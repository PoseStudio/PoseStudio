// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file backdroplayer.h
 * @brief THE IMAGE BACKDROP on the GPU: the picture as a texture, and the one fullscreen draw that
 *        puts it behind the scene (backdropimage.frag). The renderer owns one and draws it FIRST
 *        in the HDR scene pass — in every shade mode, in the Rendered mode under the path-traced
 *        picture, in a Cartoon render in place of the paper — never in a headset (a picture fixed
 *        to the eye) or a transparent render.
 *
 * What the picture IS, where it lies and how it is adjusted are scene/backdropimage.h's; this
 * class only holds the texture (the working image: blurred already, see workingImage) and records
 * the draw with the placement and adjustments it is handed. Like the Grid it owns its pipeline.
 * Qt-free (plain Vulkan + std).
 */

#ifndef BACKDROPLAYER_H
#define BACKDROPLAYER_H

#include "backdropimage.h"
#include "decodedimage.h"
#include "vulkanhandles.h"

#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <memory>
#include <vector>

namespace pose {

class VulkanContext;
class VulkanPipeline;
class VulkanTexture;

/// backdropimage.frag's push block.
struct BackdropPushConstants {
    float place[4];  // xy = scale, zw = offset (picture UV = frame UV * scale + offset)
    float adjust[4]; // brightness, contrast, saturation; w = 1: take the color back through the ACES fit
    float flat[4];   // rgb = the flat backdrop beside the picture (linear)
    float shadow[4]; // the Shadow dials (intensity, softness, reach); w = 1: darken the picture by the floor's shadow
};
static_assert(sizeof(BackdropPushConstants) == 64, "BackdropPushConstants must match backdropimage.frag");

class BackdropLayer {
public:
    /// @param renderPass The HDR scene pass (HdrTarget::renderPass): the layer draws in it.
    /// @param cameraSetLayout The scene's camera block's layout (set 0: the eye ray and the key
    ///        light's matrix, for the floor's shadow); @param iblSetLayout the scene's set-3 layout
    ///        (its bindings 2/3: the shadow map), bound at set 2. The picture is set 1.
    BackdropLayer(VulkanContext& context, VkRenderPass renderPass, const std::vector<char>& vertSpirv,
                  const std::vector<char>& fragSpirv, VkDescriptorSetLayout cameraSetLayout,
                  VkDescriptorSetLayout iblSetLayout, const std::vector<char>& overTracedFragSpirv,
                  VkDescriptorSetLayout tracedSetLayout);
    ~BackdropLayer();

    BackdropLayer(const BackdropLayer&) = delete;
    BackdropLayer& operator=(const BackdropLayer&) = delete;

    /// The picture from now on (null: none — nothing is drawn). Uploads on its own submit; the
    /// CALLER has made the device idle (the old texture may still be sampled by a frame in
    /// flight). The same image as the last one changes nothing.
    void setImage(const DecodedImagePtr& image);
    bool hasImage() const { return m_texture != nullptr; }
    /// The picture's size in texels (the working image's: what placementOf is given).
    float imageWidth() const { return static_cast<float>(m_width); }
    float imageHeight() const { return static_cast<float>(m_height); }

    /// Draws the picture over the whole target. Call inside the HDR scene pass, FIRST, with the
    /// viewport and scissor set. @p acesInverse: the frame ends in the ACES fit (the PBR family
    /// with the tonemap on). @p flatLinear: the frame's clear color, written beside the picture.
    /// @p cameraSet / @p iblSet: the scene's sets for this frame (the camera block is the one the
    /// scene writes for this frame slot before the frame is submitted). @p shadow: the Shadow
    /// dials and, in w, whether the floor's shadow is laid on the picture (backdropimage.frag).
    /// @p tracedSet: the Rendered mode's picture (TracedView::set) to lay over the backdrop in
    /// the picture's own light — the variant pipeline (@p overTracedFragSpirv, set 3); null: the
    /// backdrop alone.
    void record(VkCommandBuffer cmd, const backdrop::Placement& place, const backdrop::Adjust& adjust, bool acesInverse,
                const glm::vec3& flatLinear, VkDescriptorSet cameraSet, VkDescriptorSet iblSet,
                const glm::vec4& shadow, VkDescriptorSet tracedSet = VK_NULL_HANDLE) const;

private:
    VulkanContext&                  m_context;
    UniqueDescriptorSetLayout       m_setLayout;
    UniqueDescriptorPool            m_pool;
    VkDescriptorSet                 m_set = VK_NULL_HANDLE; // freed with m_pool
    VkSampler                       m_sampler = VK_NULL_HANDLE; // borrowed from the context's cache
    std::unique_ptr<VulkanPipeline> m_pipeline;
    std::unique_ptr<VulkanPipeline> m_overTraced; // the BACKDROP_OVER_TRACED variant (sets 0-3)
    std::unique_ptr<VulkanTexture>  m_texture;
    DecodedImagePtr                 m_image; // the one the texture was made from (identity: setImage's no-op)
    uint32_t                        m_width = 0;
    uint32_t                        m_height = 0;
};

} // namespace pose

#endif // BACKDROPLAYER_H
