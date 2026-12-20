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
#include "vulkanpipeline.h"

#include <algorithm>
#include <array>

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
    float edge[4];  // x = the edge blend's mode (CompositeOptions::edgeMode: 0 off, 1, 2); yzw spare
};
static_assert(sizeof(PostPush) == 80, "PostPush must match composite.frag's push block");

/// Bindings of the one post set layout (composite.frag reads all six; every other pass a prefix).
constexpr uint32_t kPostBindings = 6;

/// How many sets the chain allocates: bright, blur across, blur down, composite, SSS across,
/// SSS down, and the mirror composite.
constexpr uint32_t kPostSets = 7;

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
    m_compositePipeline = std::make_unique<VulkanPipeline>(m_context, compositePass, shaders.fullscreenVert,
                                                           shaders.composite, postConfig);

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
    m_scratch = makeColorTarget(m_context, m_targetPass.get(), HdrTarget::kColorFormat, m_extent); // SSS works at full resolution

    // Initialise every target to SHADER_READ_ONLY once. The composite pass samples the bloom
    // chain unconditionally (its contribution is merely weighted to zero outside PBR mode), so a
    // freshly created target that the skipped bloom/SSS passes never rendered would otherwise be
    // sampled while still in UNDEFINED layout — a validation violation, and UB on hardware.
    // Repro without this: resize the window while in a stylized shade mode. (Runs only at
    // construction/resize, when the device is idle, so the blocking submit is fine.)
    initialiseToShaderRead(m_context, {m_bloomA.image.image(), m_bloomB.image.image(), m_scratch.image.image()});

    // The SSS pass down writes straight back into the HDR resolve image (same format/usage — the
    // target pass object is compatible and size-agnostic).
    m_sssResolveFb = createFramebuffer(device, m_targetPass.get(), &m_hdrResolveView, 1, m_extent);
}

void PostProcess::destroyTargets() {
    m_sssResolveFb.reset();
    for (ColorTarget* target : {&m_bloomA, &m_bloomB, &m_scratch}) {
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

void PostProcess::recordBloom(VkCommandBuffer cmd, float threshold) {
    const float texelX = 1.0f / static_cast<float>(m_bloomExtent.width);
    const float texelY = 1.0f / static_cast<float>(m_bloomExtent.height);

    const float pushBright[4] = {threshold, 0.0f, 0.0f, 0.0f}; // the luminance where bloom starts
    const float pushH[4] = {texelX, texelY, 1.0f, 0.0f};
    const float pushV[4] = {texelX, texelY, 0.0f, 1.0f};
    runTargetPass(cmd, m_bloomA.framebuffer.get(), m_bloomExtent, *m_brightPipeline, m_brightSet, pushBright);
    runTargetPass(cmd, m_bloomB.framebuffer.get(), m_bloomExtent, *m_blurPipeline, m_blurHSet, pushH);
    runTargetPass(cmd, m_bloomA.framebuffer.get(), m_bloomExtent, *m_blurPipeline, m_blurVSet, pushV);
}

void PostProcess::recordComposite(VkCommandBuffer cmd, bool tonemap, bool bloom,
                                  float outlineWidthPx, const CompositeOptions& options) {
    const PostPush push{{tonemap ? 1.0f : 0.0f, options.bloomStrength, bloom ? 1.0f : 0.0f, outlineWidthPx},
                        {m_outlineColor[0], m_outlineColor[1], m_outlineColor[2], options.encodeSrgb ? 1.0f : 0.0f},
                        {options.uvScale[0], options.uvScale[1], options.uvOffset[0], options.uvOffset[1]},
                        {options.photoUvScale[0], options.photoUvScale[1], options.outlineFromSplats ? 1.0f : 0.0f,
                         m_outlineOpacity},
                        {options.fromMirror ? 0.0f : static_cast<float>(options.edgeMode), 0.0f, 0.0f, 0.0f}};
    const VkDescriptorSet set = (options.fromMirror && m_hasMirror) ? m_mirrorSet : m_compositeSet;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_compositePipeline->handle());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_compositePipeline->layout(), 0,
                            1, &set, 0, nullptr);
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
