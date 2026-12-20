// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureikhang.cpp
 * @brief IDLE ARMS HANG, the shoulder — the drag tick's first POST-STEP (hangIdleArms, called
 *        by dragIkTick in armatureiksolve.cpp after each solve): every arm nothing has hold of
 *        keeps hanging at its owner's side as the trunk moves. Here: which arms hang
 *        (findHangArms), THE STRIDE SWING the stance gives them (hangArmSwings), where each
 *        wants to point this tick and the turn that takes it there (findHangTurns,
 *        hangTurnFor), and THE STOP at the body volumes and the floor (stopHangTurns),
 *        then the turns applied (applyHangTurns).
 *
 * What the hang does BELOW the shoulder — the elbow softens, a lifted hand's wrist relaxes, idle
 * fingers curl — is armatureikhangrelax.cpp, called from hangIdleArms here; the numbers of both
 * are armatureikhang_detail.h; what the hang means for BALANCE, which is blind to it, is
 * armatureikpost.cpp (the map of the tick's post-steps). The section comment below says why the
 * hang is a post-step and what was tried inside the solve first.
 * Qt-free (std + GLM).
 */

#include "armature.h"
#include "armatureikhang_detail.h" // the hang's tuning constants
#include "armatureiksolvetuning.h"  // kArmHangTrace

#include "ikmath.h"
#include "ikrig.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>

namespace pose {

// --- IDLE ARMS HANG ------------------------------------------------------------------------------
//
// An arm nothing has hold of — not the dragged limb, no pin or floor contact in it — that HUNG at
// its owner's side when the drag began (the upper arm within kArmHangCone of straight down, the
// elbow all but straight) keeps hanging as the trunk moves: after each tick's solve the shoulder is
// turned so the upper arm keeps the direction the drag found it in — its ELEVATION, that is: the
// direction is carried round with the trunk's heading, so a body that turns takes its arms round
// with it, and one that folds, leans or sits does not take them up with it. Riding the chest
// rigidly, as every idle limb does, a bowing figure held both arms stiffly back along her body,
// the hands above her hips like a ski jumper's — the first thing the in-app screenshots showed.
//
// A POST-STEP, not part of the solve. Three attempts inside it were backed out (2026-09-20): a soft
// hold of the elbow's place pulled against the cursor (3.5mm); a posture reference for the
// shoulder's whole world rotation asks the bend bone for a twist its locked channel cannot make
// (the arm swung backward); and a reference for its DIRECTION alone was right, but any unknown is a
// lever for the balance row — at a limb's price both arms were swung 50 degrees back as
// counterweights. Here the shoulder is no unknown: the solve sees the arms' weight where the last
// tick hung them (its centre-of-mass model reads the pose as it stands) and cannot move it. The
// turn is rate-limited (kArmHangStepDeg a tick) and stopped at the body volumes like any FK
// rotation (fkVolumeDepth: a side bend must not swing an arm into the hip) and at the floor.
// Posed arms — raised, akimbo, a hand on a hip — are not hanging and ride as they always did.
//
// And BALANCE IS BLIND TO THE HANG (balancePositions): the solve's balance row, its slack capture
// and the rig's step policy all weigh the arms where they would RIDE. A bowing figure's hanging
// arms carry a tenth of her weight 15cm further forward than riding ones, and weighed there every
// fold met balance's wall 2-5cm sooner — the bow rested 36mm behind its cursor, a crouching
// lean 34, the un-bow left the pelvis pitched — for a centimetre and a half of centre of mass,
// half the margin the support is inset by. The arms are for the eye; balance keeps the books it
// kept, and every reach, step and gate is what it was.
// (The numbers: armatureikhang_detail.h.)

bool Armature::hangArmHeld(const HangArm& arm) const {
    if (!m_ikRig) {
        return false;
    }
    // (Through hangIdleArms — whose parts ask this several times an arm a tick, and whose inputs,
    // the pins, their shadows and the unloaded contacts, do not change meanwhile — the answer per
    // arm of m_jsHangArms is cached: m_jsHangHeld.)
    if (m_jsHangHeldCached && !m_jsHangArms.empty() && std::less_equal<const HangArm*>()(m_jsHangArms.data(), &arm) &&
        std::less<const HangArm*>()(&arm, m_jsHangArms.data() + m_jsHangArms.size())) {
        return m_jsHangHeld[static_cast<std::size_t>(&arm - m_jsHangArms.data())] != 0;
    }
    // (An arm with a JOINED joint in it — a wrist pinned to the other wrist — is held by its
    // partner: hung plumb by this post-step it would leave it. armaturejoinedpins.cpp.)
    if (!m_ikJoined.empty() && joinedBelow(arm.socket)) {
        return true;
    }
    const std::vector<IkEffector>& pins = m_ikRig->pins();
    for (std::size_t p = 0; p < pins.size(); ++p) {
        const IkEffector& pin = pins[p];
        static const bool kShadowHolds = std::getenv("IK_SHADOW_HOLDS_ARM") != nullptr; // A/B probe
        if (!kShadowHolds && (m_ikRig->pinIsShadow(p) ||
                              (pin.node >= 0 && static_cast<std::size_t>(pin.node) < m_jsContactUnloaded.size() && m_jsContactUnloaded[static_cast<std::size_t>(pin.node)]))) {
            continue; // (a shadow of a support, or a contact the solve has unloaded, holds nothing: the arm is the hang's)
        }
        for (int cur = pin.node; cur >= 0; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
            if (cur == arm.socket) {
                return true;
            }
        }
    }
    return false;
}

namespace {

/// An upper arm's fore-aft angle from straight down about @p fore (degrees, + forward).
float sagittalDeg(const glm::vec3& dir, const glm::vec3& fore) {
    return glm::degrees(std::atan2(glm::dot(dir, fore), -dir.y));
}

} // namespace

/// THE STRIDE SWING (kArmSwingPerMetre): the stance's fore-aft SPLIT for the arm on side
/// @p armSide (+1 her left, -1 her right) — the same-side foot ahead of the other along
/// @p fore, metres — read off the two standing feet: the rig's pins (a stepping foot's target
/// walks through its swing, so the arms swing through a walk) and the DRAGGED foot where the
/// effector is one, by its own position on the floor, fading as it lifts (a foot slid forward
/// is a stride; one carried in the air is no stance). A lifted or a live foot leaves no
/// stance to read. False without exactly one foot a side.
bool Armature::hangStanceSplit(float armSide, const glm::vec3& fore, float& split) const {
    const IkRig&      rig = *m_ikRig;
    const std::size_t n = m_bones.size();
    const int         root = rig.rootNode();
    const float       floorModelY = -m_transform[3][1];
    const std::vector<IkEffector>& pins = rig.pins();
    const float scale = rig.sizeScale();
    glm::vec3   same(0.0f);
    glm::vec3   other(0.0f);
    float       sameWeight = 0.0f;
    float       otherWeight = 0.0f;
    int         sameCount = 0;
    int         otherCount = 0;
    const auto  count = [&](int node, const glm::vec3& at, float weight) {
        const float footSide = m_ikBindPos[static_cast<std::size_t>(node)].x - m_ikBindPos[static_cast<std::size_t>(root)].x;
        if (std::abs(footSide) < 0.01f * scale) {
            return;
        }
        if ((footSide > 0.0f) == (armSide > 0.0f)) {
            same = at;
            sameWeight = weight;
            ++sameCount;
        } else {
            other = at;
            otherWeight = weight;
            ++otherCount;
        }
    };
    for (std::size_t p = 0; p < pins.size(); ++p) {
        const int node = pins[p].node;
        if (node < 0 || static_cast<std::size_t>(node) >= n || rig.pinIsLive(p) || rig.pinIsUser(p) ||
            !rig.isFootClass(node)) {
            continue;
        }
        count(node, pins[p].target, 1.0f);
    }
    const int effector = rig.dragEffector();
    if (effector >= 0 && static_cast<std::size_t>(effector) < n && effector != root &&
        rig.isFootClass(effector)) {
        const glm::vec3 at(m_poseGlobal[static_cast<std::size_t>(effector)][3]);
        const float     lift = at.y - (m_ikBindPos[static_cast<std::size_t>(effector)].y + floorModelY);
        count(effector, at, 1.0f - glm::smoothstep(0.02f * scale, 0.12f * scale, lift));
    }
    if (sameCount != 1 || otherCount != 1) {
        return false;
    }
    split = glm::dot(same - other, fore) * sameWeight * otherWeight;
    return true;
}

/// ... and the swing that split gives an arm, degrees, + forward (the same-side foot ahead: the
/// arm swings BACK), faded as the hips come down below standing — a lunge is no walk —
/// saturating toward kArmSwingMaxDeg.
float Armature::hangSwingDegOf(float split) const {
    const IkRig&      rig = *m_ikRig;
    const int         root = rig.rootNode();
    const float       floorModelY = -m_transform[3][1];
    const float scale = rig.sizeScale();
    const float drop = (m_ikBindPos[static_cast<std::size_t>(root)].y + floorModelY) -
                       m_poseGlobal[static_cast<std::size_t>(root)][3].y;
    const float low = 1.0f - glm::smoothstep(kArmSwingLowFrom * scale, kArmSwingLowGone * scale, drop);
    const float cap = glm::radians(kArmSwingMaxDeg);
    const float beyond = std::max(0.0f, std::abs(split) - kArmSwingDeadZone * scale) * (split < 0.0f ? -1.0f : 1.0f);
    return glm::degrees(cap * std::tanh(-kArmSwingPerMetre * beyond * low / cap));
}

/// True once no pin (but a shadow of one) stands in @p arm: its hand has really lifted.
bool Armature::hangHandLifted(const HangArm& arm) const {
    const IkRig&      rig = *m_ikRig;
    const std::vector<IkEffector>& pins = rig.pins();
    for (std::size_t p = 0; p < pins.size(); ++p) {
        if (!rig.pinIsShadow(p) && boneUnder(pins[p].node, arm.socket)) {
            return false;
        }
    }
    return true;
}

/// The least swing, on top of the rotation the drag found, that points the upper arm at @p wanted
/// (world = parent . orient . R . orient^-1; the twist channel is none of its business).
bool Armature::hangTurnFor(const HangArm& arm, const glm::vec3& wanted, HangTurn& turn, float stepDeg) const {
    const float pace = stepDeg > 0.0f ? stepDeg : kArmHangStepDeg;
    const std::size_t s = static_cast<std::size_t>(arm.socket);
    const std::size_t par = static_cast<std::size_t>(m_bones[s].parent);
    const glm::mat3   parentNow(m_poseGlobal[par]);
    const glm::mat3   toLocal = glm::transpose(glm::mat3(m_bones[s].orient));
    const glm::vec3   rides = glm::normalize(toLocal * glm::transpose(m_jsStartRot[par]) * arm.direction);
    const glm::vec3   hangsAt = glm::normalize(toLocal * glm::transpose(parentNow) * wanted);
    // The shoulder's FREE channels are turned toward it by a Gauss-Newton step on the
    // direction itself, from where they stand — no Euler angles are read off a matrix: an
    // arm posed forward (an all-fours pre-pose has the shoulder's middle channel at -90, its
    // gimbal lock) came back from the extraction on another branch, the locked twist channel's
    // share was dropped, and the arm flew up over her back.
    // (`rides` is where the arm pointed at the PRESS, so the Euler that undoes it is the press's
    // too — pressEuler, never m_ikStartEuler: a hips or trunk lift-off re-bases that one to the pose
    // of its tick, and paired with it this model read the arm, from that tick on, as pointing where
    // it pointed at the press, whatever the hang had turned it by since. Stood up off all fours by
    // the hips and pulled on until she lifted off, the hang saw the whole of that turn — 70 to 90
    // degrees — as still to make and swung both arms on past plumb, 2026-12-01.)
    const glm::vec3 before = m_boneEuler[s];
    const glm::vec3 atZero = glm::transpose(glm::mat3(eulerMatrix(pressEuler(s), m_bones[s].rotationOrder))) * rides;
    const auto pointsAt = [&](const glm::vec3& euler) {
        return glm::normalize(glm::mat3(eulerMatrix(euler, m_bones[s].rotationOrder)) * atZero);
    };
    const glm::vec3 miss = hangsAt - pointsAt(before);
    glm::vec3       goal = before;
    float           farthest = 0.0f;
    if (glm::length(miss) > 1.0e-5f) {
        // J (3 x free channels) by differences, then (J^T J + lambda) d = J^T miss.
        glm::vec3 column[3];
        bool      isFree[3];
        // (Not the shoulder's TWIST channel, where it has one of its own: turning an arm about
        // itself points it nowhere — but beside a bent channel it does, a little, and on the one
        // generation whose upper arm is a single three-channel bone the step went down that
        // road: under a deep fold the arm was twisted 78 degrees, ran a swing channel into its
        // limit and stood out sideways, stepping 4 degrees one way and the other every tick.)
        static const bool kHangTwists = std::getenv("IK_ARM_HANG_TWISTS") != nullptr; // A/B probe
        const int freeCount = freeChannelCount(static_cast<int>(s));
        const int twistAxis = (!kHangTwists && freeCount == 3 && s < m_jsTwistAxis.size()) ? m_jsTwistAxis[s] : -1;
        for (int a = 0; a < 3; ++a) {
            isFree[a] = !isLockedChannel(static_cast<int>(s), a) && a != twistAxis;
            glm::vec3 nudged = before;
            nudged[a] += 0.5f;
            column[a] = isFree[a] ? (pointsAt(nudged) - pointsAt(before)) / 0.5f : glm::vec3(0.0f);
        }
        glm::mat3 normal(0.0f);
        glm::vec3 rhs(0.0f);
        for (int a = 0; a < 3; ++a) {
            for (int b = 0; b < 3; ++b) {
                normal[b][a] = glm::dot(column[a], column[b]);
            }
            // (Damped: the columns are per degree, kArmHangDamping — 3e-5 — on the diagonal; at
            // 1e-8 two channels that point the arm nearly the same way were played against each other.)
            normal[a][a] += isFree[a] ? kArmHangDamping : 1.0f;
            rhs[a] = glm::dot(column[a], miss);
        }
        const glm::vec3 step = glm::inverse(normal) * rhs;
        for (int a = 0; a < 3; ++a) {
            const Bone& bone = m_bones[s];
            if (!isFree[a]) {
                continue;
            }
            goal[a] = before[a] + step[a];
            if (bone.rotLimited[a]) {
                goal[a] = glm::clamp(goal[a], bone.rotMin[a], bone.rotMax[a]);
            }
            farthest = std::max(farthest, std::abs(goal[a] - before[a]));
        }
    }
    if (farthest < 0.01f) {
        return false;
    }
    turn = HangTurn{&arm, s, before, (goal - before) * std::min(1.0f, pace / farthest), wanted};
    return true;
}

/// How far @p t's arm stands inside the body volumes or under the floor as the pose stands.
float Armature::hangTurnDepth(const HangTurn& t) const {
    float floorDepth = 0.0f;
    return hangTurnDepths(t, floorDepth);
}

/// ... and its depth under the floor alone into @p floorDepth, from the ONE walk of the arm's
/// bones (a support function over a bone's skin points each): the stop asks for both at every
/// test, and asked one after the other the walk ran twice.
float Armature::hangTurnDepths(const HangTurn& t, float& floorDepth) const {
    const IkRig& rig = *m_ikRig;
    floorDepth = hangTurnFloorDepth(t);
    return std::max(rig.bodyVolumes().empty() ? 0.0f : fkVolumeDepth(t.arm->socket, false), floorDepth);
}

float Armature::hangTurnFloorDepth(const HangTurn& t) const {
    const IkRig&      rig = *m_ikRig;
    const std::size_t n = m_bones.size();
    const float       floorModel = -m_transform[3][1];
    float worst = -1.0e9f;
    for (std::size_t i = t.s; i < n; ++i) {
        if (boneUnder(static_cast<int>(i), t.arm->socket)) {
            // (The clearance AS THE BONE IS TURNED NOW, the hang having just turned it, which
            // is what the solve's floor rows, on the flesh itself, hold it to: read off the
            // tick's first rotation the two disagreed by millimetres, and a hanging hand at
            // the floor under a held sit was stepped back and forth, 4cm at a fingertip.)
            const float clearance = rig.floorClearanceAlong(
                static_cast<int>(i), glm::transpose(glm::mat3(m_poseGlobal[i])) * glm::vec3(0.0f, -1.0f, 0.0f));
            worst = std::max(worst, floorModel + clearance - m_poseGlobal[i][3].y);
        }
    }
    return worst;
}

/// Turns @p t's shoulder @p fraction of the way along its turn.
void Armature::hangTurnTo(const HangTurn& t, float fraction) {
    m_boneEuler[t.s] = t.before + t.delta * fraction;
    applyBoneEuler(t.arm->socket);
}

/// How deep a turn may leave its arm: where the drag found it, kArmHangSettle deeper at most.
float Armature::hangTurnAllow(const HangTurn& t) {
    return std::max({t.depthBefore, 0.002f, t.arm->depthAtPress + kArmHangSettle});
}

/// THE STOP for one turn: the FK collision stop at the body volumes and the floor — the turn in
/// full, else bisected back to the largest fraction that goes no deeper than hangTurnAllow.
void Armature::hangStopFraction(HangTurn& t) {
    const IkRig&      rig = *m_ikRig;
    const std::size_t n = m_bones.size();
    const float       floorModel = -m_transform[3][1];
    // (... and an arm may SETTLE kArmHangSettle deeper into a volume than the drag FOUND it —
    // no deeper: a swing is stopped exactly where the press had it otherwise, and a chest is
    // wider lower down. An arm coming down beside it from a forward hang — a figure getting
    // up off all fours by the chest, her collars shrugged forward and the mid-upper-arm point
    // 2mm inside the chest's volume — deepened that by microns with every degree of swing,
    // and the stop refused the whole of it: she came up with both arms held straight out in
    // front of her, tick after tick. Read off the PRESS, not the tick — a tolerance a tick
    // is a creep: an arm hung into a hip by a side bend would go in 0.3mm a tick for as
    // long as the bend is held.)
    const float allow = hangTurnAllow(t);
    // (... and never deeper INTO THE FLOOR than the tick found the arm, 2026-10-29: the tolerance
    // above is the volumes', and against the floor it was a RATCHET — the solve's floor rows on a
    // hanging arm's fingers stay, and only the body can answer them: an arm pushed 2mm into the floor
    // by its turn lifted the whole body 2mm at the next solve, and the turn went 2mm in again — a
    // prone figure's hips climbed 1.3mm a tick through a still hold once her hands had let go.)
    const float floorAllow = std::max(t.floorDepthBefore, 0.0f);
    t.fraction = 1.0f;
    hangTurnTo(t, 1.0f);
    if (kArmHangTrace) {
        float floorWorst = -1.0e9f;
        int   floorJoint = -1;
        for (std::size_t i = t.s; i < n; ++i) {
            if (boneUnder(static_cast<int>(i), t.arm->socket)) {
                const float clearance = rig.floorClearanceAlong(
                    static_cast<int>(i), glm::transpose(glm::mat3(m_poseGlobal[i])) * glm::vec3(0.0f, -1.0f, 0.0f));
                const float d = floorModel + clearance - m_poseGlobal[i][3].y;
                if (d > floorWorst) {
                    floorWorst = d;
                    floorJoint = static_cast<int>(i);
                }
            }
        }
        std::fprintf(stderr, "[hang-stop] %s: before %.2f allow %.2f (press %.2f) full turn: volumes %.2f floor %.2f at %s",
                     m_boneNames[t.s].c_str(), t.depthBefore * 1000.0f, allow * 1000.0f, t.arm->depthAtPress * 1000.0f,
                     (rig.bodyVolumes().empty() ? 0.0f : fkVolumeDepth(t.arm->socket, false)) * 1000.0f, floorWorst * 1000.0f,
                     floorJoint >= 0 ? m_boneNames[static_cast<std::size_t>(floorJoint)].c_str() : "-");
        std::fputc(10, stderr);
    }
    const auto tooDeep = [&]() {
        float       floorDepth = 0.0f;
        const float depth = hangTurnDepths(t, floorDepth);
        return depth > allow || floorDepth > floorAllow;
    };
    if (tooDeep()) {
        float lo = 0.0f;
        float hi = 1.0f;
        for (int k = 0; k < 6; ++k) {
            const float mid = 0.5f * (lo + hi);
            hangTurnTo(t, mid);
            (tooDeep() ? hi : lo) = mid;
        }
        t.fraction = lo;
    }
    hangTurnTo(t, 0.0f);
}

/// findHangArms' candidate test for the fold joint @p e (an elbow, a knee, a finger's middle
/// joint: the caller has checked it folds): true for the ELBOW of an arm the hang may take — not
/// listed yet, no foot below it, not the limb the user or the group has hold of and, on a later
/// tick (@p firstFind false), one whose hand has landed: @p landedNow. Its shoulder socket (up
/// past the upper arm's twist bone) into @p socket.
bool Armature::hangArmCandidate(std::size_t e, bool firstFind, int& socket, bool& landedNow) const {
    const IkRig&      rig = *m_ikRig;
    const std::size_t n = m_bones.size();
    const int         root = rig.rootNode();
    socket = m_bones[e].parent;
    while (socket >= 0 && socket != root && freeChannelCount(socket) < 2) {
        socket = m_bones[static_cast<std::size_t>(socket)].parent; // (past the upper arm's twist bone)
    }
    // (A later tick: an arm already listed is done with — asked before the scan below, which
    // every fold joint of the skeleton, the fingers' included, would otherwise pay each tick.)
    bool listed = false;
    for (std::size_t have = 0; !firstFind && have < m_jsHangArms.size(); ++have) {
        listed = listed || m_jsHangArms[have].socket == socket;
    }
    if (listed) {
        return false;
    }
    // (... nor one whose hand has not landed: the cheap question first, on a later tick —
    // before the O(n) scan for a foot below, which every unlisted fold joint would pay.)
    landedNow = false; // (a later tick: the hand is a live contact now — see above)
    if (!firstFind) {
        for (std::size_t p = 0; p < rig.pins().size(); ++p) {
            const int node = rig.pins()[p].node;
            landedNow = landedNow || (rig.pinIsLive(p) && node != static_cast<int>(e) && boneUnder(node, static_cast<int>(e)));
        }
        if (!landedNow) {
            return false;
        }
    }
    bool leg = false; // ... with no foot below it (that is a knee)
    for (std::size_t i = 0; i < n && !leg; ++i) {
        leg = rig.isFootClass(static_cast<int>(i)) && boneUnder(static_cast<int>(i), static_cast<int>(e));
    }
    if (leg || socket < 0 || socket == root || m_bones[static_cast<std::size_t>(socket)].parent < 0) {
        return false;
    }
    // Not the limb the user has hold of (the solve's effector, or the bone that was grabbed).
    if (boneUnder(rig.dragEffector(), socket) || (m_selectedBone >= 0 && boneUnder(m_selectedBone, socket))) {
        return false;
    }
    // (... nor a limb THE GROUP has hold of: a second hand pulled up with the first is no
    // hanging arm, and turned back toward hanging every tick it would fight its own row.)
    bool grouped = false;
    for (const int sec : rig.secondaryEffectors()) {
        grouped = grouped || boneUnder(sec, socket);
    }
    if (grouped) {
        return false;
    }
    return true;
}

/// findHangArms' reading "was its hand on the floor at the press" for the arm of elbow @p e — by
/// the pins (and @p landedNow, a hand that landed later) and off the pose itself; the wrist
/// below the elbow into @p handAtPress (-1: none found).
bool Armature::hangHandOnFloorAtPress(std::size_t e, bool landedNow, int& handAtPress) const {
    const IkRig&      rig = *m_ikRig;
    const std::size_t n = m_bones.size();
    // (... and an arm whose hand is ON THE FLOOR at the press — a contact, the solve's until
    // it lifts — hangs once it does, whatever its elbow reads: on all fours the oldest
    // generation's hands stand on their fingertips close together under the chest, the
    // elbows bent 45 degrees, and read as POSED its arms rode the trunk up off all fours
    // and ended 46 degrees from plumb. The bend test is for a standing start, where an arm
    // bent past kArmHangElbowDeg is a hand on a hip.)
    bool landedAtPress = landedNow;
    for (const IkEffector& pin : rig.pins()) {
        landedAtPress = landedAtPress || (boneUnder(pin.node, static_cast<int>(e)) && pin.node != static_cast<int>(e));
    }
    // (... READ OFF THE POSE as well as the pins, 2026-10-29: a hand the previous drag left a
    // hair above the rig's seed band is no pin at the press and a live contact two ticks in,
    // and when a prone descent released it as a trailing hand NOTHING had the arm — not a
    // hang arm, it rode where the release left it, straight and horizontal, the wrist flexed
    // and the fingertips on the floor: a strut under the shoulder, the heavy male's hips 10cm
    // above his belly. A hand on the floor at the press is a hand on the floor.)
    ensureHandMaps();
    handAtPress = -1;
    for (std::size_t i = e + 1; i < n && handAtPress < 0 && m_jsWristOf.size() == n; ++i) {
        if (m_jsWristOf[i] == static_cast<int>(i) && boneUnder(static_cast<int>(i), static_cast<int>(e))) {
            handAtPress = static_cast<int>(i);
        }
    }
    landedAtPress = landedAtPress || (handAtPress >= 0 && rig.restsOnFloor(handAtPress, m_jsStartPos));
    return landedAtPress;
}

/// findHangArms' last step for an arm it lists: THE STRIDE SWING's base — whether a stance can
/// be read (HangArm::hasSwing), the swing the arm carries (m_hangSwingDeg: remembered, else the
/// stance's own) and, for an arm that hung at the press (@p hung), `wants` tilted back by it.
void Armature::hangSwingBase(HangArm& arm, bool hung) {
    const int socket = arm.socket;
    const int root = m_ikRig->rootNode();
    // THE STRIDE SWING's BASE for this arm — the un-swung hang the swing is applied to:
    // the found direction LESS the swing the arm carries — remembered from the last drag
    // that hung it (m_hangSwingDeg), else the swing the stance it stands in would
    // give (a loaded stride pose with plumb arms keeps them plumb until the stance
    // changes; a standing figure's base is the found hang itself).
    const glm::vec3 lateralStart = ikHeadingLateral();
    const glm::vec3 foreStart = glm::normalize(glm::cross(lateralStart, glm::vec3(0.0f, 1.0f, 0.0f)));
    const glm::vec3 side = m_jsStartPos[static_cast<std::size_t>(socket)] - m_jsStartPos[static_cast<std::size_t>(root)];
    const float     armSide = glm::dot(side, lateralStart) < 0.0f ? -1.0f : 1.0f;
    float           splitPress = 0.0f;
    arm.hasSwing = hangStanceSplit(armSide, foreStart, splitPress);
    const std::size_t si = static_cast<std::size_t>(socket);
    if (!m_hangBaseValid[si]) {
        // (No memory: the found pose is taken to carry its stance's swing.)
        m_hangSwingDeg[si] = arm.hasSwing ? hangSwingDegOf(splitPress) : 0.0f;
        m_hangBaseValid[si] = 1;
    }
    if (hung && std::abs(m_hangSwingDeg[si]) > 1.0e-3f) {
        // (The found direction tilted BACK by the swing it carries: minus a forward
        // swing is a turn about plus the lateral.)
        arm.wants = glm::normalize(glm::mat3(glm::rotate(glm::mat4(1.0f), glm::radians(m_hangSwingDeg[si]), lateralStart)) * arm.wants);
    }
}

/// The search for the arms that HANG (see the file note), with what they want and carry: once per
/// drag, at the first tick — and then every tick for an arm whose hand LANDS mid-drag.
void Armature::findHangArms() {
    const IkRig&      rig = *m_ikRig;
    const std::size_t n = m_bones.size();
    const int         root = rig.rootNode();
    // (THE HANG'S MEMORY ACROSS DRAGS is sized here, by the function that indexes it unguarded
    // below — m_hangSwingDeg / m_hangBaseValid, m_hangElbowDeg / m_hangElbowValid — so neither
    // caller, hangIdleArms nor the landing bounce, has to remember to.)
    if (m_hangSwingDeg.size() != n) {
        m_hangSwingDeg.assign(n, 0.0f);
        m_hangBaseValid.assign(n, 0);
    }
    if (m_hangElbowValid.size() != n) {
        m_hangElbowDeg.assign(n, 0.0f);
        m_hangElbowValid.assign(n, 0);
    }
    // (ONCE per drag — and then EVERY TICK for an arm whose hand lands, 2026-10-29: a riding arm whose
    // hand becomes a LIVE contact is the hang's once that contact lifts, exactly as an arm whose hand
    // was on the floor at the press is. Not listed, the heavy male's arms rode where a prone descent's
    // release left them — straight and horizontal, the wrist flexed, the fingertips on the floor: a
    // strut under the shoulder, the hips 10cm above his belly; his hands stood a hair above the rig's
    // seed band at the press and were pinned two ticks in.)
    const bool firstFind = !m_jsHangArmsFound;
    if (firstFind) {
        m_jsHangArmsFound = true;
        m_jsHangArms.clear();
    }
    {
        for (std::size_t e = 0; e < n; ++e) {
            const Bone& bone = m_bones[e];
            const int   foldAxis = foldAxisOf(static_cast<int>(e));
            if (foldAxis < 0 || static_cast<int>(e) == root) {
                continue; // an ELBOW: a fold joint ...
            }
            // An arm the hang may take (hangArmCandidate): not one already listed, not a knee, not the
            // limb the user or the group has hold of — and, on a later tick, one whose hand has landed.
            int  socket = -1;
            bool landedNow = false;
            if (!hangArmCandidate(e, firstFind, socket, landedNow)) {
                continue;
            }
            const glm::vec3 offset = m_jsStartPos[e] - m_jsStartPos[static_cast<std::size_t>(socket)];
            const float     length = glm::length(offset);
            if (kArmHangTrace) {
                std::fprintf(stderr, "[hang] candidate %s (socket %s): down share %.2f, elbow %.1f deg",
                             m_boneNames[e].c_str(), m_boneNames[static_cast<std::size_t>(socket)].c_str(),
                             length > 1.0e-4f ? -offset.y / length : 0.0f, pressEuler(e)[foldAxis]);
                const glm::vec3 live = glm::vec3(m_poseGlobal[e][3]) - glm::vec3(m_poseGlobal[static_cast<std::size_t>(socket)][3]);
                std::fprintf(stderr, " | start offset (%.3f %.3f %.3f) live offset (%.3f %.3f %.3f)", offset.x, offset.y, offset.z,
                             live.x, live.y, live.z);
                std::fputc(10, stderr);
            }
            if (length < kArmHangMinLength * rig.sizeScale()) {
                continue; // a FINGER's middle joint is a fold joint too (found hanging, and turned, until the trace showed them)
            }
            // (A figure SEATED ON THE FLOOR whose trunk is dragged: EVERY idle arm is the hang's,
            // bent or not — it is carried clear of the floor as she is rolled onto her back, where
            // riding it would go through it, or, held as a contact, prop her up: IkRig::
            // seedPoseContacts.)
            const bool seatedTrunkDrag =
                m_jsFloorSeatStart && rig.dragEffector() != root && rig.effectorIsTrunk() &&
                m_ikBindPos[static_cast<std::size_t>(rig.dragEffector())].y > m_ikBindPos[static_cast<std::size_t>(root)].y + 0.05f * rig.sizeScale();
            int        handAtPress = -1; // (the wrist below this elbow)
            const bool landedAtPress = hangHandOnFloorAtPress(e, landedNow, handAtPress);
            static const bool kBentLandedRides = std::getenv("IK_ARM_HANG_BENT_LANDED_RIDES") != nullptr; // A/B probe
            // (... whatever its DIRECTION reads, too, 2026-10-27: a prone figure's arms stand on
            // their hands BEHIND the shoulders, the upper arms pointing back along the body — outside
            // the cone, so read as posed — and when the hips went up and the hands let go the arms
            // rode where the release left them, the hands hovering a palm off the floor ahead of
            // her. A hand on the floor is a support, not a pose; once it lifts the arm hangs.)
            bool nearBind = false;
            {
                const glm::vec3 bindOffset = m_ikBindPos[e] - m_ikBindPos[static_cast<std::size_t>(socket)];
                const float     bindLength = glm::length(bindOffset);
                if (bindLength > 1.0e-4f && length > 1.0e-4f) {
                    const float bindElev = glm::degrees(std::acos(std::max(-1.0f, std::min(1.0f, -bindOffset.y / bindLength))));
                    const float liveElev = glm::degrees(std::acos(std::max(-1.0f, std::min(1.0f, -offset.y / length))));
                    nearBind = bindElev <= kArmHangBindMaxDeg && std::abs(liveElev - bindElev) <= kArmHangBindSlackDeg;
                }
            }
            const bool hungByPose = !((offset.y / length > -kArmHangCone && !nearBind) || std::abs(pressEuler(e)[foldAxis]) > kArmHangElbowDeg);
            const bool hung = hungByPose || (!kBentLandedRides && landedAtPress);
            if (kArmHangTrace) {
                std::fprintf(stderr, "[hang] candidate %s: hungByPose=%d landedAtPress=%d (hand %s, rests on the floor at the press: %d, landed now: %d) -> %s",
                             m_boneNames[e].c_str(), hungByPose ? 1 : 0, landedAtPress ? 1 : 0,
                             handAtPress >= 0 ? m_boneNames[static_cast<std::size_t>(handAtPress)].c_str() : "-",
                             handAtPress >= 0 && rig.restsOnFloor(handAtPress, m_jsStartPos) ? 1 : 0, landedNow ? 1 : 0,
                             seatedTrunkDrag || hung ? "hangs" : "rides");
                std::fputc(10, stderr);
            }
            if (!seatedTrunkDrag && !hung) {
                m_hangBaseValid[static_cast<std::size_t>(socket)] = 0; // (posed: its swing base is forgotten)
                if (static_cast<std::size_t>(socket) < m_hangElbowValid.size()) {
                    m_hangElbowValid[static_cast<std::size_t>(socket)] = 0; // (... and its elbow's)
                }
                continue; // not hanging: a raised arm, a hand on a hip — posed, and it rides
            }
            HangArm arm{socket, static_cast<int>(e), offset / length, offset / length};
            arm.foldAxis = foldAxis;
            arm.handLandedAtPress = landedAtPress;
            arm.depthAtPress = rig.bodyVolumes().empty() ? 0.0f : fkVolumeDepth(socket, false);
            arm.foldSign = -bone.rotMin[foldAxis] > bone.rotMax[foldAxis] ? -1.0f : 1.0f;
            {
                // IDLE ELBOWS SOFTEN: the elbow is OURS when the press finds it at the bind (every
                // figure imports with straight arms), or where the hang itself left it at the last
                // drag (m_hangElbowDeg: the idle bend, the stride's, the landing's). An elbow the
                // user turned, or the solve left bent, is a posed elbow and keeps its bend.
                const std::size_t si = static_cast<std::size_t>(socket);
                const float       atPress = e < m_ikStartEuler.size() ? pressEuler(e)[foldAxis] : 1.0e9f; // (the PRESS's, not a re-based reference: this runs on later ticks too)
                arm.elbowOurs = std::abs(atPress) < kArmIdleElbowUnposedDeg ||
                                (si < m_hangElbowValid.size() && m_hangElbowValid[si] != 0 &&
                                 std::abs(atPress - m_hangElbowDeg[si]) < kArmIdleElbowUnposedDeg);
            }
            arm.hand = handAtPress; // (the wrist below this elbow, found above)
            if (!hungByPose) {
                // (Found lying beside a figure on her back, say, or standing on its hand: what it
                // wants is to hang by her side — down, a little out — as soon as the floor lets it.
                // Kept as found, a figure sat up from her back held both arms straight out in front
                // of her.)
                glm::vec3 out = m_jsStartPos[static_cast<std::size_t>(socket)] - m_jsStartPos[static_cast<std::size_t>(root)];
                const glm::vec3 lateral = ikHeadingLateral();
                out = lateral * (glm::dot(out, lateral) < 0.0f ? -1.0f : 1.0f);
                arm.wants = glm::normalize(glm::vec3(0.0f, -1.0f, 0.0f) + 0.25f * out);
            }
            hangSwingBase(arm, hung);
            m_jsHangArms.push_back(arm);
        }
    }
}

/// THE STRIDE SWING this tick, per hanging arm (degrees, + forward): see the body.
std::vector<float> Armature::hangArmSwings() const {
    const IkRig&      rig = *m_ikRig;
    const int         root = rig.rootNode();
    // THE STRIDE SWING this tick, per arm: the swing the stance gives it now (degrees, + forward),
    // absolute on the arm's remembered base. The SPLIT is read along the HIPS' heading now — the
    // stance is the legs': read along the CHEST's, a chest that turned as one hand reached the
    // floor made two symmetric feet a split of centimetres, and the other arm swung by a fraction
    // of a degree through a reach that has no stance in it (the all-fours gallery moved 0.8% of
    // its pixels on a route whose feet never moved). IK_ARM_HANG_NO_SWING is the A/B;
    // IK_ARM_HANG_TRACE prints each arm's split and swing per tick.
    static const bool kNoSwing = std::getenv("IK_ARM_HANG_NO_SWING") != nullptr; // A/B probe
    std::vector<float> swings(m_jsHangArms.size(), 0.0f);
    {
        const glm::vec3 lateralStart = ikHeadingLateral();
        const glm::mat3 rootTurned = glm::mat3(m_poseGlobal[static_cast<std::size_t>(root)]) *
                                     glm::transpose(m_jsStartRot[static_cast<std::size_t>(root)]);
        glm::vec3 hipsLateral = rootTurned * lateralStart;
        hipsLateral.y = 0.0f;
        const bool      hipsLevel = glm::length(hipsLateral) > 0.2f;
        const glm::vec3 hipsFore = hipsLevel ? glm::normalize(glm::cross(glm::normalize(hipsLateral), glm::vec3(0.0f, 1.0f, 0.0f))) : glm::vec3(0.0f);
        for (std::size_t ai = 0; ai < m_jsHangArms.size() && !kNoSwing && hipsLevel; ++ai) {
            const HangArm&    arm = m_jsHangArms[ai];
            const std::size_t s = static_cast<std::size_t>(arm.socket);
            if (!arm.hasSwing || hangArmHeld(arm)) {
                continue;
            }
            const glm::vec3 side = m_jsStartPos[s] - m_jsStartPos[static_cast<std::size_t>(root)];
            float           splitNow = 0.0f;
            if (hangStanceSplit(glm::dot(side, lateralStart) < 0.0f ? -1.0f : 1.0f, hipsFore, splitNow)) {
                swings[ai] = hangSwingDegOf(splitNow);
            }
            if (kArmHangTrace) {
                std::fprintf(stderr, "[hang-swing] %s: split %.4f m -> swing %.3f deg (carried %.3f)\n", m_boneNames[s].c_str(), splitNow,
                             swings[ai], s < m_hangSwingDeg.size() ? m_hangSwingDeg[s] : 0.0f);
            }
        }
    }
    return swings;
}

/// findHangTurns' step "never asked further in": @p wanted with the arm's OUTWARD share (along
/// @p out, its side's levelled lateral) kept as the arm stands, for an arm resting against the body.
glm::vec3 Armature::hangKeepOutward(const HangArm& arm, const glm::vec3& out, glm::vec3 wanted) const {
    const IkRig&      rig = *m_ikRig;
    const std::size_t s = static_cast<std::size_t>(arm.socket);
    // An arm RESTING AGAINST THE BODY is never asked further IN. The plumb's "a little out" is
    // less out than an arm stands on all fours (the collars shrugged forward, the mid-upper-arm
    // point 2mm inside the chest's volume), and a turn is ONE rotation: asked in toward the
    // chest as it was asked down, the stop below blocked the whole of it, and a figure got up
    // off all fours by the chest with both arms held straight out in front of her, tick after
    // tick (IK_FK_DEPTH_TRACE: the twist joint 2.2mm inside the chest, 2.4 after any step). Its
    // outward share is kept as it stands; the rest of the direction is the hang's.
    static const bool kAsksIn = std::getenv("IK_ARM_HANG_ASKS_IN") != nullptr; // A/B probe
    if (!kAsksIn && glm::length(out) > 0.5f && !rig.bodyVolumes().empty() && fkVolumeDepth(arm.socket, false) > 0.5e-3f) {
        const glm::vec3 nowDir = glm::normalize(glm::vec3(m_poseGlobal[static_cast<std::size_t>(arm.elbow)][3]) - glm::vec3(m_poseGlobal[s][3]));
        const float     outNow = glm::dot(nowDir, out);
        const float     outWanted = glm::dot(wanted, out);
        if (outNow > outWanted && outNow < 0.999f) {
            const glm::vec3 rest = wanted - out * outWanted;
            const float     restLen = glm::length(rest);
            const float     restWanted = std::sqrt(std::max(0.0f, 1.0f - outNow * outNow));
            wanted = glm::normalize(out * outNow + (restLen > 1.0e-5f ? rest * (restWanted / restLen) : glm::vec3(0.0f, -restWanted, 0.0f)));
        }
    }
    return wanted;
}

/// findHangTurns' step "kept off the floor" (while the seat rolls, or the hips are taken down:
/// the caller says when): @p wanted turned from the hang toward a direction along the trunk,
/// outside the body, by the LEAST angle whose turn — probed through the shoulder's own channels
/// — clears the floor by kArmHangFloorMargin and the body volumes. Probes the pose and puts it back.
glm::vec3 Armature::hangAvoidFloor(const HangArm& arm, const glm::mat3& parentNow, const glm::vec3& out, glm::vec3 wanted) {
    const IkRig&      rig = *m_ikRig;
    const std::size_t s = static_cast<std::size_t>(arm.socket);
    const std::size_t par = static_cast<std::size_t>(m_bones[s].parent);
    const glm::vec3 ridesWorld = glm::normalize(parentNow * glm::transpose(m_jsStartRot[par]) * arm.direction);
    const float     margin = kArmHangFloorMargin * rig.sizeScale();
    // (... AND THE VOLUMES, 2026-10-29: a direction that clears the floor but lies inside the
    // hip's capsule is one the stop blocks outright — the lying body's arm, left where the
    // sinking trunk took it, propped the hips on its fingertips' floor rows.)
    const float volumeBefore = rig.bodyVolumes().empty() ? 0.0f : fkVolumeDepth(arm.socket, false);
    const float volumeAllow = std::max(volumeBefore, kArmHangSettle * rig.sizeScale());
    bool        probed = false; // (a probe has left the skeleton posed with ITS shoulder: see clears)
    const auto  clears = [&](const glm::vec3& direction) {
        // (THE TURN ITSELF — through the shoulder's channels, hangTurnFor — measured as the stop
        // measures it (hangTurnFloorDepth), 2026-10-29. Carried RIGIDLY from where it points, as
        // this read it until then, the arm differs from the real turn by a twist about its own
        // axis: a thumb the rigid reading cleared by the margin stood 5mm into the floor by the
        // turn, the stop refused every step toward the direction the avoid had chosen, and the
        // arm never left the floor — the heavy male's released arms rested on their thumbs,
        // which propped his chest. ITERATED to the direction in steps of ten degrees: hangTurnFor
        // is ONE Gauss-Newton step, right for the hang's four degrees a tick and a linear guess
        // for a right angle — taken whole, the guess stood the third generation's hanging arms
        // through the floor as she lay down, 294mm at a fingertip.)
        // (ONE whole-skeleton pass a probe, 2026-12-01: hangTurnFor reads the shoulder's Euler,
        // its limits and its PARENT's posed frame — nothing of the arm's own forward
        // kinematics — so the steps of the iteration only write the Euler, the skeleton is
        // posed once for the two depths below, and the shoulder is put back as an Euler:
        // the block poses it back once, after its last probe (`probed`). Posed after every
        // step and again after every probe, as it was, the avoid cost of the order of 600
        // passes over the skeleton a tick with both arms in it — the same numbers.)
        const glm::vec3 before = m_boneEuler[s];
        HangTurn        step;
        bool            turned = false;
        for (int k = 0; k < 24 && hangTurnFor(arm, direction, step, 10.0f); ++k) {
            m_boneEuler[s] = step.before + step.delta;
            clampBoneEuler(arm.socket);
            turned = true;
        }
        if (turned || probed) {
            applyBoneEuler(arm.socket);
        }
        const HangTurn probeTurn{&arm, s, m_boneEuler[s], glm::vec3(0.0f), direction};
        const float    depth = hangTurnFloorDepth(probeTurn);
        const float    volume = rig.bodyVolumes().empty() ? 0.0f : fkVolumeDepth(arm.socket, false);
        m_boneEuler[s] = before;
        clampBoneEuler(arm.socket);
        probed = turned; // (the skeleton is posed with the probe's shoulder until the next probe, or the block's end, poses it back)
        return depth < -margin && volume <= volumeAllow;
    };
    // (The end is ALWAYS of the trunk-axis family, 2026-10-29 — the ride direction taken when
    // it cleared flipped the end by 27 degrees the tick it did, as a lying trunk settled: the
    // ride direction of a supine trunk IS along the trunk toward the feet, and of a seated
    // one straight down — the family holds them both, continuously.)
    glm::vec3 end = ridesWorld;
    {
        // ALONG THE TRUNK, OUTSIDE THE BODY (2026-10-29): the trunk's down axis as posed — the
        // chest top's -up: down for a seated trunk, backward-horizontal for a prone one — read
        // as the heading's backward horizontal until this day, which swung a seated figure's
        // arms up behind her; turned OUT by the least share that clears the floor and the
        // volumes (0.12 out was inside a lying body's hip capsule, and the stop blocked it).
        const int       chestTop = rig.neckBase() >= 0 ? m_bones[static_cast<std::size_t>(rig.neckBase())].parent : -1;
        const glm::mat3 trunkRot = chestTop >= 0 ? glm::mat3(m_poseGlobal[static_cast<std::size_t>(chestTop)]) : parentNow;
        glm::vec3       alongBody = trunkRot * glm::vec3(0.0f, -1.0f, 0.0f);
        if (glm::length(alongBody) < 1.0e-3f) {
            alongBody = glm::vec3(end.x, 0.0f, end.z);
        }
        alongBody = glm::normalize(alongBody);
        // (The share is BISECTED to the boundary, as the arc is: chosen in steps of 0.12 it
        // flipped from 0.36 to 0.12 as a lying body settled, and the arm swung in 27 degrees
        // at the hang's pace through the lay-down's hold — 46mm a tick on two rigs.)
        const auto lieAt = [&](float share) { return alongBody + share * out; };
        // (AS FAR OUT AS THE ARM HANGS, at least — the hang direction's own outward share, a
        // function of the stance and so history-free (an in-step clamp from the share the arm
        // HAD was tried for an hour and gained the sit-up 14mm of left/right asymmetry, each
        // arm keeping its own history). From 0.12 the arc swept an A-pose arm (0.64 out) INWARD
        // across the hip's capsule as well as forward, the first clearing angle stood a third
        // of the way along it the tick the avoid came on, and the hang turned at its full pace:
        // 57-68mm a tick at a fingertip through every recline and lay-down, 19-32 before.)
        const float hangOut = glm::clamp(glm::dot(wanted, out) / std::max(glm::dot(wanted, alongBody), 0.3f), 0.12f, 0.60f);
        float       lo = hangOut; // taken when it clears
        float       hi = -1.0f;                                          // the first scanned share that clears (-1: none)
        if (glm::length(lieAt(lo)) > 1.0e-3f && !clears(glm::normalize(lieAt(lo)))) {
            for (float share = lo + 0.12f; share <= 0.60f + 1.0e-4f; share += 0.12f) {
                if (glm::length(lieAt(share)) > 1.0e-3f && clears(glm::normalize(lieAt(share)))) {
                    hi = share;
                    break;
                }
                lo = share;
            }
            if (hi > 0.0f) {
                for (int i = 0; i < 8; ++i) {
                    const float mid = 0.5f * (lo + hi);
                    if (glm::length(lieAt(mid)) > 1.0e-3f && clears(glm::normalize(lieAt(mid)))) {
                        hi = mid;
                    } else {
                        lo = mid;
                    }
                }
                lo = hi;
            }
        }
        if (glm::length(lieAt(lo)) > 1.0e-3f) {
            end = glm::normalize(lieAt(lo));
        }
    }
    const float between = std::acos(glm::clamp(glm::dot(wanted, end), -1.0f, 1.0f));
    glm::vec3   about = glm::cross(wanted, end);
    static const bool kAvoidTrace = std::getenv("IK_ARM_HANG_AVOID_TRACE") != nullptr; // the avoid's search, per arm and tick
    const bool        hangClears = clears(wanted);
    if (kAvoidTrace) {
        std::fprintf(stderr, "[hang-avoid] %s: hang (%.2f %.2f %.2f) clears %d | end (%.2f %.2f %.2f) between %.1f deg",
                     m_boneNames[s].c_str(), wanted.x, wanted.y, wanted.z, hangClears ? 1 : 0, end.x, end.y, end.z, glm::degrees(between));
        std::fputc(10, stderr);
    }
    if (between > 1.0e-3f && glm::length(about) > 1.0e-5f && !hangClears) {
        about = glm::normalize(about);
        const auto along = [&](float angle) {
            return glm::vec3(glm::mat3(glm::rotate(glm::mat4(1.0f), angle, about)) * wanted);
        };
        // The least turn that clears: a scan of sixteen steps along the arc brackets it, and
        // THE BOUNDARY IS BISECTED (2026-10-28; IK_ARM_HANG_FLOOR_NO_BISECT): taken at the
        // first clearing step alone, the direction was quantized in steps of between/16 —
        // 4.7 degrees of a 75-degree arc — and as the chest rolled down the clearing step's
        // index changed once, the wanted direction jumped by a whole step and the hang took
        // its full 4 degrees in one tick: 46mm at a fingertip on a long-armed character, one
        // tick into a still hold (every lay-down on every rig had the jump, hidden in the
        // move's gate). Eight halvings make it 0.02 degrees: a continuous function of the
        // pose, which the arm follows in small steps.
        static const bool kNoFloorBisect = std::getenv("IK_ARM_HANG_FLOOR_NO_BISECT") != nullptr; // A/B probe
        float lo = 0.0f; // does not clear (the hang itself)
        float hi = -1.0f; // the first scanned angle that clears (-1: none, the ride direction is taken)
        for (int k = 1; k <= 16; ++k) {
            const float angle = between * static_cast<float>(k) / 16.0f;
            if (clears(along(angle))) {
                hi = angle;
                break;
            }
            lo = angle;
        }
        if (kAvoidTrace) {
            std::fprintf(stderr, "[hang-avoid]   first clearing angle %.1f deg (lo %.1f)", hi < 0.0f ? -1.0f : glm::degrees(hi), glm::degrees(lo));
            std::fputc(10, stderr);
        }
        if (hi < 0.0f) {
            wanted = end; // (nothing on the arc clears: the end of it, as near the floor as it is)
        } else {
            if (!kNoFloorBisect) {
                for (int i = 0; i < 8; ++i) {
                    const float mid = 0.5f * (lo + hi);
                    if (clears(along(mid))) {
                        hi = mid;
                    } else {
                        lo = mid;
                    }
                }
            }
            wanted = along(hi);
        }
    }
    if (probed) {
        applyBoneEuler(arm.socket); // (the shoulder as the solve left it again: the Euler was put back by the last probe)
    }
    return wanted;
}

/// Every hanging arm's turn, FOUND on the pose as the solve left it (and only then stopped and
/// applied: stopHangTurns, applyHangTurns): where each arm wants to point this tick — carried round
/// with the trunk's heading, plumb under a tilted trunk, never asked further into the body, kept off
/// the floor while the seat rolls or the hips go down, tilted by the stride swing — and the turn.
void Armature::findHangTurns(const std::vector<float>& swings, std::vector<HangTurn>& turns) {
    const IkRig&      rig = *m_ikRig;
    const int         root = rig.rootNode();
    for (const HangArm& arm : m_jsHangArms) {
        const std::size_t s = static_cast<std::size_t>(arm.socket);
        const std::size_t par = static_cast<std::size_t>(m_bones[s].parent);
        if (hangArmHeld(arm)) {
            continue; // a pin or a floor contact in the arm: the solve has it now
        }
        // The heading the trunk has turned by since the press: the parent's lateral axis, levelled.
        const glm::mat3 parentNow(m_poseGlobal[par]);
        const glm::mat3 turned = parentNow * glm::transpose(m_jsStartRot[par]);
        glm::vec3       lateral = turned * glm::vec3(1.0f, 0.0f, 0.0f);
        lateral.y = 0.0f;
        glm::vec3 wanted = arm.wants;
        if (glm::length(lateral) > 0.2f) {
            lateral = glm::normalize(lateral);
            const float yaw = std::atan2(-lateral.z, lateral.x);
            wanted = glm::mat3(glm::rotate(glm::mat4(1.0f), yaw, glm::vec3(0.0f, 1.0f, 0.0f))) * arm.wants;
        }
        // ... and under a trunk that has TILTED it hangs PLUMB: straight down, a little out. The
        // elevation it was found at is the rest pose's - an A-pose arm stands 46 degrees out from
        // the vertical - and kept through a deep fold it took a figure onto all fours with her
        // hands a metre apart, fingers pointing sideways. By the tilt the trunk has GAINED since
        // the press (none of it under 25 degrees, all from 70: a bow keeps the arms as they were,
        // nothing pops at the press, and a drag brought home brings them home).
        static const bool kNoPlumb = std::getenv("IK_ARM_HANG_NO_PLUMB") != nullptr; // A/B probe
        const glm::vec3 lateralStart = ikHeadingLateral();
        const glm::vec3 side = m_jsStartPos[s] - m_jsStartPos[static_cast<std::size_t>(root)];
        const glm::vec3 out = glm::length(lateral) > 0.2f ? lateral * (glm::dot(side, lateralStart) < 0.0f ? -1.0f : 1.0f) : glm::vec3(0.0f);
        if (!kNoPlumb && glm::length(lateral) > 0.2f) {
            const glm::vec3 upNow = turned * glm::vec3(0.0f, 1.0f, 0.0f);
            const float     tilted = glm::degrees(std::acos(glm::clamp(upNow.y, -1.0f, 1.0f)));
            // (THE DANGLE, 2026-11-02: a body hanging from the held hand has its free arm plumb too —
            // kept at the A-pose's 46 degrees it stood out from the hanging body like a signpost.)
            const float     plumbShare = std::max(glm::smoothstep(25.0f, 70.0f, tilted), m_jsDangle);
            if (plumbShare > 0.0f) {
                const glm::vec3 plumb = glm::normalize(glm::vec3(0.0f, -1.0f, 0.0f) + 0.12f * out);
                wanted = glm::normalize(glm::mix(wanted, plumb, plumbShare));
            }
        }
        // (... never asked further IN where it rests against the body: hangKeepOutward.)
        wanted = hangKeepOutward(arm, out, wanted);
        // While THE SEAT ROLLS (ikPosturePolicy: a figure sitting on the floor, let down onto her back or
        // brought back up) the arm keeps OFF THE FLOOR: its direction is turned from the hang
        // toward the one it would RIDE the chest at — which, as she goes down, is along the floor
        // toward her feet — by just as much as clears it. Left to hang, the hands came down on the
        // floor halfway, were planted there as contacts, and the arms — the solve's now, a planted
        // hand under a shoulder on its way to the floor — were folded one way and the other tick
        // after tick (solves that ran out of iterations, 12-16cm at the fingertips). She is laid
        // down with her arms beside her. (A hand the user PUT on the floor is a contact from the
        // press, and props her as it did.)
        static const bool kNoHangFloor = std::getenv("IK_NO_ARM_HANG_FLOOR") != nullptr; // A/B probe
        // ... AND WHILE THE HIPS ARE TAKEN DOWN (2026-10-27; IK_ARM_HANG_FLOOR_SEAT_ONLY): a figure
        // sat down onto the floor by the hips hangs her hands beside her hips, and whether their
        // fingertips come within the contact band of the floor was a knife edge — with the
        // rotation order composed the format's way the third generation's hands touched down a
        // centimetre lower in its floor sit, were planted as live contacts, and with the hips
        // still going down the trunk folded forward between them, 38 degrees; the sit-up that
        // followed read a trunk 51 degrees from upright and SAT her up (74cm short) where it had
        // stood her. A person sitting down keeps her hands off the floor, or rests them on her
        // thighs — the hang turns them clear, as it does while the seat rolls.
        static const bool kFloorSeatOnly = std::getenv("IK_ARM_HANG_FLOOR_SEAT_ONLY") != nullptr; // A/B probe: the seat roll alone
        static const bool kFloorAnyDrag = std::getenv("IK_ARM_HANG_FLOOR_ANY_DRAG") != nullptr;  // A/B probe: under every drag (tried 2026-10-29)
        const bool hipsDown = !kFloorSeatOnly && rig.dragEffector() == rig.rootNode() && m_jsTargetDown > 0.0f;
        // (Under the seat roll and a pelvis drag going down — NOT every drag: made unconditional for
        // an hour on 2026-10-29, it kept the hands of a figure going onto all fours by the CHEST
        // three centimetres off the floor they were coming down to land on. An arm hanging from a
        // prone trunk under a hand drag rests on the floor instead, which the stop's floor rule —
        // never deeper than found — keeps from ratcheting the body up.)
        if ((kFloorAnyDrag || m_jsSeatRolls || hipsDown) && !kNoHangFloor) {
            wanted = hangAvoidFloor(arm, parentNow, out, wanted);
        }
        // THE STRIDE SWING, last: the wanted direction tilted fore or aft by the arm's swing (found
        // above) about the trunk's lateral axis — down turned toward fore is a turn about minus the
        // lateral. The un-swung target is kept on the turn: what the arm actually ends up carrying,
        // measured against it below, is what the next press undoes (m_hangSwingDeg).
        const glm::vec3   unswung = wanted;
        const std::size_t ai = static_cast<std::size_t>(&arm - m_jsHangArms.data());
        if (ai < swings.size() && std::abs(swings[ai]) > 1.0e-3f && glm::length(lateral) > 0.2f) {
            wanted = glm::normalize(glm::mat3(glm::rotate(glm::mat4(1.0f), -glm::radians(swings[ai]), lateral)) * wanted);
        }
        HangTurn turn;
        if (hangTurnFor(arm, wanted, turn)) {
            turn.out = out;
            turn.unswung = unswung;
            turn.fore = glm::length(lateral) > 0.2f ? glm::normalize(glm::cross(lateral, glm::vec3(0.0f, 1.0f, 0.0f))) : glm::vec3(0.0f);
            turn.swingAsked = ai < swings.size() ? swings[ai] : 0.0f;
            turns.push_back(turn);
        }
    }
}

void Armature::stopHangTurns(std::vector<HangTurn>& turns) {
    // THE STOP: the FK collision stop (as Armature::nudgeBone's, the Transform dials'), at the body volumes and the
    // FLOOR: a turn in full, else bisected back to the largest fraction that goes no deeper than it
    // was. ORDER-INDEPENDENT: each arm's fraction is measured against a body that is otherwise as
    // the solve left it (the arm is put back before the next one is measured), then all are applied,
    // and if two arms that each cleared the other where it STOOD have turned INTO each other, they
    // give way together. Turned and stopped one after the other, the second arm was measured against
    // the first where the loop had just left it, and two arms that touch (an all-fours pose whose
    // hands meet under the chest) came down lopsided: one hand 4cm ahead of the other and planted
    // a tick sooner, on six of the eight reference rigs (found by the harness's symmetry measure).
    static const bool kHangInTurn = std::getenv("IK_ARM_HANG_IN_TURN") != nullptr; // A/B probe: the old, ordered stop
    static const bool kNoHangOut = std::getenv("IK_ARM_HANG_NO_OUT") != nullptr; // A/B probe
    for (HangTurn& t : turns) {
        t.depthBefore = hangTurnDepths(t, t.floorDepthBefore);
        hangStopFraction(t);
        // AN ARM AGAINST THE BODY HANGS WHERE THE BODY LETS IT. The settle allowance above is spent
        // in 20 degrees of swing down a chest that widens 2mm a degree, and the arm stopped there,
        // 25 degrees forward of plumb. Blocked by a volume it is inside, the arm asks for the same
        // hang turned OUTWARD — the least angle, up to kArmHangOutMost, whose turn goes (nearly)
        // through: it slides down the chest's surface. (Coarse steps of 3 degrees, taken at half
        // a turn, ratcheted the arm out to 35 degrees by the time it hung.)
        if (!kNoHangOut && t.fraction < kArmHangOutThrough && t.depthBefore > 0.5e-3f && glm::length(t.out) > 0.5f) {
            // (A BISECTION on the angle, not steps of it: mirror arms must get mirror answers, and in
            // steps of 0.6 degrees one arm took a step the other did not — an un-bow ended 12mm
            // lopsided at the hands on one rig.)
            const auto outwardTurn = [&](float angle, HangTurn& retry) {
                if (!hangTurnFor(*t.arm, glm::normalize(t.wanted + std::tan(angle) * t.out), retry)) {
                    return false;
                }
                retry.out = t.out;
                retry.unswung = t.unswung;
                retry.fore = t.fore;
                retry.swingAsked = t.swingAsked;
                retry.depthBefore = t.depthBefore;
                retry.floorDepthBefore = t.floorDepthBefore;
                hangStopFraction(retry);
                return true;
            };
            HangTurn best = t;
            HangTurn atMost;
            if (outwardTurn(kArmHangOutMost, atMost) && atMost.fraction >= kArmHangOutThrough) {
                float lo = 0.0f;
                float hi = kArmHangOutMost;
                best = atMost;
                for (int k = 0; k < kArmHangOutBisections; ++k) {
                    const float mid = 0.5f * (lo + hi);
                    HangTurn        retry;
                    if (outwardTurn(mid, retry) && retry.fraction >= kArmHangOutThrough) {
                        hi = mid;
                        best = retry;
                    } else {
                        lo = mid;
                    }
                }
            } else if (atMost.arm != nullptr && atMost.fraction > best.fraction) {
                best = atMost;
            }
            t = best;
        }
        if (kHangInTurn) {
            hangTurnTo(t, t.fraction);
        }
    }
    if (!kHangInTurn) {
        const auto together = [&](float share) {
            for (const HangTurn& t : turns) {
                hangTurnTo(t, t.fraction * share);
            }
            for (const HangTurn& t : turns) {
                float       floorDepth = 0.0f;
                const float depth = hangTurnDepths(t, floorDepth);
                if (depth > hangTurnAllow(t) || floorDepth > std::max(t.floorDepthBefore, 0.0f)) {
                    return false;
                }
            }
            return true;
        };
        if (!together(1.0f) && turns.size() > 1) {
            float lo = 0.0f;
            float hi = 1.0f;
            for (int k = 0; k < 6; ++k) {
                const float mid = 0.5f * (lo + hi);
                (together(mid) ? lo : hi) = mid;
            }
            together(lo);
            for (HangTurn& t : turns) {
                t.fraction *= lo;
            }
        }
    }
}

/// The turns applied as stopped; what each arm now carries of its stride swing is remembered.
bool Armature::applyHangTurns(const std::vector<HangTurn>& turns) {
    bool changed = false;
    for (const HangTurn& t : turns) {
        const std::size_t s = t.s;
        changed = changed || glm::length(m_boneEuler[s] - t.before) > 1.0e-4f;
        if (s < m_jsPostStepEuler.size()) {
            m_jsPostStepEuler[s] = m_boneEuler[s];
            m_jsPostStepTurned[s] = 1;
        }
        if (glm::length(t.fore) > 0.5f && s < m_hangSwingDeg.size()) {
            // The swing the arm now CARRIES: its fore-aft angle against the un-swung target's — no
            // more than was ASKED, and never the other way: a shortfall of the hang's own (an arm
            // the body stops short of its plumb under a fold) is not a swing, and remembered as one
            // it was asked for again at the next press.
            const glm::vec3 nowDir = glm::normalize(glm::vec3(m_poseGlobal[static_cast<std::size_t>(t.arm->elbow)][3]) - glm::vec3(m_poseGlobal[s][3]));
            const float     carried = sagittalDeg(nowDir, t.fore) - sagittalDeg(t.unswung, t.fore);
            m_hangSwingDeg[s] = glm::clamp(carried, std::min(0.0f, t.swingAsked), std::max(0.0f, t.swingAsked));
        }
        if (kArmHangTrace) {
            std::fprintf(stderr, "[hang] %s: wanted step (%.2f %.2f %.2f) applied (%.2f %.2f %.2f) depth %.1f -> %.1f mm",
                         m_boneNames[s].c_str(), t.delta.x, t.delta.y, t.delta.z, m_boneEuler[s].x - t.before.x,
                         m_boneEuler[s].y - t.before.y, m_boneEuler[s].z - t.before.z, t.depthBefore * 1000.0f,
                         hangTurnDepth(t) * 1000.0f);
            const glm::vec3 nowDir = glm::normalize(glm::vec3(m_poseGlobal[static_cast<std::size_t>(t.arm->elbow)][3]) -
                                                    glm::vec3(m_poseGlobal[s][3]));
            std::fprintf(stderr, " | wanted dir (%.2f %.2f %.2f) now (%.2f %.2f %.2f) euler (%.1f %.1f %.1f)", t.wanted.x,
                         t.wanted.y, t.wanted.z, nowDir.x, nowDir.y, nowDir.z, m_boneEuler[s].x, m_boneEuler[s].y,
                         m_boneEuler[s].z);
            std::fputc(10, stderr);
        }
    }
    return changed;
}

bool Armature::hangIdleArms() {
    static const bool kNoArmHang = std::getenv("IK_NO_ARM_HANG") != nullptr; // A/B probe
    if (kNoArmHang || !m_ikRig || !m_ikRig->dragActive()) {
        return false;
    }
    const std::size_t n = m_bones.size();
    if (m_jsStartPos.size() != n || m_jsStartRot.size() != n) {
        return false;
    }
    findHangArms(); // (it sizes the hang's memory across drags itself)
    m_jsHangHeld.resize(m_jsHangArms.size());
    for (std::size_t a = 0; a < m_jsHangArms.size(); ++a) {
        m_jsHangHeld[a] = hangArmHeld(m_jsHangArms[a]) ? 1 : 0;
    }
    m_jsHangHeldCached = true; // (the parts below read the cache; cleared before the return)
    bool changed = false;
    const std::vector<float> swings = hangArmSwings();
    if (softenHangElbows(swings)) {
        changed = true;
    }
    if (relaxLiftedWrists()) {
        changed = true;
    }
    if (relaxIdleFingers()) {
        changed = true;
    }
    // (Every arm's turn is FOUND first, on the pose as the solve left it, and only then are they
    // all stopped and applied: findHangTurns, stopHangTurns, applyHangTurns.)
    std::vector<HangTurn> turns;
    findHangTurns(swings, turns);
    stopHangTurns(turns);
    if (applyHangTurns(turns)) {
        changed = true;
    }
    m_jsHangHeldCached = false;
    return changed;
}

} // namespace pose
