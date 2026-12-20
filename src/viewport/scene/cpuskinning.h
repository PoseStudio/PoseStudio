// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file cpuskinning.h
 * @brief THE SKINNING OF ONE VERTEX ON THE CPU — skinning.glsl's arithmetic, in its order: a
 *        quaternion's rotation, a dual quaternion's rigid transform, and the blend of a vertex's
 *        influencing joints (sign-aligned against the first joint's hemisphere, normalized).
 *
 * Read by Model::bakePosedMesh (modelbake.cpp: a render engine's geometry) and by the fold
 * contact's sampling at import (foldcontactfields.cpp), which must pose the skin exactly as the
 * shaders will: change skinning.glsl and change this. Header-only; std + GLM.
 */

#ifndef CPUSKINNING_H
#define CPUSKINNING_H

#include "vertex.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstddef>
#include <vector>

namespace pose::cpuskin {

/// Rotates v by unit quaternion r ((xyz, w) layout) — skinning.glsl's quatRotate.
inline glm::vec3 quatRotate(const glm::vec4& r, const glm::vec3& v) {
    const glm::vec3 q(r);
    return v + 2.0f * glm::cross(q, glm::cross(q, v) + r.w * v);
}

/// The rigid transform of a (normalized) dual quaternion applied to a point — dualQuatTransform.
inline glm::vec3 dualQuatTransform(const glm::vec4& real, const glm::vec4& dual, const glm::vec3& p) {
    const glm::vec3 r(real);
    const glm::vec3 d(dual);
    return quatRotate(real, p) + 2.0f * (real.w * d - dual.w * r + glm::cross(r, d));
}

/// A joint index as the shaders read it: past the buffer it is the last joint.
inline std::size_t jointIndex(uint32_t index, std::size_t jointCount) {
    return std::min<std::size_t>(index, jointCount - 1);
}

/// blendDualQuat: the vertex's joints' dual quaternions (@p dq: real, dual per joint) blended by
/// its weights, each sign-aligned against the first joint's hemisphere, then normalized.
inline void blendDualQuat(const Vertex& in, const std::vector<glm::vec4>& dq, std::size_t jointCount, glm::vec4& real, glm::vec4& dual) {
    const glm::vec4 r0 = dq[2 * jointIndex(in.joints[0], jointCount)];
    real = in.weights[0] * r0;
    dual = in.weights[0] * dq[2 * jointIndex(in.joints[0], jointCount) + 1];
    for (int k = 1; k < 4; ++k) {
        const std::size_t j = jointIndex(in.joints[k], jointCount);
        const float       s = glm::dot(dq[2 * j], r0) < 0.0f ? -1.0f : 1.0f;
        real += (in.weights[k] * s) * dq[2 * j];
        dual += (in.weights[k] * s) * dq[2 * j + 1];
    }
    const float invLength = 1.0f / std::max(glm::length(real), 1.0e-6f);
    real *= invLength;
    dual *= invLength;
}

/// One vertex as the vertex stage skins it: model space, before the model transform.
struct SkinnedVertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f};                 ///< Rotated with the skin, NOT normalized (the shader normalizes after the model transform).
    glm::vec4 real{0.0f, 0.0f, 0.0f, 1.0f}; ///< Dual-quaternion skinning: the vertex's blended rotation ((xyz, w)) — what turns a direction with this vertex. Not set under linear skinning (see linearSkinMatrix).
};

/// THE SKINNING HALF OF THE VERTEX STAGE for one vertex — skinPoint / skinVector of skinning.glsl:
/// @p bind and @p bindNormal are the vertex's bind position and normal AFTER the correctives'
/// deltas (applyCorrectives is the caller's: it knows the delta table). Under linear skinning
/// (@p linearSkinning: a rig authored for it) each joint's rigid transform is applied and the
/// results are summed by weight; else the joints' dual quaternions are blended first
/// (blendDualQuat) and applied once. @p jointCount must not be 0.
inline SkinnedVertex skinVertex(const Vertex& in, const glm::vec3& bind, const glm::vec3& bindNormal, const std::vector<glm::vec4>& dq,
                                std::size_t jointCount, bool linearSkinning) {
    SkinnedVertex out;
    if (linearSkinning) {
        for (int k = 0; k < 4; ++k) {
            const float       w = in.weights[k];
            const std::size_t j = jointIndex(in.joints[k], jointCount);
            out.position += w * dualQuatTransform(dq[2 * j], dq[2 * j + 1], bind);
            out.normal += w * quatRotate(dq[2 * j], bindNormal);
        }
    } else {
        glm::vec4 dual;
        blendDualQuat(in, dq, jointCount, out.real, dual);
        out.position = dualQuatTransform(out.real, dual, bind);
        out.normal = quatRotate(out.real, bindNormal);
    }
    return out;
}

/// Linear skinning's blended ROTATION of a vertex as a matrix: the weighted sum of its joints'
/// rotations — what turns a direction as the vertex is skinned, and whose inverse takes a posed
/// displacement back to the bind (the fold contact's bake). Not a rotation matrix where the
/// joints disagree: the sum of rotations shrinks.
inline glm::mat3 linearSkinMatrix(const Vertex& in, const std::vector<glm::vec4>& dq, std::size_t jointCount) {
    glm::mat3 m(0.0f);
    for (int k = 0; k < 4; ++k) {
        const float       w = in.weights[k];
        const std::size_t j = jointIndex(in.joints[k], jointCount);
        for (int c = 0; c < 3; ++c) {
            glm::vec3 axis(0.0f);
            axis[c] = 1.0f;
            m[c] += w * quatRotate(dq[2 * j], axis);
        }
    }
    return m;
}

} // namespace pose::cpuskin

#endif // CPUSKINNING_H
