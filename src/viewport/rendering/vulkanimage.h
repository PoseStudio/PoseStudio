// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanimage.h
 * @brief A sampled RGBA8 texture: device-local image + view, with a full mip chain, and the
 *        shared sampler it is bound with.
 *
 * Takes already-decoded, tightly-packed RGBA8 pixels (the Qt layer decodes image files via
 * QImage and hands the raw bytes down — keeping rendering/ free of any image-codec dependency).
 * Move-only RAII. The color space is the caller's choice per map: color maps (diffuse,
 * translucency) are created sRGB, so the view's _SRGB format linearises on sample; data maps
 * (normal, bump, roughness, spec mask, micro-detail) are created linear (_UNORM) and sampled
 * verbatim. The sampler is NOT owned — every texture uses the same repeat/trilinear sampler,
 * borrowed from the context's SamplerCache (one VkSampler for the whole app instead of one per
 * map). Qt-free.
 */

#ifndef VULKANIMAGE_H
#define VULKANIMAGE_H

#include "vulkanhandles.h"

#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

#include <cstdint>

namespace pose {

class VulkanContext;
class ImmediateBatch;

/**
 * @class VulkanTexture
 * @brief Owns one sampled image (image + allocation + view); borrows its sampler. Move-only.
 */
class VulkanTexture {
public:
    VulkanTexture() = default;
    /// @param pixels Tightly packed RGBA8, exactly width*height*4 bytes. Uploads on its own
    ///   submit + fence wait (fine for a one-off texture).
    /// @param srgb  true for color maps (diffuse — the view linearises on sample); false for data
    ///   maps (normal/bump/roughness), which must be sampled verbatim as a LINEAR (_UNORM) texture.
    VulkanTexture(VulkanContext& context, const uint8_t* pixels, uint32_t width, uint32_t height,
                  bool srgb = true);
    /// Batched variant: records the upload + mip generation into @p batch (so many textures share
    /// one submit) and hands its staging buffer to the batch. The image is ready for sampling once
    /// the batch's submitAndWait() completes.
    VulkanTexture(VulkanContext& context, const uint8_t* pixels, uint32_t width, uint32_t height,
                  ImmediateBatch& batch, bool srgb = true);
    ~VulkanTexture();

    VulkanTexture(const VulkanTexture&) = delete;
    VulkanTexture& operator=(const VulkanTexture&) = delete;
    VulkanTexture(VulkanTexture&& other) noexcept;
    VulkanTexture& operator=(VulkanTexture&& other) noexcept;

    VkImageView imageView() const { return m_view.get(); }
    /// The shared sampler this texture is meant to be bound with (borrowed — never destroy it).
    VkSampler   sampler()   const { return m_sampler; }

private:
    /// Allocates the image + view, records its upload + mip-chain generation into @p batch, and
    /// retains the staging buffer in @p batch. Shared by both constructors. On a throw the image
    /// is freed before the exception propagates (a throwing constructor runs no destructor).
    void recordUpload(ImmediateBatch& batch, const uint8_t* pixels, uint32_t width, uint32_t height);
    void destroy();

    VulkanContext*  m_context    = nullptr;
    VmaAllocator    m_allocator  = VK_NULL_HANDLE; // borrowed from the context
    VkImage         m_image      = VK_NULL_HANDLE;
    VmaAllocation   m_allocation = VK_NULL_HANDLE;
    UniqueImageView m_view;
    VkSampler       m_sampler    = VK_NULL_HANDLE; // borrowed from the context's SamplerCache
    uint32_t        m_mipLevels  = 1;
    VkFormat        m_format     = VK_FORMAT_R8G8B8A8_SRGB; // _UNORM for linear data (normal/bump) maps
};

} // namespace pose

#endif // VULKANIMAGE_H
