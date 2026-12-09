// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureiksolvecursor.cpp
 * @brief The DRAGGED JOINT's rows (see armatureiksolve.cpp for the map): the cursor's row with its
 *        bounded pull, the hips drawn under a rising trunk, the hip sway's level chest, a sliding
 *        foot's sole, a hand slid along the floor (ikHandSlideRows), a hand laid on the body with
 *        the akimbo's elbow (ikHandLayRows), THE GROUP's secondary cursors, a suspended body's hang.
 *
 * What the user's own gesture asks of the solve, as the pin rows (armatureiksolvepins.cpp) are what
 * the world asks. Every stage is a member function over the tick's IkSolveScratch
 * (armatureiksolvestate.h) and begins by naming the members it reads and writes. Qt-free (std + GLM).
 */

#include "armature.h"
#include "armatureiksolvegeometry.h"
#include "armatureiksolvestate.h"
#include "armatureiksolvetuning.h"

#include "ikmath.h"
#include "ikrig.h"
#include "jointsolver.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace pose {

namespace {
// A/B levers read at more than one site of this TU.
const double kSlidePitchW = envOr("IK_JS_SLIDEPITCH", kSlideSolePitchWeight);
const double kSlideHeadingW = envOr("IK_JS_SLIDEHEADING", kSlideSoleHeadingWeight);
const double kSlideRollW = envOr("IK_JS_SLIDEROLL", kSlideSoleRollWeight);
const double kCursorPull = envOr("IK_JS_PULL", kEffectorPull);         // the cursor row's bounded pull ...
const double kCursorRootPull = envOr("IK_JS_ROOTPULL", kRootDragPullScale); // ... and a pelvis drag's multiple of it
} // namespace

/// ikCursorRows' part: A HAND SLID ALONG THE FLOOR — a dragged wrist whose target is at the hand's
/// floor height lies on its palm, headed along the drag (see the block's own comment).
void Armature::ikHandSlideRows(IkSolveScratch& s) {
    IkRig& rig = s.rig;
    const std::size_t n = s.n;
    const int root = s.root;
    const int effector = s.effector;
    const glm::vec3* const dragTarget = s.dragTarget;
    const float& floorModel = s.floorModel;
    const float& legScale = s.legScale;
    JointSolver::Problem& problem = s.problem;

    // A HAND SLID ALONG THE FLOOR (2026-09-23; IK_JS_NO_HAND_SLIDE): a dragged WRIST whose
    // target lies at the hand's floor height is a hand being placed on the floor — pulled out
    // from under a prone body, walked ahead of the shoulders for a push-up — and it lies on
    // its PALM as it goes, fingers along the way it is dragged. Nothing said so: the cursor
    // pulled the wrist and the arm found its cheapest way there, which from a hand folded
    // under the chest was as often the ELBOW swung out sideways with the forearm pivoting
    // (a chicken wing: the hand ahead, the elbow out on the floor, the wrist at its limits)
    // as the arm extending — two basins a 1e-7 rounding chose between, and from the folded
    // one the push-up that followed left the chest down, 23mm off its cursor. The landed
    // hand's palm-flat frame (the bind's fingers line and palm normal — see the live-contact
    // block), headed along the drag, held at the foot slide's weights by the same share of
    // the target's height: soft beside the cursor's pull, decades over the wrist's posture.
    static const bool kNoHandSlide = std::getenv("IK_JS_NO_HAND_SLIDE") != nullptr; // A/B probe
    if (!kNoHandSlide && dragTarget != nullptr && effector != root && m_jsWristOf.size() == n &&
        m_jsWristOf[static_cast<std::size_t>(effector)] == effector && m_jsHandTip[static_cast<std::size_t>(effector)] >= 0) {
        const std::size_t hnode = static_cast<std::size_t>(effector);
        const int         tip = m_jsHandTip[hnode];
        const float       handFloor = floorModel + rig.floorClearance(effector);
        const float       handSlide = 1.0f - glm::smoothstep(kSlideBandFrom * legScale, kSlideBandGone * legScale, dragTarget->y - handFloor);
        const glm::vec3   fingers = m_ikBindPos[static_cast<std::size_t>(tip)] - m_ikBindPos[hnode];
        glm::vec3         travel = *dragTarget - m_jsEffectorStartPos;
        travel.y = 0.0f;
        if (handSlide > 1.0e-3f && glm::length(fingers) > 1.0e-4f) {
            // (A hand being PLACED on the floor is landing, and its arm is out of the fold retry as
            // a landed hand's is (JointSolverDof::foldRetry). Kicked, a straight arm reaching the
            // floor from a standing fold flipped its hand between the palm frame's basins every
            // tick of the hold: 133mm at a thumb tip on a heavy character, the grab oscillating
            // 1.8mm; 38 and 0.03 without the kick.)
            if (handSlide > 0.5f) {
                const int junction = rig.limbJunction(effector);
                for (int cur = effector; cur >= 0 && cur != junction && cur != root; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
                    for (JointSolverDof& dof : problem.dofs) {
                        if (dof.bone == cur) {
                            dof.foldRetry = false;
                        }
                    }
                }
            }
            glm::vec3       f(0.0f);
            glm::vec3       palm(0.0f);
            const bool      palmFound = handBindFrame(fingers, f, palm);
            const glm::vec3 down(0.0f, -1.0f, 0.0f);
            // (The heading: the drag's own way along the floor once it has gone a few
            // centimetres, the figure's forward until then.)
            // (Not the scratch's fore axis: this one is normalized, and differs from it in the last bit.)
            const glm::vec3 forward = glm::normalize(glm::vec3(std::sin(m_jsRootHeading), 0.0f, std::cos(m_jsRootHeading)));
            const float     went = glm::length(travel);
            const glm::vec3 h = went > 0.03f * legScale ? glm::normalize(travel) : forward;
            if (palmFound) {
                const glm::mat3 local(f, palm, glm::cross(f, palm));
                const glm::mat3 world(h, down, glm::cross(h, down));
                glm::mat3 lieRot = world * glm::transpose(local);
                // (Eased in from the rotation the drag found the hand at, kPalmTurnStepDeg a
                // tick, as a landed hand's palm roll is: asked flat at once, a hand folded under
                // the chest swung its forearm 149mm in the drag's second tick.)
                {
                    const glm::quat from = glm::normalize(glm::quat_cast(m_jsEffectorStartRot));
                    glm::quat       to = glm::normalize(glm::quat_cast(lieRot));
                    if (glm::dot(from, to) < 0.0f) {
                        to = -to;
                    }
                    const float whole = glm::degrees(2.0f * std::acos(glm::clamp(glm::dot(from, to), -1.0f, 1.0f)));
                    m_jsHandSlideEase = whole > kPalmTurnStepDeg ? std::min(1.0f, m_jsHandSlideEase + kPalmTurnStepDeg / whole) : 1.0f;
                    lieRot = glm::mat3_cast(glm::slerp(from, to, m_jsHandSlideEase));
                }
                lieRot = capPalmLead(glm::mat3(m_poseGlobal[hnode]), lieRot); // (never more than kPalmLeadDeg ahead of the hand)
                const glm::dvec3 up(0.0, 1.0, 0.0);
                const glm::dvec3 fore(h);
                JointOrientationTask flat;
                flat.bone = effector;
                flat.target = glm::dmat3(lieRot);
                flat.perAxis = true;
                flat.frame = glm::dmat3(glm::cross(up, fore), up, fore);
                flat.axisWeights = glm::dvec3(kSlidePitchW, kSlideHeadingW, kSlideRollW) * static_cast<double>(handSlide);
                problem.orientations.push_back(flat);
            }
        }
    }
}

/// ikCursorRows' part: A HAND LAID ON THE BODY — a dragged wrist whose target comes to rest against
/// a body volume lies on its palm, or the back of its hand, by the forearm's twist room (see the
/// block's own comment).
void Armature::ikHandLayRows(IkSolveScratch& s) {
    IkRig& rig = s.rig;
    const std::size_t n = s.n;
    const int root = s.root;
    const int effector = s.effector;
    const glm::vec3* const dragTarget = s.dragTarget;
    const float& floorModel = s.floorModel;
    const float& legScale = s.legScale;
    JointSolver::Problem& problem = s.problem;

    // A HAND LAID ON THE BODY (2026-09-25; IK_JS_NO_HAND_LAY): a dragged WRIST whose target comes to
    // rest against a BODY VOLUME — the hip, the chest, the head, a knee, the other forearm — is a
    // hand being laid on the body, and it lies on its PALM there as a hand on the floor does.
    // Nothing said so: the wrist rode the forearm at the rotation the drag found it, so a hand
    // brought to the hip stood edge-on beside it, a hand to the chin lay across the face palm
    // down, and the everyday hand-on-hip and hand-on-knee poses needed a manual wrist turn after
    // every drag (the round-96 audit's shots). THE SURFACE is every volume the rig built that is in
    // reach, the hand's own arm excepted — the legs included, though a hand is never kept OUT of
    // them (it rests on knees and thighs: the palm turns to the knee the hand is put on) — each
    // weighing in by how nearly the wrist's target, the forearm into it or the raw cursor touches
    // it (kHandLayNear/Far over IkRig::volumeClearance), and the lie's normal is their BLEND (the
    // first block below; read off the nearest alone it flipped between two capsules equally near at
    // the hip); the floor's own share stands the lay down (a hand laid on the floor is the floor's,
    // above), and so does a hand that is only passing (the speed gate). The palm faces INTO the
    // surface and the fingers keep the heading they have across it — the heading row is soft, so
    // the arm chooses — the target eased from the rotation the hand had toward the lie at
    // kHandLayTurnStepDeg x the lay a tick (re-read while the lay is under kHandLayEngage), the
    // ease only ever leading. WHICH SIDE lies on the surface — the palm, or the BACK of the hand —
    // is the forearm's TWIST ROOM's, decided where the target enters the band and kept while it
    // stays (the side block below; kHandLayBackMarginDeg; IK_JS_HAND_LAY_PALM_ONLY is the A/B — the
    // least-turn rule it replaced was a coin flip): palm-in everywhere, a hand brought to the small
    // of the back was laid palm-to-sacrum by a forearm twisted to its limit, where a hand behind
    // the back rests on its back — while a hand brought to the hip, the chest, the head or a knee
    // arrives palm-first and lies on its palm. Its arm STAYS in the
    // fold retry (a hand sliding on the floor takes its arm out of it): taken out, a hand lowered
    // beside the body after a lift — the arm dead straight, the straight limb's saddle — could not
    // unlock its elbow for a cursor 13cm away (the suspension-lower phase: the hand 133mm off).
    static const bool kNoHandLay = std::getenv("IK_JS_NO_HAND_LAY") != nullptr; // A/B probe
    static const bool kHandLayTrace = std::getenv("IK_JS_HAND_LAY_TRACE") != nullptr;
    // (The akimbo's share is THIS tick's lay's: set only inside the lay block, it stayed at its last
    // value once the lay dropped — the hand leaving the hip or moving on — and the shoulder's reference
    // followed the hand through the rest of the drag: the all-fours route's hands pass the hips.)
    m_jsAkimboShare = 0.0f;
    const float akimboEaseBefore = m_jsAkimboEase; // (the ease decays unless the lay re-engages it below)
    m_jsAkimboEase = std::max(0.0f, akimboEaseBefore - kHandLayElbowEaseStep);
    bool              handLaid = false;
    if (!kNoHandLay && dragTarget != nullptr && effector != root && m_jsWristOf.size() == n &&
        m_jsWristOf[static_cast<std::size_t>(effector)] == effector && m_jsHandTip[static_cast<std::size_t>(effector)] >= 0) {
        const std::size_t hnode = static_cast<std::size_t>(effector);
        const int         tip = m_jsHandTip[hnode];
        const float       scale = rig.sizeScale();
        const glm::vec3   T = *dragTarget;
        // (The floor's own share — the hand slide above.)
        const float handFloor = floorModel + rig.floorClearance(effector);
        const float floorShare = 1.0f - glm::smoothstep(kSlideBandFrom * legScale, kSlideBandGone * legScale, T.y - handFloor);
        // The hand's own arm has no surface to offer it.
        std::vector<char> ownArm(n, 0);
        {
            const int junction = rig.limbJunction(effector);
            for (int cur = effector; cur >= 0 && cur != junction && cur != root; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
                ownArm[static_cast<std::size_t>(cur)] = 1;
            }
        }
        // ... nor has the arm of a hand this hand is PINNED TO (a joined pin: armaturejoinedpins.cpp).
        // A wrist tied to the other wrist rests against that forearm for as long as it is tied, and
        // that is no hand laid on it: read as one, the lay turned the palm onto the other arm, the
        // pair went with the turn and the lay let go again — a 13-tick cycle through a still hold
        // (38mm of the hand's miss given and taken) on the oldest generation, whose arms stand at
        // their limits with the wrists together. Hand to HAND only: a hand joined to a knee, a hip
        // or the other elbow is a hand kept on it, and lies on it as ever. (By the wrist each PIN
        // POINT ties — pinPointWrist: a point moved up the forearm to where a cuff sits is still
        // the wrist's, on this arm and on the other.)
        if (m_jsWristOf.size() == n) {
            for (const IkJoinedPin& held : m_ikJoined) {
                const int  wristA = pinPointWrist(held.a, pinPointModel(JoinedPinPoint{held.a, held.offsetA}));
                const int  wristB = pinPointWrist(held.b, pinPointModel(JoinedPinPoint{held.b, held.offsetB}));
                const bool mineA = ownArm[static_cast<std::size_t>(held.a)] != 0 || wristA == effector;
                const bool mineB = ownArm[static_cast<std::size_t>(held.b)] != 0 || wristB == effector;
                const int  partner = mineA == mineB ? -1 : mineA ? wristB : wristA;
                if (partner < 0) {
                    continue;
                }
                const int partnerJunction = rig.limbJunction(partner);
                for (int cur = partner; cur >= 0 && cur != partnerJunction && cur != root; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
                    ownArm[static_cast<std::size_t>(cur)] = 1;
                }
            }
        }
        // THE SURFACE IS THE BLEND OF EVERY VOLUME IN REACH (IK_JS_HAND_LAY_NEAREST is the nearest alone):
        // each volume within the band weighs in with its own share, and the lie's normal is their
        // share-weighted sum. A hand at the hip sits between the pelvis band's capsule and the thigh's,
        // about equally near, and read off the NEAREST alone the lie flipped between the two surfaces'
        // normals — 43 degrees apart — tick to tick as the nearest changed, and the arm with it (61-63mm
        // in a tick on the second generation, at rest). Blended, the normal is a continuous function
        // of the target, as everything about the lay must be.
        static const bool  kNearestOnly = std::getenv("IK_JS_HAND_LAY_NEAREST") != nullptr; // A/B probe
        static const float kNear = envOr("IK_JS_HANDLAYNEAR", kHandLayNear);
        static const float kFar = envOr("IK_JS_HANDLAYFAR", kHandLayFar);
        const float clearance = rig.volumeClearance(effector);
        const auto  pos = [&](int i) { return glm::vec3(m_poseGlobal[static_cast<std::size_t>(i)][3]); };
        float     bestGap = 1.0e9f;
        float     bestShare = 0.0f;
        glm::vec3 bestNormal(0.0f);
        glm::vec3 blendNormal(0.0f);
        int       bestA = -1;
        int       bestB = -1;
        for (const BodyVolume& v : rig.bodyVolumes()) {
            if (v.a < 0 || v.b < 0 || v.a >= static_cast<int>(n) || v.b >= static_cast<int>(n) ||
                ownArm[static_cast<std::size_t>(v.a)] || ownArm[static_cast<std::size_t>(v.b)]) {
                continue;
            }
            const VolumeAxis ax = volumeAxis(v, static_cast<int>(n), pos);
            if (!ax.ok) {
                continue;
            }
            const float     t = volumeAxisParam(ax, T);
            const glm::vec3 away = T - (ax.A + ax.ab * t);
            const float     d = glm::length(away);
            if (d < 1.0e-4f) {
                continue;
            }
            float gap = d - volumeRadiusAt(v, t);
            // ... or the FOREARM's touch (IK_JS_HAND_LAY_WRIST_ONLY): the drag clamp keeps the forearm
            // segment's flesh out of the torso, and where the forearm comes to the body first the wrist
            // is held off it by the forearm's own thickness — on the newest generation a hand brought to
            // the hip rests 9cm off the pelvis capsule, its forearm against the hip, and read at the wrist
            // alone it never lay (the palm 53 degrees off). The segment's gap is read as if it were the
            // wrist's: its flesh touching counts as the wrist at its clearance.
            static const bool kWristOnly = std::getenv("IK_JS_HAND_LAY_WRIST_ONLY") != nullptr; // A/B probe
            const int   hpar = m_bones[hnode].parent;
            const float segFlesh = kVolumeSegmentFlesh * rig.volumeSegmentRadius(effector);
            if (!kWristOnly && hpar >= 0 && segFlesh > 0.0f) {
                float sPar = 0.0f;
                float tPar = 0.0f;
                const float dSeg = closestSegmentPoints(pos(hpar), T, ax.A, ax.B, sPar, tPar);
                if (sPar > 0.05f && sPar < 0.95f) {
                    gap = std::min(gap, dSeg - volumeRadiusAt(v, tPar) - segFlesh + clearance);
                }
            }
            // ... or the RAW CURSOR's (the target before the drag clamp pushed it out of the volumes):
            // a cursor inside the body is a hand on it, however far the clamp holds the wrist off —
            // a hand that arrives fingers-first is held a hand's length out by the riders' clearance
            // (the newest generation's hand on the hip rested 9cm off, its fingers pointing at the hip,
            // and read at the wrist it never lay). A function of the target, like the wrist's gap. (The
            // FINGERTIPS' own touch was tried first, the tip carried rigidly from where the hand stands:
            // it fed back — the palm turning moved the tip, the tip's gap swung centimetres a tick, and
            // the oldest generation's hand on the chest fell into a growing limit cycle in the hold.)
            if (!kWristOnly && m_jsRawTargetValid) {
                const glm::vec3& R = m_jsRawTarget;
                const float      tRaw = volumeAxisParam(ax, R);
                const float      dRaw = glm::length(R - (ax.A + ax.ab * tRaw));
                gap = std::min(gap, dRaw - volumeRadiusAt(v, tRaw) + clearance);
            }
            const float share = 1.0f - glm::smoothstep(clearance + kNear * scale, clearance + kFar * scale, std::max(gap, 0.0f));
            blendNormal += (away / d) * share;
            if (gap < bestGap) {
                bestGap = gap;
                bestShare = share;
                bestNormal = away / d;
                bestA = v.a;
                bestB = v.b;
            }
        }
        // ... AND THE TRUNK'S OWN SKIN (2026-12-04; IK_JS_HAND_LAY_NO_SKIN is the A/B): where the skin
        // shell keeps a hand out of the trunk (BodyVolume::skinCovers) the hand rests on the SKIN,
        // which stands centimetres inside the torso's capsules where the body is hollow and outside
        // them where it is full — a hand laid on a buttock stood 7cm from the capsule that used to
        // stop it, out of the lay's band. The skin weighs in as one more surface: the wrist target's
        // own distance from it (and the raw cursor's, as for a volume), its normal the skin's own
        // there. A function of the target and the trunk's pose, like every other reading here.
        static const bool kLayNoSkin = std::getenv("IK_JS_HAND_LAY_NO_SKIN") != nullptr; // A/B probe
        bool              skinKeeps = false;
        for (const BodyVolume& v : rig.bodyVolumes()) {
            skinKeeps = skinKeeps || volumeYieldsToSkin(v, effector);
        }
        if (!kLayNoSkin && skinKeeps && rig.skin() != nullptr) {
            std::vector<glm::vec3>& at = s.skinPos; // (the scratch's buffers: the plane source fills them afresh)
            std::vector<glm::mat3>& turned = s.skinRot;
            at.resize(n);
            turned.resize(n);
            for (std::size_t i = 0; i < n; ++i) {
                at[i] = glm::vec3(m_poseGlobal[i][3]);
                turned[i] = glm::mat3(m_poseGlobal[i]);
            }
            float     d = 0.0f;
            glm::vec3 out(0.0f);
            int       fieldBone = -1;
            // ON THE HEAD THE NORMAL IS A PALM'S, NOT A POINT'S (2026-12-07;
            // IK_JS_HAND_LAY_HEAD_POINT_NORMAL is the A/B). The trunk's skin turns over a hand's
            // breadth; a face turns over a finger's — the lips, the chin's point, the jaw's edge —
            // and a palm asked to face the skin's normal AT ONE POINT was turned back and forth
            // as the hand slid over them: a hand brought to the chin swung its elbow 7cm in one
            // tick on three of the reference rigs (the touch matrix), 2cm with the lay reading no
            // skin. The normal there is the mean of the skin's own at the point and at four more
            // a palm's half-width round it, across the normal: what a flat palm bridges.
            static const bool kHeadPointNormal = std::getenv("IK_JS_HAND_LAY_HEAD_POINT_NORMAL") != nullptr; // A/B probe
            const auto        palmNormal = [&](const glm::vec3& point, glm::vec3& outward, int bone) {
                if (kHeadPointNormal || bone < 0 || !rig.skinIsHeads(bone)) {
                    return;
                }
                const glm::vec3 seed = std::abs(outward.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
                const glm::vec3 t1 = glm::normalize(glm::cross(seed, outward));
                const glm::vec3 t2 = glm::cross(outward, t1);
                const float     reach = kHandLayPalmReach * scale;
                glm::vec3       sum = outward;
                for (const glm::vec3& step : {t1, -t1, t2, -t2}) {
                    float     dAt = 0.0f;
                    glm::vec3 outAt(0.0f);
                    int       boneAt = -1;
                    if (rig.skinDistanceToTrunk(point + step * reach, at, turned, dAt, outAt, &boneAt, true) && rig.skinIsHeads(boneAt)) {
                        sum += outAt;
                    }
                }
                if (glm::dot(sum, sum) > 0.25f) {
                    outward = glm::normalize(sum);
                }
            };
            bool      have = rig.skinDistanceToTrunk(T, at, turned, d, out, &fieldBone, true); // (the head's and the neck's skin with the trunk's)
            if (have) {
                palmNormal(T, out, fieldBone);
            }
            // ON THE HEAD THE PALM FACES THE SKIN WHERE THE POINTER HOLDS THE HAND (2026-12-07;
            // IK_JS_HAND_LAY_HEAD_NORMAL_AT_WRIST is the A/B: the wrist target's own reading). A
            // hand is held by a point of its palm or its back, a palm's length from the wrist,
            // and the head is a ball a hand's length across: the skin under the WRIST and the
            // skin under the PALM face ways tens of degrees apart. A hand taken to the top of
            // the head has its wrist at the hairline, by the temple, and read there the palm was
            // laid on the temple's slope — tangent to the skull at the wrist, the fingers
            // standing off the crown in the air, 41 degrees from flat (the hands gallery's hand
            // on the head; while one rounded shape stood for the head its dome read "up" from
            // anywhere near the top, and the forearm passed through the temple to get there).
            // Where the pointer — the grabbed point's own place — is at or under the head's
            // skin, the surface the hand lies on is the skin OVER THE POINTER, and the palm's
            // reading is taken there (IkRig::skinOverHeadPoint: the skin's nearest for a pointer off
            // the skin; for one under it the line from the middle of the part through it, or the
            // skin's nearest where that line only grazes the skin — a chin, a jaw). It comes in
            // over the last kHandLayHeadCursorBand of the pointer's way to the skin and goes
            // again for a pointer deep in the head (kHandLayHeadDeepFrom/Gone), where "the skin
            // over it" is no one place — a function of the pointer and the head's pose alone.
            // The trunk is broad, its skin at the wrist and at the palm alike: read as it was.
            static const bool kHeadNormalAtWrist = std::getenv("IK_JS_HAND_LAY_HEAD_NORMAL_AT_WRIST") != nullptr; // A/B probe
            // (IK_JS_HAND_LAY_HEAD_PALM_AT_SKIN: the palm's four other readings round the pointer's
            // place taken at the skin itself, not a finger's breadth off it.)
            static const bool kPalmAtSkin = std::getenv("IK_JS_HAND_LAY_HEAD_PALM_AT_SKIN") != nullptr; // A/B probe
            if (!kHeadNormalAtWrist && have && rig.skinIsHeads(fieldBone) && (m_jsGroupCursorValid || m_jsRawTargetValid)) {
                const glm::vec3 pointer = m_jsGroupCursorValid ? m_jsGroupCursorRaw : m_jsRawTarget;
                float           dPointer = 0.0f;
                glm::vec3       onSkin(0.0f), outSkin(0.0f);
                int             boneSkin = -1;
                if (rig.skinOverHeadPoint(pointer, at, turned, onSkin, outSkin, dPointer, &boneSkin, true)) {
                    const float under = (1.0f - glm::smoothstep(0.0f, kHandLayHeadCursorBand * scale, dPointer)) *
                                        (1.0f - glm::smoothstep(kHandLayHeadDeepFrom * scale, kHandLayHeadDeepGone * scale, -dPointer));
                    if (under > 1.0e-4f) {
                        // (... its four other readings from the same finger's breadth off the skin
                        // the place's own way out was read at: IkRig::skinOverHeadPoint.)
                        palmNormal(kPalmAtSkin ? onSkin : onSkin + outSkin * (kHandLayHeadHover * scale), outSkin, boneSkin);
                        const glm::vec3 mixed = glm::mix(out, outSkin, under);
                        if (kHandLayTrace) {
                            std::fprintf(stderr, "[js-lay] the head's skin over the pointer (%.1fmm from it) faces (%.2f %.2f %.2f), under the wrist (%.2f %.2f %.2f): share %.2f; pointer (%.4f %.4f %.4f) on the skin at (%.4f %.4f %.4f)",
                                         dPointer * 1000.0f, outSkin.x, outSkin.y, outSkin.z, out.x, out.y, out.z, under, pointer.x, pointer.y, pointer.z, onSkin.x, onSkin.y, onSkin.z);
                            std::fputc(10, stderr);
                        }
                        if (glm::dot(mixed, mixed) > 0.04f) {
                            out = glm::normalize(mixed);
                        }
                    }
                }
            }
            const bool haveAtTarget = have; // (the wrist's own target within the skin's reach)
            float     gap = have ? d : 1.0e9f;
            // ... or the CURSOR's: a cursor at or under the skin is a hand on it — the joint's raw
            // target, as for a volume, AND THE GRABBED POINT'S OWN (2026-12-04;
            // IK_JS_HAND_LAY_SKIN_AT_TARGET is the A/B: the wrist target's reading, or none). A
            // hand is grabbed by a point of its skin, centimetres from its joint, and the joint's
            // raw target is that cursor less the offset AS THE HAND IS TURNED NOW: a hand that
            // arrives edge-on stands a hand's width off the skin it is held out of, its wrist
            // target out of the skin's reach (a field answers a few centimetres out and no
            // further), the lay all but off — and so it stayed edge-on. A hand taken behind the
            // back in one stroke ended so, 15mm from the skin with its palm facing sideways, the
            // cursor two centimetres inside the body. Where the user's cursor is, is no function of
            // how the hand is turned. (The normal is the wrist target's own where it has one.)
            static const bool kLaySkinAtTarget = std::getenv("IK_JS_HAND_LAY_SKIN_AT_TARGET") != nullptr; // A/B probe
            const auto        alsoAt = [&](const glm::vec3& point) {
                float     dAt = 0.0f;
                glm::vec3 outAt(0.0f);
                int       boneAt = -1;
                if (rig.skinDistanceToTrunk(point, at, turned, dAt, outAt, &boneAt, true)) {
                    gap = std::min(gap, dAt + clearance);
                    if (!have && !kLaySkinAtTarget) {
                        have = true;
                        out = outAt;
                        fieldBone = boneAt;
                        // (ON THE HEAD THE POINTER'S READING IS THE SKIN OVER IT HERE TOO — 2026-12-07,
                        // IK_JS_HAND_LAY_HEAD_POINTER_PLAIN is the A/B. This is the reading of a hand
                        // whose wrist target stands out of the skin's reach: a hand edge-on against
                        // the side of the head, a palm's width off it. The field's own way out at a
                        // pointer UNDER the head's skin is no surface's, and with it the palm kept
                        // facing the side of the head it was stuck against: one stroke of twelve to
                        // the top of the head ended so, by a hair's difference in how the hand first
                        // met the temple — the reading that turns the palm onto the crown is the one
                        // a stuck hand needs most.)
                        static const bool kPointerPlain = std::getenv("IK_JS_HAND_LAY_HEAD_POINTER_PLAIN") != nullptr; // A/B probe
                        float             dOver = 0.0f;
                        glm::vec3         onSkin(0.0f), outSkin(0.0f);
                        int               boneSkin = -1;
                        if (!kPointerPlain && !kHeadNormalAtWrist && rig.skinIsHeads(boneAt) &&
                            rig.skinOverHeadPoint(point, at, turned, onSkin, outSkin, dOver, &boneSkin, true)) {
                            palmNormal(kPalmAtSkin ? onSkin : onSkin + outSkin * (kHandLayHeadHover * scale), outSkin, boneSkin);
                            out = outSkin;
                            fieldBone = boneSkin;
                        } else {
                            palmNormal(point, out, fieldBone);
                        }
                    }
                }
            };
            if (m_jsRawTargetValid && (have || !kLaySkinAtTarget)) {
                alsoAt(m_jsRawTarget);
            }
            if (m_jsGroupCursorValid && !kLaySkinAtTarget) {
                alsoAt(m_jsGroupCursorRaw);
            }
            if (have) {
                float share = 1.0f - glm::smoothstep(clearance + kNear * scale, clearance + kFar * scale, std::max(gap, 0.0f));
                // (A surface the CURSOR alone says is there counts only as the cursor itself comes
                // to rest — its own speed, not the lesser of it and the target's, which the gate
                // below reads: the target of a hand held back by the body crawls while the cursor
                // sweeps on through her — and it stands in for the nearest surface only where it
                // says MORE than the nearest does: while the cursor moves it says nothing, and the
                // surfaces the hand itself is near decide as they always did. Counted at any
                // speed, a hand taken from the hip to the top of the head in one stroke, its cursor
                // passing through the shoulder, re-folded 110 mm in a tick on one generation
                // where the stroke reads 94; counted as nearest with nothing to say, it silenced
                // the hip's own surface through a stroke behind the back and the hand arrived
                // palm-first with its forearm wrung round.)
                if (!haveAtTarget) {
                    static const bool  kAnySpeedHere = std::getenv("IK_JS_HAND_LAY_ANY_SPEED") != nullptr; // A/B probe (the gate's own)
                    static const float kFromHere = envOr("IK_JS_HANDLAYSPEEDFROM", kHandLaySpeedFrom);
                    static const float kToHere = envOr("IK_JS_HANDLAYSPEEDTO", kHandLaySpeedTo);
                    if (!kAnySpeedHere) {
                        share *= 1.0f - glm::smoothstep(kFromHere * scale, kToHere * scale, m_jsCursorSpeed);
                    }
                }
                blendNormal += out * share;
                if (haveAtTarget ? gap < bestGap : share > bestShare) {
                    bestGap = gap;
                    bestShare = share;
                    bestNormal = out;
                    bestA = fieldBone;
                    bestB = fieldBone;
                }
            }
        }
        // (The nearest volume's share is the lay's: the blend only turns the normal. Two surfaces facing
        // each other — a hand between the thighs — cancel, and the nearest alone stands in.)
        if (!kNearestOnly && glm::length(blendNormal) > 0.3f) {
            bestNormal = glm::normalize(blendNormal);
        }
        float lay = bestA >= 0 ? bestShare : 0.0f;
        lay *= 1.0f - floorShare;
        // ... and only as the target SLOWS (kHandLaySpeedFrom/To): a hand lies on what it rests against,
        // not on what it passes. Engaged at any speed a hand dragged past the body was turned onto each
        // surface it brushed, and where the forearm's twist ran out mid-pass the arm flipped basins.
        static const bool  kAnySpeed = std::getenv("IK_JS_HAND_LAY_ANY_SPEED") != nullptr; // A/B probe
        static const float kSpeedFrom = envOr("IK_JS_HANDLAYSPEEDFROM", kHandLaySpeedFrom);
        static const float kSpeedTo = envOr("IK_JS_HANDLAYSPEEDTO", kHandLaySpeedTo);
        // (... THE USER'S speed, never the body's own: the target the solve is given is the cursor
        // pushed out of whatever it is in, and where it stands depends on the pose — a hand held with
        // the cursor inside the belly turned as the lay engaged, the turn moved the target, the moving
        // target read as a hand in motion and the lay let go: ten to seventeen millimetres a tick for
        // as long as the button was down, a forearm thrown 55 every dozen ticks, with the mouse dead
        // still. The gate reads the slower of the target's move and the cursor's own (which outlasts a
        // stop by the ticks the follower takes to arrive). IK_JS_HAND_LAY_TARGET_SPEED is the A/B.)
        static const bool kTargetSpeedOnly = std::getenv("IK_JS_HAND_LAY_TARGET_SPEED") != nullptr; // A/B probe
        const float targetSpeed = m_jsPrevGoalValid ? glm::length(T - m_jsPrevGoal) : 0.0f;
        const float speed = kTargetSpeedOnly ? targetSpeed : std::min(targetSpeed, m_jsCursorSpeed);
        const float still = kAnySpeed ? 1.0f : 1.0f - glm::smoothstep(kSpeedFrom * scale, kSpeedTo * scale, speed);
        lay *= still;
        // THE LIE COMES TO REST UNDER A CURSOR THAT STANDS (2026-12-07; IK_JS_HAND_LAY_NORMAL_FREE
        // is the lie as it was). The way the surface faces is the blend of every surface in reach
        // by its share, read off where those surfaces ARE — and one of them may be an arm that
        // hangs idle, which the hang's post-step puts in its place AFTER the solve the lie went
        // into. The lie turns the palm, the trunk gives a degree or two with the turn, the hang
        // carries the idle arm back to where it hangs, its share of the blend is another, and the
        // blend faces another way: on one character of the sweep a hand held on the other upper
        // arm had its lie turned ten degrees and back on alternate ticks and its ELBOW 3-4cm from
        // where it had been on every tick, for as long as the button was down and through the
        // settle's whole 120 ticks — and ended two centimetres off the arm it had been touching
        // (the touch matrix: a hold that never rested). An iteration that feeds its own input is
        // under-relaxed (the seat's fade, 2026-12-03): while the user's cursor stands still the
        // normal turns toward its reading by a step that HALVES each time it turns back on
        // itself, so the swings shrink geometrically and the pose settles; the moment the cursor
        // moves it is its reading again, in full.
        // AND SO DOES HOW FAR THE HAND LIES ON IT, the lay's own share: the head's skin answers
        // only within a few centimetres of itself, so a hand laid flat on the chin, its wrist
        // carried a palm's thickness further out by the lie, read no skin at all on the next
        // tick — the lay 1.00 on one tick and 0.08 on the next, the palm flat and edge-on by
        // turns, 3cm at a fingertip on every tick of the hold on one character and 2-4cm on two
        // of the reference rigs (the hand to the chin, new with the head's skin this round: the
        // matrix's settle rows found it). The share moves toward its reading by its own halving
        // step. (The same rule on the drag target's walk along the skin was built with these and
        // taken out: it did nothing for either hold and left one a little less calm.)
        static const bool kLayNormalFree = std::getenv("IK_JS_HAND_LAY_NORMAL_FREE") != nullptr; // A/B probe: the normal
        static const bool kLayShareFree = std::getenv("IK_JS_HAND_LAY_SHARE_FREE") != nullptr;   // A/B probe: the share
        if (!kLayShareFree) {
            const bool cursorStands = m_jsCursorSpeed < kHandLayRestSpeed * scale;
            if (!cursorStands || !m_jsHandLayShareValid) {
                m_jsHandLayShareStep = 1.0f;
                m_jsHandLayShareWent = 0;
            } else {
                const float want = lay - m_jsHandLayShare;
                const int   went = want > kHandLayRestBand ? 1 : want < -kHandLayRestBand ? -1 : 0;
                if (went != 0 && m_jsHandLayShareWent != 0 && went != m_jsHandLayShareWent) {
                    m_jsHandLayShareStep = std::max(m_jsHandLayShareStep * 0.5f, kHandLayRestStepLeast);
                }
                if (went != 0) {
                    m_jsHandLayShareWent = went;
                }
                lay = m_jsHandLayShare + want * m_jsHandLayShareStep;
            }
            m_jsHandLayShare = lay;
            m_jsHandLayShareValid = true;
        }
        if (!kLayNormalFree) {
            const bool cursorStands = m_jsCursorSpeed < kHandLayRestSpeed * scale;
            if (!cursorStands || !m_jsHandLayNormalValid || lay <= 1.0e-3f) {
                m_jsHandLayNormalStep = 1.0f;
                m_jsHandLayNormalWent = glm::vec3(0.0f);
            } else {
                const glm::vec3 want = bestNormal - m_jsHandLayNormal;
                if (glm::length(want) > kHandLayRestBand) {
                    if (glm::dot(want, m_jsHandLayNormalWent) < 0.0f) {
                        m_jsHandLayNormalStep = std::max(m_jsHandLayNormalStep * 0.5f, kHandLayRestStepLeast);
                    }
                    m_jsHandLayNormalWent = want;
                }
                const glm::vec3 turned = m_jsHandLayNormal + want * m_jsHandLayNormalStep;
                if (glm::length(turned) > 1.0e-4f) {
                    bestNormal = glm::normalize(turned);
                }
            }
            m_jsHandLayNormal = bestNormal;
            m_jsHandLayNormalValid = lay > 1.0e-3f;
        }
        const glm::vec3 fingers = m_ikBindPos[static_cast<std::size_t>(tip)] - m_ikBindPos[hnode];
        if (kHandLayTrace && lay <= 1.0e-3f && bestA >= 0) {
            std::fprintf(stderr, "[js-lay] %s near no surface: nearest %s-%s, gap %.1fmm (clearance %.1f, band to %.1f); target (%.3f %.3f %.3f)\n",
                         m_boneNames[hnode].c_str(), m_boneNames[static_cast<std::size_t>(bestA)].c_str(),
                         m_boneNames[static_cast<std::size_t>(bestB)].c_str(), bestGap * 1000.0f, clearance * 1000.0f,
                         (clearance + kFar * scale) * 1000.0f, T.x, T.y, T.z);
        }
        if (lay > 1.0e-3f && glm::length(fingers) > 1.0e-4f) {
            handLaid = true;
            glm::vec3 f(0.0f);
            glm::vec3 palm(0.0f);
            if (handBindFrame(fingers, f, palm)) {
                const glm::mat3 now(m_poseGlobal[hnode]);
                const glm::vec3 nOut = bestNormal;
                // AKIMBO — A HAND LAID ON THE HIP TAKES ITS ELBOW OUT (2026-11-02; kHandLayElbow*): the lay
                // turns the palm to the hip, and the arm's redundancy — the elbow — stayed where the
                // posture terms left it, hanging straight beside the body: a hand pressed to the hip's
                // side on a straight arm, which nobody does. Where the laid surface's normal is LATERAL
                // (the hip's side, not the belly: the belly's normal is forward) and the hand lies at the
                // hips' height, the SHOULDER'S ABDUCTION channel — the socket's Side-Side dial — gets a
                // REFERENCE that stands the upper arm kHandLayElbowOutDeg from straight down on the side
                // that takes the elbow OUT (the dial's sweep says which), at kHandLayElbowStiffness x the
                // lay (ikPostureDofs, the next tick): a reference moves its own channel and nothing else.
                // (A soft POSITION row on the elbow was the first cut: the trunk answered it as readily
                // as the shoulder — at 300/m2 the head moved 90-185mm on four rigs as the body leaned
                // toward the elbow's target; at 100 the arm came out only 23-32 degrees.) IK_JS_NO_AKIMBO.
                static const bool kNoAkimbo = std::getenv("IK_JS_NO_AKIMBO") != nullptr; // A/B probe
                {
                    const glm::vec3 rootAt(m_poseGlobal[static_cast<std::size_t>(root)][3]);
                    const float     lateralShare = std::abs(glm::dot(nOut, s.lateral));
                    // The surface must be the BODY's — the pelvis, the belly's side, a thigh — not the
                    // other ARM's: a hand laid on the other forearm hanging beside the hip reads a lateral
                    // normal at the hips' height too, and took its elbow out.
                    bool armSurface = false;
                    for (std::size_t w = 0; w < n && !armSurface; ++w) {
                        if (m_jsWristOf[w] != static_cast<int>(w)) {
                            continue;
                        }
                        const int sock = armSocketOf(static_cast<int>(w));
                        armSurface = sock >= 0 && (bestA == sock || boneUnder(bestA, sock));
                    }
                    const float     hipBand = 1.0f - glm::smoothstep(0.5f * kHandLayHipBand * scale, kHandLayHipBand * scale, std::abs(T.y - rootAt.y));
                    const int       socket = armSocketOf(effector);
                    const JointDial dial = socket >= 0 ? jointDial(socket, JointDialKind::BendSideways) : JointDial{};
                    JointDialSweep  sweep;
                    if (!kNoAkimbo && !armSurface && lateralShare > 0.7f && hipBand > 1.0e-3f && dial.valid() && dial.bone == socket &&
                        jointDialSweep(dial, sweep) && std::abs(dial.fullDeg) > 1.0e-3f) {
                        const glm::vec3 socketAt(m_poseGlobal[static_cast<std::size_t>(socket)][3]);
                        const float     side = glm::dot(socketAt - rootAt, s.lateral) >= 0.0f ? 1.0f : -1.0f; // the arm's own side
                        const glm::vec3 outDir = s.lateral * side;
                        // The upper arm's angle from straight down now, and how a degree of the dial's
                        // positive side moves its far end: + takes it out, - in.
                        const glm::vec3 upper = sweep.tip - socketAt;
                        const float     upperLen = glm::length(upper);
                        const float     outNowDeg = upperLen > 1.0e-4f ? glm::degrees(std::acos(glm::clamp(glm::dot(upper / upperLen, glm::vec3(0.0f, -1.0f, 0.0f)), -1.0f, 1.0f))) : 0.0f;
                        const float     outPerDialDeg = glm::dot(sweep.tipPerDegree, outDir); // metres per degree of the channel, outward
                        // WHAT THE ARM CAN REACH (kHandLayElbowReachMarginDeg): with the hand held on the hip, the
                        // upper arm may stand out only as far as the FOREARM still reaches the hand's target -
                        // the elbow on the upper arm's sphere about the socket, within the forearm's length of
                        // the target: the law of cosines gives the half-angle of that cap about the socket->
                        // target direction, and the outboard edge of the cap, in the lateral-down plane the
                        // dial swings in, is the most abduction there is. A fixed 45 asked 3cm more than the
                        // forearm had on a broad-shouldered, narrow-hipped body (the hand 2cm INBOARD of the
                        // socket), and the solve paid it with the trunk: the body leaned and sank toward the
                        // hand (head 71mm, hips 18mm down, knees 25 degrees).
                        int elbow = -1;
                        for (int cur = m_bones[hnode].parent; cur >= 0 && cur != socket && elbow < 0; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
                            if (foldAxisOf(cur) >= 0) {
                                elbow = cur;
                            }
                        }
                        float reachOutDeg = kHandLayElbowOutDeg;
                        bool  reachable = true;
                        if (elbow >= 0) {
                            const glm::vec3 elbowAt(m_poseGlobal[static_cast<std::size_t>(elbow)][3]);
                            const glm::vec3 handAt(m_poseGlobal[hnode][3]);
                            const float     U = glm::length(elbowAt - socketAt); // the upper arm, socket to elbow
                            const float     F = glm::length(handAt - elbowAt);   // the forearm, elbow to wrist
                            const glm::vec3 d = T - socketAt;
                            const float     R = glm::length(d);
                            if (U > 1.0e-3f && F > 1.0e-3f && R > 1.0e-3f) {
                                const float cosAlpha = glm::clamp((U * U + R * R - F * F) / (2.0f * U * R), -1.0f, 1.0f);
                                // u(theta) = out sin(theta) - up cos(theta); cos(beta) = u . d/R = a sin + b cos
                                const float a = glm::dot(d, outDir) / R;
                                const float b = -d.y / R;
                                const float hyp = std::sqrt(a * a + b * b);
                                if (hyp > 1.0e-4f && cosAlpha <= hyp) {
                                    const float psi = std::atan2(b, a);
                                    const float thetaMax = glm::pi<float>() - std::asin(glm::clamp(cosAlpha / hyp, -1.0f, 1.0f)) - psi;
                                    reachOutDeg = std::min(kHandLayElbowOutDeg, glm::degrees(thetaMax) - kHandLayElbowReachMarginDeg);
                                } else {
                                    reachable = false; // (no abduction in that plane reaches the target: leave the arm alone)
                                }
                            }
                        }
                        if (reachable && reachOutDeg > 0.0f && std::abs(outPerDialDeg) > 1.0e-5f && upperLen > 1.0e-4f) {
                            // (The dial's positive side is the channel moving by sign(fullDeg): the channel's
                            // direction that takes the elbow OUT is that sign times the sweep's; a degree of
                            // channel is a degree of arm, as near as the swing is a rotation about the socket.)
                            const float chanSign = (outPerDialDeg > 0.0f ? 1.0f : -1.0f) * (dial.fullDeg < 0.0f ? -1.0f : 1.0f);
                            // (OUT, never in — 2026-12-04; IK_JS_AKIMBO_PULLS_IN is the A/B. The reach is the
                            // abduction in the lateral plane and the arm's angle from straight down is any
                            // direction's: an elbow held forward read as "13 degrees out with 1 of reach", the
                            // reference asked it 12 degrees IN, the arm coming in moved the reach under zero,
                            // the rule let go, the arm went back out and the rule took hold again — three ticks
                            // on, three off, the elbow 3-5mm a tick for as long as a hand was held at the hip
                            // with the mouse still. An arm already as far out as it can reach is left alone.)
                            static const bool kAkimboPullsIn = std::getenv("IK_JS_AKIMBO_PULLS_IN") != nullptr; // A/B probe
                            const float needDeg = kAkimboPullsIn ? reachOutDeg - outNowDeg : std::max(0.0f, reachOutDeg - outNowDeg);
                            m_jsAkimboBone = socket;
                            m_jsAkimboAxis = dial.axis;
                            m_jsAkimboRefDeg = m_boneEuler[static_cast<std::size_t>(socket)][dial.axis] + chanSign * needDeg;
                            m_jsAkimboEase = std::min(1.0f, akimboEaseBefore + kHandLayElbowEaseStep);
                            m_jsAkimboShare = lay * lateralShare * hipBand * m_jsAkimboEase;
                            if (kHandLayTrace) {
                                std::fprintf(stderr, "[js-lay] akimbo: %s's %s axis %d at %.1f (upper arm %.1f deg out, reach %.1f, %+.4f m/deg out) -> ref %.1f, share %.2f (ease %.2f)",
                                             m_boneNames[hnode].c_str(), m_boneNames[static_cast<std::size_t>(socket)].c_str(), dial.axis,
                                             m_boneEuler[static_cast<std::size_t>(socket)][dial.axis], outNowDeg, reachOutDeg, outPerDialDeg, m_jsAkimboRefDeg, m_jsAkimboShare, m_jsAkimboEase);
                                std::fputc(10, stderr);
                            }
                        }
                    }
                }
                // The fingers' heading ACROSS the surface: where they point now, projected onto it
                // (pointing straight into or out of it, the palm's own direction across instead; a
                // hand that is degenerate both ways takes any tangent).
                glm::vec3 h = now * f;
                h -= nOut * glm::dot(h, nOut);
                if (glm::length(h) < 0.2f) {
                    h = now * palm;
                    h -= nOut * glm::dot(h, nOut);
                }
                if (glm::length(h) < 0.2f) {
                    h = glm::cross(nOut, glm::vec3(0.0f, 1.0f, 0.0f));
                    if (glm::length(h) < 0.2f) {
                        h = glm::cross(nOut, glm::vec3(1.0f, 0.0f, 0.0f));
                    }
                }
                h = glm::normalize(h);
                const glm::mat3 local(f, palm, glm::cross(f, palm));
                static const bool kPalmOnly = std::getenv("IK_JS_HAND_LAY_PALM_ONLY") != nullptr; // A/B probe
                // (While the lay is under kHandLayEngage the start rotation and the side are re-read every
                // tick: the rows are all but weightless there, and an ease that ran on from a stale start
                // stood at the full lie by the time they came in — see the tuning note.)
                if (!m_jsHandLayValid || lay < kHandLayEngage) {
                    m_jsHandLayValid = lay >= kHandLayEngage;
                    m_jsHandLayFrom = now;
                    m_jsHandLayEase = 0.0f;
                    // THE SIDE, by the forearm's TWIST ROOM (kHandLayBackMarginDeg): the elbow is the
                    // first fold joint up from the wrist, the forearm's axis runs from it to the wrist,
                    // and each side's lie asks a rotation of the hand whose part about that axis is
                    // pronation the twist channels between the wrist and the elbow must have room for.
                    static const double kBackMargin = envOr("IK_JS_HANDLAYBACKMARGIN", kHandLayBackMarginDeg);
                    int elbow = -1;
                    {
                        const int junction = rig.limbJunction(effector);
                        for (int cur = m_bones[hnode].parent; cur >= 0 && cur != root && cur != junction;
                             cur = m_bones[static_cast<std::size_t>(cur)].parent) {
                            if (foldAxisOf(cur) >= 0) {
                                elbow = cur;
                                break;
                            }
                        }
                    }
                    const int       hpar = m_bones[hnode].parent;
                    const glm::vec3 wristAt(m_poseGlobal[hnode][3]);
                    const glm::vec3 elbowAt(m_poseGlobal[static_cast<std::size_t>(elbow >= 0 ? elbow : (hpar >= 0 ? hpar : effector))][3]);
                    glm::vec3       forearm = wristAt - elbowAt;
                    float           need[2] = {0.0f, 0.0f};
                    float           room[2] = {0.0f, 0.0f};
                    float           deficit[2] = {0.0f, 0.0f};
                    if (glm::length(forearm) > 1.0e-4f) {
                        forearm = glm::normalize(forearm);
                        for (int side = 0; side < 2; ++side) {
                            const glm::vec3 ln = -nOut * (side == 0 ? 1.0f : -1.0f);
                            const glm::mat3 worldSide(h, ln, glm::cross(h, ln));
                            const glm::mat3 lieSide = worldSide * glm::transpose(local);
                            glm::quat       dq = glm::normalize(glm::quat_cast(lieSide * glm::transpose(now)));
                            if (dq.w < 0.0f) {
                                dq = -dq;
                            }
                            const float     ang = 2.0f * std::acos(glm::clamp(dq.w, -1.0f, 1.0f));
                            const glm::vec3 dv(dq.x, dq.y, dq.z);
                            const glm::vec3 ax = glm::length(dv) > 1.0e-6f ? glm::normalize(dv) : glm::vec3(0.0f);
                            const float     twist = glm::degrees(ang * glm::dot(ax, forearm)); // signed, about the forearm
                            float           have = 0.0f;
                            for (int cur = hpar; cur >= 0; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
                                const std::size_t cb = static_cast<std::size_t>(cur);
                                const int         a = cb < m_jsTwistAxis.size() ? m_jsTwistAxis[cb] : -1;
                                if (a >= 0) {
                                    const Bone& bone = m_bones[cb];
                                    // (the channel's axis as it stands: the rotation-order prefix applied)
                                    const glm::mat3 prefix = channelPrefix(cb, a);
                                    glm::vec3 e(0.0f);
                                    e[a] = 1.0f;
                                    const int       cpar = bone.parent;
                                    const glm::mat3 parentRot = cpar >= 0 ? glm::mat3(m_poseGlobal[static_cast<std::size_t>(cpar)]) : glm::mat3(1.0f);
                                    const glm::vec3 axisWorld = parentRot * glm::mat3(bone.orient) * prefix * e;
                                    const float     along = glm::dot(axisWorld, forearm);
                                    if (std::abs(along) > 0.5f) {
                                        const bool  positive = twist * along > 0.0f;
                                        const float at = m_boneEuler[cb][a];
                                        const float channelRoom = !bone.rotLimited[a] ? 360.0f : (positive ? bone.rotMax[a] - at : at - bone.rotMin[a]);
                                        have += std::max(channelRoom, 0.0f) * std::abs(along);
                                    }
                                }
                                if (cur == elbow) {
                                    break;
                                }
                            }
                            need[side] = twist;
                            room[side] = have;
                            deficit[side] = std::max(0.0f, std::abs(twist) - have);
                        }
                    }
                    // In front of the body the palm is preferred, behind it the back of the hand.
                    const glm::vec3& forward = s.fore;
                    const bool      behind = glm::dot(T - glm::vec3(m_poseGlobal[static_cast<std::size_t>(root)][3]), forward) < -0.05f * scale;
                    const int       preferred = behind ? 1 : 0;
                    const int       other = 1 - preferred;
                    const int       chosen = (kPalmOnly || deficit[preferred] <= deficit[other] + static_cast<float>(kBackMargin)) ? preferred : other;
                    m_jsHandLaySide = chosen == 0 ? 1.0f : -1.0f;
                    if (kPalmOnly) {
                        m_jsHandLaySide = 1.0f;
                    }
                    if (kHandLayTrace) {
                        std::fprintf(stderr, "[js-lay] %s enters the band on %s-%s%s: palm needs %.0f deg of forearm twist (room %.0f), the back %.0f (room %.0f) -> %s\n",
                                     m_boneNames[hnode].c_str(), m_boneNames[static_cast<std::size_t>(bestA)].c_str(),
                                     m_boneNames[static_cast<std::size_t>(bestB)].c_str(), behind ? " (behind the body)" : "",
                                     need[0], room[0], need[1], room[1], m_jsHandLaySide > 0.0f ? "palm" : "back");
                    }
                }
                // (The back of the hand on the surface: the palm faces OUT along the normal, and the
                // fingers' line is mirrored across it so the frame stays right-handed.)
                const glm::vec3 lieNormal = -nOut * m_jsHandLaySide;
                const glm::mat3 world(h, lieNormal, glm::cross(h, lieNormal));
                glm::mat3       lieRot = world * glm::transpose(local);
                // ON THE HEAD THE HAND IS TIPPED DOWN ONTO THE SKIN (2026-12-07; kHandLayHeadTip*;
                // IK_JS_HAND_LAY_HEAD_LEVEL is the A/B). The lie turns the palm to FACE the skin; on a
                // ball a hand's length across that is not the same as lying on it. On top of the head
                // the forearm rests against the head and holds the wrist up by its own thickness, and
                // a hand held level from there hung a centimetre over the crown, the whole of it, on
                // every stroke. So the lie is tipped about the hand's own cross axis by the angle that
                // takes the middle of the palm — where it would be with the hand level, half way out
                // along the fingers' heading from the wrist — down onto the skin under it: a function
                // of the wrist's place and the heading, never of how far the hand has tipped already
                // (read off the hand as it is, the tip would undo itself as it was made). The palm's
                // side only, and no more than kHandLayHeadTipMostDeg.
                static const bool  kHeadLevel = std::getenv("IK_JS_HAND_LAY_HEAD_LEVEL") != nullptr; // A/B probe
                static const float kTipClear = envOr("IK_JS_HANDLAYHEADTIPCLEAR", kHandLayHeadTipClear);
                if (!kHeadLevel && m_jsHandLaySide > 0.0f && bestA >= 0 && rig.skinIsHeads(bestA) && s.skinPos.size() == n && s.skinRot.size() == n) {
                    const float     reach = kHandLayHeadTipAt * glm::length(fingers);
                    const glm::vec3 middle = glm::vec3(m_poseGlobal[hnode][3]) + h * reach;
                    glm::vec3       onSkin(0.0f), outward(0.0f);
                    float           off = 0.0f;
                    if (reach > 1.0e-3f) {
                        // (NO SKIN WITHIN A FIELD'S REACH of the palm's middle — five centimetres or
                        // so — is a palm FURTHER off than that, where the tip has long reached its
                        // most: read as "no tip", a hand wrapped round the side of the neck, its
                        // middle 44-48mm off the skin, lost all twenty degrees in the tick the
                        // reading failed and had them back in the next, and never came to rest.
                        // Where there IS skin in reach and it is not the head's to read — the palm's
                        // middle over the chest under a chin, or under the skin — there is nothing
                        // to tip onto.)
                        const bool  read = rig.skinOverHeadPoint(middle, s.skinPos, s.skinRot, onSkin, outward, off);
                        float       dAny = 0.0f;
                        glm::vec3   outAny(0.0f);
                        const bool  far = !read && !rig.skinDistanceToTrunk(middle, s.skinPos, s.skinRot, dAny, outAny, nullptr, true);
                        const float most = glm::radians(kHandLayHeadTipMostDeg);
                        const float tipped = read ? glm::clamp(std::atan2(off - kTipClear * scale, reach), 0.0f, most) : far ? most : 0.0f;
                        if (tipped > 1.0e-4f) {
                            lieRot = glm::mat3(glm::rotate(glm::mat4(1.0f), tipped, glm::normalize(glm::cross(nOut, h)))) * lieRot;
                            if (kHandLayTrace) {
                                std::fprintf(stderr, "[js-lay] on the head: the palm's middle would stand %.1fmm off the skin with the hand level -> tipped %.1f deg onto it",
                                             off * 1000.0f, glm::degrees(tipped));
                                std::fputc(10, stderr);
                            }
                        }
                    }
                }
                if (m_jsHandLayEase < 1.0f) {
                    static const float kLayStep = envOr("IK_JS_HANDLAYSTEP", kHandLayTurnStepDeg);
                    const float        step = kLayStep * lay; // (the ease advances WITH the lay)
                    const LeadingEase  ends = advanceLeadingEase(m_jsHandLayFrom, lieRot, now, step, m_jsHandLayEase);
                    lieRot = glm::mat3_cast(glm::slerp(ends.from, ends.to, m_jsHandLayEase));
                }
                lieRot = capPalmLead(now, lieRot); // (never more than kPalmLeadDeg ahead of the hand)
                static const double kPitch = envOr("IK_JS_HANDLAYPITCH", kHandLayPitchWeight);
                static const double kLevel = envOr("IK_JS_HANDLAYLEVEL", kHandLayLevelWeight);
                static const double kHeading = envOr("IK_JS_HANDLAYHEADING", kHandLayHeadingWeight);
                JointOrientationTask lie;
                lie.bone = effector;
                lie.target = glm::dmat3(lieRot);
                lie.perAxis = true;
                const glm::dvec3 up(nOut);
                const glm::dvec3 fore(h);
                lie.frame = glm::dmat3(glm::cross(up, fore), up, fore);
                lie.axisWeights = glm::dvec3(kPitch, kHeading, kLevel) * static_cast<double>(lay);
                // THE LIE ON THE HEAD RIDES THE HEAD (2026-12-07; IK_JS_HAND_LAY_RIDES_NOTHING is the
                // A/B). The palm's lie is an orientation AGAINST THE SKIN, and the head's skin turns
                // with the head; held to a direction in the room, a wrist that had run out left the
                // rows unmet, and a tilt of the whole trunk — which turns the hand and the head alike —
                // was credited with turning the palm onto its lie: a hand laid on top of the head
                // leaned the trunk back and to the side, the head 3cm (3mm with the lay off). The
                // rows' target and frame turn with the head inside the solve, so only what turns the
                // hand AGAINST the head answers them. (The trunk's own surfaces — a hip, the chest,
                // the belly — are read as they were: what a lay there asks of the trunk is in every
                // hand-lay gate of the reference rigs.)
                static const bool kLayRidesNothing = std::getenv("IK_JS_HAND_LAY_RIDES_NOTHING") != nullptr; // A/B probe
                const bool onHeadSkin = bestA >= 0 && rig.skinIsHeads(bestA) && rig.headNode() >= 0 && rig.headNode() != effector &&
                                        !boneUnder(effector, rig.headNode());
                if (!kLayRidesNothing && onHeadSkin) {
                    lie.rideBone = rig.headNode();
                    lie.rideShare = 1.0;
                }
                problem.orientations.push_back(lie);
                if (kHandLayTrace) {
                    const glm::vec3 palmNow = now * palm;
                    std::fprintf(stderr, "[js-lay] %s on %s-%s (%s): gap %.1fmm speed %.1fmm/tick lay %.2f ease %.2f side-to-surface %.0f deg\n",
                                 m_boneNames[hnode].c_str(), m_boneNames[static_cast<std::size_t>(bestA)].c_str(),
                                 m_boneNames[static_cast<std::size_t>(bestB)].c_str(), m_jsHandLaySide > 0.0f ? "palm" : "back",
                                 bestGap * 1000.0f, speed * 1000.0f, lay, m_jsHandLayEase,
                                 glm::degrees(std::acos(glm::clamp(glm::dot(palmNow * m_jsHandLaySide, -nOut), -1.0f, 1.0f))));
                }
            }
        }
    }
    if (!handLaid) {
        m_jsHandLayValid = false; // (the hand has left the band: the next approach eases from where it then is)
    }
}

/// The CURSOR's row and its company: THE GROUP's secondary cursors, the hips drawn under a rising trunk,
/// the sway's level chest, a slid foot's sole, a hand slid along the floor (ikHandSlideRows), a hand laid
/// on the body (ikHandLayRows), a suspended body's hang.
void Armature::ikCursorRows(IkSolveScratch& s) {
    IkRig& rig = s.rig;
    const std::size_t n = s.n;
    const int root = s.root;
    const int effector = s.effector;
    const glm::vec3* const dragTarget = s.dragTarget;
    const glm::vec3* const holdTarget = s.holdTarget;
    const float& rising = s.rising;
    const float& risen = s.risen;
    int& swayChest = s.swayChest;
    const float& legScale = s.legScale;
    const float& footFloor = s.footFloor;
    const float& slide = s.slide;
    bool& kneeDrag = s.kneeDrag;
    glm::vec3& kneeGoal = s.kneeGoal;
    bool& elbowDrag = s.elbowDrag;
    glm::vec3& elbowGoal = s.elbowGoal;
    JointSolver::Problem& problem = s.problem;
    std::vector<char>& pinned = s.pinned;

    // RISING by the TRUNK (the chest, the head pulled up out of a low pose): the HIPS are drawn
    // under the grabbed joint — where they sit under it in a standing body, turned to the figure's
    // heading; from where they were when the drag began, by the rise — and balance stands down as
    // they are, exactly as it does under a pelvis drag: the user is taking the BODY somewhere.
    // Left to infer the hips from the cursor, the contacts and balance, the solve had no good
    // answer: the knees' support went in one tick and balance hauled the hips back faster than the
    // chest moved (the spine crushed between them, twisting); kept as supports they let the hips
    // drift 15cm forward under an arched back; and whichever way the support was handled, some
    // generation stood up bowed, short of the cursor, or not at all. Dragged by the HIP the same
    // figure had always got up cleanly on every rig — so that is what a rising trunk drag now is.
    static const bool kNoUnder = std::getenv("IK_JS_NO_HIPS_UNDER") != nullptr; // A/B probe
    s.trunkRise = !kNoUnder && rising > 0.0f && effector != root && rig.effectorIsTrunk() &&
                  dragTarget != nullptr;
    const bool& trunkRise = s.trunkRise;
    if (trunkRise) {
        const glm::vec3 upright =
            glm::mat3_cast(glm::angleAxis(m_jsRootHeading, glm::vec3(0.0f, 1.0f, 0.0f))) *
            (m_ikBindPos[static_cast<std::size_t>(effector)] - m_ikBindPos[static_cast<std::size_t>(root)]);
        JointPositionTask under;
        under.bone = root;
        under.target = glm::dvec3(*dragTarget - glm::mix(m_jsStartGrabFromRoot, upright, risen));
        under.weight = kEffectorWeight;
        under.huber = kEffectorPull * static_cast<double>(rising) / (2.0 * kEffectorWeight);
        problem.positions.push_back(under);
    }

    // The cursor (a drag tick) or the released joint held where it was let go (the settle).
    s.goal = dragTarget != nullptr ? dragTarget : holdTarget;
    const glm::vec3*& goal = s.goal;
    s.goalTask = problem.positions.size();
    std::size_t& goalTask = s.goalTask;
    if (goal != nullptr && !pinned[static_cast<std::size_t>(effector)]) {
        JointPositionTask task;
        task.bone = effector;
        task.target = glm::dvec3(kneeDrag ? kneeGoal : elbowDrag ? elbowGoal : *goal);
        m_jsSolveGoal = glm::vec3(task.target);
        task.weight = kEffectorWeight;
        // A PELVIS drag pulls harder: the user is placing the body itself, and what stops the
        // hip is the legs running out (the hard ball pins), not a posture preference.
        // (A trunk joint's drag keeps the hand's pull. The pelvis's fivefold was tried for it: a
        // crouching figure's chest reached no further once its real blockers were gone — the
        // pelvis's prices under a hinge, the spine's S-curve — a slouched head raised 15cm went
        // 6cm up onto her toes, and with a foot pinned a far chest drag turned the planted one
        // 10-12 degrees.)
        task.huber = kCursorPull * (effector == root ? kCursorRootPull : 1.0) / (2.0 * kEffectorWeight);
        // THE TARGET RIDES THE HEAD (2026-12-07; IK_JS_TARGET_RIDES_NOTHING is the A/B). A hand's
        // target that the head's own skin holds back is a place ON THE HEAD — the drag's target put
        // out of that skin (IkRig::clampOutOfSkin) — and it goes where the head goes. The row took
        // it for a place in the room: with the hand at the brow and its place on the crown behind
        // it, a lean of the whole trunk BACKWARD carries the hand toward that place for the length
        // of one step — the cheapest thing in the model, the trunk moving 0.3mm for every unit of
        // the cursor's pull — and the next tick's place is read off the head where the lean has
        // left it: she walked herself over backward a tick at a time, the head 4-6cm back and the
        // hand slid down onto the forehead (the hand taken to the top of the head in one stroke:
        // nine of twelve strokes a centimetre or two apart, where all twelve passed while one
        // rounded shape that the forearm could pass through stood for the head). The row's target
        // rides the head by the share the walk's answer is the head's (m_jsTargetRide): a channel
        // that carries the hand and the head alike then does nothing for the row, and what brings
        // the hand to its place is the arm.
        static const bool kTargetRidesNothing = std::getenv("IK_JS_TARGET_RIDES_NOTHING") != nullptr; // A/B probe
        if (!kTargetRidesNothing && m_jsTargetRide > 1.0e-3f && dragTarget != nullptr && !kneeDrag && !elbowDrag && rig.headNode() >= 0 &&
            rig.headNode() != effector && !boneUnder(effector, rig.headNode())) {
            task.rideBone = rig.headNode();
            task.rideShare = static_cast<double>(m_jsTargetRide);
        }
        problem.positions.push_back(task);
    } else {
        goalTask = static_cast<std::size_t>(-1);
    }
    // THE GROUP's secondaries (2026-10-27): one row each on its own target — where it stood at the
    // press, carried by the cursor's displacement (Armature::updateGroupTargets) — at the cursor
    // row's weight and bounded pull: with every grabbed joint on its target the pose is the one
    // the posture model finds for them together, and a target out of reach draws its limb only
    // until the posture's gradient matches the pull, as the primary's does.
    for (std::size_t i = 0; i < s.secondaries.size(); ++i) {
        const int sec = s.secondaries[i];
        if (goal == nullptr || sec < 0 || static_cast<std::size_t>(sec) >= n || i >= m_jsGroupTargetValid.size() ||
            !m_jsGroupTargetValid[i] || pinned[static_cast<std::size_t>(sec)]) {
            continue;
        }
        JointPositionTask task;
        task.bone = sec;
        task.target = glm::dvec3(m_jsGroupTargets[i]);
        task.weight = kEffectorWeight;
        task.huber = kCursorPull * (sec == root ? kCursorRootPull : 1.0) / (2.0 * kEffectorWeight);
        problem.positions.push_back(task);
    }

    // The hip sway's CHEST: level (its roll about the fore axis), as the drag found it. (Its HEADING
    // under THE STRIDE TURNS THE HIPS is held by the spine's twist REFERENCES, ikPostureDofs — not by
    // a row here: a 1000/rad^2 heading row tipped a standing knee off its saddle, a 67mm pop.)
    if (swayChest >= 0 && static_cast<std::size_t>(swayChest) < m_jsStartRot.size()) {
        static const double kChestLevel = envOr("IK_JS_SWAYCHEST", kSwayChestLevelWeight);
        const glm::dvec3 lateral(s.lateral);
        const glm::dvec3 up(0.0, 1.0, 0.0);
        JointOrientationTask level;
        level.bone = swayChest;
        level.target = glm::dmat3(m_jsStartRot[static_cast<std::size_t>(swayChest)]);
        level.perAxis = true;
        level.frame = glm::dmat3(lateral, up, glm::cross(lateral, up));
        level.axisWeights = glm::dvec3(0.0, 0.0, kChestLevel);
        problem.orientations.push_back(level);
    }

    // A sliding foot's SOLE: held as the drag found it (a foot that began in the air comes down
    // FLAT, its heading kept), softly, by the slide — so the ankle gives as the leg swings out
    // over it. Riding its shin rigidly, a foot slid 40cm sideways stood on its inner edge, and one
    // taken 45cm back stopped 3cm short of the floor: its toes, pointing down the leg's line,
    // reached the floor first.
    if (slide > 0.0f && goalTask != static_cast<std::size_t>(-1)) {
        const std::size_t e = static_cast<std::size_t>(effector);
        // The foot's fore axis at bind: toward the middle of its subtree's leaves (the toe tips).
        glm::vec3 tips(0.0f);
        int tipCount = 0;
        std::vector<int> stack(m_children[e].begin(), m_children[e].end());
        while (!stack.empty()) {
            const int b = stack.back();
            stack.pop_back();
            if (m_children[static_cast<std::size_t>(b)].empty()) {
                tips += m_ikBindPos[static_cast<std::size_t>(b)];
                ++tipCount;
            }
            stack.insert(stack.end(), m_children[static_cast<std::size_t>(b)].begin(),
                         m_children[static_cast<std::size_t>(b)].end());
        }
        glm::vec3 bindFore = tipCount > 0 ? tips / static_cast<float>(tipCount) - m_ikBindPos[e] : glm::vec3(0.0f);
        bindFore.y = 0.0f;
        if (glm::length(bindFore) > 1.0e-4f) {
            const glm::vec3 lateralLocal = glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), bindFore));
            glm::mat3 target = m_jsEffectorStartRot;
            const float slideAtStart =
                1.0f - glm::smoothstep(kSlideBandFrom * legScale, kSlideBandGone * legScale, m_jsEffectorStartPos.y - footFloor);
            glm::quat level;
            if (slideAtStart < 1.0f && flatKeepingHeading(target, lateralLocal, level)) {
                target = glm::mat3_cast(glm::slerp(level, glm::quat_cast(target), slideAtStart));
            }
            // THE SOLE TURNS FLAT AS THE FOOT COMES DOWN (2026-09-25; IK_JS_NO_SOLE_EASE): the
            // hold's target is eased from the rotation the slide FOUND the foot at — the tick the
            // target came within the slide's band — toward its flat target at kSoleTurnStepDeg a
            // tick, and the ease only ever LEADS (a foot already further along is met there). A
            // foot lifted and carried on a taut leg rides its shin, 50 degrees from flat (once the
            // weight shift took the hips over the standing foot, a foot carried 35cm sideways
            // stood 57cm outside its socket); the hold, at a fiftieth of its weight already
            // twenty times the ankle's posture term, flipped it flat in two ticks: 85mm at a toe,
            // on four of the newest generation's characters and the reference rig alike.
            static const bool kNoSoleEase = std::getenv("IK_JS_NO_SOLE_EASE") != nullptr; // A/B probe
            if (!kNoSoleEase) {
                if (!m_jsSoleEaseValid) {
                    m_jsSoleEaseFrom = glm::mat3(m_poseGlobal[e]);
                    m_jsSoleEase = 0.0f;
                    m_jsSoleEaseValid = true;
                }
                if (m_jsSoleEase < 1.0f) {
                    const LeadingEase ends = advanceLeadingEase(m_jsSoleEaseFrom, target, glm::mat3(m_poseGlobal[e]), kSoleTurnStepDeg,
                                                                m_jsSoleEase);
                    if (m_jsSoleEase < 1.0f) {
                        target = glm::mat3_cast(glm::slerp(ends.from, ends.to, m_jsSoleEase));
                        m_jsPinsEasing = true; // (the settle waits for the sole to arrive, as for a pin)
                    }
                }
            }
            const glm::dvec3 lateral = glm::normalize(glm::dvec3(target * lateralLocal));
            JointOrientationTask sole;
            sole.bone = effector;
            sole.target = glm::dmat3(target);
            sole.perAxis = true;
            sole.frame = frameSquareTo(lateral);
            sole.axisWeights = glm::dvec3(kSlidePitchW, kSlideHeadingW, kSlideRollW) * static_cast<double>(slide);
            problem.orientations.push_back(sole);
        }
    }

    ikHandSlideRows(s); // A HAND SLID ALONG THE FLOOR
    ikHandLayRows(s);   // A HAND LAID ON THE BODY

    // SUSPENDED (IkRig::suspended: a sustained beyond-reach lift released the feet): the root
    // HANGS the grab-to-root chain length below the cursor, so the body dangles under the
    // raised arm; without it the posture term simply floated the figure up with its arm at its
    // side. Lowered back, the feet meet the floor's rows and the rig lands them (takeLanded).
    if (rig.suspended() && dragTarget != nullptr && effector != root) {
        // ... WHILE ONE OF THE USER'S PINS HOLDS, BELOW THE GRAB ITSELF (2026-12-03; IK_JS_HANG_UNDER_CURSOR
        // is the A/B: the row as it was). The cursor's own row is bounded; this one is not, and a body
        // that hangs from the cursor AND from a pinned hand follows the cursor only as far as that arm
        // reaches. Past it the root was still asked straight below the cursor, and came up under a grab
        // that could not: the hips hauled up to the chest's height, the trunk folded double. (The rig's
        // lift-off test refuses a lift the pins have no room for at all — IkRig::updateSuspension; this
        // is the cursor going on once she hangs.)
        //   - A TRUNK joint's grab (the chest, the neck, the head) gets NO hang row: the root is under
        //     it already, the trunk keeps its shape by its posture terms, and the body rises with the
        //     grab as one piece until a pinned arm runs out — hands pinned overhead and the chest
        //     pulled 40cm up is a pull-up of 34cm, every joint of the trunk travelling alike.
        //   - A LIMB's grab keeps the row, the root hung below where the grabbed joint IS (the pose
        //     the last solve left) instead of below the cursor: the same place wherever the grab keeps
        //     up, and a body that stops where its pins stop it.
        // (The second form for the trunk too, IK_JS_HANG_TRUNK_WITH_PINS, was tried first: a row that
        // trails the grab by a tick is a brake on the rise — the pull-up came up 1.5mm a tick, 16cm
        // of its 34 by the end of a second's hold.)
        static const bool kHangUnderCursor = envSet("IK_JS_HANG_UNDER_CURSOR");  // A/B probe: as before 2026-12-03
        static const bool kHangTrunkToo = envSet("IK_JS_HANG_TRUNK_WITH_PINS"); // A/B probe: the rejected variant
        glm::dvec3 anchor(*dragTarget);
        bool       userPinHolds = false;
        if (!kHangUnderCursor && static_cast<std::size_t>(effector) < m_jsPositionsBuf.size()) {
            for (std::size_t p = 0; p < rig.pins().size() && !userPinHolds; ++p) {
                userPinHolds = rig.pinIsUser(p);
            }
            if (userPinHolds) {
                anchor = glm::dvec3(m_jsPositionsBuf[static_cast<std::size_t>(effector)]);
            }
        }
        if (!userPinHolds || kHangTrunkToo || !rig.trunkEffector()) {
            JointPositionTask hang;
            hang.bone = root;
            hang.target = anchor - glm::dvec3(0.0, rig.suspendHang(), 0.0) + glm::dvec3(m_jsHangDeficit);
            hang.weight = kSuspendHangWeight;
            problem.positions.push_back(hang);
        }
    }
}

} // namespace pose
