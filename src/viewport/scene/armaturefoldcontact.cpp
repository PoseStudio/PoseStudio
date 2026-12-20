// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturefoldcontact.cpp
 * @brief FOLD CONTACT, the Armature's side (2026-11-30; the user, with a picture of a calf passing
 *        straight through a thigh: "when a joint bends like the elbow or knee … the thigh and calf
 *        don't deform in a natural way. They just intersect into one another. We need to solve this
 *        problem to create natural looking deformation on these types of bends"): WHICH joints
 *        fold a limb onto itself, how one is posed alone for the Model's sampling at import, and
 *        the weight each baked contact field gets from the pose.
 *
 * THE DIVISION OF LABOUR. The geometry — two skins pressed against each other inside their
 * contact, their flesh spread at the sides, the line they meet along left closed — is
 * foldcontact.h's, solved on the CPU. It is solved AT IMPORT, never per
 * frame: a fold joint is a hinge, so how its two segments meet is a function of ONE angle. The
 * Model (foldcontactfields.cpp) folds each joint through a ladder of angles from its limit down to
 * where the two segments no longer touch, solves the contact at each rung on the skin as the
 * shaders would pose it (the pose correctives in, then the skinning), and keeps each answer as
 * bind-space delta fields — two more soft-body correctives a rung, its press and its swell (the
 * spread at the sides and the lips beside the contact's edge), blended by the GPU before skinning
 * exactly as the buttocks' and the boneless breasts' fields are (correctiveset.h). At run time all that is left is this file's foldContactWeight: a rung's
 * weight is a hat about its angle — rising from the rung below, falling to the rung above — so
 * the skin moves linearly from one solved contact to the next as the joint turns, and holds the
 * deepest one at the limit; times THE AMOUNT (softbody::foldStrength, the tab's dial, 0-200 %:
 * "maybe we need a slider to select amount of elbow and knee bend squish, then users can tweak
 * it depending on the figure"), which the press takes up to 100 % and the swell — the lips and the
 * spread — beyond it, at half the pace. No
 * shader knows about it, and the shadow, the outline and a render see the same surface.
 *
 * THE FOLDS are found by the rig standard's roles: per side the knee (the shin's fold channel,
 * between the thigh's skin and the shin's) and the elbow (the forearm's, between the upper arm's
 * and the forearm's). A segment's skin is its bone's subtree less the next segment's: a thigh
 * with its twist helpers, a shin with its own — never the foot or the hand, whose place also
 * turns on the ankle and the wrist and cannot be a function of the fold alone.
 *
 * OFF in the engine's core (softbodysettings.h) like every soft-body part: the Soft Body Physics
 * tab turns it on. The fields exist on every figure from the import; off, their weights read 0.
 * POSESTUDIO_FOLD_CONTACT_TRACE prints what was found. Qt-free (std + GLM).
 */

#include "armature.h"

#include "ikrig.h"
#include "rigroles.h"
#include "softbodysettings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace pose {

namespace {

constexpr float kFoldLeastRangeDeg = 70.0f; ///< A fold that cannot fold this far never brings its two segments together.
constexpr float kFoldMostDeg = 165.0f;      ///< No fold is sampled past this (a limit authored wider is a rig's slip).
constexpr float kFoldOverShare = 0.5f;      ///< Past an Amount of 100 % the swell grows by this share of the dial's travel (200 % = one and a half times the baked swell).

const bool kFoldContactTrace = std::getenv("POSESTUDIO_FOLD_CONTACT_TRACE") != nullptr;

} // namespace

void Armature::setupFoldContacts() {
    m_folds.clear();
    m_foldsReady = true;
    if (!m_ikRig || !m_ikRig->roles().built() || m_bones.empty()) {
        return;
    }
    const RigRoles& roles = m_ikRig->roles();
    struct Limb {
        RigRole upper, fold, end;
    };
    const Limb limbs[] = {{RigRole::Thigh, RigRole::Shin, RigRole::Foot}, {RigRole::UpperArm, RigRole::Forearm, RigRole::Hand}};
    for (const RigSide side : {RigSide::Left, RigSide::Right}) {
        for (const Limb& limb : limbs) {
            if (m_folds.size() >= static_cast<std::size_t>(kMaxFolds)) {
                break;
            }
            FoldJoint fold;
            fold.upper = roles.find(limb.upper, side);
            fold.bone = roles.find(limb.fold, side);
            fold.end = roles.find(limb.end, side);
            if (fold.upper < 0 || fold.bone < 0 || fold.end < 0 || !boneUnder(fold.bone, fold.upper) || !boneUnder(fold.end, fold.bone)) {
                continue;
            }
            // The fold channel and its sense: the long side of a one-sided range (a knee's -11..155).
            fold.axis = foldAxisOf(fold.bone);
            if (fold.axis < 0) {
                continue;
            }
            const Bone& bone = m_bones[static_cast<std::size_t>(fold.bone)];
            const float up = bone.rotMax[fold.axis];
            const float down = -bone.rotMin[fold.axis];
            fold.sign = up >= down ? 1.0f : -1.0f;
            fold.mostDeg = std::min(std::max(up, down), kFoldMostDeg);
            if (fold.mostDeg < kFoldLeastRangeDeg) {
                continue;
            }
            if (kFoldContactTrace) {
                std::fprintf(stderr, "[fold] %s: between %s and %s, channel %c, folds to %.0f degrees\n", m_boneNames[static_cast<std::size_t>(fold.bone)].c_str(),
                             m_boneNames[static_cast<std::size_t>(fold.upper)].c_str(), m_boneNames[static_cast<std::size_t>(fold.end)].c_str(),
                             "xyz"[fold.axis], fold.sign * fold.mostDeg);
            }
            m_folds.push_back(fold);
        }
    }
}

void Armature::foldSegments(int fold, std::vector<signed char>& side) const {
    side.assign(m_bones.size(), 0);
    if (fold < 0 || static_cast<std::size_t>(fold) >= m_folds.size()) {
        return;
    }
    const FoldJoint& f = m_folds[static_cast<std::size_t>(fold)];
    std::vector<int> bones;
    collectSubtree(f.upper, bones);
    for (const int b : bones) {
        side[static_cast<std::size_t>(b)] = 1;
    }
    bones.clear();
    collectSubtree(f.bone, bones);
    for (const int b : bones) {
        side[static_cast<std::size_t>(b)] = -1;
    }
    bones.clear();
    collectSubtree(f.end, bones);
    for (const int b : bones) {
        side[static_cast<std::size_t>(b)] = 0; // (the foot, the hand: no function of the fold alone)
    }
}

void Armature::poseFoldSample(int fold, float deg) {
    if (fold < 0 || static_cast<std::size_t>(fold) >= m_folds.size()) {
        return;
    }
    const FoldJoint& f = m_folds[static_cast<std::size_t>(fold)];
    // Every joint at the bind but this one: the samples are of the fold ALONE (a figure is at
    // the bind when the Model samples; whatever stood posed is the caller's to restore).
    for (std::size_t i = 0; i < m_bones.size(); ++i) {
        if (m_boneEuler[i] != glm::vec3(0.0f) || m_boneTranslation[i] != glm::vec3(0.0f)) {
            m_boneEuler[i] = glm::vec3(0.0f);
            m_boneTranslation[i] = glm::vec3(0.0f);
            recomposePoseLocal(i);
        }
    }
    m_boneEuler[static_cast<std::size_t>(f.bone)][f.axis] = f.sign * std::clamp(deg, 0.0f, f.mostDeg);
    applyBoneEuler(f.bone);
}

void Armature::setFoldSamples(int fold, const float* deg, int count, float onsetDeg) {
    if (fold < 0 || static_cast<std::size_t>(fold) >= m_folds.size()) {
        return;
    }
    FoldJoint& f = m_folds[static_cast<std::size_t>(fold)];
    f.samples = std::clamp(count, 0, FoldJoint::kMaxSamples);
    for (int k = 0; k < f.samples; ++k) {
        f.sampleDeg[k] = deg[k];
    }
    f.onsetDeg = onsetDeg;
}

float Armature::foldDeg(int fold) const {
    if (fold < 0 || static_cast<std::size_t>(fold) >= m_folds.size()) {
        return 0.0f;
    }
    const FoldJoint& f = m_folds[static_cast<std::size_t>(fold)];
    return f.sign * m_boneEuler[static_cast<std::size_t>(f.bone)][f.axis];
}

int Armature::foldOfBone(int bone) const {
    for (std::size_t i = 0; i < m_folds.size(); ++i) {
        if (m_folds[i].bone == bone) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

float Armature::foldContactWeight(int fold, int sample, bool swell) const {
    if (!softbody::foldContact() || fold < 0 || static_cast<std::size_t>(fold) >= m_folds.size()) {
        return 0.0f;
    }
    const FoldJoint& f = m_folds[static_cast<std::size_t>(fold)];
    if (sample < 0 || sample >= f.samples) {
        return 0.0f;
    }
    // A hat about the rung's own angle: up from the rung below (the onset under the first), down
    // to the rung above — and the deepest rung held from its angle on. Times the tab's Amount: the
    // fields are deltas, so a share of one is a share of what it moves. Up to 100 % the press, the
    // crease's shadow and the swell go together; past it the SWELL alone goes on (rounder lips
    // beside the crease, more flesh at the sides) — the press is whole at 100, and scaled further
    // it only parted the two skins: at 150 a black slit along the crease, looked at. And the swell
    // goes on at HALF the pace (kFoldOverShare: the dial's 200 is one and a half times the baked
    // swell): doubled, the lips and the spread together stood a calf's side out from under the
    // thigh like a wing, seen from behind, while from the side one and a half already reads as
    // deeply pressed.
    const float amount = softbody::foldStrength();
    const float strength = swell ? (amount <= 1.0f ? amount : 1.0f + kFoldOverShare * (amount - 1.0f)) : std::min(amount, 1.0f);
    const float deg = f.sign * m_boneEuler[static_cast<std::size_t>(f.bone)][f.axis];
    const float here = f.sampleDeg[sample];
    const float below = sample == 0 ? f.onsetDeg : f.sampleDeg[sample - 1];
    if (deg <= below) {
        return 0.0f;
    }
    if (deg <= here) {
        return strength * (here > below ? (deg - below) / (here - below) : 1.0f);
    }
    if (sample + 1 >= f.samples) {
        return strength;
    }
    const float above = f.sampleDeg[sample + 1];
    return deg >= above ? 0.0f : strength * (above - deg) / (above - here);
}

float Armature::foldContactShare(int fold, bool swell) const {
    if (fold < 0 || static_cast<std::size_t>(fold) >= m_folds.size()) {
        return 0.0f;
    }
    const FoldJoint& f = m_folds[static_cast<std::size_t>(fold)];
    float            sum = 0.0f;
    for (int k = 0; k < f.samples; ++k) {
        sum += foldContactWeight(fold, k, swell);
    }
    return sum;
}

} // namespace pose
