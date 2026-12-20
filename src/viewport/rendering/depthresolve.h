// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file depthresolve.h
 * @brief VR Mode's DEPTH RESOLVE: an eye's multisampled scene depth written into the headset's
 *        single-sample depth image (XR_KHR_composition_layer_depth).
 *
 * A headset runtime that is handed the depth of each eye image can reproject a late frame by
 * depth instead of by rotation alone. The scene's depth is multisampled (HdrTarget, at the
 * context's MSAA count) and the runtime's depth swapchain image is single-sample, so one
 * fullscreen pass per eye resolves it: depthresolve.frag takes the NEAREST of each pixel's
 * samples (at a silhouette the closer surface is what a reprojection should move with) and
 * writes it as gl_FragDepth through the session's depth-only render pass — cleared to 1.0, depth
 * test LESS + write, so a far-plane fragment leaves the clear and every nearer one lands.
 *
 * VR only, and only on a multisampled device (the shader reads a sampler2DMS): VulkanRenderer's
 * VrTargets owns one when the session has a depth pass (vulkanrenderer_vr.cpp). The eye target
 * never resizes, so there is no resize() here. (The PHOTO pass's depth, which the Gaussian splats
 * are tested against, is resolved by HdrTarget itself — photoresolve.frag: the same rule over a
 * block of texels, with the scene's coverage written beside it.) Pure Vulkan + std, no Qt.
 */

#ifndef DEPTHRESOLVE_H
#define DEPTHRESOLVE_H

#include "vulkanhandles.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace pose {

class VulkanContext;
class VulkanPipeline;

class DepthResolve {
public:
    /// @param depthRenderPass The session's depth-only single-sample pass over its depth
    ///                        swapchain images (borrowed: it must outlive this object).
    /// @param msaaDepth       The eye target's multisampled depth (HdrTarget::depthInfo).
    /// @param sampleCount     How many samples a pixel of it has.
    /// @param fullscreenVertSpirv, depthResolveFragSpirv  fullscreen.vert and depthresolve.frag.
    DepthResolve(VulkanContext& context, VkRenderPass depthRenderPass, const VkDescriptorImageInfo& msaaDepth,
                 uint32_t sampleCount, const std::vector<char>& fullscreenVertSpirv,
                 const std::vector<char>& depthResolveFragSpirv);
    ~DepthResolve(); // out of line: VulkanPipeline is incomplete here

    DepthResolve(const DepthResolve&) = delete;
    DepthResolve& operator=(const DepthResolve&) = delete;

    /// Records the resolve of the eye just drawn into @p framebuffer (the session's framebuffer
    /// over the depth image the caller acquired), @p extent the eye's size. Call after the eye's
    /// scene pass, outside any render pass.
    void record(VkCommandBuffer cmd, VkFramebuffer framebuffer, VkExtent2D extent);

private:
    VulkanContext& m_context;
    VkRenderPass   m_renderPass = VK_NULL_HANDLE; // borrowed (the session's)
    uint32_t       m_samples = 1;

    // Declaration order = reverse destruction order: the pipeline before the layout it was
    // built against, the set with its pool.
    UniqueDescriptorSetLayout       m_setLayout; // one sampler: the MSAA depth
    UniqueDescriptorPool            m_pool;
    VkDescriptorSet                 m_set = VK_NULL_HANDLE; // freed with the pool
    std::unique_ptr<VulkanPipeline> m_pipeline;
};

} // namespace pose

#endif // DEPTHRESOLVE_H
