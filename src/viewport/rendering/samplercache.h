// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file samplercache.h
 * @brief Shared, device-lifetime VkSamplers keyed by their creation parameters.
 *
 * A sampler describes HOW to filter, not WHAT — yet every VulkanTexture used to create its own
 * identical repeat/linear/mipmapped sampler (a figure imports ~40 unique maps, and every further
 * model adds more, against drivers whose maxSamplerAllocationCount is 4000), and four more
 * identical clamp/linear samplers lived in the HDR target, the outline mask, the post chain and
 * the IBL maps. The cache hands out one VkSampler per distinct SamplerDesc, owned by the
 * VulkanContext for the device's lifetime; textures and targets borrow the handle and own only
 * their image + view. Handles returned by get() must never be destroyed by the caller.
 *
 * Mipmapped presets use VK_LOD_CLAMP_NONE rather than the image's own level count: the sampled
 * level is clamped to the VIEW's mip range after the sampler's LOD clamp (Vulkan spec, image
 * level selection), so one sampler serves every mip count with bit-identical results.
 *
 * Pure Vulkan + std, no Qt. Not thread-safe (GUI-thread use only, like the rest of the engine).
 */

#ifndef SAMPLERCACHE_H
#define SAMPLERCACHE_H

#include "vulkanhandles.h"

#include <vulkan/vulkan.h>

#include <utility>
#include <vector>

namespace pose {

/// The sampler parameters the engine varies. Everything else (unnormalized coordinates off, zero
/// LOD bias) is fixed.
struct SamplerDesc {
    VkFilter             filter = VK_FILTER_LINEAR;                      // mag + min
    VkSamplerMipmapMode  mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;   // irrelevant at maxLod 0
    VkSamplerAddressMode addressMode = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; // all three axes
    VkBorderColor        borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    bool                 compare = false;
    VkCompareOp          compareOp = VK_COMPARE_OP_NEVER;
    float                maxLod = 0.0f;
    /// ANISOTROPIC filtering, as far as the device goes (SamplerCache::setMaxAnisotropy; plain
    /// trilinear on a device without the feature): a surface seen at a slant is read along its
    /// long axis at the detail of its short one, where trilinear alone reads it at the long
    /// axis's — blurred. For model textures.
    bool                 anisotropic = false;

    bool operator==(const SamplerDesc& o) const {
        return filter == o.filter && mipmapMode == o.mipmapMode && addressMode == o.addressMode &&
               borderColor == o.borderColor && compare == o.compare && compareOp == o.compareOp &&
               maxLod == o.maxLod && anisotropic == o.anisotropic;
    }

    // --- The engine's presets -----------------------------------------------------------------
    /// Linear, clamp-to-edge, no mips: the screen-sized targets the post passes sample (HDR
    /// resolve, outline mask, bloom/SSS) and the single-level BRDF LUT.
    static SamplerDesc linearClamp();
    /// Linear + trilinear mips, REPEAT, anisotropic: model textures (UV-wrapping material maps).
    static SamplerDesc linearRepeatMipmapped();
    /// Linear + trilinear mips, clamp-to-edge: the prefiltered specular cubemap (mip = roughness).
    static SamplerDesc linearClampMipmapped();
    /// The shadow map's comparison sampler: linear (hardware PCF), clamp-to-border OPAQUE WHITE so
    /// receivers outside the fitted light frustum read fully lit, compare LESS_OR_EQUAL.
    static SamplerDesc shadowCompare();
    /// The shadow map's raw-depth twin: NEAREST (averaging depths across a caster's silhouette
    /// would invent phantom blocker distances), same white border, no compare.
    static SamplerDesc shadowRaw();
};

/**
 * @class SamplerCache
 * @brief Creates each distinct sampler once and keeps it until the cache is destroyed.
 */
class SamplerCache {
public:
    explicit SamplerCache(VkDevice device) : m_device(device) {}

    /// The most anisotropy a sampler that asks for it gets (VulkanContext, at device creation:
    /// the device's limit, at most kMaxAnisotropy, where the samplerAnisotropy feature was
    /// enabled; 0 = none, the default). Before the first get().
    void setMaxAnisotropy(float most) { m_maxAnisotropy = most; }
    static constexpr float kMaxAnisotropy = 16.0f;

    SamplerCache(const SamplerCache&) = delete;
    SamplerCache& operator=(const SamplerCache&) = delete;

    /// The shared sampler for @p desc (created on first request). Borrowed — never destroy it.
    VkSampler get(const SamplerDesc& desc);

private:
    VkDevice                                          m_device;
    float                                             m_maxAnisotropy = 0.0f;
    std::vector<std::pair<SamplerDesc, UniqueSampler>> m_samplers; // a handful of entries: linear scan
};

} // namespace pose

#endif // SAMPLERCACHE_H
