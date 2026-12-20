// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file fullscreenpass.h
 * @brief What every FULLSCREEN pass of the engine is made of, once: the whole-target viewport,
 *        "one render pass = one fullscreen triangle", and a single-sample color target to draw
 *        such a pass into.
 *
 * The post chain (postprocess.h), the cartoon lines (toonlines.h), the photo pass's resolves
 * (hdrtarget.h) and VR Mode's depth resolve (depthresolve.h) all draw the same thing: a render
 * pass begun over a whole framebuffer, the dynamic viewport and scissor set to it, a pipeline
 * built on fullscreen.vert (which makes a screen-covering triangle from gl_VertexIndex — no
 * vertex buffer), ONE descriptor set of sampled images, a fragment-stage push block, three
 * vertices. Each of them used to type that out; they call runFullscreenPass() now, and anything
 * that only needs the viewport (the scene pass, the composite inside the swapchain's pass) calls
 * setFullViewport().
 *
 * Header-only (a handful of inline functions), pure Vulkan + std, no Qt — the rendering/ rule.
 */

#ifndef FULLSCREENPASS_H
#define FULLSCREENPASS_H

#include "attachmentimage.h"
#include "renderpassbuilder.h"
#include "vulkancontext.h"
#include "vulkanhandles.h"
#include "vulkanpipeline.h"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace pose {

/// Sets the dynamic viewport + scissor to the whole of @p extent (depth range 0..1). Every
/// pipeline of the engine leaves the two dynamic, so each pass sets them once after it begins.
inline void setFullViewport(VkCommandBuffer cmd, VkExtent2D extent) {
    VkViewport viewport{};
    viewport.width = static_cast<float>(extent.width);
    viewport.height = static_cast<float>(extent.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    VkRect2D scissor{};
    scissor.extent = extent;
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
}

/**
 * @brief Records one whole fullscreen pass: @p renderPass begun on @p framebuffer over
 *        @p extent (with @p clears, for a pass whose attachments load CLEAR), the viewport set,
 *        @p pipeline and @p set bound, @p pushSize bytes of @p push pushed to the FRAGMENT stage,
 *        one triangle drawn, the pass ended.
 *
 * @p extent is both the render area and the viewport: a pass that draws into the top-left part
 * of a larger framebuffer (the photo layer at a reduced scale) passes that part's size.
 * @p clears must follow the pass's attachment order and cover every attachment that clears.
 */
inline void runFullscreenPass(VkCommandBuffer cmd, VkRenderPass renderPass, VkFramebuffer framebuffer,
                              VkExtent2D extent, const VulkanPipeline& pipeline, VkDescriptorSet set,
                              const void* push, uint32_t pushSize, const VkClearValue* clears = nullptr,
                              uint32_t clearCount = 0) {
    VkRenderPassBeginInfo rp{};
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp.renderPass = renderPass;
    rp.framebuffer = framebuffer;
    rp.renderArea.extent = extent;
    rp.clearValueCount = clearCount;
    rp.pClearValues = clears;
    vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    setFullViewport(cmd, extent);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.handle());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.layout(), 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, pipeline.layout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, pushSize, push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);
}

/// One single-sample color render target a fullscreen pass draws into and a later pass samples:
/// the image (+ its view) and the framebuffer over it. Move-only; empty by default. Reset the
/// framebuffer before the image when freeing by hand (member order does it on destruction).
struct ColorTarget {
    AttachmentImage   image;
    UniqueFramebuffer framebuffer; // declared last: destroyed before the image it references
};

/// Creates a ColorTarget of @p format and @p extent whose framebuffer is built for @p pass (a
/// single-color-attachment pass of that format). The image is COLOR_ATTACHMENT | SAMPLED and
/// starts in UNDEFINED layout: a target that may be SAMPLED before its pass has ever drawn into
/// it must be moved to the read layout once (initialiseToShaderRead, attachmentimage.h).
inline ColorTarget makeColorTarget(VulkanContext& context, VkRenderPass pass, VkFormat format, VkExtent2D extent) {
    ColorTarget target;
    target.image = AttachmentImage(context, format, extent, VK_SAMPLE_COUNT_1_BIT,
                                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                   VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageView view = target.image.view();
    target.framebuffer = createFramebuffer(context.device(), pass, &view, 1, extent);
    return target;
}

} // namespace pose

#endif // FULLSCREENPASS_H
