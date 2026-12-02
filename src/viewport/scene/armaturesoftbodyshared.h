// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturesoftbodyshared.h
 * @brief What the soft body's translation units share — armaturesoftbody.cpp, armaturebreasts.cpp,
 *        armaturebreastfield.cpp, armaturebuttocks.cpp, armaturethighs.cpp — and nobody else
 *        includes: the trace switches (and, through it, util/envlever.h, the reader of the
 *        look's levers), when a mass counts as
 *        at rest, how many substeps a tick takes, and the DELTA-FIELD MASS's integration step (a
 *        cheek's, a thigh's).
 *
 * Each part's MODEL and its tuning constants stay in its own file. The breasts' integrator (a
 * floor below the sculpt, a wall about the pose's rest, a tether) is deliberately not the
 * delta-field masses': the two were calibrated apart. Qt-free (std + GLM).
 */

#ifndef ARMATURE_SOFT_BODY_SHARED_H
#define ARMATURE_SOFT_BODY_SHARED_H

#include "envlever.h" // envNonEmptyOr: the look's levers

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace pose {

// THE LOOK'S A/B LEVERS (POSESTUDIO_BREAST_*, POSESTUDIO_BUTTOCK_*, POSESTUDIO_THIGH_*) are read
// with envNonEmptyOr (util/envlever.h): the variable's value, or the default when it is unset
// or EMPTY. Read once by each caller, at start-up.

/// POSESTUDIO_BREAST_TRACE=1: what the set-up read off the figure — each breast's profile and the
/// fullness it was given, a boneless breast's field, the cheeks' apexes, the thighs. =2: the first
/// breast's, the left cheek's and the left thigh's mass per tick as well.
inline const bool kSoftBodyTrace = envSet("POSESTUDIO_BREAST_TRACE");
inline const bool kSoftBodyTickTrace = kSoftBodyTrace && std::getenv("POSESTUDIO_BREAST_TRACE")[0] == '2';

/// A mass is STILL MOVING while it stands further than this from its rest (m), or travels faster
/// than this (m/s): what the settle's tail and the fall's tail wait for.
constexpr float kSoftBodyRestDistance = 0.0003f;
constexpr float kSoftBodyRestSpeed = 0.003f;

/// True once a mass has come to REST: within kSoftBodyRestDistance of where it is drawn to
/// (@p fromRest: its displacement less its rest, either way round) and slower than
/// kSoftBodyRestSpeed (@p vel).
inline bool softBodyAtRest(const glm::vec3& fromRest, const glm::vec3& vel) {
    return !(glm::length(fromRest) > kSoftBodyRestDistance || glm::length(vel) > kSoftBodyRestSpeed);
}

/// How many SUBSTEPS a tick's spring integration takes: @p perUnit of them for every unit of
/// @p span — seconds at a rate per second (the thighs), or 60 Hz ticks at a count per tick (the
/// breasts) — and never fewer than @p least. A longer tick (the fall's and the landing's
/// wall-clock dt) takes proportionally more, so a frame stall never lengthens a substep:
/// semi-implicit Euler holds only while omega × the substep is well under 2. (The span comes in
/// the caller's own unit because each caller's product is kept as it was written, to the bit —
/// the two orders round apart just where the ceiling is taken: 1/60 s as a float is a hair OVER a
/// sixtieth, and at the 60 Hz tick (dt · 60) · 10 comes out exactly 10, ten substeps, where
/// dt · 600 is 10.000001 and would take eleven.)
inline int softBodySubsteps(float span, float perUnit, int least) {
    return std::max(least, static_cast<int>(std::ceil(span * perUnit)));
}

/// ONE SUBSTEP OF A DELTA-FIELD MASS (a cheek, a thigh): a damped spring toward @p rest that
/// STIFFENS with the excursion — by 1 + e² / cap², capped at @p stiffenMax: past the cap the
/// tissue runs out — integrated semi-implicitly over @p h seconds (the velocity first, then the
/// displacement by the new velocity). @p omega is the spring's angular frequency (rad/s),
/// @p damping its damping ratio.
inline void softBodyStiffenedStep(glm::vec3& disp, glm::vec3& vel, const glm::vec3& rest, float omega, float damping, float cap,
                                  float stiffenMax, float h) {
    const glm::vec3 excursion = disp - rest;
    const float     stiffen = std::min(stiffenMax, 1.0f + glm::dot(excursion, excursion) / (cap * cap));
    vel += (omega * omega * stiffen * (rest - disp) - 2.0f * damping * omega * vel) * h;
    disp += vel * h;
}

} // namespace pose

#endif // ARMATURE_SOFT_BODY_SHARED_H
