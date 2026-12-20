// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonlines.cpp
 * @brief Implementation of ToonLines. See toonlines.h for the passes and what is borrowed.
 */

#include "toonlines.h"

#include "descriptorutil.h"
#include "hdrtarget.h"
#include "renderpassbuilder.h"
#include "samplercache.h"
#include "vulkancommon.h"
#include "vulkancontext.h"
#include "vulkanpipeline.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>

namespace pose {

namespace {

/// Bindings of the one set layout (toonedgems.frag reads all three; every other pass a prefix).
constexpr uint32_t kToonBindings = 3;
/// The sets: the edge pass's, one reading each scratch target, the thinning pass's.
constexpr uint32_t kToonSets = 4;

/// The line passes' push block (toonedge.frag / toonfeature.frag / toonthin.frag / toonline.frag
/// declare the four vec4s each under its own names — see the builders below).
struct ToonPush {
    float a[4];
    float b[4];
    float c[4];
    float d[4];
};
static_assert(sizeof(ToonPush) == 64, "ToonPush must match the push block of the four toon line shaders");

// --- THE FIRST FAMILY's dials as thresholds (toonedge.frag): what a difference between two
// neighbouring pixels must pass at a sensitivity of 0 ("most") and of 1 ("least"). ---------------
/// An OUTLINE: a relative depth step of 6% .. 0.35%.
constexpr float kOutlineStepMost = 0.06f;
constexpr float kOutlineStepLeast = 0.0035f;
/// A CREASE: a turn of the normal of 1 - cos = 0.9 .. 0.027 (a right angle and more .. thirteen
/// degrees).
constexpr float kCreaseTurnMost = 0.9f;
constexpr float kCreaseTurnLeast = 0.027f;
/// A TEXTURE line: a color signature step of 0.4 .. 0.02.
constexpr float kTextureStepMost = 0.4f;
constexpr float kTextureStepLeast = 0.02f;
/// How much each kind weighs — outline, crease, texture: a crease and a texture border weigh less
/// than an outline, so they come out as lighter (thinner) lines (toonline.frag).
constexpr float kEdgeWeights[3] = {1.0f, 0.75f, 0.65f};

// --- THE FEATURE FAMILY's one dial as thresholds (toonfeature.frag). ---------------------------
/// A FOLD: a curvature of 140 .. 9 per metre.
constexpr float kFoldCurvatureMost = 140.0f;
constexpr float kFoldCurvatureLeast = 9.0f;
/// A PAINTED border: a signature step of 0.12 .. 0.006 (half the texture lines' own: an areola's
/// rim and a lip's are faint borders, a pixel of them a fraction of the whole step).
constexpr float kPaintedStepMost = 0.12f;
constexpr float kPaintedStepLeast = 0.006f;
/// How much each kind weighs — form (a fold), painted, the eye's opening.
constexpr float kFeatureWeights[3] = {0.9f, 0.8f, 1.0f};
/// How far either side of the pixel a fold's two points stand IN THE SCENE, in metres: the
/// normals' turn is read between two points seven millimetres apart (a mesh's fold is a triangle
/// or two wide, and a narrower look sees the even turn inside one triangle and no fold).
constexpr float kFoldReach = 0.0035f;

/// The blur that widens a band is never under a pixel: it is what takes the stair-steps of the
/// pixel grid out of a band (a crease's and a texture line's are found per pixel) and what makes
/// an isolated speck of a band — the noise in a head of hair cards — too faint to pass the cut.
/// Chosen by looking, at 0.5 / 0.8 / 1.1: at half a pixel a line kept its steps.
constexpr float kLineSigmaFloor = 1.0f;

/// A sensitivity dial (0..1) as the threshold a difference must pass: `least` at a sensitivity
/// of 1, `most` at 0, exponentially between (each step of the dial changes what it finds by the
/// same factor); 0 = off.
float thresholdOf(float sensitivity, float most, float least) {
    if (sensitivity <= 0.0f) {
        return 0.0f;
    }
    return most * std::pow(least / most, std::clamp(sensitivity, 0.0f, 1.0f));
}

/// A band `width` pixels wide, at full strength, blurred by a Gaussian of `sigma`: its value
/// `x` pixels from its middle.
float blurredBand(float x, float width, float sigma) {
    const float k = 1.0f / (sigma * 1.41421356f);
    return 0.5f * (std::erf((x + 0.5f * width) * k) - std::erf((x - 0.5f * width) * k));
}

/// toonline.frag's push block, by name:
///   @p texelX, @p texelY  one pixel in UV;
///   @p sigma              the Gaussian's sigma in pixels (0 = no blur: the band is read as it is);
///   @p dirX, @p dirY      the blur's direction (across = 1,0; down = 0,1);
///   @p lay                the pass that LAYS the line over the scene (the overlay pass) rather
///                         than writing the blurred band on;
///   @p cutOutside, @p cutInside  the threshold's two ends — the band's value half a pixel
///                         outside and inside the line's edge, a straight ramp between them;
///   @p bandIsLine         no cut: the band itself is the line, at its own strength;
///   @p opacity            the line's opacity.
ToonPush linePush(float texelX, float texelY, float sigma, float dirX, float dirY, bool lay, float cutOutside,
                  float cutInside, bool bandIsLine, float opacity) {
    return ToonPush{{texelX, texelY, sigma, 0.0f},
                    {dirX, dirY, lay ? 1.0f : 0.0f, 0.0f},
                    {cutOutside, cutInside, bandIsLine ? 1.0f : 0.0f, opacity},
                    {0.0f, 0.0f, 0.0f, 0.0f}};
}

} // namespace

ToonLines::ToonLines(VulkanContext& context, VkRenderPass targetPass, const Sources& sources, VkExtent2D extent,
                     const Shaders& shaders)
    : m_context(context), m_extent(extent), m_targetPass(targetPass), m_sceneColorView(sources.sceneColor.imageView),
      m_firstFramebuffer(sources.scratchFramebuffer) {
    VkDevice device = m_context.device();

    // --- The overlay pass: the single RGBA16F attachment of the target pass LOADED, drawn over
    // and left sampleable — the lines blended into the HDR resolve. Its contents come from the
    // scene pass's resolve (a color write) and were just sampled by the lines' first pass (a
    // fragment read): both must be done before this pass loads and writes, and its writes must
    // be visible to the passes that sample the image after it. ------------------------------
    {
        std::array<VkSubpassDependency, 2> deps{};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].dstSubpass = 0;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].srcSubpass = 0;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        m_overlayPass = RenderPassBuilder()
                            .colorLoaded(HdrTarget::kColorFormat, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
                            .dependencies(deps)
                            .build(device);
    }

    m_sampler = m_context.samplers().get(SamplerDesc::linearClamp());

    // --- Descriptors: one 3-sampler layout, four sets (see the members' notes). ----------------
    m_setLayout = createDescriptorSetLayout(
        device,
        uniformBindings(kToonBindings, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT));
    m_pool = createDescriptorPool(
        device, {poolSize(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kToonSets * kToonBindings)}, kToonSets);
    std::array<VkDescriptorSet, kToonSets> sets{};
    allocateDescriptorSets(device, m_pool.get(), m_setLayout.get(), static_cast<uint32_t>(sets.size()), sets.data());
    m_edgeSet = sets[0];
    m_firstSet = sets[1];
    m_secondSet = sets[2];
    m_thinSet = sets[3];

    // --- Pipelines, all single-sample and depth-free. Where the lines belong and the blur across
    // write plain targets; the blur down lays the line over the scene's color — blended by its
    // coverage, the color's alpha left as it is. --------------------------------------------
    PipelineConfig config;
    config.pushConstantSize = sizeof(ToonPush);
    config.pushConstantStages = VK_SHADER_STAGE_FRAGMENT_BIT;
    config.depthTestEnable = false;
    config.depthWriteEnable = false;
    config.blendEnable = false;
    config.descriptorSetLayouts = {m_setLayout.get()};
    config.singleSample = true;
    m_edgePipeline =
        std::make_unique<VulkanPipeline>(m_context, m_targetPass, shaders.fullscreenVert, shaders.edge, config);
    m_blurPipeline =
        std::make_unique<VulkanPipeline>(m_context, m_targetPass, shaders.fullscreenVert, shaders.line, config);
    m_featurePipeline =
        std::make_unique<VulkanPipeline>(m_context, m_targetPass, shaders.fullscreenVert, shaders.feature, config);
    m_thinPipeline =
        std::make_unique<VulkanPipeline>(m_context, m_targetPass, shaders.fullscreenVert, shaders.thin, config);
    config.blendEnable = true;
    config.colorWriteAlpha = false;
    m_linePipeline = std::make_unique<VulkanPipeline>(m_context, m_overlayPass.get(), shaders.fullscreenVert,
                                                      shaders.line, config);

    createTargets();
    updateDescriptors(sources);
}

ToonLines::~ToonLines() = default; // members clean up in reverse declaration order

void ToonLines::resize(VkExtent2D extent, const Sources& sources) {
    m_extent = extent;
    m_sceneColorView = sources.sceneColor.imageView;
    m_firstFramebuffer = sources.scratchFramebuffer;
    m_overlayFramebuffer.reset();
    m_second.framebuffer.reset();
    m_second.image.reset();
    createTargets();
    updateDescriptors(sources);
}

void ToonLines::createTargets() {
    // Scratch 2, at full resolution like scratch 1, moved to the read layout once, as every
    // sampled target of the post chain is (attachmentimage.h: initialiseToShaderRead). Every pass
    // that samples it today runs after one that drew into it, so nothing reads the fresh image —
    // the transition keeps that true by construction should the order of the passes ever change.
    // (Runs only at construction/resize, when the device is idle, so the blocking submit is fine.)
    m_second = makeColorTarget(m_context, m_targetPass, HdrTarget::kColorFormat, m_extent);
    initialiseToShaderRead(m_context, {m_second.image.image()});
    // The lines are blended over the HDR resolve itself, through the overlay pass.
    m_overlayFramebuffer = createFramebuffer(m_context.device(), m_overlayPass.get(), &m_sceneColorView, 1, m_extent);
}

void ToonLines::updateDescriptors(const Sources& sources) {
    const VkDescriptorImageInfo second = sampledImageInfo(m_second.image.view(), m_sampler);

    // Every set uses the same three-binding layout, but most of the shaders declare only binding
    // 0 (or 0 and 1). The bindings a set does not name hold its binding-0 image again rather than
    // nothing: every binding the pipeline layout declares is then a valid descriptor when the set
    // is bound, whether or not the shader reads it (the post chain's rule — postprocess.cpp).
    const auto writeSet = [&](VkDescriptorSet set, std::initializer_list<const VkDescriptorImageInfo*> named) {
        VkDescriptorImageInfo infos[kToonBindings];
        uint32_t              count = 0;
        for (const VkDescriptorImageInfo* info : named) {
            infos[count++] = *info;
        }
        for (; count < kToonBindings; ++count) {
            infos[count] = **named.begin();
        }
        writeCombinedImageSamplers(m_context.device(), set, 0, infos, kToonBindings);
    };
    // Where the lines belong reads the scene's color and its record (and, toonedgems.frag alone,
    // the scene's depth: a multisampled image there); the two blurs the stage before; the feature
    // lines' thinning their field and the scene's color (for the line's tint).
    writeSet(m_edgeSet, {&sources.sceneColor, &sources.sceneRecord, &sources.sceneDepth});
    writeSet(m_firstSet, {&sources.scratch});
    writeSet(m_secondSet, {&second});
    writeSet(m_thinSet, {&sources.scratch, &sources.sceneColor});
}

void ToonLines::record(VkCommandBuffer cmd, const Settings& lines) {
    const float texelX = 1.0f / static_cast<float>(m_extent.width);
    const float texelY = 1.0f / static_cast<float>(m_extent.height);
    const float tap = std::max(lines.tapPx, 0.5f);

    // 1. WHERE the lines belong (toonedge.frag), into scratch 1: a band about `tap` pixels wide.
    // The dials become thresholds here (the constants at the top of this file). A crease and a
    // texture border weigh less than an outline, so they come out as lighter lines
    // (toonline.frag).
    // (The w's: the scene camera's depth terms, for the outlines read off the depth buffer sample
    // by sample — toonedgems.frag.)
    const ToonPush edge{{texelX, texelY, tap, lines.orthoScale},
                        {lines.color[0], lines.color[1], lines.color[2], std::clamp(lines.tint, 0.0f, 1.0f)},
                        {thresholdOf(lines.outline, kOutlineStepMost, kOutlineStepLeast),
                         thresholdOf(lines.crease, kCreaseTurnMost, kCreaseTurnLeast),
                         thresholdOf(lines.texture, kTextureStepMost, kTextureStepLeast), lines.depthA},
                        {kEdgeWeights[0], kEdgeWeights[1], kEdgeWeights[2], lines.depthB}};
    runFullscreenPass(cmd, m_targetPass, m_firstFramebuffer, m_extent, *m_edgePipeline, m_edgeSet, &edge,
                      sizeof(edge));
    // 2. THEIR WIDTH: the band widened and laid over the scene's color.
    const float opacity = std::clamp(lines.opacity, 0.0f, 1.0f);
    layBand(cmd, /*bandInFirst=*/true, lines.widthPx, tap, opacity);

    // 3. THE FEATURE LINES, a second family over the first (toonfeature.frag has what they are):
    // found in the same record — the scene's color has the first family's lines in it by now,
    // its alpha (the second signature) untouched — thinned to a band (toonthin.frag), and given
    // their own width. One dial for the three kinds: a fold's curvature of 140 .. 9 per metre —
    // the normals' turn between two points seven millimetres apart in the scene (kFoldReach
    // either side of the pixel: a mesh's fold is a triangle or two wide, and a narrower look
    // sees the even turn inside one triangle and no fold), a difference of 1 .. 0.06 between the
    // two normals along the line joining them — a painted border's signature step of
    // 0.12 .. 0.006 (half the texture lines' own: an areola's rim and a lip's are faint borders,
    // a pixel of them a fraction of the whole step); the eyes' openings whenever the family is on.
    if (lines.feature <= 0.0f || lines.pixelWorld <= 0.0f) {
        return;
    }
    const ToonPush feature{{texelX, texelY, tap, lines.orthoScale},
                           {lines.color[0], lines.color[1], lines.color[2], std::clamp(lines.tint, 0.0f, 1.0f)},
                           {thresholdOf(lines.feature, kFoldCurvatureMost, kFoldCurvatureLeast),
                            thresholdOf(lines.feature, kPaintedStepMost, kPaintedStepLeast), 1.0f, lines.pixelWorld},
                           {kFeatureWeights[0], kFeatureWeights[1], kFeatureWeights[2], kFoldReach}};
    runFullscreenPass(cmd, m_targetPass, m_firstFramebuffer, m_extent, *m_featurePipeline, m_edgeSet, &feature,
                      sizeof(feature));
    runFullscreenPass(cmd, m_targetPass, m_second.framebuffer.get(), m_extent, *m_thinPipeline, m_thinSet, &feature,
                      sizeof(feature));
    // 4. … and THEIR width (the band is in scratch 2 this time).
    layBand(cmd, /*bandInFirst=*/false, lines.featureWidthPx, tap, opacity);
}

void ToonLines::layBand(VkCommandBuffer cmd, bool bandInFirst, float widthPx, float tap, float opacity) {
    const float texelX = 1.0f / static_cast<float>(m_extent.width);
    const float texelY = 1.0f / static_cast<float>(m_extent.height);
    // The band is in one scratch target; the blur across goes into the other.
    const VkDescriptorSet bandSet = bandInFirst ? m_firstSet : m_secondSet;
    const VkDescriptorSet blurredSet = bandInFirst ? m_secondSet : m_firstSet;
    const VkFramebuffer   blurredFb = bandInFirst ? m_second.framebuffer.get() : m_firstFramebuffer;

    // THE WIDTH. A line no wider than the band is the band itself, at its strength (and
    // fainter still below the band's width); a wider one is the band blurred and cut where a
    // full-strength band's blurred value stands at half the width — with the values half a pixel
    // to either side as the two ends of an antialiased edge, a straight ramp between them.
    const float width = std::max(widthPx, 0.05f);
    if (width <= tap * 1.15f) {
        const ToonPush lay = linePush(texelX, texelY, /*sigma=*/0.0f, /*dir=*/0.0f, 1.0f, /*lay=*/true,
                                      /*cutOutside=*/0.0f, /*cutInside=*/1.0f, /*bandIsLine=*/true,
                                      opacity * std::min(width / tap, 1.0f));
        runFullscreenPass(cmd, m_overlayPass.get(), m_overlayFramebuffer.get(), m_extent, *m_linePipeline, bandSet,
                          &lay, sizeof(lay));
        return;
    }
    const float half = 0.5f * width;
    const float sigma = std::max(0.6f * half, kLineSigmaFloor);
    const float outside = blurredBand(half + 0.5f, tap, sigma);
    const float inside = std::max(blurredBand(std::max(half - 0.5f, 0.0f), tap, sigma), outside + 1.0e-4f);
    const ToonPush across = linePush(texelX, texelY, sigma, /*dir=*/1.0f, 0.0f, /*lay=*/false, /*cutOutside=*/0.0f,
                                     /*cutInside=*/1.0f, /*bandIsLine=*/false, /*opacity=*/1.0f);
    const ToonPush down = linePush(texelX, texelY, sigma, /*dir=*/0.0f, 1.0f, /*lay=*/true, outside, inside,
                                   /*bandIsLine=*/false, opacity);
    runFullscreenPass(cmd, m_targetPass, blurredFb, m_extent, *m_blurPipeline, bandSet, &across, sizeof(across));
    runFullscreenPass(cmd, m_overlayPass.get(), m_overlayFramebuffer.get(), m_extent, *m_linePipeline, blurredSet,
                      &down, sizeof(down));
}

} // namespace pose
