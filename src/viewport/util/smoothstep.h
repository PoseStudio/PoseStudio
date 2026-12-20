// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file smoothstep.h
 * @brief THE smoothstep of the CPU side, once: a share that rises smoothly from 0 to 1 between
 *        two edges. Pure std, like everything in util/.
 *
 * Several places need "none below here, all from there, smoothly between" — how much of the fold
 * contact's answer a point of skin takes, where along the thigh its flesh jiggles, a press that
 * fades toward the far side of a limb — and had each typed the three lines out (with
 * std::clamp in one file and glm::clamp in the next). This is the one definition; it lives in
 * util/ because it belongs to no layer (scene/foldcontact*, scene/armature*).
 *
 * WHAT IT IS NOT FOR: an expression that multiplies SEVERAL ramps in one line (the cartoon
 * map's snapPass and emboldenFeatures: `a*a*(3-2a) * b*b*(3-2b) * ...`). Routed through a
 * function, those products associate differently, and the bakes — which are compared byte for
 * byte between builds — stop being identical. They stay as written.
 *
 * (glm::smoothstep(edge0, edge1, x) is the same arithmetic WITHOUT the guard below, and is what
 * the IK's files call where the two edges are distinct constants.)
 */

#ifndef SMOOTHSTEP_H
#define SMOOTHSTEP_H

#include <algorithm>

namespace pose {

/// Smoothstep of @p x from @p edge0 (0) to @p edge1 (1): t = (x - edge0) / (edge1 - edge0) held
/// to 0..1, then t² (3 - 2 t) — and a plain STEP at edge0 where the two edges coincide or cross
/// (a ramp of no width: "whole right up to the line", never 0 / 0). Rising edges only: for a
/// ramp that falls with x, write `1 - smooth01(...)`.
inline float smooth01(float edge0, float edge1, float x) {
    if (edge1 <= edge0) {
        return x < edge0 ? 0.0f : 1.0f;
    }
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace pose

#endif // SMOOTHSTEP_H
