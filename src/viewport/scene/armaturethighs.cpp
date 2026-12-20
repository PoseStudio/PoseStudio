// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturethighs.cpp
 * @brief SOFT THIGHS (2026-11-30; the user: "We have started to build this in the breasts and
 *        buttocks, we should probably also build some of this jiggle movement into the thighs"):
 *        the thighs' flesh jiggles with the legs' movement.
 *
 * THE BUTTOCKS' MODEL, ON THE THIGH (armaturebuttocks.cpp has the reasoning): no bone carries a
 * thigh's flesh apart from the thigh itself, so the jiggle is a SOFT-BODY DELTA FIELD the GPU
 * blends before skinning — at import every render vertex of the thigh's skin gets three
 * bind-space deltas of the field's weight, along bind x, y and z (thighFieldWeight), and the
 * three CORRECTIVE WEIGHTS per thigh are a mass's displacement in metres (softBodyWeight). Every
 * bind is translation-only, so the bind's axes are the thigh bone's own at rest, and the skinning
 * carries the deltas round with the thigh: the flesh moves in the THIGH's frame however the leg
 * is posed.
 *
 * WHERE (thighFieldWeight): along the bone from the hip joint to the knee the field rises over
 * the first third (the buttocks' field has the top of the leg), is whole through the middle and
 * is gone before the knee (kThighFrom / kThighTo: a knee does not wobble); it follows the SHARE
 * of a vertex's skin weights that the thigh and its twist helpers hold, never the dominant bone
 * alone, so it fades into the pelvis's skin and the shin's with the weights themselves and leaves
 * no step where the dominance changes; and round the limb the soft side — the inner thigh and
 * the back of it — moves more than the front and the outer side (kThighFirm: the quadriceps and
 * the band down the outside are firm), so the field is a wobble of flesh on a leg, not a leg
 * that bends.
 *
 * THE MASS: per thigh a point mass on springs in the thigh bone's frame, three axes, with NO
 * RESTING DISPLACEMENT (a pose changes nothing: no hang); only the ACCELERATION of the thigh's
 * middle moves it — half way from the hip joint to the knee, read as the buttocks read the hips'
 * (the velocity smoothed, differenced, smoothed again, a dead band, a cap) — so a leg swung, a
 * knee drawn up, a step, a hip jolted and a landing each set it off, and a slow move leaves it
 * still. Across the bone it sways (kThighAcross), along it it slides (kThighAlong: a landing
 * sends the flesh down the leg and back); quicker than a cheek (kThighHz). Each thigh reads its
 * OWN acceleration — which is not "only the leg the user moved": a foot swung out shifts the hips'
 * weight over the standing leg, and that thigh's middle moves as sharply (3.9 mm against the
 * swung leg's 3.5 on the base figure).
 *
 * Nothing of it is in the pose. softbody::thighMotion() (the Soft Body Physics tab's "Thighs
 * jiggle with movement", with a Softness of its own) is OFF in the core, so the harness runs the
 * engine as it was. POSESTUDIO_BREAST_TRACE=1 prints the set-up, =2 the left thigh per tick;
 * POSESTUDIO_THIGH_ACROSS / _ALONG (mm per g), _HZ, _CAP (mm) and _IMPACT are the levers.
 */

#include "armature.h"
#include "armaturesoftbodyshared.h" // the env levers' reader, the trace switches, "still moving"

#include "ikrig.h"
#include "rigroles.h"
#include "smoothstep.h" // smooth01
#include "softbodysettings.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace pose {

namespace {

constexpr float kThighFrom0 = 0.10f;   ///< Along the bone (0 the hip joint, 1 the knee) the field begins here ...
constexpr float kThighFrom1 = 0.36f;   ///< ... and is whole from here: the top of the leg is the buttocks' field's ...
constexpr float kThighTo0 = 0.60f;     ///< ... whole to here ...
constexpr float kThighTo1 = 0.90f;     ///< ... and gone here: the knee does not wobble.
constexpr float kThighShare0 = 0.10f;  ///< A vertex takes none of the field while the thigh holds under this share of its skin weights ...
constexpr float kThighShare1 = 0.70f;  ///< ... and all of it from this share.
constexpr float kThighFirm = 0.50f;    ///< The field's weight on the FIRM side of the limb (front and outer): the soft side (inner and back) is 1.
constexpr float kThighSoftBack = 0.6f; ///< The soft side's direction: toward the other leg, and this much toward the back.

constexpr float kThighAcrossDefault = 0.0096f; ///< Compliance across the bone (m per g). THE USER'S FIRST LOOK (2026-12-01): "too bouncy at 100 %; when I set it to 60 % it looks right, so make this amount the default" — 16 until then, and 0.6 of it now (the along-bone compliance and the landing's kick with it: the three the Softness dial scales).
constexpr float kThighAlongDefault = 0.0084f;  ///< Compliance along the bone (m per g): the flesh slides down the leg at a landing and back (14 until the user's first look).
constexpr float kThighHzDefault = 3.0f;       ///< The wobble's frequency: quicker than a cheek's 2.4 (less mass on a shorter tether).
constexpr float kThighDamping = 0.55f;        ///< Its damping ratio: one swing past the rest and a settle.
constexpr float kThighCapDefault = 0.016f;    ///< The stiffening spring's cap (m): the excursion past which the tissue runs out.
constexpr float kThighStiffenMax = 16.0f;     ///< The stiffening factor is capped here (stability with the substeps).
constexpr float kThighSubstepHz = 480.0f;     ///< The spring is integrated in steps no longer than 1 / this (semi-implicit Euler: omega × step well under 2 at any tick length).
constexpr float kThighDetune = 0.985f;        ///< The right thigh's frequency against the left's: the two never move quite together.
constexpr float kThighImpactShareDefault = 0.09f; ///< THE LANDING'S KICK: the share of the impact speed the flesh keeps as the leg stops (0.3, three quarters of a cheek's, slid it 21 mm down the leg from a 50 cm drop: too far for a thigh; 0.15 until the user's first look).
constexpr float kThighJoltShare = 0.7f;       ///< The share of the thigh's acceleration the mass feels (the cheeks').
// THE READER'S NUMBERS (SoftBodyAccelReader, armaturesoftbody.h) are the thighs' OWN, typed here
// and not shared: they began as the cheeks' (armaturebuttocks.cpp) on 2026-11-30 and nothing ties
// the two — retune either part and the other stays as it was looked at.
constexpr float kThighVelSmooth = 0.4f;       ///< The velocity low-passed by this a tick ...
constexpr float kThighAccelSmooth = 0.3f;     ///< ... the acceleration by this ...
constexpr float kThighAccelDeadG = 0.15f;     ///< ... accelerations under this (g) read as none: a trembling hand moves nothing ...
constexpr float kThighAccelMaxG = 1.5f;       ///< ... and they are read up to this.

const float kThighAcross = envNonEmptyOr("POSESTUDIO_THIGH_ACROSS", kThighAcrossDefault * 1000.0f) / 1000.0f;
const float kThighAlong = envNonEmptyOr("POSESTUDIO_THIGH_ALONG", kThighAlongDefault * 1000.0f) / 1000.0f;
const float kThighHz = envNonEmptyOr("POSESTUDIO_THIGH_HZ", kThighHzDefault);
const float kThighCap = envNonEmptyOr("POSESTUDIO_THIGH_CAP", kThighCapDefault * 1000.0f) / 1000.0f;
const float kThighImpactShare = envNonEmptyOr("POSESTUDIO_THIGH_IMPACT", kThighImpactShareDefault);

} // namespace

void Armature::setupThighs() {
    m_thighs.clear();
    m_thighSkin.clear();
    m_thighDynamic = false;
    m_thighsReady = true;
    if (!m_ikRig || !m_ikRig->roles().built() || m_bones.empty()) {
        return;
    }
    const RigRoles&               roles = m_ikRig->roles();
    const std::vector<glm::vec3>& bind = m_ikBindPos; // (model space; binds are translation-only)
    m_thighSkin.assign(m_bones.size(), 0);
    for (const RigSide roleSide : {RigSide::Left, RigSide::Right}) {
        Thigh thigh;
        thigh.side = roleSide == RigSide::Left ? 1.0f : -1.0f;
        thigh.bone = roles.find(RigRole::Thigh, roleSide);
        thigh.knee = roles.find(RigRole::Shin, roleSide);
        if (thigh.bone < 0 || thigh.knee < 0 || !boneUnder(thigh.knee, thigh.bone)) {
            m_thighs.clear();
            break;
        }
        thigh.hipBind = bind[static_cast<std::size_t>(thigh.bone)];
        thigh.kneeBind = bind[static_cast<std::size_t>(thigh.knee)];
        const glm::vec3 span = thigh.kneeBind - thigh.hipBind;
        thigh.length = glm::length(span);
        if (thigh.length < 1e-3f) {
            m_thighs.clear();
            break;
        }
        thigh.axisBind = span / thigh.length;
        // THE SOFT SIDE: toward the other leg and a little toward the back, square to the bone.
        glm::vec3 soft(-thigh.side, 0.0f, -kThighSoftBack);
        soft -= thigh.axisBind * glm::dot(soft, thigh.axisBind);
        thigh.softBind = glm::length(soft) > 1e-4f ? glm::normalize(soft) : glm::vec3(-thigh.side, 0.0f, 0.0f);
        // THE THIGH'S SKIN: the thigh bone's and what hangs from it above the knee (its twist
        // helpers), never the shin's subtree.
        std::vector<int> bones;
        collectSubtree(thigh.bone, bones);
        const unsigned char mark = roleSide == RigSide::Left ? 1 : 2;
        for (const int b : bones) {
            if (b >= 0 && static_cast<std::size_t>(b) < m_thighSkin.size() && !boneUnder(b, thigh.knee)) {
                m_thighSkin[static_cast<std::size_t>(b)] = mark;
            }
        }
        if (kSoftBodyTrace) {
            std::fprintf(stderr, "[thigh] %s: %s to %s, %.0f mm long\n", thigh.side > 0.0f ? "L" : "R",
                         m_boneNames[static_cast<std::size_t>(thigh.bone)].c_str(), m_boneNames[static_cast<std::size_t>(thigh.knee)].c_str(),
                         thigh.length * 1000.0f);
        }
        m_thighs.push_back(thigh);
    }
    if (m_thighs.size() != 2) {
        m_thighs.clear();
        m_thighSkin.clear();
    }
}

float Armature::thighFieldWeight(const glm::vec3& bindPos, const glm::uvec4& joints, const glm::vec4& weights, int& side) const {
    float out[2] = {0.0f, 0.0f};
    thighFieldWeights(bindPos, joints, weights, out);
    side = out[0] <= 0.0f && out[1] <= 0.0f ? -1 : out[0] >= out[1] ? 0 : 1;
    return side < 0 ? 0.0f : out[side];
}

void Armature::thighFieldWeights(const glm::vec3& bindPos, const glm::uvec4& joints, const glm::vec4& weights, float out[2]) const {
    out[0] = out[1] = 0.0f;
    if (m_thighs.size() != 2 || m_thighSkin.empty()) {
        return;
    }
    // The share of this vertex's skin weights each thigh holds.
    float share[2] = {0.0f, 0.0f};
    for (int k = 0; k < 4; ++k) {
        if (weights[k] <= 0.0f || joints[k] >= m_thighSkin.size()) {
            continue;
        }
        const unsigned char mark = m_thighSkin[joints[k]];
        if (mark == 1) {
            share[0] += weights[k];
        } else if (mark == 2) {
            share[1] += weights[k];
        }
    }
    // BY SHARE, BOTH THIGHS: skin weighted to both (the crotch) takes each thigh's field in
    // proportion to its share, the two together as much as one thigh's skin of the same total
    // takes. Given to the thigh with the larger share alone, as it was, the field jumped from one
    // thigh's mass to the other's where the two shares crossed. Skin of one thigh — nearly all of
    // it — is as it was, to the bit.
    const float total = share[0] + share[1];
    if (total <= kThighShare0) {
        return;
    }
    const float eligible = smooth01(kThighShare0, kThighShare1, total);
    for (int s = 0; s < 2; ++s) {
        if (share[s] <= 0.0f) {
            continue;
        }
        const Thigh&    thigh = m_thighs[static_cast<std::size_t>(s)];
        const glm::vec3 rel = bindPos - thigh.hipBind;
        const float     along = glm::dot(rel, thigh.axisBind);
        const float     t = along / thigh.length;
        const float     axial = smooth01(kThighFrom0, kThighFrom1, t) * (1.0f - smooth01(kThighTo0, kThighTo1, t));
        if (axial <= 0.0f) {
            continue;
        }
        // Round the limb: the soft side whole, the firm side kThighFirm of it.
        const glm::vec3 radial = rel - thigh.axisBind * along;
        const float     r = glm::length(radial);
        float           round = 1.0f;
        if (r > 1e-4f) {
            round = glm::mix(kThighFirm, 1.0f, 0.5f + 0.5f * glm::dot(radial / r, thigh.softBind));
        }
        const float proportion = share[s] == total ? 1.0f : share[s] / total;
        out[s] = axial * eligible * round * proportion;
    }
}

void Armature::tickThighs(float dt, float readDt, bool& movingOut) {
    if (!softbody::thighMotion() || !m_thighsReady || m_thighs.empty()) {
        return;
    }
    if (!m_thighDynamic) {
        for (Thigh& t : m_thighs) {
            t.reader.startAtRest(); // (the first tick of a sequence: the body stood still until now)
            t.disp = glm::vec3(0.0f);
            t.vel = glm::vec3(0.0f);
        }
    }
    const float sized = m_ikRig ? m_ikRig->sizeScale() : 1.0f; // (by the figure's size, as the buttocks': armaturebuttocks.cpp)
    const float strength = softbody::thighStrength() * sized;
    const int   substeps = softBodySubsteps(dt, kThighSubstepHz, 4); // (the tick in seconds, kThighSubstepHz a second)
    const float h = dt / static_cast<float>(substeps);
    bool        moving = false;
    for (Thigh& t : m_thighs) {
        if (t.bone < 0 || t.knee < 0 || static_cast<std::size_t>(t.bone) >= m_poseGlobal.size() ||
            static_cast<std::size_t>(t.knee) >= m_poseGlobal.size()) {
            continue;
        }
        // THE THIGH'S MIDDLE, half way from the hip joint to the knee: its acceleration is what
        // the flesh feels (a leg swung about its socket moves the middle, and the hips' own
        // travel carries it too).
        const glm::vec3 hip(m_transform * m_poseGlobal[static_cast<std::size_t>(t.bone)][3]);
        const glm::vec3 knee(m_transform * m_poseGlobal[static_cast<std::size_t>(t.knee)][3]);
        float           mag = 0.0f;
        const glm::vec3 felt = t.reader.sample(0.5f * (hip + knee), readDt, kThighVelSmooth, kThighAccelSmooth, kThighAccelDeadG, // (readDt: the tick's real length — tickSoftBody)
                                               kThighAccelMaxG, mag);
        // Into the thigh's frame: the rest the mass is drawn to is the acceleration's alone — it
        // lags behind the leg — across the bone and along it.
        const glm::vec3 a = worldInBoneFrame(t.bone, felt) * kThighJoltShare;
        const glm::vec3 across = a - t.axisBind * glm::dot(a, t.axisBind);
        const glm::vec3 rest = (-(kThighAcross * across) - kThighAlong * (t.axisBind * glm::dot(a, t.axisBind))) * strength;
        const float     omega = glm::two_pi<float>() * kThighHz * (t.side < 0.0f ? kThighDetune : 1.0f);
        for (int k = 0; k < substeps; ++k) {
            softBodyStiffenedStep(t.disp, t.vel, rest, omega, kThighDamping, kThighCap * sized, kThighStiffenMax, h);
        }
        if (!std::isfinite(t.disp.x + t.disp.y + t.disp.z + t.vel.x + t.vel.y + t.vel.z)) {
            t.disp = glm::vec3(0.0f);
            t.vel = glm::vec3(0.0f);
            t.reader.reset(); // (as the buttocks' and the breasts' guards: a NaN in the reader stays there)
        }
        if (!softBodyAtRest(rest - t.disp, t.vel)) {
            moving = true;
        }
        if (kSoftBodyTickTrace && t.side > 0.0f) {
            std::fprintf(stderr, "[thigh-tick] accel %.2f g | disp %+.1f %+.1f %+.1f mm (rest %+.1f %+.1f %+.1f)\n", mag * kThighJoltShare,
                         t.disp.x * 1000.0f, t.disp.y * 1000.0f, t.disp.z * 1000.0f, rest.x * 1000.0f, rest.y * 1000.0f, rest.z * 1000.0f);
        }
    }
    m_thighDynamic = true;
    movingOut = movingOut || moving;
}

void Armature::kickThighs(float impactSpeed) {
    if (!softbody::thighMotion() || !m_thighsReady || m_thighs.empty() || impactSpeed <= 0.0f) {
        return;
    }
    if (!m_thighDynamic) {
        for (Thigh& t : m_thighs) {
            t.disp = glm::vec3(0.0f);
            t.vel = glm::vec3(0.0f);
        }
        m_thighDynamic = true;
    }
    for (Thigh& t : m_thighs) {
        if (t.bone < 0 || static_cast<std::size_t>(t.bone) >= m_poseGlobal.size()) {
            continue;
        }
        // The kick is the landing's whole deceleration: the reader forgets the fall.
        t.reader.reset();
        t.vel += worldInBoneFrame(t.bone, glm::vec3(0.0f, -1.0f, 0.0f)) *
                 (impactSpeed * kThighImpactShare * softbody::thighStrength() * (m_ikRig ? m_ikRig->sizeScale() : 1.0f));
    }
}

void Armature::settleThighs() {
    m_thighDynamic = false;
    for (Thigh& t : m_thighs) {
        t.reader.reset();
        t.disp = glm::vec3(0.0f);
        t.vel = glm::vec3(0.0f);
    }
}

bool Armature::thighsMoving() const {
    if (!m_thighDynamic || !softbody::thighMotion()) {
        return false;
    }
    for (const Thigh& t : m_thighs) {
        if (!softBodyAtRest(t.disp, t.vel)) {
            return true;
        }
    }
    return false;
}

float Armature::thighDisplacement(int side, int axis) const {
    if (!softbody::thighMotion() || !m_thighsReady || !m_thighDynamic || side < 0 || axis < 0 || axis > 2 ||
        static_cast<std::size_t>(side) >= m_thighs.size()) {
        return 0.0f;
    }
    return m_thighs[static_cast<std::size_t>(side)].disp[axis];
}

float Armature::thighMoveMm(int side) const {
    if (!softbody::thighMotion() || !m_thighsReady || !m_thighDynamic || side < 0 || static_cast<std::size_t>(side) >= m_thighs.size()) {
        return 0.0f;
    }
    return 1000.0f * glm::length(m_thighs[static_cast<std::size_t>(side)].disp);
}

} // namespace pose
