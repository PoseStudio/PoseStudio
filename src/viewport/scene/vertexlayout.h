// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vertexlayout.h
 * @brief How the mesh pipelines READ a Vertex: the Vulkan vertex-input binding and attributes
 *        of import/vertex.h's interleaved layout. Vulkan headers + GLM, no Qt.
 *
 * The Vertex itself is the importers' contract and is plain data (import/vertex.h: std + GLM);
 * what a pipeline's vertex-input state says about it is the renderer's business, and lives here,
 * in scene/, beside the three pipeline builders that ask — the mesh pipelines
 * (scenepipelines.cpp), the shadow pass (shadowpass.cpp) and the selection outline's mask
 * (outlinepass.cpp). So an importer, a mesh repair or a check tool that only fills or reads
 * vertices needs no Vulkan header at all.
 *
 * The attribute locations are a contract with the vertex shaders (mesh.vert, shadow.vert): a
 * field added to Vertex is added here and there together, and vertex.h's static_assert on the
 * struct's size is what stops it being added in one place alone.
 */

#ifndef VERTEXLAYOUT_H
#define VERTEXLAYOUT_H

#include "vertex.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>

namespace pose {

/// Single interleaved binding at slot 0.
inline VkVertexInputBindingDescription vertexBindingDescription() {
    VkVertexInputBindingDescription binding{};
    binding.binding = 0;
    binding.stride = sizeof(Vertex);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    return binding;
}

/// loc0 = pos (vec3), loc1 = normal (vec3), loc2 = uv (vec2), loc3 = joints (uvec4),
/// loc4 = weights (vec4), loc5 = ao (float), loc6 = tangent (vec4),
/// loc7 = correctiveRange (uint) — matches mesh.vert / shadow.vert.
inline std::array<VkVertexInputAttributeDescription, 8> vertexAttributeDescriptions() {
    std::array<VkVertexInputAttributeDescription, 8> attrs{};
    attrs[0].location = 0;
    attrs[0].binding = 0;
    attrs[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    attrs[0].offset = offsetof(Vertex, pos);
    attrs[1].location = 1;
    attrs[1].binding = 0;
    attrs[1].format = VK_FORMAT_R32G32B32_SFLOAT;
    attrs[1].offset = offsetof(Vertex, normal);
    attrs[2].location = 2;
    attrs[2].binding = 0;
    attrs[2].format = VK_FORMAT_R32G32_SFLOAT;
    attrs[2].offset = offsetof(Vertex, uv);
    attrs[3].location = 3;
    attrs[3].binding = 0;
    attrs[3].format = VK_FORMAT_R32G32B32A32_UINT;
    attrs[3].offset = offsetof(Vertex, joints);
    attrs[4].location = 4;
    attrs[4].binding = 0;
    attrs[4].format = VK_FORMAT_R32G32B32A32_SFLOAT;
    attrs[4].offset = offsetof(Vertex, weights);
    attrs[5].location = 5;
    attrs[5].binding = 0;
    attrs[5].format = VK_FORMAT_R32_SFLOAT;
    attrs[5].offset = offsetof(Vertex, ao);
    attrs[6].location = 6;
    attrs[6].binding = 0;
    attrs[6].format = VK_FORMAT_R32G32B32A32_SFLOAT;
    attrs[6].offset = offsetof(Vertex, tangent);
    attrs[7].location = 7;
    attrs[7].binding = 0;
    attrs[7].format = VK_FORMAT_R32_UINT;
    attrs[7].offset = offsetof(Vertex, correctiveRange);
    return attrs;
}

} // namespace pose

#endif // VERTEXLAYOUT_H
