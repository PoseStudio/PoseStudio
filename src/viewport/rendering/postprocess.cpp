// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file postprocess.cpp
 * @brief Implementation of PostProcess. See postprocess.h.
 */

#include "postprocess.h"

#include "descriptorutil.h"
#include "hdrtarget.h"
#include "renderpassbuilder.h"
#include "samplercache.h"
#include "vulkancommon.h"
#include "vulkancontext.h"
#include "vulkanimage.h"
#include "vulkanpipeline.h"

#include "bloompasses.h" // bloomPassScales: a wide bloom's blur passes

#include <algorithm>
#include <array>
#include <cstring>

namespace pose {

namespace {

// Push-constant block shared by all post shaders (see fullscreen.vert consumers):
//   bright:    x = threshold
//   blur:      xy = texel size, zw = blur direction
//   sss:       xy = texel size, zw = blur direction (across then down; down adds the spec attachment back)
//   composite: x = tonemap (0/1), y = bloom strength, z = bloom on (0/1),
//              w = selection-outline width in pixels (0 = none); outline.rgb = its linear color,
//              outline.w = encode sRGB in the shader (0/1); uvRect = the UV crop (scale.xy,
//              offset.xy — identity for the desktop's own composite, see CompositeOptions)
// The bright/blur/sss shaders declare only the first vec4 — a shader block may be a prefix of
// the pipeline's push range.
struct PostPush {
    float params[4];
    float outline[4];
    float uvRect[4];
    float photo[4]; // xy = the photo layer's UV scale (CompositeOptions::photoUvScale); z = the
                    // outline mask is a splat scene's opacity; w = the outline's opacity
    float edge[4];  // x = the edge blend's mode (CompositeOptions::edgeMode: 0 off, 1, 2);
                    // yzw = the camera's white balance gains LESS ONE (CompositeOptions::whiteBalance)
    float lens[12]; // THE LENS: composite.frag's lensA, lensB, lensC (CompositeOptions::lens)
};
static_assert(sizeof(PostPush) == 128, "PostPush must match composite.frag's push block (and Vulkan's least push range)");

/// composite.frag's Finish block, member for member (std140: fourteen vec4).
struct FinishBlock {
    float flags[4];      // grade on; enhancement (1 = sharpness alone, 2 = with the blurred copies); halation; bloom tinted
    float tone[4];       // brightness gamma, contrast power, saturation, vibrance
    float range[4];      // shadows, highlights, whites, blacks
    float hue0[4];       // the hue's rows; hue0[3] = it turns
    float hue1[4];
    float hue2[4];
    float tintShadow[4];
    float tintMid[4];
    float tintHigh[4];
    float lut[4];        // strength, size, tiles across, tiles down
    float bloomTint[4];
    float halation[4];
    float enhance[4];    // sharpness, its radius, clarity, texture
    float grain[4];      // dehaze, the grain's power, colored grain
};
static_assert(sizeof(FinishBlock) == 224, "FinishBlock must match composite.frag's Finish block");

/// The ring of finish blocks: one a composite recorded, so the composites of the frames in flight
/// (and the several of one offscreen picture) each read their own. A slot's stride is a multiple
/// of every uniform-buffer offset alignment a device may ask for (256 at most).
constexpr uint32_t     kFinishSlots = 16;
constexpr VkDeviceSize kFinishStride = 256;
static_assert(sizeof(FinishBlock) <= kFinishStride, "a finish block must fit its slot");

/// The block of a finish (everything off for the mirror, or with no finish at all).
FinishBlock blockOf(const PostProcessFinish& f, bool off, int lutSize, int lutColumns, int lutRows) {
    FinishBlock b{};
    b.tone[0] = b.tone[1] = b.tone[2] = 1.0f;
    b.bloomTint[0] = b.bloomTint[1] = b.bloomTint[2] = 1.0f;
    b.enhance[1] = 1.0f;
    b.grain[1] = 1.0f;
    b.lut[1] = 2.0f;
    b.lut[2] = b.lut[3] = 1.0f;
    if (off) {
        return b;
    }
    b.flags[0] = f.grade ? 1.0f : 0.0f;
    b.flags[1] = f.enhance ? (f.details ? 2.0f : 1.0f) : 0.0f;
    b.flags[2] = f.halation ? 1.0f : 0.0f;
    b.flags[3] = f.bloomTinted ? 1.0f : 0.0f;
    b.tone[0] = f.gamma;
    b.tone[1] = f.power;
    b.tone[2] = f.saturation;
    b.tone[3] = f.vibrance;
    b.range[0] = f.shadows;
    b.range[1] = f.highlights;
    b.range[2] = f.whites;
    b.range[3] = f.blacks;
    for (int i = 0; i < 3; ++i) {
        b.hue0[i] = f.hue[i];
        b.hue1[i] = f.hue[3 + i];
        b.hue2[i] = f.hue[6 + i];
        b.tintShadow[i] = f.shadowTint[i];
        b.tintMid[i] = f.midtoneTint[i];
        b.tintHigh[i] = f.highlightTint[i];
        b.bloomTint[i] = f.bloomTint[i];
        b.halation[i] = f.halationGain[i];
    }
    b.hue0[3] = f.turnsHue ? 1.0f : 0.0f;
    if (lutSize >= 2) {
        b.lut[0] = f.lutStrength;
        b.lut[1] = static_cast<float>(lutSize);
        b.lut[2] = static_cast<float>(lutColumns);
        b.lut[3] = static_cast<float>(lutRows);
    }
    b.enhance[0] = f.sharpness;
    b.enhance[1] = f.sharpenRadius;
    b.enhance[2] = f.clarity;
    b.enhance[3] = f.texture;
    b.grain[0] = f.dehaze;
    b.grain[1] = f.grainPower;
    b.grain[2] = f.grainColored ? 1.0f : 0.0f;
    return b;
}

/// Bindings of the one post set layout (composite.frag reads all six; every other pass a prefix).
constexpr uint32_t kPostBindings = 6;

/// How many sets the chain allocates: bright, blur across, blur down, composite, SSS across,
/// SSS down, the mirror composite, and one each to read the halation target and the picture's two
/// blurred copies.
constexpr uint32_t kPostSets = 10;

} // namespace

PostProcess::PostProcess(VulkanContext& context, VkRenderPass compositePass, const Sources& sources,
                         VkExtent2D extent, const Shaders& shaders)
    : m_context(context), m_extent(extent), m_hdrResolveView(sources.hdrResolve.imageView) {
    VkDevice device = m_context.device();

    // --- The target pass: one single-sample RGBA16F attachment, loaded DONT_CARE (the
    // fullscreen draw overwrites every pixel) and left sampleable. The bloom chain ping-pongs
    // A -> B -> A with each pass sampling the previous one's output: the sampled-target contract
    // orders reads before overwrites and writes before reads, both directions. ------------------
    m_targetPass = RenderPassBuilder()
                       .color(HdrTarget::kColorFormat, VK_SAMPLE_COUNT_1_BIT,
                              VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
                       .dependencies(sampledTargetDependencies(/*withDepth=*/false))
                       .build(device);

    m_sampler = m_context.samplers().get(SamplerDesc::linearClamp());

    // --- Descriptors: one 6-sampler layout, seven sets (bright / blur across / blur down /
    // composite / SSS across / SSS down + the mirror composite over another chain's images, see
    // setMirrorSource). ---------------------------------------------------------------------
    m_setLayout = createDescriptorSetLayout(
        device,
        uniformBindings(kPostBindings, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT));
    m_pool = createDescriptorPool(
        device, {poolSize(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kPostSets * kPostBindings)}, kPostSets);
    std::array<VkDescriptorSet, kPostSets> sets{};
    allocateDescriptorSets(device, m_pool.get(), m_setLayout.get(), static_cast<uint32_t>(sets.size()),
                           sets.data());
    m_brightSet = sets[0];
    m_blurHSet = sets[1];
    m_blurVSet = sets[2];
    m_compositeSet = sets[3];
    m_sssHSet = sets[4];
    m_sssVSet = sets[5];
    m_mirrorSet = sets[6];
    m_halationSet = sets[7];
    m_detailSmallSet = sets[8];
    m_detailLargeSet = sets[9];

    // --- THE FINISH: the composite's second set (a dynamic uniform block + four images) and its
    // ring of blocks, every slot starting as "nothing". -----------------------------------------
    m_finishLayout = createDescriptorSetLayout(
        device, {descriptorBinding(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, VK_SHADER_STAGE_FRAGMENT_BIT),
                 descriptorBinding(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT),
                 descriptorBinding(2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT),
                 descriptorBinding(3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT),
                 descriptorBinding(4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)});
    m_finishPool = createDescriptorPool(device,
                                        {poolSize(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1),
                                         poolSize(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4)},
                                        1);
    m_finishSet = allocateDescriptorSet(device, m_finishPool.get(), m_finishLayout.get());
    m_finishBuffer = createMappedUniformBuffer(m_context, kFinishSlots * kFinishStride);
    if (auto* mapped = static_cast<unsigned char*>(m_finishBuffer.mappedData())) {
        const FinishBlock nothing = blockOf(PostProcessFinish(), /*off=*/true, 0, 1, 1);
        for (uint32_t slot = 0; slot < kFinishSlots; ++slot) {
            std::memcpy(mapped + slot * kFinishStride, &nothing, sizeof(nothing));
        }
    }

    // --- Pipelines. All single-sample: bright/blur/SSS target the target pass, the composite the
    // caller's single-sample pass (the scene's MSAA lives in the HDR target). --------------------
    PipelineConfig postConfig;
    postConfig.pushConstantSize = sizeof(PostPush);
    postConfig.pushConstantStages = VK_SHADER_STAGE_FRAGMENT_BIT;
    postConfig.depthTestEnable = false;
    postConfig.depthWriteEnable = false;
    postConfig.blendEnable = false;
    postConfig.descriptorSetLayouts = {m_setLayout.get()};
    postConfig.singleSample = true;
    m_brightPipeline = std::make_unique<VulkanPipeline>(m_context, m_targetPass.get(), shaders.fullscreenVert,
                                                        shaders.bright, postConfig);
    m_blurPipeline = std::make_unique<VulkanPipeline>(m_context, m_targetPass.get(), shaders.fullscreenVert,
                                                      shaders.blur, postConfig);
    m_sssPipeline = std::make_unique<VulkanPipeline>(m_context, m_targetPass.get(), shaders.fullscreenVert,
                                                     shaders.sssBlur, postConfig);
    PipelineConfig compositeConfig = postConfig; // ... the composite with the finish set beside its own
    compositeConfig.descriptorSetLayouts = {m_setLayout.get(), m_finishLayout.get()};
    m_compositePipeline = std::make_unique<VulkanPipeline>(m_context, compositePass, shaders.fullscreenVert,
                                                           shaders.composite, compositeConfig);

    createTargets();
    updateDescriptors(sources);
}

PostProcess::~PostProcess() = default; // members clean up in reverse declaration order

void PostProcess::resize(VkExtent2D extent, const Sources& sources) {
    m_extent = extent;
    m_hdrResolveView = sources.hdrResolve.imageView;
    destroyTargets();
    createTargets();
    updateDescriptors(sources);
}

void PostProcess::createTargets() {
    VkDevice device = m_context.device();
    m_bloomExtent = {std::max(m_extent.width / 2, 1u), std::max(m_extent.height / 2, 1u)};

    m_bloomA = makeColorTarget(m_context, m_targetPass.get(), HdrTarget::kColorFormat, m_bloomExtent);
    m_bloomB = makeColorTarget(m_context, m_targetPass.get(), HdrTarget::kColorFormat, m_bloomExtent);
    m_halation = makeColorTarget(m_context, m_targetPass.get(), HdrTarget::kColorFormat, m_bloomExtent);
    m_detailSmall = makeColorTarget(m_context, m_targetPass.get(), HdrTarget::kColorFormat, m_bloomExtent);
    m_detailLarge = makeColorTarget(m_context, m_targetPass.get(), HdrTarget::kColorFormat, m_bloomExtent);
    m_scratch = makeColorTarget(m_context, m_targetPass.get(), HdrTarget::kColorFormat, m_extent); // SSS works at full resolution

    // Initialise every target to SHADER_READ_ONLY once. The composite pass samples the bloom
    // chain unconditionally (its contribution is merely weighted to zero outside PBR mode), so a
    // freshly created target that the skipped bloom/SSS passes never rendered would otherwise be
    // sampled while still in UNDEFINED layout — a validation violation, and UB on hardware.
    // Repro without this: resize the window while in a stylized shade mode. (Runs only at
    // construction/resize, when the device is idle, so the blocking submit is fine.)
    initialiseToShaderRead(m_context, {m_bloomA.image.image(), m_bloomB.image.image(), m_scratch.image.image(),
                                       m_halation.image.image(), m_detailSmall.image.image(),
                                       m_detailLarge.image.image()});

    // The SSS pass down writes straight back into the HDR resolve image (same format/usage — the
    // target pass object is compatible and size-agnostic).
    m_sssResolveFb = createFramebuffer(device, m_targetPass.get(), &m_hdrResolveView, 1, m_extent);
}

void PostProcess::destroyTargets() {
    m_sssResolveFb.reset();
    for (ColorTarget* target : {&m_bloomA, &m_bloomB, &m_scratch, &m_halation, &m_detailSmall, &m_detailLarge}) {
        target->framebuffer.reset();
        target->image.reset();
    }
}

void PostProcess::writeSet(VkDescriptorSet set, std::initializer_list<const VkDescriptorImageInfo*> named) {
    VkDescriptorImageInfo infos[kPostBindings];
    uint32_t              count = 0;
    for (const VkDescriptorImageInfo* info : named) {
        infos[count++] = *info;
    }
    for (; count < kPostBindings; ++count) {
        infos[count] = **named.begin();
    }
    writeCombinedImageSamplers(m_context.device(), set, 0, infos, kPostBindings);
}

void PostProcess::updateDescriptors(const Sources& sources) {
    const VkDescriptorImageInfo aInfo = sampledImageInfo(m_bloomA.image.view(), m_sampler);
    const VkDescriptorImageInfo bInfo = sampledImageInfo(m_bloomB.image.view(), m_sampler);
    const VkDescriptorImageInfo scratch = scratchInfo();

    // What each set reads: bright the HDR image; blur across bloom A; blur down bloom B; the
    // composite the HDR image + bloom A + the selection-outline mask + the PHOTO layer (the
    // splats, laid over at the end) + the scene's COVERAGE, per layer texel and per pixel (the
    // edge blend); SSS across the HDR image; SSS down the scratch target + the SPECULAR resolve
    // (added back after the blur — the blur must never smear glints).
    //
    // The DUPLICATE-WRITE trick (writeSet): every set uses the same six-binding layout, but most
    // shaders declare only binding 0 (or 0 and 1). Vulkan requires every binding a pipeline's
    // layout declares to hold a valid descriptor when the set is bound (VUID-vkCmdDraw-None-02699
    // and kin), whether or not the shader reads it — so a pass's unused bindings are written with
    // its binding-0 image again rather than left uninitialised. One layout + one pool for every
    // pass in exchange for a few redundant writes.
    writeSet(m_brightSet, {&sources.hdrResolve});
    writeSet(m_blurHSet, {&aInfo});
    writeSet(m_blurVSet, {&bInfo});
    writeSet(m_compositeSet, {&sources.hdrResolve, &aInfo, &sources.outlineMask, &sources.photo, &sources.coverage,
                              &sources.coverageFull});
    writeSet(m_sssHSet, {&sources.hdrResolve});
    writeSet(m_sssVSet, {&scratch, &sources.hdrSpecResolve});
    const VkDescriptorImageInfo halation = sampledImageInfo(m_halation.image.view(), m_sampler);
    const VkDescriptorImageInfo smallCopy = sampledImageInfo(m_detailSmall.image.view(), m_sampler);
    const VkDescriptorImageInfo largeCopy = sampledImageInfo(m_detailLarge.image.view(), m_sampler);
    writeSet(m_halationSet, {&halation});
    writeSet(m_detailSmallSet, {&smallCopy});
    writeSet(m_detailLargeSet, {&largeCopy});
    writeFinishSet();
    // The mirror set follows the images it was pointed at (setMirrorSource) and, with none, this
    // chain's own composite inputs — valid either way, so a stray bind can never fault.
    if (m_hasMirror) {
        writeSet(m_mirrorSet, {&m_mirrorInfos[0], &m_mirrorInfos[1], &m_mirrorInfos[2], &m_mirrorInfos[3],
                               &m_mirrorInfos[4], &m_mirrorInfos[5]});
    } else {
        writeSet(m_mirrorSet, {&sources.hdrResolve, &aInfo, &sources.outlineMask, &sources.photo, &sources.coverage,
                               &sources.coverageFull});
    }
}

void PostProcess::writeFinishSet() {
    VkDevice                     device = m_context.device();
    const VkDescriptorBufferInfo block = bufferInfo(m_finishBuffer.handle(), sizeof(FinishBlock), 0);
    writeBufferDescriptors(device, m_finishSet, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, &block, 1);
    const VkDescriptorImageInfo halation = sampledImageInfo(m_halation.image.view(), m_sampler);
    const VkDescriptorImageInfo images[4] = {halation, sampledImageInfo(m_detailSmall.image.view(), m_sampler),
                                             sampledImageInfo(m_detailLarge.image.view(), m_sampler),
                                             m_lut ? sampledImageInfo(m_lut->imageView(), m_sampler) : halation};
    writeCombinedImageSamplers(device, m_finishSet, 1, images, 4);
}

void PostProcess::setLut(const float* rgb, int size) {
    m_lut.reset();
    m_lutSize = 0;
    m_lutColumns = m_lutRows = 1;
    if (rgb != nullptr && size >= 2 && size <= 128) {
        // The cube's blue slices as TILES of size x size texels, as near a square of them as will
        // do (one long strip of a 65-cube's slices is wider than a device need allow an image):
        // the composite reads two neighbouring slices and blends them (composite.frag's lutAt).
        int columns = 1;
        while (columns * columns < size) {
            ++columns;
        }
        const int            rows = (size + columns - 1) / columns;
        const uint32_t       width = static_cast<uint32_t>(columns * size);
        const uint32_t       height = static_cast<uint32_t>(rows * size);
        std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4u, 0);
        for (int b = 0; b < size; ++b) {
            const int tileX = (b % columns) * size;
            const int tileY = (b / columns) * size;
            for (int g = 0; g < size; ++g) {
                for (int r = 0; r < size; ++r) {
                    const float* in = rgb + (static_cast<size_t>(b) * static_cast<size_t>(size) + static_cast<size_t>(g)) *
                                                static_cast<size_t>(size) * 3u +
                                      static_cast<size_t>(r) * 3u;
                    uint8_t* out = pixels.data() +
                                   (static_cast<size_t>(tileY + g) * width + static_cast<size_t>(tileX + r)) * 4u;
                    for (int c = 0; c < 3; ++c) {
                        const float v = in[c] == in[c] ? std::clamp(in[c], 0.0f, 1.0f) : 0.0f; // (a NaN: black)
                        out[c] = static_cast<uint8_t>(v * 255.0f + 0.5f);
                    }
                    out[3] = 255;
                }
            }
        }
        m_lut = std::make_unique<VulkanTexture>(m_context, pixels.data(), width, height, /*srgb=*/false);
        m_lutSize = size;
        m_lutColumns = columns;
        m_lutRows = rows;
    }
    writeFinishSet();
}

void PostProcess::runTargetPass(VkCommandBuffer cmd, VkFramebuffer framebuffer, VkExtent2D extent,
                                const VulkanPipeline& pipeline, VkDescriptorSet set, const float params[4]) {
    PostPush push{};
    for (int i = 0; i < 4; ++i) {
        push.params[i] = params[i];
    }
    runFullscreenPass(cmd, m_targetPass.get(), framebuffer, extent, pipeline, set, &push, sizeof(push));
}

void PostProcess::setOutlineStyle(const glm::vec3& colorLinear, float opacity) {
    m_outlineColor[0] = colorLinear.x;
    m_outlineColor[1] = colorLinear.y;
    m_outlineColor[2] = colorLinear.z;
    m_outlineOpacity = std::clamp(opacity, 0.0f, 1.0f);
}

void PostProcess::recordSss(VkCommandBuffer cmd) {
    // Full-res masked blur, across into the scratch target, down back into the HDR resolve image
    // — the rest of the chain (bloom, composite) just sees the diffused image.
    const float texelX = 1.0f / static_cast<float>(m_extent.width);
    const float texelY = 1.0f / static_cast<float>(m_extent.height);
    const float pushH[4] = {texelX, texelY, 1.0f, 0.0f};
    const float pushV[4] = {texelX, texelY, 0.0f, 1.0f};
    runTargetPass(cmd, m_scratch.framebuffer.get(), m_extent, *m_sssPipeline, m_sssHSet, pushH);
    runTargetPass(cmd, m_sssResolveFb.get(), m_extent, *m_sssPipeline, m_sssVSet, pushV);
}

void PostProcess::recordBloom(VkCommandBuffer cmd, float threshold, float radius) {
    Glow glow;
    glow.threshold = threshold;
    glow.bloomRadius = radius;
    recordGlow(cmd, glow);
}

void PostProcess::recordGlow(VkCommandBuffer cmd, const Glow& glow) {
    const float texelX = 1.0f / static_cast<float>(m_bloomExtent.width);
    const float texelY = 1.0f / static_cast<float>(m_bloomExtent.height);

    // The bright light: nothing under the threshold, all of it a knee's width above.
    const float pushBright[4] = {glow.threshold, glow.knee, 0.0f, 0.0f};
    runTargetPass(cmd, m_bloomA.framebuffer.get(), m_bloomExtent, *m_brightPipeline, m_brightSet, pushBright);
    // THE BLUR: across into B and down into the target, once a pass — one pass at the kernel's
    // own width (a radius of 1: the chain as it always ran), more for a wider glow, each spread
    // no further than what the passes before it have smoothed (util/bloompasses.h). The blur
    // shader takes its tap spacing from the direction's length, so a pass's scale rides in it.
    float scales[kBloomMostPasses];
    if (glow.halation) {
        // THE HALATION first, while A still holds the bright light as extracted: its first pass
        // reads A, the rest the halation target itself.
        const int passes = bloomPassScales(glow.halationRadius, scales);
        for (int i = 0; i < passes; ++i) {
            const float pushH[4] = {texelX, texelY, scales[i], 0.0f};
            const float pushV[4] = {texelX, texelY, 0.0f, scales[i]};
            runTargetPass(cmd, m_bloomB.framebuffer.get(), m_bloomExtent, *m_blurPipeline,
                          i == 0 ? m_blurHSet : m_halationSet, pushH);
            runTargetPass(cmd, m_halation.framebuffer.get(), m_bloomExtent, *m_blurPipeline, m_blurVSet, pushV);
        }
    }
    if (glow.bloom) {
        const int passes = bloomPassScales(glow.bloomRadius, scales);
        for (int i = 0; i < passes; ++i) {
            const float pushH[4] = {texelX, texelY, scales[i], 0.0f};
            const float pushV[4] = {texelX, texelY, 0.0f, scales[i]};
            runTargetPass(cmd, m_bloomB.framebuffer.get(), m_bloomExtent, *m_blurPipeline, m_blurHSet, pushH);
            runTargetPass(cmd, m_bloomA.framebuffer.get(), m_bloomExtent, *m_blurPipeline, m_blurVSet, pushV);
        }
    }
}

void PostProcess::recordDetail(VkCommandBuffer cmd, float heightScale, float largeRadius) {
    const float texelX = 1.0f / static_cast<float>(m_bloomExtent.width);
    const float texelY = 1.0f / static_cast<float>(m_bloomExtent.height);
    const float scale = std::max(heightScale, 1.0f);
    const auto  blur = [&](VkDescriptorSet from, const ColorTarget& into, float by) {
        const float pushH[4] = {texelX, texelY, by, 0.0f};
        const float pushV[4] = {texelX, texelY, 0.0f, by};
        runTargetPass(cmd, m_bloomB.framebuffer.get(), m_bloomExtent, *m_blurPipeline, from, pushH);
        runTargetPass(cmd, into.framebuffer.get(), m_bloomExtent, *m_blurPipeline, m_blurVSet, pushV);
    };
    // The picture's light at half size, as it is (bloombright.frag's plain copy) ...
    const float pushCopy[4] = {0.0f, 1.0f, 1.0f, 0.0f};
    runTargetPass(cmd, m_detailSmall.framebuffer.get(), m_bloomExtent, *m_brightPipeline, m_brightSet, pushCopy);
    // ... THE SMALL COPY: one bloom pass wide (more passes only for a picture taller than the
    // reference) ...
    float scales[kBloomMostPasses];
    int   passes = bloomPassScales(scale, scales);
    for (int i = 0; i < passes; ++i) {
        blur(m_detailSmallSet, m_detailSmall, scales[i]);
    }
    // ... and THE LARGE ONE: the small one blurred on by the rest of a bloom of the large radius
    // (cameralook.cpp's makeDetailPictures: the passes after the first).
    passes = bloomPassScales(std::max(largeRadius, 1.0f) * scale, scales);
    bool first = true;
    for (int i = 1; i < passes; ++i) {
        blur(first ? m_detailSmallSet : m_detailLargeSet, m_detailLarge, scales[i]);
        first = false;
    }
    if (first) {
        blur(m_detailSmallSet, m_detailLarge, 1.0f); // (a large radius of one pass: the small copy, once more)
    }
}

void PostProcess::recordComposite(VkCommandBuffer cmd, bool tonemap, bool bloom,
                                  float outlineWidthPx, const CompositeOptions& options) {
    const PostPush push{{tonemap ? 1.0f : 0.0f, options.bloomStrength, bloom ? 1.0f : 0.0f, outlineWidthPx},
                        {m_outlineColor[0], m_outlineColor[1], m_outlineColor[2], options.encodeSrgb ? 1.0f : 0.0f},
                        {options.uvScale[0], options.uvScale[1], options.uvOffset[0], options.uvOffset[1]},
                        {options.photoUvScale[0], options.photoUvScale[1], options.outlineFromSplats ? 1.0f : 0.0f,
                         m_outlineOpacity},
                        {options.fromMirror ? 0.0f : static_cast<float>(options.edgeMode), options.whiteBalance[0] - 1.0f,
                         options.whiteBalance[1] - 1.0f, options.whiteBalance[2] - 1.0f},
                        {options.lens[0], options.lens[1], options.lens[2], options.lens[3], options.lens[4], options.lens[5],
                         options.lens[6], options.lens[7], options.lens[8], options.lens[9], options.lens[10], options.lens[11]}};
    // THE FINISH: this composite's block in the ring's next slot (nothing for the mirror), read
    // through the finish set at that slot's offset.
    const uint32_t slot = m_finishSlot;
    m_finishSlot = (m_finishSlot + 1) % kFinishSlots;
    const uint32_t offset = slot * static_cast<uint32_t>(kFinishStride);
    if (auto* mapped = static_cast<unsigned char*>(m_finishBuffer.mappedData())) {
        const FinishBlock block = blockOf(options.finish, options.fromMirror, m_lutSize, m_lutColumns, m_lutRows);
        std::memcpy(mapped + offset, &block, sizeof(block));
    }
    const VkDescriptorSet sets[2] = {(options.fromMirror && m_hasMirror) ? m_mirrorSet : m_compositeSet, m_finishSet};
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_compositePipeline->handle());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_compositePipeline->layout(), 0,
                            2, sets, 1, &offset);
    vkCmdPushConstants(cmd, m_compositePipeline->layout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

void PostProcess::setMirrorSource(const VkDescriptorImageInfo& hdrResolve, const VkDescriptorImageInfo& bloom,
                                  const VkDescriptorImageInfo& outlineMask, const VkDescriptorImageInfo& photo,
                                  const VkDescriptorImageInfo& coverage,
                                  const VkDescriptorImageInfo& coverageFull) {
    m_mirrorInfos[0] = hdrResolve;
    m_mirrorInfos[1] = bloom;
    m_mirrorInfos[2] = outlineMask;
    m_mirrorInfos[3] = photo;
    m_mirrorInfos[4] = coverage;
    m_mirrorInfos[5] = coverageFull;
    m_hasMirror = true;
    writeCombinedImageSamplers(m_context.device(), m_mirrorSet, 0, m_mirrorInfos, kPostBindings);
}

void PostProcess::clearMirrorSource() {
    if (!m_hasMirror) {
        return;
    }
    m_hasMirror = false;
    // Point the set back at this chain's own images (they outlive the mirror's) so it stays valid.
    const VkDescriptorImageInfo aInfo = sampledImageInfo(m_bloomA.image.view(), m_sampler);
    writeSet(m_mirrorSet, {&aInfo});
}

VkDescriptorImageInfo PostProcess::bloomInfo() const {
    return sampledImageInfo(m_bloomA.image.view(), m_sampler);
}

VkDescriptorImageInfo PostProcess::scratchInfo() const {
    return sampledImageInfo(m_scratch.image.view(), m_sampler);
}

} // namespace pose
