// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file outlinepass.h
 * @brief The selection-outline MASK pass: the selected model's silhouette, drawn into the
 *        OutlineMask for the composite to dilate into the blue outline.
 *
 * Two pipelines against the mask's render pass: the meshes' (shadow.vert's skinned position-only
 * vertex shader, projected by the camera through its push matrix, + outlinemask.frag writing
 * coverage 1) and the Gaussian splats' (splat.vert + splatmask.frag: the selected cloud's quads
 * blended into the mask by their opacity, so the mask ends as the capture's total opacity per
 * pixel and the composite outlines its half contour — stamped as hard coverage over a threshold,
 * every hole and island between splats wore an outline of its own), so a selected capture wears
 * the outline like any model. Pure Vulkan + std, no Qt.
 */

#ifndef OUTLINEPASS_H
#define OUTLINEPASS_H

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace pose {

class Camera;
class Model;
class OutlineMask;
class VulkanContext;
class VulkanPipeline;

class OutlinePass {
public:
    /// Builds the mask pipelines against @p maskPass (the OutlineMask's render pass): the
    /// meshes' from shadow.vert (@p vertSpirv — its push matrix is a generic viewProj: the
    /// light's in the shadow pass, the camera's here) + outlinemask.frag (@p fragSpirv), its only
    /// descriptor set the per-model POSE layout (@p poseSetLayout, at index 0); the splats' from
    /// splat.vert (@p splatVertSpirv) + splatmask.frag (@p splatMaskFragSpirv) over the splat
    /// pipeline's own two sets (@p cameraSetLayout at 0, @p splatSetLayout at 1).
    OutlinePass(VulkanContext& context, VkRenderPass maskPass, VkDescriptorSetLayout poseSetLayout,
                const std::vector<char>& vertSpirv, const std::vector<char>& fragSpirv,
                VkDescriptorSetLayout cameraSetLayout, VkDescriptorSetLayout splatSetLayout,
                const std::vector<char>& splatVertSpirv, const std::vector<char>& splatMaskFragSpirv);
    ~OutlinePass();

    OutlinePass(const OutlinePass&) = delete;
    OutlinePass& operator=(const OutlinePass&) = delete;

    /// Records the pass — begins @p mask's render pass, draws @p selected's silhouette through
    /// @p camera (a splat scene's through @p cameraSet and the order in slot @p orderSlot, sorted
    /// for this view first — with @p asyncSort on the worker thread, VR Mode's way), ends it.
    /// A selected ATTACHED model (a hair fitted onto a figure) also has its masked cards drawn by
    /// their own shape through @p cardPipeline (ScenePipelines::outlineCutout; null: none), over
    /// @p cameraSet and the scene-wide @p iblSet as the mesh passes bind them — left out of the
    /// silhouette as every model's cards are, they were all of a hair's outline.
    /// Returns true (the composite then draws the outline).
    bool record(VkCommandBuffer cmd, const Camera& camera, uint32_t frameIndex, const OutlineMask& mask,
                Model& selected, VkDescriptorSet cameraSet, uint32_t orderSlot, bool asyncSort,
                const VulkanPipeline* cardPipeline = nullptr, VkDescriptorSet iblSet = VK_NULL_HANDLE);

private:
    std::unique_ptr<VulkanPipeline> m_pipeline;      // the meshes'
    std::unique_ptr<VulkanPipeline> m_splatPipeline; // the Gaussian splats'
};

} // namespace pose

#endif // OUTLINEPASS_H
