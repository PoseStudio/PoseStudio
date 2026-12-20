// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file tracedview.cpp
 * @brief The Rendered viewport mode's picture as a texture and its one draw. See tracedview.h.
 */

#include "tracedview.h"

#include "descriptorutil.h"
#include "samplercache.h"
#include "vulkancommon.h" // kMaxFramesInFlight, VK_CHECK
#include "vulkancontext.h"
#include "vulkanpipeline.h"

#include <cstring>
#include <exception>

namespace pose {

namespace {

constexpr VkFormat kTracedFormat = VK_FORMAT_R32G32B32A32_SFLOAT; // what the engine hands over, as it is

} // namespace

TracedView::TracedView(VulkanContext& context, VkRenderPass sceneRenderPass,
                       const std::vector<char>& fullscreenVertSpirv, const std::vector<char>& tracedFragSpirv)
    : m_context(context) {
    VkDevice device = m_context.device();
    m_setLayout = createDescriptorSetLayout(
        device, uniformBindings(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT));
    m_pool = createDescriptorPool(device, {poolSize(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1)}, 1);
    m_set = allocateDescriptorSet(device, m_pool.get(), m_setLayout.get());

    // Texel for pixel: nearest (a 32-bit float format's linear filtering is optional, and there is
    // nothing to filter).
    SamplerDesc nearest = SamplerDesc::linearClamp();
    nearest.filter = VK_FILTER_NEAREST;
    m_sampler = m_context.samplers().get(nearest);

    // A fullscreen triangle in the HDR scene pass, as the HDRI backdrop is: no depth, the
    // specular attachment present but masked off. Blended PREMULTIPLIED (one, one minus its
    // alpha) — over an image backdrop the picture is laid by its coverage; otherwise its alpha
    // is 1 (traced.frag) and the blend writes it as it is. The alpha is left alone: the HDR
    // target's alpha is the subsurface mask (a path-traced picture has done its own scattering,
    // and nothing after reads it in this mode).
    PipelineConfig config;
    config.depthTestEnable = false;
    config.depthWriteEnable = false;
    config.blendEnable = true;
    config.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    config.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    config.colorWriteAlpha = false;
    config.pushConstantSize = sizeof(float) * 4;
    config.pushConstantStages = VK_SHADER_STAGE_FRAGMENT_BIT;
    config.colorAttachmentCount = 2;
    config.descriptorSetLayouts = {m_setLayout.get()};
    m_pipeline = std::make_unique<VulkanPipeline>(m_context, sceneRenderPass, fullscreenVertSpirv, tracedFragSpirv, config);

    // A texel of nothing, so the set is valid before the first picture.
    createImage(1, 1);
}

TracedView::~TracedView() = default;

void TracedView::createImage(uint32_t width, uint32_t height) {
    m_staging.clear();
    m_image.reset();
    m_imageWritten = false; // (from here on there is no image to sample, whatever happens below)
    m_extent = {width, height};
    m_image = AttachmentImage(m_context, kTracedFormat, m_extent, VK_SAMPLE_COUNT_1_BIT,
                              VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    // (Sampled only once a picture has been copied into it: record() draws nothing before. The
    // set still names a valid image in a known layout.)
    initialiseToShaderRead(m_context, {m_image.image()});
    m_imageWritten = false;

    const VkDeviceSize bytes = static_cast<VkDeviceSize>(width) * height * 4u * sizeof(float);
    m_staging.reserve(kMaxFramesInFlight);
    for (int i = 0; i < kMaxFramesInFlight; ++i) {
        m_staging.emplace_back(m_context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_MEMORY_USAGE_AUTO,
                               VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
    }
    const VkDescriptorImageInfo info = sampledImageInfo(m_image.view(), m_sampler);
    writeCombinedImageSamplers(m_context.device(), m_set, 0, &info, 1);
}

float* TracedView::beginImage(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0) {
        return nullptr;
    }
    if (width != m_pendingWidth || height != m_pendingHeight) {
        // Another size: a picture committed but not yet uploaded goes with the buffer it was in
        // (prepare() must never copy a buffer of one size into staging of another); the picture
        // on the GPU stays what it was until the new one is committed.
        m_dirty = false;
        m_pendingWidth = width;
        m_pendingHeight = height;
        m_pending.resize(static_cast<std::size_t>(width) * height * 4u);
    }
    return m_pending.data();
}

void TracedView::commitImage() {
    if (m_pending.empty()) {
        return;
    }
    m_dirty = true;
    m_hasImage = true;
}

void TracedView::clear() {
    m_hasImage = false;
    m_dirty = false;
    // The picture's MEMORY goes with it: the buffer it was handed over in, the staging buffers
    // (one per frame in flight) and the image are each a float picture of the viewport's size —
    // about 100 MB between them at a 1.5-megapixel viewport, half a gigabyte at 4K — and a
    // session that left the Rendered mode would otherwise carry them to its end. Back to the
    // texel of nothing the view was built with (never under a frame in flight: the wait).
    std::vector<float>().swap(m_pending);
    m_pendingWidth = 0;
    m_pendingHeight = 0;
    if (m_extent.width != 1 || m_extent.height != 1) {
        try {
            vkDeviceWaitIdle(m_context.device());
            createImage(1, 1);
        } catch (const std::exception&) {
            // (A device that is failing: the mode is being left BECAUSE of it, or the renderer is
            // on its way down. Nothing is drawn from this view until a picture is committed, and
            // that begins by making the image anew — so what could not be made here is not missed.)
        }
    }
}

void TracedView::prepare(VkCommandBuffer cmd, uint32_t frameIndex) {
    if (!m_dirty) {
        return;
    }
    m_dirty = false;
    if (m_pendingWidth != m_extent.width || m_pendingHeight != m_extent.height) {
        // Another size: the image, its staging buffers and the set that names it are replaced —
        // none of which may happen under a frame still in flight.
        vkDeviceWaitIdle(m_context.device());
        createImage(m_pendingWidth, m_pendingHeight);
    }
    VulkanBuffer& staging = m_staging[frameIndex % m_staging.size()];
    std::memcpy(staging.mappedData(), m_pending.data(), m_pending.size() * sizeof(float));

    const VkImageSubresourceRange range = wholeImageRange(VK_IMAGE_ASPECT_COLOR_BIT);
    transitionImage(cmd, m_image.image(), range, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {m_extent.width, m_extent.height, 1};
    vkCmdCopyBufferToImage(cmd, staging.handle(), m_image.image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    transitionImage(cmd, m_image.image(), range, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    m_imageWritten = true;
}

void TracedView::record(VkCommandBuffer cmd, bool overBackdrop) {
    if (!m_hasImage || !m_imageWritten) {
        return;
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->handle());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->layout(), 0, 1, &m_set, 0, nullptr);
    const float push[4] = {overBackdrop ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f};
    vkCmdPushConstants(cmd, m_pipeline->layout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

} // namespace pose
