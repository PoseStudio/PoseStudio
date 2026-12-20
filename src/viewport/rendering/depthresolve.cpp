// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file depthresolve.cpp
 * @brief Implementation of DepthResolve. See depthresolve.h.
 */

#include "depthresolve.h"

#include "descriptorutil.h"
#include "fullscreenpass.h"
#include "vulkancommon.h"
#include "vulkancontext.h"
#include "vulkanpipeline.h"

namespace pose {

namespace {

/// depthresolve.frag's push block: params.x = the sample count (the rest of the vec4 unused).
struct DepthResolvePush {
    float samples;
    float pad[3];
};
static_assert(sizeof(DepthResolvePush) == 16, "DepthResolvePush must match depthresolve.frag's push block");

} // namespace

DepthResolve::DepthResolve(VulkanContext& context, VkRenderPass depthRenderPass,
                           const VkDescriptorImageInfo& msaaDepth, uint32_t sampleCount,
                           const std::vector<char>& fullscreenVertSpirv,
                           const std::vector<char>& depthResolveFragSpirv)
    : m_context(context), m_renderPass(depthRenderPass), m_samples(sampleCount) {
    const VkDevice device = m_context.device();
    m_setLayout = createDescriptorSetLayout(
        device, {descriptorBinding(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)});
    m_pool = createDescriptorPool(device, {poolSize(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1)}, 1);
    m_set = allocateDescriptorSet(device, m_pool.get(), m_setLayout.get());
    writeCombinedImageSamplers(device, m_set, 0, &msaaDepth, 1);

    // A depth-only single-sample pipeline: the fullscreen triangle writes gl_FragDepth and the
    // depth test (LESS against the pass's clear of 1.0) lets every nearer value land.
    PipelineConfig config;
    config.pushConstantSize = sizeof(DepthResolvePush);
    config.pushConstantStages = VK_SHADER_STAGE_FRAGMENT_BIT;
    config.depthTestEnable = true;
    config.depthWriteEnable = true;
    config.blendEnable = false;
    config.descriptorSetLayouts = {m_setLayout.get()};
    config.singleSample = true;
    config.hasColorAttachment = false;
    m_pipeline = std::make_unique<VulkanPipeline>(m_context, depthRenderPass, fullscreenVertSpirv,
                                                  depthResolveFragSpirv, config);
}

DepthResolve::~DepthResolve() = default; // members clean up in reverse declaration order

void DepthResolve::record(VkCommandBuffer cmd, VkFramebuffer framebuffer, VkExtent2D extent) {
    VkClearValue clear{};
    clear.depthStencil = {1.0f, 0};
    const DepthResolvePush push{static_cast<float>(m_samples), {0.0f, 0.0f, 0.0f}};
    runFullscreenPass(cmd, m_renderPass, framebuffer, extent, *m_pipeline, m_set, &push, sizeof(push), &clear, 1);
}

} // namespace pose
