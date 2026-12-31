// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file modelbake.cpp
 * @brief Model::bakePosedMesh — a mesh as posed, on the CPU, for a render engine. See model.h.
 *
 * THE VERTEX STAGE, REPEATED (mesh.vert through skinning.glsl and correctives.glsl): the pose
 * correctives and the soft-body fields are blended into the bind position by the vertex's packed
 * range into the model's delta table, the result is skinned — the influencing joints' dual
 * quaternions blended, sign-aligned against the first joint's hemisphere, and normalized, or
 * (a rig authored for it) each joint's rigid transform blended linearly — and carried through
 * the model transform. The arithmetic is the shaders', in the shaders' order, so a render shows
 * the surface the viewport shows: change one and change the other.
 */

#include "model.h"

#include "cpuskinning.h" // skinVertex, quatRotate: skinning.glsl on the CPU
#include "parallelfor.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace pose {

using cpuskin::quatRotate;

bool Model::bakePosedMesh(std::size_t i, PosedMesh& out) {
    if (i >= m_meshes.size()) {
        return false;
    }
    // The corrective weights for the pose as it stands (a frame recorded since the pose last
    // moved has evaluated them already; a bake straight after an edit has not). Evaluated once
    // a pose, not once a mesh: a capture bakes every zone of the model in turn.
    m_correctives.evaluateIfMoved(m_armature);
    updateBreastDent(); // (THE DENT of the pose as it stands: breastdent.h)

    const Mesh&                         mesh = m_meshes[i];
    const std::vector<Vertex>&          vertices = mesh.cpuVertices();
    const std::vector<CorrectiveEntry>& entries = m_correctives.entries();
    const std::vector<float>&           weights = m_correctives.weights();
    const std::vector<glm::vec4>&       dent = m_correctives.dentValues();
    const std::vector<glm::vec4>&       dq = m_armature.skinDualQuats(); // (real, dual) per joint
    const std::size_t                   jointCount = dq.size() / 2;
    const glm::mat4&                    model = m_armature.transform();
    const glm::mat3                     linear(model);
    // A normal goes through the cofactor matrix where the model is scaled by axis (mesh.vert's rule:
    // a normal stays square to its surface), through the matrix itself otherwise (the old arithmetic).
    const glm::vec3 len2(glm::dot(linear[0], linear[0]), glm::dot(linear[1], linear[1]), glm::dot(linear[2], linear[2]));
    const float     spread = std::max(std::abs(len2.x - len2.y), std::abs(len2.y - len2.z));
    const glm::mat3 normalLinear =
        spread > 1.0e-5f * std::max(len2.x, std::max(len2.y, len2.z))
            ? glm::mat3(glm::cross(linear[1], linear[2]), glm::cross(linear[2], linear[0]), glm::cross(linear[0], linear[1]))
            : linear;
    const bool                          linearSkinning = m_linearSkinning;

    const std::size_t count = vertices.size();
    out.positions.resize(count);
    out.normals.resize(count);
    out.uvs.resize(count);
    out.tangents.resize(count);
    out.indices = mesh.cpuIndices();
    if (count == 0 || jointCount == 0) {
        return count != 0;
    }

    constexpr std::size_t kChunk = 4096;
    const int             chunks = static_cast<int>((count + kChunk - 1) / kChunk);
    parallelFor(chunks, [&](int chunk) {
        const std::size_t begin = static_cast<std::size_t>(chunk) * kChunk;
        const std::size_t end = std::min(count, begin + kChunk);
        for (std::size_t v = begin; v < end; ++v) {
            const Vertex& in = vertices[v];

            // applyCorrectives: the bind position plus the vertex's weighted deltas — and the
            // bind normal's, where a field says how its moved skin is lit (a fold's contact). The
            // occlusion entries are the viewport's alone: a path tracer finds a crease's shadow itself.
            glm::vec3       normalDelta(0.0f);
            const glm::vec3 bind = correctedBind(in.pos, in.correctiveRange, entries, weights, &normalDelta, &dent);
            glm::vec3       bindNormal = in.normal;
            if (normalDelta != glm::vec3(0.0f)) {
                bindNormal = glm::normalize(in.normal + normalDelta);
            }

            // skinPoint / skinVector (cpuskinning.h: the dual-quaternion blend, sign-aligned and
            // normalized, or each joint's rigid transform summed by weight) — and the tangent
            // turned the way the normal is.
            const cpuskin::SkinnedVertex skinned = cpuskin::skinVertex(in, bind, bindNormal, dq, jointCount, linearSkinning);
            glm::vec3                    tangent(0.0f);
            if (linearSkinning) {
                for (int k = 0; k < 4; ++k) {
                    tangent += in.weights[k] * quatRotate(dq[2 * cpuskin::jointIndex(in.joints[k], jointCount)], glm::vec3(in.tangent));
                }
            } else {
                tangent = quatRotate(skinned.real, glm::vec3(in.tangent));
            }
            const glm::vec3& position = skinned.position;
            const glm::vec3& normal = skinned.normal;

            out.positions[v] = glm::vec3(model * glm::vec4(position, 1.0f));
            const glm::vec3 worldNormal = normalLinear * normal;
            const float     normalLength = glm::length(worldNormal);
            out.normals[v] = normalLength > 1.0e-12f ? worldNormal / normalLength : glm::vec3(0.0f, 1.0f, 0.0f);
            out.tangents[v] = glm::vec4(linear * tangent, in.tangent.w);
            out.uvs[v] = in.uv;
        }
    });
    return true;
}

} // namespace pose
