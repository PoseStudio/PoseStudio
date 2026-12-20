// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureikpost.cpp
 * @brief The drag tick's POST-STEPS: the map of them, and what they mean for BALANCE, which is
 *        blind to them (balancePositions, balanceIsBlind).
 *
 * After each solve (dragIkTick, armatureiksolve.cpp) the tick turns bones the solve does not
 * have, on the solved pose, in this order:
 *
 *   IDLE ARMS HANG     hangIdleArms         armatureikhang.cpp (the shoulder) and
 *                                           armatureikhangrelax.cpp (the elbow, the wrist, the
 *                                           fingers), tuned by armatureikhang_detail.h
 *   THE HEAD STAYS UP  rightIdleHead        armatureikhead.cpp
 *   THE HANGING FEET   landHangFeetByFloor  armaturehangfeet.cpp (a floating figure's feet
 *                                           come flat as the floor nears)
 *
 * and the soft body ticks after all three (armaturesoftbody.cpp). None is part of the solve: the
 * arms and the head are turned at a bounded rate and stopped at the body volumes and the floor
 * like any FK rotation, and each file's section comment says why it is a post-step and what was
 * tried inside the solve first.
 *
 * AND BALANCE IS BLIND TO THE ARMS' HANG AND THE HEAD'S RIGHTING: the solve's balance row, its
 * slack capture and the rig's step policy all weigh the arms and the head where they would RIDE
 * (the joints a post-step turned put back at the rotation the drag found them with) — the two
 * functions here. The arms and the head are for the eye; balance keeps the books it kept.
 * Qt-free (std + GLM).
 */

#include "armature.h"
#include "armatureiksolvetuning.h"

#include "ikmath.h"

#include <cstdlib>
#include <vector>

namespace pose {

bool Armature::balanceIsBlind() const {
    for (const HangArm& arm : m_jsHangArms) {
        const std::size_t s = static_cast<std::size_t>(arm.socket);
        if (!hangArmHeld(arm) && glm::length(m_boneEuler[s] - m_ikStartEuler[s]) >= 1.0e-3f) {
            return true;
        }
    }
    for (const int bone : m_jsHeadFree) { // (the bones the righting HAS: under a head drag the neck's are the solve's)
        const std::size_t b = static_cast<std::size_t>(bone);
        if (glm::length(m_boneEuler[b] - m_ikStartEuler[b]) >= 1.0e-3f) {
            return true;
        }
    }
    return false;
}

void Armature::balancePositions(std::vector<glm::vec3>& positions) const {
    const std::size_t n = m_bones.size();
    positions.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        positions[i] = glm::vec3(m_poseGlobal[i][3]);
    }
    // The joints a post-step turned, put back at the rotation the drag found them with: a hung
    // arm's shoulder, the righted neck's bones. Everything below keeps the local pose it has
    // (children follow parents in the bone order).
    std::vector<char>& putBack = m_jsBalancePutBackBuf; // (kept across ticks, like its two fellows below: no allocation)
    putBack.assign(n, 0);
    bool any = false;
    const auto mark = [&](int bone) {
        const std::size_t b = static_cast<std::size_t>(bone);
        if (m_bones[b].parent >= 0 && glm::length(m_boneEuler[b] - m_ikStartEuler[b]) >= 1.0e-3f) {
            putBack[b] = 1;
            any = true;
        }
    };
    for (const HangArm& arm : m_jsHangArms) {
        // (A hand on the floor WHEN THE DRAG BEGAN is a contact: that arm is the solve's, and weighed
        // where it is. One that LANDS during the drag stays unweighed for the rest of it: balance had
        // been blind to it all the way down, and seen the tick its hand touched the floor a tenth of
        // her weight arrived 40cm ahead of where the books had it - 4cm of centre of mass in one
        // tick, against a support that grows in at a centimetre a tick. IK_ARM_LANDED_WEIGHED.)
        static const bool kLandedWeighed = std::getenv("IK_ARM_LANDED_WEIGHED") != nullptr; // A/B probe
        if (!hangArmHeld(arm) || (arm.landed && !kLandedWeighed)) {
            mark(arm.socket);
            // (... and its ELBOW, where the soften has turned it — IDLE ELBOWS SOFTEN, 2026-11-02: the
            // idle bend carries both forearms and hands 5cm forward, 2-3mm of centre of mass, and
            // weighed it leaned every hip hinge 13mm less at the head. The arms are for the eye.
            // IK_ARM_HANG_ELBOW_WEIGHED.)
            static const bool kElbowWeighed = std::getenv("IK_ARM_HANG_ELBOW_WEIGHED") != nullptr; // A/B probe
            if (!kElbowWeighed && arm.elbow >= 0 && static_cast<std::size_t>(arm.elbow) < m_jsPostStepTurned.size() &&
                m_jsPostStepTurned[static_cast<std::size_t>(arm.elbow)]) {
                mark(arm.elbow);
            }
        }
    }
    static const bool kHeadSeen = std::getenv("IK_HEAD_RIGHT_NOT_BLIND") != nullptr; // A/B probe
    for (const int bone : m_jsHeadFree) {
        if (!kHeadSeen) {
            mark(bone);
        }
    }
    // (... and to the FINGERS the relax has turned — IDLE HANDS RELAX: every post-step-turned bone
    // below a wrist. Their mass is a token, but a token is not nothing to a threshold: the relaxing
    // fingers' hair of centre-of-mass shift tipped a knife-edge step start on one character, and a
    // walking bow let go of four ticks into its hold had no step in flight. IK_FINGERS_WEIGHED.)
    static const bool kFingersWeighed = std::getenv("IK_FINGERS_WEIGHED") != nullptr; // A/B probe
    for (std::size_t b = 0; !kFingersWeighed && b < n && b < m_jsPostStepTurned.size() && b < m_jsWristOf.size(); ++b) {
        if (m_jsPostStepTurned[b] && m_jsWristOf[b] >= 0 && m_jsWristOf[b] != static_cast<int>(b)) {
            mark(static_cast<int>(b));
        }
    }
    if (!any) {
        return;
    }
    std::vector<glm::mat4>& ride = m_jsBalanceRideBuf; // (an entry is written before it is read: below a bone that rides)
    std::vector<char>&      rides = m_jsBalanceRidesBuf;
    ride.resize(n);
    rides.assign(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        const int p = m_bones[i].parent;
        if (p < 0 || (!putBack[i] && !rides[static_cast<std::size_t>(p)])) {
            continue;
        }
        const Bone& bone = m_bones[i];
        glm::mat4   local = bone.poseLocal;
        if (putBack[i]) {
            local = bone.localBind * bone.orient * eulerMatrix(m_ikStartEuler[i], bone.rotationOrder) * bone.invOrient;
            local[3] += glm::vec4(m_boneTranslation[i], 0.0f);
        }
        const std::size_t par = static_cast<std::size_t>(p);
        ride[i] = (rides[par] ? ride[par] : m_poseGlobal[par]) * local;
        rides[i] = 1;
        positions[i] = glm::vec3(ride[i][3]);
    }
}

} // namespace pose
