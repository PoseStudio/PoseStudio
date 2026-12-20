// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturebreastdent.cpp
 * @brief THE DENT, the Armature's half (2026-12-05; the user: "when a limb or hand touches the
 *        breast it should indent somewhat as well as move ... it is not indenting where the limb
 *        is touching, which naturally happens on larger breasts"): where the limbs' skin is as
 *        posed, how much of a press a breast takes up by denting, how deep it may dent, and what
 *        the Model last read of its drawn skin. The reading itself — the breast's vertices against
 *        the limbs' skin — is the Model's (breastdent.h), which has the vertices.
 *
 * THE LIMBS' SKIN is the skin shell's (ik/skinshell.h): every arm's, leg's, hand's and foot's
 * bone that carries a signed-distance field of its skin; a FINGER, which carries none (a finger is
 * thinner than a field's grid), is a capsule from its joint to the next, its radius the median
 * distance of its skin's probes from that segment — fitted once, on first use.
 *
 * HOW MUCH OF A PRESS IS A DENT (breastDentShare): a breast under a limb both moves out of the way
 * (the contact: armaturebreastcontact.cpp) and is impressed where the limb lies — the fuller and
 * softer it is, the more of the press the dent takes: kDentShareBase + kDentSharePerFull per unit
 * of fullness, a fifth of the press on a flat chest to half on the fullest, by the Soft Body tab's
 * Squish (0: the breast moves as one piece, no dent). The contact moves the mass by the rest and
 * leaves the limb in the breast by the share; the dent takes it up where it is. ONLY WHERE THE
 * DENT IS DRAWN (setBreastDentDrawn, by the Model that found the breasts' vertices): an armature
 * with no Model — the IK harness's — moves the mass by the whole press, as before the dent.
 *
 * POSESTUDIO_BREAST_NO_DENT=1 is the A/B (the breasts as before: moved and squashed, never
 * dented); levers POSESTUDIO_BREAST_DENT_SHARE_BASE / _PER_FULL / _MOST (the share's line, and
 * the deepest dent as a share of the breast's depth).
 * Qt-free (std + GLM).
 */

#include "armature.h"
#include "armaturesoftbodyshared.h"

#include "ikmath.h" // normalizedFrame
#include "ikrig.h"
#include "skinshell.h"
#include "softbodysettings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace pose {

namespace {

const bool  kNoDent = envSet("POSESTUDIO_BREAST_NO_DENT");
const float kDentShareBase = envNonEmptyOr("POSESTUDIO_BREAST_DENT_SHARE_BASE", 0.20f);
const float kDentSharePerFull = envNonEmptyOr("POSESTUDIO_BREAST_DENT_SHARE_PER_FULL", 0.15f);
/// The share is never under this on a breast that moves at all, nor over the most (a breast is
/// still moved by most of a press).
constexpr float kDentShareLeast = 0.15f;
constexpr float kDentShareMost = 0.5f;
/// ... and the tab's Squish takes it this far at most (Squish 200).
constexpr float kDentSquishMost = 1.4f;
/// The deepest dent: this share of the breast's body's half-depth (Breast::squashRadii.z: 21 mm on
/// the base female, 27 on the fullest bust here) — half the breast's depth.
const float kDentMostShare = envNonEmptyOr("POSESTUDIO_BREAST_DENT_MOST", 1.0f);
/// A breast with no body measured (squashRadii zero): its depth taken as this a unit of fullness (m).
constexpr float kDentDepthPerFull = 0.04f;
/// A finger's capsule: its radius never under / over these (m, at the reference size).
constexpr float kFingerRadiusLeast = 0.004f;
constexpr float kFingerRadiusMost = 0.014f;
const bool kDentBoxDistance = envSet("POSESTUDIO_BREAST_DENT_BOX_DISTANCE");
/// How far past its skin a part is looked at (m): what a breast's skin that near it may be read against.
constexpr float kDentSkinMargin = 0.01f;

glm::vec3 closestOnSegment(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b) {
    const glm::vec3 ab = b - a;
    const float     len2 = glm::dot(ab, ab);
    const float     t = len2 > 1.0e-12f ? std::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f) : 0.0f;
    return a + ab * t;
}

} // namespace

float Armature::DentSkin::distance(const glm::vec3& p) const {
    if (field == nullptr) {
        return glm::length(p - closestOnSegment(p, a, b)) - radius;
    }
    const glm::vec3 local = toBone * (p - joint);
    float           d = 0.0f;
    if (field->distanceAt(local, d)) {
        return d;
    }
    // OUTSIDE THE GRID: the field at the nearest place inside it, plus the way there — a distance
    // changes by no more than the way, and at the grid's face the two agree. (It was the box's own
    // distance, a LOWER BOUND that is 0 at the face wherever the skin lies: in a grid's empty
    // corner, six centimetres from the skin, a breast's skin read as touching a forearm, and
    // flipped to 60 mm as it crossed into the grid — the twitch of 2026-12-06, and dents where no
    // limb was. POSESTUDIO_BREAST_DENT_BOX_DISTANCE=1 is the A/B.)
    const float box = field->outsideBy(local) + 1.0e-4f;
    if (kDentBoxDistance) {
        return box;
    }
    const float     inset = 1.0e-3f * field->cell;
    const glm::vec3 top = field->origin + field->cell * glm::vec3(static_cast<float>(field->nx - 1), static_cast<float>(field->ny - 1), static_cast<float>(field->nz - 1));
    const glm::vec3 inside = glm::clamp(local, field->origin + glm::vec3(inset), top - glm::vec3(inset));
    float           there = 0.0f;
    if (!field->distanceAt(inside, there)) {
        return box;
    }
    return there + glm::length(local - inside);
}

void Armature::breastDentSkins(std::vector<DentSkin>& out, bool atBind) const {
    out.clear();
    if (kNoDent || !m_ikRig || m_ikRig->skin() == nullptr || m_poseGlobal.size() != m_bones.size() || m_breasts.empty() ||
        (!atBind && !softbody::breastMotion())) {
        return;
    }
    const SkinShell& skin = *m_ikRig->skin();
    thread_local std::vector<IkRig::LimbSkinBone> bones;
    m_ikRig->limbSkinBones(bones);
    if (!m_dentFingersFitted) {
        // THE FINGERS' CAPSULES, once: from the finger's joint to its next joint (a leaf: to the
        // far end of its skin along the bone), the radius the median distance of its skin's
        // probes from that segment. (Every bind is translation-only: the probes, in the bone's
        // frame about its joint, are the bind's offsets from it.)
        m_dentFingersFitted = true;
        m_dentFingers.clear();
        const float scale = m_ikRig->sizeScale();
        for (const IkRig::LimbSkinBone& s : bones) {
            if (!s.finger || s.bone < 0 || static_cast<std::size_t>(s.bone) >= m_bones.size()) {
                continue;
            }
            const std::vector<glm::vec3>& probes = skin.probes(s.bone);
            if (probes.empty()) {
                continue;
            }
            const std::size_t bone = static_cast<std::size_t>(s.bone);
            glm::vec3         end(0.0f);
            bool              haveEnd = false;
            for (const int child : m_children[bone]) {
                const glm::vec3 offset = m_ikBindPos[static_cast<std::size_t>(child)] - m_ikBindPos[bone];
                if (glm::dot(offset, offset) > 1.0e-8f) {
                    end = offset;
                    haveEnd = true;
                    break;
                }
            }
            if (!haveEnd) {
                // A fingertip: along the way the finger goes (from its parent), to its skin's far end.
                const int parent = m_bones[bone].parent;
                glm::vec3 along = parent >= 0 ? m_ikBindPos[bone] - m_ikBindPos[static_cast<std::size_t>(parent)] : glm::vec3(0.0f);
                if (glm::dot(along, along) < 1.0e-10f) {
                    glm::vec3 mean(0.0f);
                    for (const glm::vec3& q : probes) {
                        mean += q;
                    }
                    along = mean;
                }
                const float alongLength = glm::length(along);
                if (alongLength < 1.0e-6f) {
                    continue;
                }
                along /= alongLength;
                float farthest = 0.0f;
                for (const glm::vec3& q : probes) {
                    farthest = std::max(farthest, glm::dot(q, along));
                }
                end = along * farthest;
            }
            std::vector<float> apart;
            apart.reserve(probes.size());
            for (const glm::vec3& q : probes) {
                apart.push_back(glm::length(q - closestOnSegment(q, glm::vec3(0.0f), end)));
            }
            std::nth_element(apart.begin(), apart.begin() + static_cast<std::ptrdiff_t>(apart.size() / 2), apart.end());
            const float radius = std::clamp(apart[apart.size() / 2], kFingerRadiusLeast * scale, kFingerRadiusMost * scale);
            if (!haveEnd) {
                // (The tip's own hemisphere ends where the skin does.)
                const float length = glm::length(end);
                end *= std::max(length - radius, 0.5f * length) / std::max(length, 1.0e-6f);
            }
            DentFinger finger;
            finger.bone = s.bone;
            finger.limb = s.limb;
            finger.a = glm::vec3(0.0f);
            finger.b = end;
            finger.radius = radius;
            m_dentFingers.push_back(finger);
        }
    }
    out.reserve(bones.size());
    for (const IkRig::LimbSkinBone& s : bones) {
        if (!s.field || s.bone < 0 || static_cast<std::size_t>(s.bone) >= m_bones.size()) {
            continue;
        }
        const SkinField& field = skin.field(s.bone);
        if (field.empty()) {
            continue;
        }
        const std::size_t bone = static_cast<std::size_t>(s.bone);
        const glm::mat3   turn = atBind ? glm::mat3(1.0f) : normalizedFrame(m_poseGlobal[bone]);
        DentSkin          part;
        part.field = &field;
        part.toBone = glm::transpose(turn);
        part.joint = atBind ? m_ikBindPos[bone] : glm::vec3(m_poseGlobal[bone][3]);
        part.centre = part.joint + turn * field.centre;
        part.reach = field.radius + kDentSkinMargin;
        part.bone = s.bone;
        part.limb = s.limb;
        out.push_back(part);
    }
    for (const DentFinger& finger : m_dentFingers) {
        const std::size_t bone = static_cast<std::size_t>(finger.bone);
        const glm::mat3   turn = atBind ? glm::mat3(1.0f) : normalizedFrame(m_poseGlobal[bone]);
        DentSkin          part;
        part.joint = atBind ? m_ikBindPos[bone] : glm::vec3(m_poseGlobal[bone][3]);
        part.a = part.joint + turn * finger.a;
        part.b = part.joint + turn * finger.b;
        part.radius = finger.radius;
        part.centre = 0.5f * (part.a + part.b);
        part.reach = 0.5f * glm::length(part.b - part.a) + finger.radius + kDentSkinMargin;
        part.bone = finger.bone;
        part.limb = finger.limb;
        out.push_back(part);
    }
}

float Armature::breastDentShare(int side) const {
    const Breast* b = breastOfSide(side);
    if (b == nullptr || kNoDent || kBreastNoSquash || !m_breastDentDrawn) {
        return 0.0f;
    }
    const float squish = std::min(softbody::breastSquish(), kDentSquishMost);
    if (squish <= 0.0f) {
        return 0.0f;
    }
    const float share = std::clamp(kDentShareBase + kDentSharePerFull * b->size, kDentShareLeast, kDentShareMost);
    return share * squish; // (no more than kDentShareMost x kDentSquishMost: both factors are held to theirs)
}

float Armature::breastDentMost(int side) const {
    const Breast* b = breastOfSide(side);
    if (b == nullptr || kNoDent) {
        return 0.0f;
    }
    const float depth = b->squashRadii.z > 0.0f ? b->squashRadii.z : kDentDepthPerFull * std::max(b->size, 0.3f);
    // (By the tab's Squish, and by its Softness as everything the breasts do — never deeper than at
    // 100 %, as the press into the chest: a breast at Softness 0 is firm, and is not dented.)
    const float softness = std::clamp(softbody::breastStrength(), 0.0f, 1.0f);
    return kDentMostShare * depth * std::min(std::max(softbody::breastSquish(), 0.0f), kDentSquishMost) * softness;
}

void Armature::setBreastDentReading(int side, float gap, float dent, float through) {
    if (side < 0 || side > 1) {
        return;
    }
    m_dentGap[side] = gap;
    m_dentDepth[side] = dent;
    m_dentThrough[side] = through;
}

float Armature::breastDentGap(int side) const {
    return side >= 0 && side <= 1 ? m_dentGap[side] : 1.0e9f;
}

float Armature::breastDentDepth(int side) const {
    return side >= 0 && side <= 1 ? m_dentDepth[side] : 0.0f;
}

float Armature::breastDentThrough(int side) const {
    return side >= 0 && side <= 1 ? m_dentThrough[side] : 0.0f;
}

} // namespace pose
