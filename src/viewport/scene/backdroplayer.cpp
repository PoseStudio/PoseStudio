// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file backdroplayer.cpp
 * @brief The image backdrop's texture and draw. See backdroplayer.h.
 */

#include "backdroplayer.h"

#include "descriptorutil.h"
#include "samplercache.h"
#include "vulkancontext.h"
#include "vulkanimage.h"
#include "vulkanpipeline.h"

namespace pose {

BackdropLayer::BackdropLayer(VulkanContext& context, VkRenderPass renderPass, const std::vector<char>& vertSpirv,
                             const std::vector<char>& fragSpirv, VkDescriptorSetLayout cameraSetLayout,
                             VkDescriptorSetLayout iblSetLayout, const std::vector<char>& overTracedFragSpirv,
                             VkDescriptorSetLayout tracedSetLayout)
    : m_context(context) {
    VkDevice device = m_context.device();
    m_setLayout = createDescriptorSetLayout(
        device, uniformBindings(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT));
    m_pool = createDescriptorPool(device, {poolSize(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1)}, 1);
    m_set = allocateDescriptorSet(device, m_pool.get(), m_setLayout.get());
    // Trilinear, clamped: a picture larger than the frame is minified through its mips.
    m_sampler = m_context.samplers().get(SamplerDesc::linearClampMipmapped());

    // A fullscreen triangle in the HDR scene pass, as the HDRI backdrop is: no depth, no blend,
    // the specular attachment present but masked off. It WRITES the alpha: a negative one marks
    // the picture for the bloom (backdropimage.frag).
    PipelineConfig config;
    config.depthTestEnable = false;
    config.depthWriteEnable = false;
    config.blendEnable = false;
    config.colorAttachmentCount = 2;
    config.pushConstantSize = sizeof(BackdropPushConstants);
    config.pushConstantStages = VK_SHADER_STAGE_FRAGMENT_BIT;
    config.descriptorSetLayouts = {cameraSetLayout, m_setLayout.get(), iblSetLayout}; // (backdropimage.frag's sets 0-2)
    m_pipeline = std::make_unique<VulkanPipeline>(m_context, renderPass, vertSpirv, fragSpirv, config);
    // The Rendered mode's: the same draw with the engine's picture laid over it (set 3).
    config.descriptorSetLayouts.push_back(tracedSetLayout);
    m_overTraced = std::make_unique<VulkanPipeline>(m_context, renderPass, vertSpirv, overTracedFragSpirv, config);
}

BackdropLayer::~BackdropLayer() = default;

void BackdropLayer::setImage(const DecodedImagePtr& image) {
    if (image == m_image) {
        return;
    }
    if (!image || image->width == 0 || image->height == 0 ||
        image->pixels.size() < static_cast<std::size_t>(image->width) * image->height * 4u) {
        m_texture.reset();
        m_image.reset();
        m_width = m_height = 0;
        return;
    }
    // An sRGB texture with its mip chain: the picture's display values sampled as linear light.
    auto texture = std::make_unique<VulkanTexture>(m_context, image->pixels.data(), image->width, image->height, /*srgb=*/true);
    const VkDescriptorImageInfo info = sampledImageInfo(texture->imageView(), m_sampler);
    writeCombinedImageSamplers(m_context.device(), m_set, 0, &info, 1);
    m_texture = std::move(texture);
    m_image = image;
    m_width = image->width;
    m_height = image->height;
}

void BackdropLayer::record(VkCommandBuffer cmd, const backdrop::Placement& place, const backdrop::Adjust& adjust,
                           bool acesInverse, const glm::vec3& flatLinear, VkDescriptorSet cameraSet,
                           VkDescriptorSet iblSet, const glm::vec4& shadow, VkDescriptorSet tracedSet) const {
    if (!m_texture) {
        return;
    }
    BackdropPushConstants push{};
    push.place[0] = place.scale[0];
    push.place[1] = place.scale[1];
    push.place[2] = place.offset[0];
    push.place[3] = place.offset[1];
    push.adjust[0] = adjust.brightness;
    push.adjust[1] = adjust.contrast;
    push.adjust[2] = adjust.saturation;
    push.adjust[3] = acesInverse ? 1.0f : 0.0f;
    push.flat[0] = flatLinear.x;
    push.flat[1] = flatLinear.y;
    push.flat[2] = flatLinear.z;
    for (int i = 0; i < 4; ++i) {
        push.shadow[i] = shadow[i];
    }
    const VulkanPipeline& pipeline = tracedSet != VK_NULL_HANDLE ? *m_overTraced : *m_pipeline;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.handle());
    const VkDescriptorSet sets[4] = {cameraSet, m_set, iblSet, tracedSet};
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.layout(), 0, tracedSet != VK_NULL_HANDLE ? 4u : 3u,
                            sets, 0, nullptr);
    vkCmdPushConstants(cmd, pipeline.layout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

} // namespace pose
