// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureikhangrelax.cpp
 * @brief IDLE ARMS HANG, below the shoulder — what the hang (hangIdleArms, armatureikhang.cpp)
 *        does to the rest of an arm it has: THE ELBOW SOFTENS (softenHangElbows: the idle bend,
 *        the stride's bend, the soften as the hand nears the floor), THE WRIST RELAXES once a
 *        hand that was on the floor has lifted (relaxLiftedWrists), and IDLE HANDS RELAX — the
 *        fingers of an unposed hanging hand curl, and open again as the hand comes down on the
 *        floor (relaxIdleFingers).
 *
 * Each is forward kinematics on bones the solve does not have, at a bounded pace, on the pose as
 * the solve left it; each marks the bones it turned (m_jsPostStepTurned / m_jsPostStepEuler:
 * where the solve's references pick them up if it takes the arm over, and what balance puts
 * back — armatureikpost.cpp). The numbers are armatureikhang_detail.h. Qt-free (std + GLM).
 */

#include "armature.h"
#include "armatureikhang_detail.h" // the hang's tuning constants
#include "armatureiksolvetuning.h"  // kArmLandSoften*

#include "ikrig.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace pose {

/// The hand's lowest part over the floor (world height, m): the wrist and every joint below it,
/// each against its own floor clearance — as the hang's own floor stop reads it. What the elbow's
/// soften and the fingers' opening both ask as a hand comes down.
float Armature::handLowestOverFloor(int wrist) const {
    const IkRig&      rig = *m_ikRig;
    const std::size_t n = m_bones.size();
    float             lowest = 1.0e9f;
    for (std::size_t i = static_cast<std::size_t>(wrist); i < n; ++i) { // (children follow parents in the bone order)
        if (boneUnder(static_cast<int>(i), wrist)) {
            lowest = std::min(lowest, m_poseGlobal[i][3].y + m_transform[3][1] - rig.floorClearance(static_cast<int>(i)));
        }
    }
    return lowest;
}

/// THE ELBOW SOFTENS as the hand nears the floor, and bends with the forward swing. True if an elbow turned.
bool Armature::softenHangElbows(const std::vector<float>& swings) {
    const IkRig&      rig = *m_ikRig;
    bool changed = false;
    // THE ELBOW SOFTENS as the hand nears the floor (kArmLandSoftenDeg): by the fingertip's height
    // over its clearance, eased. Only ever MORE flexion than the drag found, and given back as the
    // hand comes away again. (... and the FORWARD-swung arm's elbow flexes with its swing, up to
    // kArmSwingElbowDeg: a walker's leading arm is bent, the trailing one straight.)
    static const bool kNoSoften = std::getenv("IK_ARM_HANG_NO_SOFTEN") != nullptr; // A/B probe
    // IDLE ELBOWS SOFTEN (kArmIdleElbowDeg, 2026-11-02; IK_ARM_HANG_NO_IDLE_ELBOW): an arm the hang
    // OWNS (HangArm::elbowOurs) bends kArmIdleElbowDeg at the elbow, at kArmIdleElbowStepDeg a
    // tick, the way an idle hand's fingers curl -- a relaxed arm hangs with a soft elbow, and every
    // hanging arm in every gallery shot was dead straight, a mannequin's. The landing's soften and
    // the stride's bend still win where they ask MORE; and for an owned elbow the flexion the drag
    // found is NO floor, so the stride's 18 degrees relax back to the idle bend as the stance
    // closes (a posed elbow keeps its bend, as ever). Balance is blind to it as to the whole hang.
    static const bool kNoIdleElbow = std::getenv("IK_ARM_HANG_NO_IDLE_ELBOW") != nullptr; // A/B probe
    struct ElbowSoft {
        const HangArm* arm;
        std::size_t    e;           // the elbow bone
        float          before;      // its fold channel as the solve left it
        float          delta;       // the soften's whole ask (channel units)
        float          fraction;    // how much of it the stop lets through
        float          depthBefore; // how deep the forearm stood in the volumes before
    };
    std::vector<ElbowSoft> softs;
    for (const HangArm& arm : m_jsHangArms) {
        if (arm.hand < 0 || hangArmHeld(arm)) {
            continue;
        }
        const std::size_t ai = static_cast<std::size_t>(&arm - m_jsHangArms.data());
        const float       swingShare = ai < swings.size() ? glm::clamp(swings[ai] / kArmSwingMaxDeg, 0.0f, 1.0f) : 0.0f;
        const float       swingWanted = kArmSwingElbowDeg * swingShare;
        const float       idleWanted = (kNoIdleElbow || !arm.elbowOurs) ? 0.0f : kArmIdleElbowDeg;
        if (kNoSoften && swingWanted <= 0.0f && idleWanted <= 0.0f) {
            continue;
        }
        const float       lowest = handLowestOverFloor(arm.hand);
        const float       scale = rig.sizeScale();
        const float       landWanted = kNoSoften ? 0.0f : kArmLandSoftenDeg * (1.0f - glm::smoothstep(0.02f * scale, kArmLandSoftenFrom * scale, lowest));
        const float       wanted = std::max({landWanted, swingWanted, idleWanted});
        const std::size_t e = static_cast<std::size_t>(arm.elbow);
        // (The flexion the drag FOUND is the floor of the goal for an arm that hung at the press; an
        // arm that stood on its hand — handLandedAtPress — found its bend on the floor, a strut's,
        // and once the hand lifts it hangs straight: folded back to the strut's 71 degrees at the
        // soften's pace, a figure kneeling up off a sphinx hung her forearms up like paws.)
        // (... and NO floor at all for an elbow the hang owns: what the hang bent, the hang may
        // straighten -- the stride's bend relaxes back to the idle one as the stance closes.)
        const float       found = (arm.handLandedAtPress || arm.elbowOurs) ? 0.0f : pressEuler(e)[arm.foldAxis] * arm.foldSign; // (its flexion as the drag found it: at the PRESS — re-based by a lift-off, the soften's own bend became its floor)
        const float       now = m_boneEuler[e][arm.foldAxis] * arm.foldSign;
        const float       goal = std::max(found, wanted);
        // (The idle bend comes in at its own gentle pace; the landing's and the stride's bends come at
        // theirs, and so does every STRAIGHTENING -- a released strut arm straightens toward the idle
        // bend as fast as it straightened to nothing before: at the gentle pace two hands released
        // a few ticks apart were still 40mm lopsided at the end of the third generation's rise.)
        const float       pace = (goal < now || wanted > idleWanted) ? kArmLandSoftenStepDeg : kArmIdleElbowStepDeg;
        const float       next = now + glm::clamp(goal - now, -pace, pace);
        if (std::abs(next - now) > 1.0e-3f) {
            softs.push_back({&arm, e, m_boneEuler[e][arm.foldAxis], next * arm.foldSign - m_boneEuler[e][arm.foldAxis], 1.0f, 0.0f});
        }
    }
    // THE STOP (2026-11-02): the soften is FK of the forearm and stops at the body volumes as every FK
    // turn does (the hang's turn, a Transform dial) -- ORDER-INDEPENDENTLY, the hang stop's way: each
    // arm's fraction is measured against the pose as the solve left it (the arm put back before the
    // next is measured), all are applied, and two forearms that have turned INTO each other give way
    // together. Unstopped, the released arms of the third generation's all-fours rise bent their
    // forearms into each other under the chest, and the hang's own stop then blocked one arm's
    // swing and not the other's: 40mm lopsided at the hands (the symmetry gate's catch).
    const bool volumes = !rig.bodyVolumes().empty();
    const auto softTo = [&](const ElbowSoft& sft, float fraction) {
        m_boneEuler[sft.e][sft.arm->foldAxis] = sft.before + sft.delta * fraction;
        applyBoneEuler(sft.arm->elbow);
    };
    // (The bend may come no nearer than kArmIdleElbowClear of touching -- and no nearer than it stands,
    // where that is nearer already. Allowed to TOUCH, the third generation's released forearms met
    // under the chest after its all-fours rise, each hand inside the other forearm's capsule, and the
    // hang's own stop then jittered in a two-cycle at the contact whose outward turns resolved one
    // arm out and the other not: 40mm lopsided at the hands. A cosmetic bend makes no contact.)
    const auto allowOf = [](const ElbowSoft& sft) { return std::max(sft.depthBefore, -kArmIdleElbowClear); };
    for (ElbowSoft& sft : softs) {
        if (!volumes) {
            continue;
        }
        sft.depthBefore = fkVolumeDepth(sft.arm->elbow, false);
        softTo(sft, 1.0f);
        if (fkVolumeDepth(sft.arm->elbow, false) > allowOf(sft)) {
            float lo = 0.0f;
            float hi = 1.0f;
            for (int k = 0; k < 8; ++k) {
                const float mid = 0.5f * (lo + hi);
                softTo(sft, mid);
                (fkVolumeDepth(sft.arm->elbow, false) > allowOf(sft) ? hi : lo) = mid;
            }
            sft.fraction = lo;
        }
        softTo(sft, 0.0f); // (put back: the next arm is measured against the solve's pose)
    }
    if (!softs.empty()) {
        const auto together = [&](float share) {
            for (const ElbowSoft& sft : softs) {
                softTo(sft, sft.fraction * share);
            }
            if (!volumes) {
                return true;
            }
            for (const ElbowSoft& sft : softs) {
                if (fkVolumeDepth(sft.arm->elbow, false) > allowOf(sft)) {
                    return false;
                }
            }
            return true;
        };
        if (!together(1.0f) && softs.size() > 1) {
            float lo = 0.0f;
            float hi = 1.0f;
            for (int k = 0; k < 6; ++k) {
                const float mid = 0.5f * (lo + hi);
                (together(mid) ? lo : hi) = mid;
            }
            together(lo);
            for (ElbowSoft& sft : softs) {
                sft.fraction *= lo;
            }
        }
        for (const ElbowSoft& sft : softs) {
            if (std::abs(sft.delta * sft.fraction) > 1.0e-4f) {
                if (sft.e < m_jsPostStepEuler.size()) {
                    m_jsPostStepEuler[sft.e] = m_boneEuler[sft.e];
                    m_jsPostStepTurned[sft.e] = 1;
                }
                changed = true;
            }
        }
    }
    for (const HangArm& arm : m_jsHangArms) {
        if (arm.hand < 0 || hangArmHeld(arm)) {
            continue;
        }
        if (arm.elbowOurs && static_cast<std::size_t>(arm.socket) < m_hangElbowValid.size()) {
            // (Where the hang leaves an elbow it owns is what the next press reads as still ours.)
            const std::size_t e = static_cast<std::size_t>(arm.elbow);
            m_hangElbowDeg[static_cast<std::size_t>(arm.socket)] = m_boneEuler[e][arm.foldAxis];
            m_hangElbowValid[static_cast<std::size_t>(arm.socket)] = 1;
        }
    }
    return changed;
}

/// THE WRIST RELAXES once a hand that was on the floor at the press has lifted. True if one turned.
bool Armature::relaxLiftedWrists() {
    bool changed = false;
    // THE WRIST RELAXES once a hand that was on the floor at the press is unloaded or lifted: its
    // channels ease toward neutral, kWristRelaxStepDeg a tick (within the limits). Left at its
    // posture reference - the all-fours hand, bent back 80 degrees to lie flat under a vertical
    // forearm - a hand lifted off all fours by a kneel-up hung flat, held out like a paw.
    // (Once LIFTED — the pin gone or a shadow — not once its rows have faded: the fade goes to zero
    // for a tick as a planted hand bobs under a held prone, and a wrist turned 4 degrees then
    // re-planted fought its palm rows — a 224mm pop on the newest generation; and on the rig whose
    // carpals are two contacts a hand, one faded before the other and the hands relaxed lopsided.)
    static const bool kNoWristRelax = std::getenv("IK_ARM_HANG_NO_WRIST_RELAX") != nullptr; // A/B probe
    for (const HangArm& arm : m_jsHangArms) {
        if (kNoWristRelax || arm.hand < 0 || !arm.handLandedAtPress || !hangHandLifted(arm)) {
            continue;
        }
        const std::size_t h = static_cast<std::size_t>(arm.hand);
        const Bone&       bone = m_bones[h];
        glm::vec3         next = m_boneEuler[h];
        bool              moved = false;
        for (int a = 0; a < 3; ++a) {
            const float step = glm::clamp(-next[a], -kWristRelaxStepDeg, kWristRelaxStepDeg);
            if (std::abs(step) > 1.0e-3f) {
                next[a] += step;
                if (bone.rotLimited[a]) {
                    next[a] = glm::clamp(next[a], bone.rotMin[a], bone.rotMax[a]);
                }
                moved = true;
            }
        }
        if (moved) {
            m_boneEuler[h] = next;
            applyBoneEuler(arm.hand);
            if (h < m_jsPostStepEuler.size()) {
                m_jsPostStepEuler[h] = m_boneEuler[h];
                m_jsPostStepTurned[h] = 1;
            }
            changed = true;
        }
    }
    return changed;
}

/// IDLE HANDS RELAX, and a hand coming down on the floor opens. True if a finger turned.
bool Armature::relaxIdleFingers() {
    const IkRig&      rig = *m_ikRig;
    bool changed = false;
    // IDLE HANDS RELAX (2026-09-25; IK_ARM_HANG_NO_FINGER_RELAX): the fingers of an arm that HANGS
    // — nothing has hold of it, its hand is not on the floor — and whose hand is UNPOSED (every
    // finger joint's widest channel within kFingerUnposedDeg of the bind at the press: the flat,
    // spread hand every figure imports with) curl to a relaxed hand — each finger joint's widest
    // channel to kFingerRelaxShare of its flexion side, kFingerRelaxStepDeg a tick, within the
    // limits. A POSED hand — fingers the user turned — is left as it is; a hand an earlier drag
    // relaxed is still OURS (recognised by the relaxed value itself, below) and goes on being
    // relaxed, and opened near the floor; Reset Pose flattens it, and the next drag of anything
    // relaxes it again. The
    // mannequin hands were the most visible thing left in every gallery shot once the arms hung
    // and the head stayed up: a person's idle hand is never flat with the fingers spread.
    // ... and A HAND COMING DOWN ON THE FLOOR OPENS again: a relaxed hand within kFingerOpenHeight
    // of the floor, or on it — a live contact, the dragged hand's fingertip hold — flattens at the
    // same pace (a hand put down on the floor opens onto its palm; landed on curled fingers, the
    // oldest generation's all-fours stood its wrists 113mm up where flat palms stand 90). It opens
    // as it NEARS the floor: opened only once its fingertip was held there, the fingers moved under
    // the hold and the third generation's prone popped 157mm. Only hands that are OURS — unposed at
    // the press, or at the relaxed hand an earlier drag left them with — are touched either way.
    static const bool kNoFingerRelax = std::getenv("IK_ARM_HANG_NO_FINGER_RELAX") != nullptr; // A/B probe
    for (std::size_t w = 0; !kNoFingerRelax && w < m_jsWristOf.size(); ++w) {
        if (m_jsWristOf[w] != static_cast<int>(w)) {
            continue; // a wrist only
        }
        const HangArm* hang = nullptr;
        for (const HangArm& arm : m_jsHangArms) {
            if (arm.hand == static_cast<int>(w)) {
                hang = &arm;
            }
        }
        bool onFloor = w < m_jsHandTipValid.size() && m_jsHandTipValid[w];
        {
            const std::vector<IkEffector>& pins = rig.pins();
            for (std::size_t p = 0; p < pins.size() && !onFloor; ++p) {
                onFloor = rig.pinIsLive(p) && !rig.pinIsShadow(p) && pins[p].node >= 0 &&
                          m_jsWristOf.size() > static_cast<std::size_t>(pins[p].node) &&
                          m_jsWristOf[static_cast<std::size_t>(pins[p].node)] == static_cast<int>(w);
            }
        }
        const bool hanging = hang != nullptr && !hang->landed && !hangArmHeld(*hang) && hangHandLifted(*hang);
        const bool nearFloor = handLowestOverFloor(static_cast<int>(w)) < kFingerOpenHeight * rig.sizeScale();
        const bool opens = onFloor || nearFloor;
        if (!opens && !hanging) {
            continue;
        }
        // The fingers: every descendant of the hand with a channel that spans kFingerRelaxMinRangeDeg,
        // each with its widest channel (the bend) and the sign of that channel's wide side (flexion).
        struct FingerJoint {
            std::size_t bone;
            int         axis;
            float       relaxed;
        };
        std::vector<FingerJoint> joints;
        std::vector<int>         stack(m_children[w].begin(), m_children[w].end());
        bool ours = true;
        while (!stack.empty()) {
            const int b = stack.back();
            stack.pop_back();
            const std::size_t bi = static_cast<std::size_t>(b);
            stack.insert(stack.end(), m_children[bi].begin(), m_children[bi].end());
            const Bone& fb = m_bones[bi];
            int   widest = -1;
            float widestRange = 0.0f;
            for (int a = 0; a < 3; ++a) {
                const float range = fb.rotLimited[a] ? fb.rotMax[a] - fb.rotMin[a] : 0.0f;
                if (range > widestRange) {
                    widestRange = range;
                    widest = a;
                }
            }
            if (widest < 0 || widestRange < kFingerRelaxMinRangeDeg) {
                continue; // a carpal, a locked joint
            }
            const float wide = fb.rotMax[widest] > -fb.rotMin[widest] ? fb.rotMax[widest] : fb.rotMin[widest];
            const float relaxed = wide * kFingerRelaxShare;
            joints.push_back({bi, widest, relaxed});
            const float atPress = bi < m_ikStartEuler.size() ? pressEuler(bi)[widest] : 1.0e9f; // (the PRESS's: re-based by a lift-off mid-curl, a half-relaxed hand read as posed and froze)
            ours = ours && (std::abs(atPress) < kFingerUnposedDeg || std::abs(atPress - relaxed) < 3.0f * kFingerUnposedDeg);
        }
        if (!ours) {
            continue;
        }
        std::sort(joints.begin(), joints.end(), [](const FingerJoint& x, const FingerJoint& y) { return x.bone < y.bone; }); // parents first
        for (const FingerJoint& j : joints) {
            const Bone& fb = m_bones[j.bone];
            float&      value = m_boneEuler[j.bone][j.axis];
            const float target = opens ? 0.0f : j.relaxed;
            const float step = glm::clamp(target - value, -kFingerRelaxStepDeg, kFingerRelaxStepDeg);
            if (std::abs(step) <= 1.0e-3f) {
                continue;
            }
            value = glm::clamp(value + step, fb.rotMin[j.axis], fb.rotMax[j.axis]);
            clampBoneEuler(static_cast<int>(j.bone));
            recomposePoseLocal(j.bone);
            if (j.bone < m_jsPostStepEuler.size()) {
                m_jsPostStepEuler[j.bone] = m_boneEuler[j.bone];
                m_jsPostStepTurned[j.bone] = 1;
            }
            changed = true;
        }
    }
    // (The skeleton is posed ONCE for every finger turned, 2026-12-01 — some fifteen joints a hand
    // while the fingers curl or open, each of which posed it whole: nothing in the loops above
    // reads a posed frame of a hand whose fingers this tick has already turned.)
    if (changed) {
        computeSkinMatrices();
    }
    return changed;
}

} // namespace pose
