// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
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

} // namespace pose::cpuskin

#endif // CPUSKINNING_H
