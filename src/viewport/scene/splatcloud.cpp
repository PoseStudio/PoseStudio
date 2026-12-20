// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file splatcloud.cpp
 * @brief The Gaussian splat cloud on the GPU: the upload of a scene's splats (the constructor),
 *        the teardown (which stops the sort's worker first) and the one instanced draw (record).
 *        See splatcloud.h. The class is three translation units: the far-first draw order and
 *        its worker thread are splatcloud_sort.cpp, the CPU pick splatcloud_pick.cpp; what they
 *        share with the constructor is splatcloud_detail.h.
 */

#include "splatcloud.h"

#include "camera.h"
#include "descriptorutil.h"
#include "envlever.h" // envIntOr, envSet
#include "splatcloud_detail.h"
#include "splatimporter.h"
#include "vulkancontext.h"

#include <glm/gtc/packing.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace pose {

using splatdetail::chunkCountFor;
using splatdetail::kBins;

SplatCloud::SplatCloud(VulkanContext& context, const SplatData& data, VkDescriptorSetLayout setLayout)
    : m_count(data.count()), m_shDegree(data.shDegree) {
    const std::size_t n = m_count;
    // The GPU splats: the centre with its opacity, then the covariance Σ = (R S)(R S)ᵀ.
    std::vector<glm::vec4> gpu(n * 3);
    m_pick.resize(n);
    m_boundsMin = glm::vec3(std::numeric_limits<float>::max());
    m_boundsMax = glm::vec3(std::numeric_limits<float>::lowest());
    for (std::size_t i = 0; i < n; ++i) {
        const glm::vec3& p = data.positions[i];
        const glm::vec4& q = data.rotations[i]; // (w, x, y, z)
        const glm::vec3& s = data.scales[i];
        const glm::mat3  R = glm::mat3_cast(glm::quat(q.x, q.y, q.z, q.w));
        const glm::mat3  M(R[0] * s.x, R[1] * s.y, R[2] * s.z); // R · diag(s), column by column
        const glm::mat3  cov = M * glm::transpose(M);
        gpu[i * 3] = glm::vec4(p, data.opacities[i]);
        gpu[i * 3 + 1] = glm::vec4(cov[0][0], cov[1][0], cov[2][0], cov[1][1]);
        gpu[i * 3 + 2] = glm::vec4(cov[2][1], cov[2][2], 0.0f, 0.0f);
        m_pick[i] = PickSplat{{cov[0][0], cov[1][0], cov[2][0], cov[1][1], cov[2][1], cov[2][2]},
                              data.opacities[i],
                              3.0f * std::max(s.x, std::max(s.y, s.z))};
        m_boundsMin = glm::min(m_boundsMin, p);
        m_boundsMax = glm::max(m_boundsMax, p);
    }
    if (n == 0) {
        m_boundsMin = m_boundsMax = glm::vec3(0.0f);
    }
    m_splatBuffer = createDeviceLocalBuffer(context, gpu.data(), sizeof(glm::vec4) * std::max<std::size_t>(gpu.size(), 1),
                                            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    gpu.clear();
    gpu.shrink_to_fit();

    // The harmonics as halves, two to a uint, one run of (coefficients × 3) a splat.
    const std::size_t elements = static_cast<std::size_t>(data.coefficients()) * 3;
    m_shStride = static_cast<uint32_t>((elements + 1) / 2);
    std::vector<uint32_t> packed(std::max<std::size_t>(n * m_shStride, 1), 0);
    for (std::size_t i = 0; i < n; ++i) {
        const float* sh = &data.sh[i * elements];
        for (std::size_t e = 0; e < elements; e += 2) {
            const float second = e + 1 < elements ? sh[e + 1] : 0.0f;
            packed[i * m_shStride + e / 2] = glm::packHalf2x16(glm::vec2(sh[e], second));
        }
    }
    m_shBuffer = createDeviceLocalBuffer(context, packed.data(), sizeof(uint32_t) * packed.size(),
                                         VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    packed.clear();
    packed.shrink_to_fit();

    // The order buffers (host-mapped, rewritten after every sort) and the sets that bind the three.
    const VkDevice device = context.device();
    m_pool = createDescriptorPool(device, {poolSize(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 * kMaxFramesInFlight)},
                                  kMaxFramesInFlight);
    allocateDescriptorSets(device, m_pool.get(), setLayout, kMaxFramesInFlight, m_sets.data());
    const VkDeviceSize orderBytes = sizeof(uint32_t) * std::max<std::size_t>(n, 1);
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        const auto slot = static_cast<std::size_t>(f);
        m_orderBuffers[slot] = VulkanBuffer(context, orderBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VMA_MEMORY_USAGE_AUTO,
                                            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT);
        const VkDescriptorBufferInfo infos[3] = {
            bufferInfo(m_splatBuffer.handle()),
            bufferInfo(m_shBuffer.handle()),
            bufferInfo(m_orderBuffers[slot].handle(), orderBytes),
        };
        writeBufferDescriptors(device, m_sets[slot], 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, infos, 3);
    }

    // The CPU side of the sort.
    m_positions = data.positions;
    m_world.resize(n);
    m_depth.resize(n);
    m_keys.resize(n);
    m_order.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        m_order[i] = static_cast<uint32_t>(i);
    }
    const int chunks = chunkCountFor(n, 32); // the most any sort runs over: the scratch is sized for it
    m_maxChunks = chunks;
    m_hist.resize(static_cast<std::size_t>(chunks) * kBins);
    m_chunkMin.resize(static_cast<std::size_t>(chunks));
    m_chunkMax.resize(static_cast<std::size_t>(chunks));
}

SplatCloud::~SplatCloud() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_quit = true;
    }
    m_cv.notify_all();
    if (m_worker.joinable()) {
        m_worker.join(); // a sort in flight finishes first (milliseconds)
    }
}

void SplatCloud::record(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex, const Camera& camera,
                        const glm::mat4& model, const glm::vec4& cut) const {
    if (m_count == 0) {
        return;
    }
    SplatPushConstants push{};
    push.model = model;
    const glm::mat4& proj = camera.projection();
    const float      w = camera.viewportWidth();
    const float      h = camera.viewportHeight();
    const bool       ortho = camera.projectionIsOrthographic();
    // The focal lengths in pixels off the projection: for a perspective P[0][0] = 1 / (aspect ·
    // tan(fov/2)) and P[1][1] its negated twin (Vulkan's y), for an orthographic 1 / half-extent.
    push.focal = glm::vec4(std::abs(proj[0][0]) * w * 0.5f, std::abs(proj[1][1]) * h * 0.5f, w, h);
    // POSESTUDIO_SPLAT_SH_DEGREE=<0..3> caps the harmonics evaluated (a diagnostic: the color
    // with its view dependence off).
    static const int kDegreeCap = envIntOr("POSESTUDIO_SPLAT_SH_DEGREE", 3);
    // POSESTUDIO_SPLAT_TINY=1: every quad a pixel — the vertex stage's cost alone, the fill's
    // being the difference (a diagnostic for the perf readouts).
    static const bool kTiny = envSet("POSESTUDIO_SPLAT_TINY");
    push.params = glm::vec4(static_cast<float>(std::min(m_shDegree, kDegreeCap)), static_cast<float>(m_shStride),
                            kTiny ? 1.0f : 0.0f, ortho ? 1.0f : 0.0f);
    // The opacity compensation of the antialiased (mip-splatting) formulation — for EVERY scene
    // since 2026-11-05, not only one trained with it: without it a splat smaller than a pixel
    // keeps its whole trained opacity through the 0.3 px dilation, and a capture seen from a
    // distance — in a headset above all, at the photo layer's reduced scale — breaks into dark
    // speckles where the thin shading splats in front of the surface collapse into single
    // pixels; with it the capture stays smooth at any distance, and close up, where the splats
    // are pixels wide and the compensation tends to one, the picture is the same (1.4% of pixels
    // differ by over 8 of 255 on the real capture, the leggings' mottling among them).
    // POSESTUDIO_SPLAT_NO_AA=1: the compensation off (the A/B).
    static const bool kNoAa = envSet("POSESTUDIO_SPLAT_NO_AA");
    // The eye in the splat's own frame, for the harmonics' view direction: a point in a
    // perspective view; in an orthographic one the DIRECTION to the eye (the view's own axis,
    // taken into the model's frame as a direction), since every splat is seen along it.
    glm::vec3 eyeLocal;
    if (ortho) {
        const glm::mat4 view = camera.view();
        eyeLocal = glm::inverse(glm::mat3(model)) * glm::vec3(view[0][2], view[1][2], view[2][2]);
    } else {
        eyeLocal = glm::vec3(glm::inverse(model) * glm::vec4(camera.position(), 1.0f));
    }
    push.camPos = glm::vec4(eyeLocal, kNoAa ? 0.0f : 1.0f);
    push.cut = cut;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 1, &m_sets[frameIndex], 0, nullptr);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
    vkCmdDraw(cmd, 4, static_cast<uint32_t>(m_count), 0, 0); // a strip of four, once a splat
}

} // namespace pose