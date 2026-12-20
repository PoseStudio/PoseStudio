// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturestructure.cpp
 * @brief What the Armature's skeleton IS, asked by everyone: the STRUCTURE QUERIES — a twist bone, a
 *        fold channel, a locked channel, the rotations composed outside a channel, ancestry, chain
 *        lengths, a limb's top and an arm's socket, the main child, the rigid limb segment a bone
 *        is a piece of — the FK collision stop's measure (fkVolumeDepth), and the two structures
 *        found lazily, once per skeleton: the SPINE CHAIN (ensureSpineChain) and the HAND MAPS
 *        (ensureHandMaps, with handPalmNormal, their public reading).
 *
 * None of it is a stage of the solve or a step of a drag: the solve's stages, the drag's lifecycle,
 * the dials, the post-steps, the bone classes and the soft body's set-up all ask these. Everything
 * here reads the BIND skeleton (and, where it says so, the pose as it stands); the lazily found
 * structures are dropped with the rig (buildJointSolver) and searched again on first need.
 * Vulkan-free and Qt-free like the rest of the Armature (std + GLM): the IK harness links it.
 */

#include "armature.h"
#include "armatureiksolvegeometry.h" // handBindFrame (the hand's bind frame: handPalmNormal)

#include "ikmath.h" // closestSegmentPoints (the segment test of the FK collision stop)
#include "ikrig.h"  // the body volumes, the limb junctions, the foot class
#include "jointsolver.h" // the O(1) ancestry test once the rig is built

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace pose {

// --- The structure queries --------------------------------------------------------------------

bool Armature::isTwistBone(int bone) const {
    if (bone < 0 || bone >= static_cast<int>(m_bones.size())) {
        return false;
    }
    // Two locked axes and the free one ALONG the bone: a hinge (an elbow, on the generations
    // that lock its other two channels) has two locked axes too, its free one across the bone.
    const Bone& b = m_bones[static_cast<std::size_t>(bone)];
    int locked = 0;
    int freeAxis = -1;
    for (int a = 0; a < 3; ++a) {
        if (isLockedChannel(bone, a)) {
            ++locked;
        } else {
            freeAxis = a;
        }
    }
    if (locked != 2 || freeAxis < 0) {
        return false;
    }
    glm::vec3 along(0.0f);
    float longest = 0.0f;
    for (const int c : m_children[static_cast<std::size_t>(bone)]) {
        const glm::vec3 offset(m_bones[static_cast<std::size_t>(c)].localBind[3]);
        if (glm::length(offset) > longest) {
            longest = glm::length(offset);
            along = offset;
        }
    }
    if (longest < 1.0e-4f) {
        along = glm::vec3(b.localBind[3]); // (a leaf helper: the way it lies from its parent)
        longest = glm::length(along);
    }
    if (longest < 1.0e-4f && b.parent >= 0) {
        // A leaf lying AT its parent's joint (a game export's twist bone, zero length) turns about
        // its PARENT's bone: the parent's longest child offset is the way it lies.
        for (const int c : m_children[static_cast<std::size_t>(b.parent)]) {
            const glm::vec3 offset(m_bones[static_cast<std::size_t>(c)].localBind[3]);
            if (glm::length(offset) > longest) {
                longest = glm::length(offset);
                along = offset;
            }
        }
    }
    return longest > 1.0e-4f && std::abs(glm::dot(glm::vec3(b.orient[freeAxis]), along / longest)) > 0.8f;
}

bool Armature::isFoldChannel(int b, int axis) const {
    const Bone& bone = m_bones[static_cast<std::size_t>(b)];
    const float range = bone.rotMax[axis] - bone.rotMin[axis];
    return bone.rotLimited[axis] && range >= kFoldRangeDeg && bone.rotMin[axis] < 0.0f && bone.rotMax[axis] > 0.0f &&
           std::min(-bone.rotMin[axis], bone.rotMax[axis]) <= kFoldNarrowFraction * std::max(-bone.rotMin[axis], bone.rotMax[axis]);
}

int Armature::foldAxisOf(int b) const {
    if (b < 0 || b >= static_cast<int>(m_bones.size())) {
        return -1;
    }
    for (int a = 0; a < 3; ++a) {
        if (isFoldChannel(b, a)) {
            return a;
        }
    }
    return -1;
}

glm::mat3 Armature::channelPrefix(std::size_t b, int axis) const {
    const Bone& bone = m_bones[b];
    glm::mat3   prefix(1.0f);
    for (const char ch : bone.rotationOrder) {
        const int letter = ch == 'X' ? 0 : ch == 'Y' ? 1 : ch == 'Z' ? 2 : -1;
        if (letter < 0 || letter == axis) {
            break;
        }
        glm::vec3 e(0.0f);
        e[letter] = 1.0f;
        prefix = prefix * glm::mat3(glm::rotate(glm::mat4(1.0f), glm::radians(m_boneEuler[b][letter]), e));
    }
    return prefix;
}

bool Armature::isLockedChannel(int b, int axis) const {
    const Bone& bone = m_bones[static_cast<std::size_t>(b)];
    return bone.rotLimited[axis] && bone.rotMax[axis] - bone.rotMin[axis] < kLockedRangeDeg;
}

int Armature::freeChannelCount(int b) const {
    int count = 0;
    for (int a = 0; a < 3; ++a) {
        count += isLockedChannel(b, a) ? 0 : 1;
    }
    return count;
}

bool Armature::isHingeAbout(int b, int axis) const {
    // A fold joint is a HINGE: its other channel, the twist excepted, is narrow (kFoldHingeOtherDeg) —
    // a knee's side channel spans 10 degrees, an elbow's is locked; a thigh's abduction, -85..15 on
    // two generations, has 115 degrees of flexion beside it and is no fold. (The twist is the one the
    // joint solver's skeleton found, m_jsTwistAxis: none until the rig is built.)
    const Bone& bone = m_bones[static_cast<std::size_t>(b)];
    const int   twist = static_cast<std::size_t>(b) < m_jsTwistAxis.size() ? m_jsTwistAxis[static_cast<std::size_t>(b)] : -1;
    bool        hinge = true;
    for (int o = 0; o < 3 && hinge; ++o) {
        if (o == axis || twist == o) {
            continue;
        }
        const float otherRange = bone.rotLimited[o] ? bone.rotMax[o] - bone.rotMin[o] : 360.0f;
        hinge = otherRange <= kFoldHingeOtherDeg;
    }
    return hinge;
}

int Armature::limbEndBelowFold(int fold) const {
    // Down the child with the longest bind offset, four bones at most, to the first with two free
    // channels: past the forearm's twist bones to the wrist.
    int end = -1;
    int cur = fold;
    for (int depth = 0; depth < 4 && end < 0; ++depth) {
        int   main = -1;
        float longest = 0.0f;
        for (const int c : m_children[static_cast<std::size_t>(cur)]) {
            const float len = glm::length(glm::vec3(m_bones[static_cast<std::size_t>(c)].localBind[3]));
            if (len > longest) {
                longest = len;
                main = c;
            }
        }
        if (main < 0) {
            break;
        }
        if (freeChannelCount(main) >= 2) {
            end = main;
        }
        cur = main;
    }
    return end;
}

bool Armature::boneUnder(int node, int ancestor) const {
    if (node < 0 || ancestor < 0 || node >= static_cast<int>(m_bones.size())) {
        return false;
    }
    if (m_jointSolver) {
        return m_jointSolver->isAncestorOrSelf(ancestor, node);
    }
    for (int cur = node; cur >= 0; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
        if (cur == ancestor) {
            return true;
        }
    }
    return false;
}

int Armature::armSocketOf(int hand) const {
    if (!m_ikRig || hand < 0 || static_cast<std::size_t>(hand) >= m_bones.size()) {
        return -1;
    }
    const int junction = m_ikRig->limbJunction(hand);
    int cur = hand;
    int below = -1; // the bone below `cur` on the path
    while (cur >= 0 && m_bones[static_cast<std::size_t>(cur)].parent != junction) {
        below = cur;
        cur = m_bones[static_cast<std::size_t>(cur)].parent;
    }
    // (`cur` is the collar — the junction's child; `below` the bone hanging from it: the upper arm)
    return below >= 0 ? below : m_bones[static_cast<std::size_t>(hand)].parent;
}

float Armature::chainLength(int from, int upTo) const {
    float length = 0.0f;
    for (int cur = from; cur >= 0 && cur != upTo; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
        length += glm::length(glm::vec3(m_bones[static_cast<std::size_t>(cur)].localBind[3]));
    }
    return length;
}

int Armature::limbTop(int joint, float& length) const {
    const int junction = m_ikRig->limbJunction(joint);
    const int root = m_ikRig->rootNode();
    int       top = joint;
    length = 0.0f;
    for (;;) {
        const int par = m_bones[static_cast<std::size_t>(top)].parent;
        if (par < 0 || par == junction || par == root) {
            break;
        }
        length += glm::length(glm::vec3(m_bones[static_cast<std::size_t>(top)].localBind[3]));
        top = par;
    }
    return top;
}

int Armature::mainChild(int bone) const {
    if (bone < 0 || bone >= static_cast<int>(m_mainChild.size())) {
        return -1;
    }
    // The child with the biggest subtree, the first of equals: found once, in build().
    return m_mainChild[static_cast<std::size_t>(bone)];
}

bool Armature::sameRigidSegment(int a, int b) const {
    if (a == b) {
        return a >= 0;
    }
    int nearA = -1, farA = -1, nearB = -1, farB = -1;
    return rigidSegment(a, nearA, farA) && rigidSegment(b, nearB, farB) && nearA == nearB && farA == farB;
}

bool Armature::rigidSegment(int bone, int& nearJoint, int& farJoint) const {
    nearJoint = bone;
    while (isTwistBone(nearJoint) && m_bones[static_cast<std::size_t>(nearJoint)].parent >= 0) {
        nearJoint = m_bones[static_cast<std::size_t>(nearJoint)].parent;
    }
    farJoint = mainChild(bone);
    while (farJoint >= 0 && isTwistBone(farJoint)) {
        farJoint = mainChild(farJoint);
    }
    if (farJoint < 0 && nearJoint != bone) {
        // (A LEAF twist helper beside the limb's next joint, as one generation hangs them: the
        // segment is its parent's.)
        for (int next = mainChild(nearJoint); next >= 0; next = mainChild(next)) {
            if (!isTwistBone(next)) {
                farJoint = next;
                break;
            }
        }
    }
    return farJoint >= 0 && farJoint != nearJoint;
}

float Armature::skinPenetration(bool fingers, int* probeBone, int* fieldBone, bool everyPair) const {
    if (probeBone != nullptr) {
        *probeBone = -1;
    }
    if (fieldBone != nullptr) {
        *fieldBone = -1;
    }
    if (!m_ikRig || m_ikRig->skin() == nullptr) {
        return 0.0f;
    }
    const std::size_t      n = m_bones.size();
    std::vector<glm::vec3> at(n);
    std::vector<glm::mat3> turned(n);
    for (std::size_t i = 0; i < n; ++i) {
        at[i] = glm::vec3(m_poseGlobal[i][3]);
        turned[i] = glm::mat3(m_poseGlobal[i]);
    }
    return m_ikRig->skinDepth(at, turned, nullptr, probeBone, fieldBone, everyPair, fingers ? 0.0f : 1.0e9f);
}

float Armature::skinGapToTrunk(int bone, int* fieldBone) const {
    if (fieldBone != nullptr) {
        *fieldBone = -1;
    }
    if (!m_ikRig || m_ikRig->skin() == nullptr) {
        return 1.0e9f;
    }
    const std::size_t      n = m_bones.size();
    std::vector<glm::vec3> at(n);
    std::vector<glm::mat3> turned(n);
    for (std::size_t i = 0; i < n; ++i) {
        at[i] = glm::vec3(m_poseGlobal[i][3]);
        turned[i] = glm::mat3(m_poseGlobal[i]);
    }
    return m_ikRig->skinGapToTrunk(at, turned, bone, fieldBone);
}

float Armature::skinGapBetween(int boneA, int boneB, int* probeBone, int* fieldBone, bool partsOnly) const {
    if (probeBone != nullptr) {
        *probeBone = -1;
    }
    if (fieldBone != nullptr) {
        *fieldBone = -1;
    }
    if (!m_ikRig || m_ikRig->skin() == nullptr) {
        return 1.0e9f;
    }
    const std::size_t      n = m_bones.size();
    std::vector<glm::vec3> at(n);
    std::vector<glm::mat3> turned(n);
    for (std::size_t i = 0; i < n; ++i) {
        at[i] = glm::vec3(m_poseGlobal[i][3]);
        turned[i] = glm::mat3(m_poseGlobal[i]);
    }
    return m_ikRig->skinGapBetween(at, turned, boneA, boneB, probeBone, fieldBone, partsOnly);
}

bool Armature::trunkSkinAt(const glm::vec3& point, float& distance, glm::vec3& outward, bool withHead) const {
    if (!m_ikRig || m_ikRig->skin() == nullptr) {
        return false;
    }
    const std::size_t      n = m_bones.size();
    std::vector<glm::vec3> at(n);
    std::vector<glm::mat3> turned(n);
    for (std::size_t i = 0; i < n; ++i) {
        at[i] = glm::vec3(m_poseGlobal[i][3]);
        turned[i] = glm::mat3(m_poseGlobal[i]);
    }
    return m_ikRig->skinDistanceToTrunk(point, at, turned, distance, outward, nullptr, withHead);
}

float Armature::skinGapOfParts(int boneA, int boneB, int* probeBone, int* fieldBone, bool partsOnly, float clearOfA, bool withFingers) const {
    if (probeBone != nullptr) {
        *probeBone = -1;
    }
    if (fieldBone != nullptr) {
        *fieldBone = -1;
    }
    if (!m_ikRig || m_ikRig->skin() == nullptr) {
        return 1.0e9f;
    }
    const std::size_t      n = m_bones.size();
    std::vector<glm::vec3> at(n);
    std::vector<glm::mat3> turned(n);
    for (std::size_t i = 0; i < n; ++i) {
        at[i] = glm::vec3(m_poseGlobal[i][3]);
        turned[i] = glm::mat3(m_poseGlobal[i]);
    }
    return m_ikRig->skinGapOfParts(at, turned, boneA, boneB, probeBone, fieldBone, partsOnly, clearOfA, withFingers);
}

bool Armature::limbSkinAt(int bone, const glm::vec3& point, float& distance, glm::vec3& outward) const {
    if (!m_ikRig || m_ikRig->skin() == nullptr) {
        return false;
    }
    const std::size_t      n = m_bones.size();
    std::vector<glm::vec3> at(n);
    std::vector<glm::mat3> turned(n);
    for (std::size_t i = 0; i < n; ++i) {
        at[i] = glm::vec3(m_poseGlobal[i][3]);
        turned[i] = glm::mat3(m_poseGlobal[i]);
    }
    return m_ikRig->skinDistanceToLimbOf(bone, point, at, turned, distance, outward);
}

// --- The FK collision stop's measure ----------------------------------------------------------

float Armature::fkVolumeDepth(int rotatedBone, bool withSkin) const {
    if (!m_ikRig || rotatedBone < 0 || rotatedBone >= static_cast<int>(m_bones.size())) {
        return 0.0f;
    }
    const int n = static_cast<int>(m_bones.size());
    // The rotated bone's subtree (the solver's O(1) ancestor test), on a buffer kept across calls:
    // the hang's outward bisection asks this of an arm several times a tick.
    std::vector<char>& inSub = m_fkInSubBuf;
    inSub.assign(static_cast<std::size_t>(n), 0);
    for (int i = 0; i < n; ++i) {
        inSub[static_cast<std::size_t>(i)] = boneUnder(i, rotatedBone) ? 1 : 0;
    }
    const auto pos = [&](int i) { return glm::vec3(m_poseGlobal[static_cast<std::size_t>(i)][3]); };
    float worst = 0.0f;
    static const bool kDepthTrace = std::getenv("IK_FK_DEPTH_TRACE") != nullptr; // which pair stops an FK turn
    static const bool kSkinRowsOff = std::getenv("IK_JS_NO_SKIN_ROWS") != nullptr; // A/B probe: the skin shell asks nothing of the posing
    const bool        skinAnswers = withSkin && !kSkinRowsOff && m_ikRig->skin() != nullptr;
    for (const BodyVolume& v : m_ikRig->bodyVolumes()) {
        const VolumeAxis ax = volumeAxis(v, n, pos);
        if (!ax.ok) {
            continue;
        }
        const bool volumeMoves = inSub[static_cast<std::size_t>(v.a)] || inSub[static_cast<std::size_t>(v.b)];
        for (int i = 0; i < n; ++i) {
            const char applies = v.applies[static_cast<std::size_t>(i)];
            if (!applies || (inSub[static_cast<std::size_t>(i)] != 0) == volumeMoves) {
                continue; // no relative motion: this rotation cannot change the pair
            }
            if (skinAnswers && volumeYieldsToSkin(v, i, true, true)) {
                continue; // (a hand or a forearm's middle against the torso, one arm against the other, one leg against the other — a turn is a leg moved: the skin's own reading, below)
            }
            const glm::vec3 P = pos(i);
            const float t = volumeAxisParam(ax, P);
            const float d = glm::length(P - (ax.A + ax.ab * t));
            if (applies == kVolumeAppliesRider) {
                worst = std::max(worst, volumeRadiusAt(v, t) + m_ikRig->riderClearance() - d);
                continue;
            }
            float pair = volumeRadiusAt(v, t) + m_ikRig->volumeClearance(i) - d;
            // The segment into the joint (two limbs cross at their middles).
            const float segR = m_ikRig->volumeSegmentRadius(i);
            const int par = m_bones[static_cast<std::size_t>(i)].parent;
            if (volumeAppliesSegment(v, applies) && segR > 0.0f && par >= 0) {
                float sPar = 0.0f;
                float tPar = 0.0f;
                const float dSeg = closestSegmentPoints(pos(par), P, ax.A, ax.B, sPar, tPar);
                pair = std::max(pair, volumeRadiusAt(v, tPar) + std::max(kVolumeSegmentFlesh * segR, m_ikRig->volumeClearance(i)) - dSeg);
            }
            if (kDepthTrace && pair > 1.0e-3f) {
                std::fprintf(stderr, "[fk-depth] rotated %s: %s inside volume %s-%s by %.1f mm", m_boneNames[static_cast<std::size_t>(rotatedBone)].c_str(),
                             m_boneNames[static_cast<std::size_t>(i)].c_str(), m_boneNames[static_cast<std::size_t>(v.a)].c_str(),
                             m_boneNames[static_cast<std::size_t>(v.b)].c_str(), pair * 1000.0f);
                std::fputc(10, stderr);
            }
            worst = std::max(worst, pair);
        }
    }
    // ... and THE SKIN SHELL (skinshell.h): the pairs the capsules leave open — an arm against a
    // leg, a foot, a hand — by the skin itself, for the pairs this turn moves against each other.
    static const bool kNoSkinRows = std::getenv("IK_JS_NO_SKIN_ROWS") != nullptr; // A/B probe: the skin shell asks nothing of the posing
    if (withSkin && m_ikRig->skin() != nullptr && !kNoSkinRows) {
        std::vector<glm::vec3>& at = m_fkPosBuf;
        std::vector<glm::mat3>& turned = m_fkRotBuf;
        at.resize(static_cast<std::size_t>(n));
        turned.resize(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) {
            at[static_cast<std::size_t>(i)] = pos(i);
            turned[static_cast<std::size_t>(i)] = glm::mat3(m_poseGlobal[static_cast<std::size_t>(i)]);
        }
        int         probeBone = -1, fieldBone = -1;
        const float skinDeep = m_ikRig->skinDepth(at, turned, &inSub, &probeBone, &fieldBone, false, m_ikRig->skinFingerGive());
        if (kDepthTrace && skinDeep > 1.0e-3f && probeBone >= 0 && fieldBone >= 0) {
            std::fprintf(stderr, "[fk-depth] rotated %s: %s's skin inside %s's by %.1f mm", m_boneNames[static_cast<std::size_t>(rotatedBone)].c_str(),
                         m_boneNames[static_cast<std::size_t>(probeBone)].c_str(), m_boneNames[static_cast<std::size_t>(fieldBone)].c_str(), skinDeep * 1000.0f);
            std::fputc(10, stderr);
        }
        worst = std::max(worst, skinDeep);
    }
    return worst;
}

// --- The structures found lazily, once per skeleton -------------------------------------------

/// The SPINE chain, searched ONCE per skeleton (m_jsSpineChain; cleared with the rig): from the
/// root up through the child with the biggest foot-free subtree to the first bone three big
/// branches leave — the chest junction, where the collars and the neck branch — eight bones at
/// most. m_jsSpineChainChest is that last bone when the chain ended there (the sway's level
/// chest), -1 when it ran out first. Called by ikTrunkUnknowns and ikPosturePolicy (each rebuilt
/// the search every tick until 2026-10-29); the chain is read by ikPostureDofs, ikSpineCoupling and
/// the trunk's re-base (ikRebaseContactArm) too.
void Armature::ensureSpineChain() {
    if (!m_jsSpineChain.empty()) {
        return;
    }
    const IkRig&      rig = *m_ikRig;
    const std::size_t n = m_bones.size();
    const int         root = rig.rootNode();
    m_jsSpineChainChest = -1;
    std::vector<int> size(n, 1);
    std::vector<char> hasFoot(n, 0);
    for (std::size_t i = n; i-- > 0;) { // children follow parents
        hasFoot[i] = hasFoot[i] || rig.isFootClass(static_cast<int>(i));
        const int par = m_bones[i].parent;
        if (par >= 0) {
            size[static_cast<std::size_t>(par)] += size[i];
            hasFoot[static_cast<std::size_t>(par)] = hasFoot[static_cast<std::size_t>(par)] || hasFoot[i];
        }
    }
    m_jsSpineChain.push_back(-1); // (searched: an empty chain stays "searched")
    for (int cur = root, depth = 0; depth < 8; ++depth) {
        int next = -1;
        for (const int c : m_children[static_cast<std::size_t>(cur)]) {
            if (!hasFoot[static_cast<std::size_t>(c)] &&
                (next < 0 || size[static_cast<std::size_t>(c)] > size[static_cast<std::size_t>(next)])) {
                next = c;
            }
        }
        if (next < 0) {
            break;
        }
        m_jsSpineChain.push_back(next);
        int branches = 0;
        for (const int c : m_children[static_cast<std::size_t>(next)]) {
            branches += size[static_cast<std::size_t>(c)] >= 4 ? 1 : 0;
        }
        if (branches >= 3) {
            m_jsSpineChainChest = next; // (the chain ended at the chest junction: the hip sway's level chest, ikTrunkUnknowns)
            break;
        }
        cur = next;
    }
}

void Armature::ensureHandMaps() const {
    const std::size_t n = m_bones.size();
    if (m_jsWristOf.size() == n || !m_ikRig) {
        return;
    }
    m_jsWristOf.assign(n, -1);
    m_jsHandTip.assign(n, -1);
    const IkRig& rig = *m_ikRig;
    for (std::size_t e = 0; e < n; ++e) {
        const bool folds = foldAxisOf(static_cast<int>(e)) >= 0; // an ELBOW: a fold joint ...
        if (!folds || static_cast<int>(e) == rig.rootNode()) {
            continue;
        }
        bool leg = false; // ... with no foot below it (that is a knee)
        for (std::size_t i = 0; i < n && !leg; ++i) {
            leg = rig.isFootClass(static_cast<int>(i)) && boneUnder(static_cast<int>(i), static_cast<int>(e));
        }
        if (leg) {
            continue;
        }
        const int wrist = limbEndBelowFold(static_cast<int>(e));
        if (wrist < 0 || m_jsWristOf[static_cast<std::size_t>(wrist)] >= 0) {
            continue; // (a finger's middle joint is a fold joint too: its "wrist" is inside a hand already found)
        }
        float reach = 0.0f;
        for (std::size_t i = static_cast<std::size_t>(wrist); i < n; ++i) {
            if (!boneUnder(static_cast<int>(i), wrist)) {
                continue;
            }
            m_jsWristOf[i] = wrist;
            const float d = glm::length(m_ikBindPos[i] - m_ikBindPos[static_cast<std::size_t>(wrist)]);
            if (d > reach) {
                reach = d;
                m_jsHandTip[static_cast<std::size_t>(wrist)] = static_cast<int>(i);
            }
        }
    }
}

glm::vec3 Armature::handPalmNormal(int wrist) const {
    ensureHandMaps();
    const std::size_t n = m_bones.size();
    if (wrist < 0 || static_cast<std::size_t>(wrist) >= n || m_jsWristOf.size() != n ||
        m_jsWristOf[static_cast<std::size_t>(wrist)] != wrist || m_jsHandTip[static_cast<std::size_t>(wrist)] < 0) {
        return glm::vec3(0.0f);
    }
    // The bind's fingers line and palm normal (every bind is translation-only: the bone's local
    // axes are the world's there — the floor palm's frame, see ikPinRows).
    const std::size_t tip = static_cast<std::size_t>(m_jsHandTip[static_cast<std::size_t>(wrist)]);
    const glm::vec3   fingers = m_ikBindPos[tip] - m_ikBindPos[static_cast<std::size_t>(wrist)];
    if (glm::length(fingers) < 1.0e-4f) {
        return glm::vec3(0.0f);
    }
    glm::vec3 f(0.0f);
    glm::vec3 palm(0.0f);
    if (!handBindFrame(fingers, f, palm)) { // (the rows' own reading of a hand's bind frame: armatureiksolvegeometry.h)
        return glm::vec3(0.0f);
    }
    const glm::vec3 posed = glm::mat3(m_transform) * (glm::mat3(m_poseGlobal[static_cast<std::size_t>(wrist)]) * palm);
    const float     len = glm::length(posed);
    return len > 1.0e-6f ? posed / len : glm::vec3(0.0f);
}

} // namespace pose
