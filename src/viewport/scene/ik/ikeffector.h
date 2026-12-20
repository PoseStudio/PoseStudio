// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file ikeffector.h
 * @brief IkEffector: one pin of an IK drag, as the rig keeps it. Qt-free (GLM).
 */

#ifndef IKEFFECTOR_H
#define IKEFFECTOR_H

#include <glm/glm.hpp>

namespace pose {

/// One PIN of the current drag: @p node held at @p target — a planted contact, a user pin, a
/// live contact, the airborne root fallback. The rig owns the list (IkRig::pins) and its
/// policy (targets that heal, step, slide, lift); the Armature's solve turns each into rows.
struct IkEffector {
    int       node = -1;
    glm::vec3 target{0.0f};
    float     weight = 1.0f;       ///< Kept for the rig's bookkeeping and traces (1 = a full pin).
    /// The pin's REACH LEASH: how far the limb's socket may sit from this pin — the socket-to-pin
    /// distance the stance provably held, never more than the limb can span (IkRig::socketLeash).
    /// The lift-off (suspension) test reads it: a root at the edge of a leash is a body stretched
    /// as far as its planted feet allow. THREE STATES: a positive length is a leash; 1e9 is "none"
    /// (a live contact, a foot mid-step: never bound); and the default -1 is "never measured" —
    /// the airborne root pin, which no socketLeash() call touches — which the lift-off test's
    /// `> 0` reads as no leash too. (The ball is the SOCKET's, not the root's: the limb hangs from
    /// the root's child on the pin's chain. Nothing stores the root→socket offset — the member
    /// that did, `leashOffset`, was written at every plant and read by no one, and went in the
    /// refactoring round of 2026-12-01; IkRig::updateSuspension says why its test measures from
    /// the root all the same.)
    float     leashRadius = -1.0f;
    /// A HARD pin: a user-placed pin, or a knee planted over its still-pinned foot while the body
    /// goes down (IkRig::boundLivePins). It is held in full. A live contact that is NOT hard is
    /// unilateral — held in place on the floor, free to lift off it.
    bool hard = false;
};

} // namespace pose

#endif // IKEFFECTOR_H
