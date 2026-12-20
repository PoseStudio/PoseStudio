// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureikhead.cpp
 * @brief THE HEAD STAYS UP — the drag tick's second POST-STEP (rightIdleHead, called by
 *        dragIkTick in armatureiksolve.cpp after the arms' hang): as the trunk tilts, the neck
 *        and the head — when nothing has hold of them — give most of the tilt back, so a figure
 *        leaned, bowed or walked forward keeps looking ahead.
 *
 * The section comment below is the model; balance is blind to the righting as it is to the hang
 * (balancePositions, armatureikpost.cpp: the map of the tick's post-steps).
 * Qt-free (std + GLM).
 */

#include "armature.h"
#include "armatureiksolvetuning.h" // envOr, kNoRiseTrunkHome

#include "ikmath.h"
#include "ikrig.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace pose {

// --- THE HEAD STAYS UP ---------------------------------------------------------------------------
//
// The neck and the head ride the chest like any idle limb, so a figure leaned or hinged 20 degrees
// forward looked at the floor, one walked forward by her chest arrived staring at her feet, and a
// kneel or a sit bowed her head with her back — the second thing the in-app screenshots showed
// (tools/ikscripts), after the arms. People do not move like that: the head is RIGHTED — as the
// trunk tilts, the neck gives most of the tilt back, up to what a neck comfortably gives.
//
// A POST-STEP like the arms' hang, and balance is blind to it the same way (balancePositions).
// The chest's tilt from upright (every bind is translation-only, so a bone's world rotation IS its
// rotation away from the bind) is given back by righted(tilt) = C tanh(tilt / C), C = kHeadRightDeg:
// all but a degree or two of a 15 degree lean, 28 of a 60 degree bow (she looks at the floor ahead
// of her, as a bowing person does), fading out from 70 to 110 degrees (on all fours or lying down a
// neck is not held up against the trunk). The head's TARGET is the righting applied to the chest's
// rotation, times the head's rotation in the chest's righted frame AS THE DRAG FOUND IT — what the
// user posed the head to, over and above the righting: a function of the trunk's pose alone, so
// nothing pops at the press, a drag brought back brings the head back, and two drags compose (a
// bow let go of and taken back up in another drag ends with the neck where it began).
//
// The chain's free channels are found by a small regularized least-squares of their own — the
// head's rotation held at the target (1e4), each channel pulled to its drag-start value by
// 1/range^2 — solved in its 3x3 dual from the pose as it stands, so the split between the neck's
// bones is the ranges' and the answer does not depend on the path; limits as an active set; the
// move rate-limited (kHeadRightStepDeg a tick). Not when the solve has the neck (a head or neck
// drag, a pin or a floor contact in the head, a suspended body: a child of the chain is ACTIVE).
constexpr float kHeadRightDeg = 30.0f;          // C: the most tilt the neck gives back
constexpr float kHeadRightFadeFromDeg = 70.0f;  // past this tilt the righting fades ...
constexpr float kHeadRightFadeGoneDeg = 110.0f; // ... and is gone: all fours, lying down
constexpr float kHeadRightStepDeg = 3.0f;       // per tick, the largest channel
constexpr float kHeadRightRangeCap = 60.0f;     // a channel's range as its share's weight, at most
constexpr float kHeadRightHold = 1.0e4f;        // the rotation's weight over the channels' 1/range^2

namespace {

/// The rotation that gives a tilted base most of its tilt back (see THE HEAD STAYS UP).
/// @p fadeOff (0-1) withholds the deep-tilt fade by that share: a STANDING figure reaching down
/// keeps looking at the floor ahead of her however far she folds (REACHING DOWN) — the fade is
/// for a body on all fours or lying down, whose neck is not held up against the trunk.
glm::mat3 rightingOf(const glm::mat3& base, float giveDeg, float fadeOff = 0.0f) {
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const glm::vec3 axisNow = glm::normalize(base * up);
    const float     tilt = std::acos(glm::clamp(axisNow.y, -1.0f, 1.0f));
    glm::vec3       about = glm::cross(up, axisNow); // up -> axisNow turns about this, by +tilt
    const float     length = glm::length(about);
    if (length < 1.0e-5f || tilt < 1.0e-5f || giveDeg <= 0.0f) {
        return glm::mat3(1.0f);
    }
    about /= length;
    const float give = glm::radians(giveDeg);
    static const bool kNoFade = std::getenv("IK_HEAD_RIGHT_NO_FADE") != nullptr; // A/B probe
    const float fade = 1.0f - glm::smoothstep(glm::radians(kHeadRightFadeFromDeg), glm::radians(kHeadRightFadeGoneDeg), tilt);
    const float back = give * std::tanh(tilt / give) * (kNoFade ? 1.0f : glm::mix(fade, 1.0f, glm::clamp(fadeOff, 0.0f, 1.0f)));
    return glm::mat3(glm::rotate(glm::mat4(1.0f), -back, about));
}

/// C as the run has it: kHeadRightDeg, or the lever IK_HEAD_RIGHT_DEG (read once).
const float kGiveDeg = envOr<float>("IK_HEAD_RIGHT_DEG", kHeadRightDeg);

} // namespace

/// rightIdleHead's once-per-drag search: the chain from the rig's neck base up to the head
/// (m_jsHeadChain; empty where the rig has none), the bone it stands on (m_jsHeadBase: the chest's
/// top), and the righting the press found, UNDONE, in the chest's frame — what the user posed the
/// head to over and above the righting (m_jsHeadIntrinsic), with how far that righting was faded
/// by a deep tilt (m_jsHeadIntrinsicHang).
void Armature::findHeadChain() {
    const IkRig& rig = *m_ikRig;
    m_jsHeadFound = true;
    m_jsHeadChain.clear();
    m_jsHeadBase = -1;
    const int head = rig.headNode();
    const int neck = rig.neckBase();
    std::vector<int> chain;
    for (int cur = head; cur >= 0 && neck >= 0; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
        chain.insert(chain.begin(), cur);
        if (cur == neck) {
            break;
        }
    }
    if (!chain.empty() && chain.front() == neck && m_bones[static_cast<std::size_t>(neck)].parent >= 0) {
        m_jsHeadChain = chain;
        m_jsHeadBase = m_bones[static_cast<std::size_t>(neck)].parent;
        const glm::mat3& base = m_jsStartRot[static_cast<std::size_t>(m_jsHeadBase)];
        // K = chest0^T . righting(chest0)^T . chest0: the drag-start righting UNDONE, in the chest's frame.
        m_jsHeadIntrinsic = glm::transpose(base) * glm::transpose(rightingOf(base, kGiveDeg)) * base;
        // (... and how far the righting was FADED at the press — on all fours or lying down the
        // neck is not held up, and the head's hang is captured here as if the user had posed it.
        // That share of the intrinsic relaxes as the body RISES: stood up by the hips off all
        // fours she kept looking 57 degrees down. A head the user turned on an upright trunk
        // keeps its turn. 2026-10-28.)
        {
            const glm::vec3 axis0 = glm::normalize(base * glm::vec3(0.0f, 1.0f, 0.0f));
            const float     tilt0 = std::acos(glm::clamp(axis0.y, -1.0f, 1.0f));
            m_jsHeadIntrinsicHang = glm::smoothstep(glm::radians(kHeadRightFadeFromDeg), glm::radians(kHeadRightFadeGoneDeg), tilt0);
        }
    }
}

bool Armature::rightIdleHead() {
    static const bool  kNoRight = std::getenv("IK_NO_HEAD_RIGHT") != nullptr; // A/B probe
    static const bool  kTrace = std::getenv("IK_HEAD_RIGHT_TRACE") != nullptr;
    if (kNoRight || !m_ikRig || !m_ikRig->dragActive()) {
        return false;
    }
    const IkRig&      rig = *m_ikRig;
    const std::size_t n = m_bones.size();
    if (m_jsStartRot.size() != n || m_ikStartEuler.size() != n) {
        return false;
    }
    if (!m_jsHeadFound) {
        findHeadChain();
    }
    if (m_jsHeadChain.empty()) {
        return false;
    }
    // Which of the chain's bones has the SOLVE got? (A bone is one of its unknowns when a child of
    // it is active.) The righting works with the rest: under a HEAD drag that is the head bone
    // alone (its own channels do nothing for the grabbed joint's place, so the solve leaves them).
    // And what it gives back is the TRUNK's tilt, never the neck's own bend: drag a head sideways
    // and it tilts that way, pull it forward and it nods — that is what grabbing a head is FOR,
    // and what every posing tool's users expect of it (levelling a dragged head outright was
    // tried, 2026-09-21: a head slid sideways on a level gaze is a pose nobody asks for). But a
    // BOW made by the head tilts the chest 35 degrees under a neck flexed 30 more, and riding it
    // she stared back at her own feet: the head bone gives the chest's share back, as under any
    // other drag.
    static const bool kNoDragLevel = std::getenv("IK_NO_HEAD_DRAG_LEVEL") != nullptr; // A/B probe
    const std::vector<char>& active = rig.activeNodes();
    std::vector<char>        inChain(n, 0);
    std::vector<char>        owned(n, 0);
    for (const int bone : m_jsHeadChain) {
        inChain[static_cast<std::size_t>(bone)] = 1;
    }
    for (std::size_t i = 0; i < n && i < active.size(); ++i) {
        const int p = m_bones[i].parent;
        if (active[i] && p >= 0 && inChain[static_cast<std::size_t>(p)]) {
            owned[static_cast<std::size_t>(p)] = 1;
        }
    }
    // (... and the chain bones THE FACE LIFT has given the solve this tick — m_jsNeckLift, a pelvis drag
    // going down with the trunk tilted — are the solve's, as under a head drag.)
    for (const int bone : m_jsHeadChain) {
        if (bone >= 0 && static_cast<std::size_t>(bone) < m_jsNeckLift.size() && m_jsNeckLift[static_cast<std::size_t>(bone)]) {
            owned[static_cast<std::size_t>(bone)] = 1;
        }
    }
    m_jsHeadFree.clear();
    for (const IkEffector& pin : rig.pins()) {
        for (int cur = pin.node; cur >= 0; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
            if (inChain[static_cast<std::size_t>(cur)]) {
                return false; // a pin or a floor contact in the head: held
            }
        }
    }
    bool anyOwned = false;
    for (const int bone : m_jsHeadChain) {
        anyOwned = anyOwned || owned[static_cast<std::size_t>(bone)];
    }
    if (anyOwned && kNoDragLevel) {
        return false;
    }
    for (const int bone : m_jsHeadChain) {
        if (!owned[static_cast<std::size_t>(bone)]) {
            m_jsHeadFree.push_back(bone);
        }
    }
    if (m_jsHeadFree.empty()) {
        return false;
    }
    const glm::mat3 baseNow(m_poseGlobal[static_cast<std::size_t>(m_jsHeadBase)]);
    // The target: the chest's rotation, RIGHTED — less the righting the drag found, which is part
    // of the pose it began with — and then the chain as it would RIDE: the solve's bones as the
    // solve has them, the righting's own at their drag-start values. (With the whole chain the
    // righting's this is the head's drag-start rotation in the chest's righted frame.)
    // (The PRESS's values — pressEuler — as the intrinsic above is the press's: m_ikStartEuler is
    // re-based by a hips or trunk lift-off, to a neck the righting had already turned, and paired
    // with it the righting the press found was undone twice — lowered back onto her feet in the
    // same drag, a figure whose drag began bowed looked down by it. 2026-12-01.)
    glm::mat3 rides(1.0f);
    for (const int b : m_jsHeadChain) {
        const Bone&     bone = m_bones[static_cast<std::size_t>(b)];
        const glm::vec3 e = owned[static_cast<std::size_t>(b)] ? m_boneEuler[static_cast<std::size_t>(b)]
                                                               : pressEuler(static_cast<std::size_t>(b));
        rides = rides * glm::mat3(bone.orient) * glm::mat3(eulerMatrix(e, bone.rotationOrder)) * glm::mat3(bone.invOrient);
    }
    glm::mat3 intrinsic = m_jsHeadIntrinsic;
    {
        const float relax = kNoRiseTrunkHome ? 0.0f : glm::clamp(m_jsTrunkHomeShare * m_jsHeadIntrinsicHang, 0.0f, 1.0f);
        if (relax > 1.0e-4f) {
            const glm::quat k = glm::normalize(glm::quat_cast(m_jsHeadIntrinsic));
            intrinsic = glm::mat3_cast(glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), k, 1.0f - relax));
        }
    }
    const glm::mat3 target = rightingOf(baseNow, kGiveDeg, m_jsReachHinge) * baseNow * intrinsic * rides;

    // The chain's channels, and the head's rotation as a function of them.
    struct Channel {
        int   bone;
        int   axis;
        float weight; // range^2 (degrees^2)
        float lo, hi;
        bool  limited;
    };
    std::vector<Channel> channels;
    for (const int b : m_jsHeadFree) {
        const Bone& bone = m_bones[static_cast<std::size_t>(b)];
        for (int a = 0; a < 3; ++a) {
            if (isLockedChannel(b, a)) {
                continue;
            }
            const float range = bone.rotMax[a] - bone.rotMin[a];
            const float share = bone.rotLimited[a] ? glm::clamp(range, 20.0f, kHeadRightRangeCap) : kHeadRightRangeCap;
            channels.push_back({b, a, share * share, bone.rotMin[a], bone.rotMax[a], bone.rotLimited[a]});
        }
    }
    if (channels.empty()) {
        return false;
    }
    std::vector<glm::vec3> euler(m_jsHeadChain.size());
    for (std::size_t k = 0; k < m_jsHeadChain.size(); ++k) {
        euler[k] = m_boneEuler[static_cast<std::size_t>(m_jsHeadChain[k])];
    }
    const auto slot = [&](int bone) {
        return static_cast<std::size_t>(std::find(m_jsHeadChain.begin(), m_jsHeadChain.end(), bone) - m_jsHeadChain.begin());
    };
    const auto headRotation = [&](const std::vector<glm::vec3>& eulers) {
        glm::mat3 rotation = baseNow;
        for (std::size_t k = 0; k < m_jsHeadChain.size(); ++k) {
            const Bone& bone = m_bones[static_cast<std::size_t>(m_jsHeadChain[k])];
            rotation = rotation * glm::mat3(bone.orient) * glm::mat3(eulerMatrix(eulers[k], bone.rotationOrder)) *
                       glm::mat3(bone.invOrient);
        }
        return rotation;
    };
    std::vector<char> fixed(channels.size(), 0);
    for (int pass = 0; pass < 4; ++pass) {
        const glm::mat3 now = headRotation(euler);
        const glm::vec3 miss = rotationVector(target * glm::transpose(now));
        // J (3 x channels, radians per degree) by differences; y = W J^T (J W J^T + 1/w)^-1 (miss + J d).
        std::vector<glm::vec3> column(channels.size(), glm::vec3(0.0f));
        std::vector<glm::vec3>& nudged = m_jsHeadNudgeBuf; // (the chain's Euler with ONE channel nudged: copied once a pass, the channel put back after its column)
        nudged = euler;
        glm::vec3              rhs = miss;
        glm::mat3              dual(0.0f);
        for (std::size_t c = 0; c < channels.size(); ++c) {
            if (fixed[c]) {
                continue;
            }
            const std::size_t k = slot(channels[c].bone);
            nudged[k][channels[c].axis] += 0.5f;
            column[c] = rotationVector(headRotation(nudged) * glm::transpose(now)) / 0.5f;
            nudged[k][channels[c].axis] = euler[k][channels[c].axis];
            const float away = euler[k][channels[c].axis] -
                               pressEuler(static_cast<std::size_t>(channels[c].bone))[channels[c].axis];
            rhs += column[c] * away;
            for (int r = 0; r < 3; ++r) {
                for (int q = 0; q < 3; ++q) {
                    dual[q][r] += channels[c].weight * column[c][r] * column[c][q];
                }
            }
        }
        for (int r = 0; r < 3; ++r) {
            dual[r][r] += 1.0f / kHeadRightHold;
        }
        const glm::vec3 lambda = glm::inverse(dual) * rhs;
        bool            clamped = false;
        for (std::size_t c = 0; c < channels.size(); ++c) {
            if (fixed[c]) {
                continue;
            }
            const std::size_t k = slot(channels[c].bone);
            float value = pressEuler(static_cast<std::size_t>(channels[c].bone))[channels[c].axis] +
                          channels[c].weight * glm::dot(column[c], lambda);
            if (channels[c].limited && (value < channels[c].lo || value > channels[c].hi)) {
                value = glm::clamp(value, channels[c].lo, channels[c].hi);
                fixed[c] = 1;
                clamped = true;
            }
            euler[k][channels[c].axis] = value;
        }
        if (!clamped && glm::length(miss) < 1.0e-4f) {
            break;
        }
    }
    // Toward it, the largest channel kHeadRightStepDeg a tick.
    float farthest = 0.0f;
    for (std::size_t k = 0; k < m_jsHeadChain.size(); ++k) {
        const glm::vec3 delta = euler[k] - m_boneEuler[static_cast<std::size_t>(m_jsHeadChain[k])];
        farthest = std::max({farthest, std::abs(delta.x), std::abs(delta.y), std::abs(delta.z)});
    }
    if (farthest < 0.005f) {
        return false;
    }
    const float share = std::min(1.0f, kHeadRightStepDeg / farthest);
    for (std::size_t k = 0; k < m_jsHeadChain.size(); ++k) {
        const std::size_t b = static_cast<std::size_t>(m_jsHeadChain[k]);
        m_boneEuler[b] += (euler[k] - m_boneEuler[b]) * share;
        clampBoneEuler(m_jsHeadChain[k]);
        recomposePoseLocal(b);
        if (b < m_jsPostStepEuler.size() && !owned[b]) {
            m_jsPostStepEuler[b] = m_boneEuler[b];
            m_jsPostStepTurned[b] = 1;
        }
    }
    computeSkinMatrices();
    if (kTrace) {
        const glm::vec3 up = glm::mat3(m_poseGlobal[static_cast<std::size_t>(m_jsHeadBase)]) * glm::vec3(0.0f, 1.0f, 0.0f);
        const glm::vec3 look = glm::mat3(m_poseGlobal[static_cast<std::size_t>(m_jsHeadChain.back())]) * glm::vec3(0.0f, 0.0f, 1.0f);
        std::fprintf(stderr, "[head] chest tilt %.1f deg, gaze %.1f deg, step share %.2f, miss %.2f deg |",
                     glm::degrees(std::acos(glm::clamp(up.y, -1.0f, 1.0f))),
                     glm::degrees(std::asin(glm::clamp(look.y, -1.0f, 1.0f))), share,
                     glm::degrees(glm::length(rotationVector(target * glm::transpose(headRotation(euler))))));
        for (std::size_t k = 0; k < m_jsHeadChain.size(); ++k) {
            const glm::vec3& e = m_boneEuler[static_cast<std::size_t>(m_jsHeadChain[k])];
            std::fprintf(stderr, " %s(%.1f %.1f %.1f)", m_boneNames[static_cast<std::size_t>(m_jsHeadChain[k])].c_str(), e.x, e.y, e.z);
        }
        std::fputc(10, stderr);
    }
    return true;
}

} // namespace pose
