// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanbuffer.cpp
 * @brief Implementation of VulkanBuffer and its creation helpers. See vulkanbuffer.h.
 */

#include "vulkanbuffer.h"

#include "vulkancommands.h"
#include "vulkancommon.h"
#include "vulkancontext.h"

#include <cstring>
#include <utility>

namespace pose {

VulkanBuffer::VulkanBuffer(VulkanContext& context, VkDeviceSize size, VkBufferUsageFlags usage,
                           VmaMemoryUsage memoryUsage, VmaAllocationCreateFlags allocFlags)
    : m_allocator(context.allocator()) {
    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = size;
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = memoryUsage;
    allocInfo.flags = allocFlags;
    // Host-written allocations (staging, mapped UBOs) must be HOST_COHERENT: nothing in the
    // codebase calls vmaFlushAllocation after its memcpys, which is only spec-correct on coherent
    // memory. Requiring the bit here makes that true by construction — the spec guarantees every
    // device exposes at least one HOST_VISIBLE|HOST_COHERENT type, so this can never fail, but a
    // VMA_MEMORY_USAGE_AUTO pick alone doesn't promise it.
    if (allocFlags & (VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                      VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT)) {
        allocInfo.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    }

    VmaAllocationInfo info{};
    VK_CHECK(vmaCreateBuffer(m_allocator, &bufferInfo, &allocInfo, &m_buffer, &m_allocation, &info));
    m_mappedData = info.pMappedData; // non-null only when a MAPPED flag was requested
}

VulkanBuffer::~VulkanBuffer() { destroy(); }

void VulkanBuffer::destroy() {
    if (m_buffer != VK_NULL_HANDLE) {
        vmaDestroyBuffer(m_allocator, m_buffer, m_allocation);
    }
    m_buffer = VK_NULL_HANDLE;
    m_allocation = VK_NULL_HANDLE;
    m_mappedData = nullptr;
}

VulkanBuffer::VulkanBuffer(VulkanBuffer&& other) noexcept
    : m_allocator(other.m_allocator), m_buffer(other.m_buffer), m_allocation(other.m_allocation),
      m_mappedData(other.m_mappedData) {
    other.m_buffer = VK_NULL_HANDLE;
    other.m_allocation = VK_NULL_HANDLE;
    other.m_mappedData = nullptr;
}

VulkanBuffer& VulkanBuffer::operator=(VulkanBuffer&& other) noexcept {
    if (this != &other) {
        destroy();
        m_allocator = other.m_allocator;
        m_buffer = other.m_buffer;
        m_allocation = other.m_allocation;
        m_mappedData = other.m_mappedData;
        other.m_buffer = VK_NULL_HANDLE;
        other.m_allocation = VK_NULL_HANDLE;
        other.m_mappedData = nullptr;
    }
    return *this;
}

VulkanBuffer createDeviceLocalBuffer(VulkanContext& context, const void* data, VkDeviceSize size,
                                     VkBufferUsageFlags usage, ImmediateBatch& batch) {
    // Host-visible staging buffer we can memcpy into directly.
    VulkanBuffer staging(context, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_MEMORY_USAGE_AUTO,
                         VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                             VMA_ALLOCATION_CREATE_MAPPED_BIT);
    std::memcpy(staging.mappedData(), data, static_cast<size_t>(size));

    // Device-local destination; record the copy into the shared batch rather than submitting now.
    VulkanBuffer buffer(context, size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                        VMA_MEMORY_USAGE_AUTO, 0);
    VkBufferCopy region{};
    region.size = size;
    vkCmdCopyBuffer(batch.commandBuffer(), staging.handle(), buffer.handle(), 1, &region);
    batch.retain(std::move(staging)); // the GPU reads it until the batch's submit completes
    return buffer;
}

VulkanBuffer createDeviceLocalBuffer(VulkanContext& context, const void* data, VkDeviceSize size,
                                     VkBufferUsageFlags usage) {
    // Single-buffer convenience: one batch, one submit.
    ImmediateBatch batch(context);
    VulkanBuffer buffer = createDeviceLocalBuffer(context, data, size, usage, batch);
    batch.submitAndWait();
    return buffer;
}

VulkanBuffer createMappedUniformBuffer(VulkanContext& context, VkDeviceSize size) {
    return VulkanBuffer(context, size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VMA_MEMORY_USAGE_AUTO,
                        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                            VMA_ALLOCATION_CREATE_MAPPED_BIT);
}

VulkanBuffer makeZeroedHostStorageBuffer(VulkanContext& context, VkDeviceSize bytes) {
    VulkanBuffer buffer(context, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VMA_MEMORY_USAGE_AUTO,
                        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                            VMA_ALLOCATION_CREATE_MAPPED_BIT);
    if (buffer.mappedData() != nullptr) {
        std::memset(buffer.mappedData(), 0, static_cast<std::size_t>(bytes));
    }
    return buffer;
}

VulkanBuffer makeReadbackBuffer(VulkanContext& context, VkDeviceSize bytes) {
    return VulkanBuffer(context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VMA_MEMORY_USAGE_AUTO,
                        VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
}

} // namespace pose
