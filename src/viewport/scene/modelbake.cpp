// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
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

#include "cpuskinning.h" // quatRotate, dualQuatTransform, blendDualQuat: skinning.glsl on the CPU
#include "parallelfor.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace pose {

using cpuskin::dualQuatTransform;
using cpuskin::quatRotate;

bool Model::bakePosedMesh(std::size_t i, PosedMesh& out) {
    if (i >= m_meshes.size()) {
        return false;
    }
    // The corrective weights for the pose as it stands (a frame recorded since the pose last
    // moved has evaluated them already; a bake straight after an edit has not). Evaluated once
    // a pose, not once a mesh: a capture bakes every zone of the model in turn.
    m_correctives.evaluateIfMoved(m_armature);

    const Mesh&                         mesh = m_meshes[i];
    const std::vector<Vertex>&          vertices = mesh.cpuVertices();
    const std::vector<CorrectiveEntry>& entries = m_correctives.entries();
    const std::vector<float>&           weights = m_correctives.weights();
    const std::vector<glm::vec4>&       dq = m_armature.skinDualQuats(); // (real, dual) per joint
    const std::size_t                   jointCount = dq.size() / 2;
    const glm::mat4&                    model = m_armature.transform();
    const glm::mat3                     linear(model); // (rigid or uniformly scaled: mesh.vert's rule)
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

    const auto joint = [&](uint32_t index) { return std::min<std::size_t>(index, jointCount - 1); };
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
            glm::vec3      bind = in.pos;
            glm::vec3      bindNormal = in.normal;
            glm::vec3      normalDelta(0.0f);
            const uint32_t deltaCount = in.correctiveRange & 0xFFu;
            const uint32_t deltaFirst = in.correctiveRange >> 8;
            for (uint32_t k = 0; k < deltaCount; ++k) {
                const std::size_t e = static_cast<std::size_t>(deltaFirst) + k;
                if (e >= entries.size()) {
                    continue;
                }
                const uint32_t index = correctiveIndex(entries[e].corrective);
                if (index >= weights.size()) {
                    continue;
                }
                switch (correctiveKind(entries[e].corrective)) {
                    case CorrectiveKind::Position:
                        bind += weights[index] * entries[e].delta;
                        break;
                    case CorrectiveKind::Normal:
                        normalDelta += weights[index] * entries[e].delta;
                        break;
                    case CorrectiveKind::Occlusion:
                        break;
                }
            }
            if (normalDelta != glm::vec3(0.0f)) {
                bindNormal = glm::normalize(in.normal + normalDelta);
            }

            glm::vec3 position;
            glm::vec3 normal;
            glm::vec3 tangent;
            if (linearSkinning) {
                position = glm::vec3(0.0f);
                normal = glm::vec3(0.0f);
                tangent = glm::vec3(0.0f);
                for (int k = 0; k < 4; ++k) {
                    const float       w = in.weights[k];
                    const std::size_t j = joint(in.joints[k]);
                    position += w * dualQuatTransform(dq[2 * j], dq[2 * j + 1], bind);
                    normal += w * quatRotate(dq[2 * j], bindNormal);
                    tangent += w * quatRotate(dq[2 * j], glm::vec3(in.tangent));
                }
            } else {
                // blendDualQuat: sign-align against the first joint's hemisphere, then normalize.
                glm::vec4 real;
                glm::vec4 dual;
                cpuskin::blendDualQuat(in, dq, jointCount, real, dual);
                position = dualQuatTransform(real, dual, bind);
                normal = quatRotate(real, bindNormal);
                tangent = quatRotate(real, glm::vec3(in.tangent));
            }

            out.positions[v] = glm::vec3(model * glm::vec4(position, 1.0f));
            const glm::vec3 worldNormal = linear * normal;
            const float     normalLength = glm::length(worldNormal);
            out.normals[v] = normalLength > 1.0e-12f ? worldNormal / normalLength : glm::vec3(0.0f, 1.0f, 0.0f);
            out.tangents[v] = glm::vec4(linear * tangent, in.tangent.w);
            out.uvs[v] = in.uv;
        }
    });
    return true;
}

} // namespace pose
