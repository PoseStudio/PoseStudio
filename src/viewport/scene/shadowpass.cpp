// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file shadowpass.cpp
 * @brief The key-light shadow pass. See shadowpass.h.
 */

#include "shadowpass.h"

#include "fullscreenpass.h" // setFullViewport
#include "mesh.h" // ShadowPushConstants
#include "model.h"
#include "shadowmap.h"
#include "vertexlayout.h" // how a pipeline reads a Vertex: its vertex-input binding and attributes
#include "vulkanpipeline.h"

#include <glm/gtc/matrix_transform.hpp> // lookAt / ortho for the shadow frustum

#include <cmath>
#include <limits>

namespace pose {

ShadowPass::ShadowPass(VulkanContext& context, VkDescriptorSetLayout poseSetLayout,
                       const std::vector<char>& vertSpirv, const std::vector<char>& fragSpirv)
    : m_shadowMap(std::make_unique<ShadowMap>(context)) {
    // Depth-only shadow pipeline: same skinned vertex layout as the mesh pass, rendered into the
    // shadow map's own single-sample pass with a static depth bias (acne) and no color
    // attachment. Its only descriptor set is the pose layout (bound at index 0 — see
    // Model::recordShadow).
    PipelineConfig shadowConfig;
    shadowConfig.pushConstantSize = sizeof(ShadowPushConstants);
    shadowConfig.pushConstantStages = VK_SHADER_STAGE_VERTEX_BIT;
    shadowConfig.singleSample = true;
    shadowConfig.hasColorAttachment = false;
    shadowConfig.depthBiasConstant = kDepthBiasConstant;
    shadowConfig.depthBiasSlope = kDepthBiasSlope;
    // No culling: imported winding is inconsistent (same as the main pass) — PipelineConfig's
    // default.
    const VkVertexInputBindingDescription binding = vertexBindingDescription();
    const auto attrs = vertexAttributeDescriptions();
    shadowConfig.vertexBindings.assign(1, binding);
    shadowConfig.vertexAttributes.assign(attrs.begin(), attrs.end());
    shadowConfig.descriptorSetLayouts = {poseSetLayout};
    m_pipeline = std::make_unique<VulkanPipeline>(context, m_shadowMap->renderPass(), vertSpirv,
                                                  fragSpirv, shadowConfig);
}

ShadowPass::~ShadowPass() = default;

bool ShadowPass::fit(const std::vector<std::unique_ptr<Model>>& models, const glm::vec3& keyDir,
                     bool enabled) {
    // Shadows off: skip the whole pass (its cost included) and park the light matrix on the same
    // degenerate projection the no-casters case uses — every receiver (figure + floor) reads
    // fully lit through it.
    if (!enabled) {
        m_lightViewProj = glm::mat4(0.0f);
        m_lightViewProj[3][3] = 1.0f;
        return false;
    }

    // Fit the light's ortho frustum around every caster AND its shadow's landing spot on the floor
    // (casting each AABB corner along the light onto y=0) — the ground shadow is only correct where
    // the RECEIVER is inside the frustum, so the floor patch must be covered too.
    glm::vec3 mn(std::numeric_limits<float>::max());
    glm::vec3 mx(std::numeric_limits<float>::lowest());
    bool any = false;
    const glm::vec3 dir = keyDir; // TO the light; a shadow ray travels along -dir
    // Whether anything but a backdrop casts (the fit's subjects: below).
    bool subjects = false;
    for (const std::unique_ptr<Model>& model : models) {
        subjects = subjects || (model->hasMeshes() && !model->hiddenNow() && !model->isBackdrop());
    }
    for (const std::unique_ptr<Model>& model : models) {
        // Only what the pass can draw or the map can shade: a model with meshes (one with
        // see-through zones alone casts nothing but still receives). A Gaussian splat scene
        // neither casts nor receives, and its box — an environment capture's is metres across —
        // spread the map's texels thin over the figure standing in it.
        if (!model->hasMeshes() || model->hiddenNow()) { // (hidden in the Scene panel: it casts nothing)
            continue;
        }
        // A BACKDROP (a cyclorama: metres of floor and wall) is drawn into the map where the map
        // reaches and shaded by it, but the map is not fitted round it — as for a splat scene,
        // its box would spread the texels thin over the figure standing in it. Alone in the
        // scene it is what the map is fitted to.
        if (model->isBackdrop() && subjects) {
            continue;
        }
        // Where the model IS (Model::posedBounds): a figure's bind box goes with her hips. Taken
        // where she was imported, the frustum spanned both places once she had been moved or
        // walked, and the map's resolution on her fell with the distance.
        glm::vec3 a;
        glm::vec3 b;
        if (!model->posedBounds(a, b)) {
            continue;
        }
        any = true;
        mn = glm::min(mn, a);
        mx = glm::max(mx, b);
        if (dir.y > 0.05f) {
            for (int i = 0; i < 8; ++i) {
                const glm::vec3 c((i & 1) ? b.x : a.x, (i & 2) ? b.y : a.y, (i & 4) ? b.z : a.z);
                const glm::vec3 onFloor = c - dir * (c.y / dir.y); // where c's shadow lands on y=0
                mn = glm::min(mn, onFloor);
                mx = glm::max(mx, onFloor);
            }
        }
    }
    if (!any) {
        // No casters: skip the pass (the map was cleared fully-lit at creation) and park the light
        // matrix on a projection that maps every receiver to depth 0 — the LESS_OR_EQUAL compare
        // then always passes, i.e. everything reads unshadowed.
        m_lightViewProj = glm::mat4(0.0f);
        m_lightViewProj[3][3] = 1.0f;
        return false;
    }

    // Ortho frustum around the fitted bounding sphere (padded ~10%: the bounds are the posed
    // JOINTS' with a flesh margin — Model::posedBounds — and the flesh beyond the joints reaches a
    // little past them).
    const glm::vec3 center = 0.5f * (mn + mx);
    const float radius = 0.55f * glm::length(mx - mn) + 0.05f;
    const glm::vec3 eye = center + dir * (radius + 0.25f);
    const glm::vec3 up =
        (std::abs(dir.y) > 0.95f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::mat4 view = glm::lookAt(eye, center, up);
    // GLM_FORCE_DEPTH_ZERO_TO_ONE puts z in [0,1]. No Vulkan Y-negate here: the map is rendered
    // and sampled through this same matrix, so the flip would cancel anyway.
    const glm::mat4 proj = glm::ortho(-radius, radius, -radius, radius, 0.01f, 2.0f * radius + 0.5f);
    m_lightViewProj = proj * view;
    return true;
}

void ShadowPass::record(VkCommandBuffer cmd, const std::vector<std::unique_ptr<Model>>& models,
                        uint32_t frameIndex, const VulkanPipeline* cards) {
    VkClearValue clear{};
    clear.depthStencil = {1.0f, 0};
    VkRenderPassBeginInfo rp{};
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp.renderPass = m_shadowMap->renderPass();
    rp.framebuffer = m_shadowMap->framebuffer();
    rp.renderArea.extent = {m_shadowMap->size(), m_shadowMap->size()};
    rp.clearValueCount = 1;
    rp.pClearValues = &clear;
    vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

    setFullViewport(cmd, {m_shadowMap->size(), m_shadowMap->size()}); // (the map's own extent)

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->handle());
    for (const std::unique_ptr<Model>& model : models) {
        model->recordShadow(cmd, m_pipeline->layout(), m_lightViewProj, frameIndex);
    }
    // The masked cards, through the mesh pipelines' layout (their map and material entry are
    // read: shadowcutout.frag) — the viewport and scissor set above are dynamic and stay.
    if (cards != nullptr) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, cards->handle());
        for (const std::unique_ptr<Model>& model : models) {
            model->recordShadowCards(cmd, cards->layout(), m_lightViewProj, frameIndex);
        }
    }
    vkCmdEndRenderPass(cmd);
}

} // namespace pose
