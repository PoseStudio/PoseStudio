// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturebuttocks.cpp
 * @brief SOFT BUTTOCKS (2026-11-05; the user: "can we do something similar for the buttocks? It
 *        would have to be way less pronounced, and no hang at all in different poses, just some
 *        jiggle on movement, probably about 50 % of what we have on the breasts"): the glutes'
 *        skin jiggles with the hips' movement.
 *
 * NO BONE CARRIES THE BUTTOCKS — the glutes' skin is the pelvis bone's and the upper thighs' on
 * every rig seen — so the breasts' rigid skin transform is no use here. The buttocks are a
 * SOFT-BODY DELTA FIELD blended by the GPU exactly as the pose correctives are (correctiveset.h):
 * at import every render vertex near a cheek's fullest point gets a bind-space delta of the
 * field's weight along the figure's lateral axis and another along her trunk (buttockFieldWeights:
 * a quartic bump of kButtockRadius about the APEX — the rearmost skin the pelvis bone or the hips
 * dominate on that side, behind the hip joint — by the share of the vertex's skin the hips, the
 * pelvis bone and that side's thigh hold, fading out in front of the hip joint; the two cheeks
 * share the cleft, and the thighs' field gives way to this one), and the two CORRECTIVE WEIGHTS per
 * cheek are the mass's displacement in metres (softBodyWeight). The skinning then carries the
 * delta with the pelvis as it carries the skin, so a seated cheek jiggles in the seated pelvis's
 * frame; the field exists on every figure from the import (the vertex ranges ride in the vertex
 * data) and its weights read 0 while the preference is off.
 *
 * THE MASS: each cheek is a point mass on springs in the hips' frame — sideways and along the
 * trunk, nothing in and out — with NO RESTING DISPLACEMENT: a pose changes nothing (no hang; the
 * breasts' pose term is left out), only the hips' ACCELERATION moves it, read as the breasts'
 * chest is (the hip joint's velocity smoothed, differenced, smoothed again, a dead band, a cap,
 * kButtockJoltShare of it felt), with the breasts' figure of eight (a drop spreads the cheeks a
 * little) and the landing's KICK. Compliance half the breasts' sideways and, along the trunk,
 * what the breasts' own was that day (kButtockSide, kButtockDown: the first look read the
 * up-and-down too subtle at half), its own frequency and damping (kButtockHz, kButtockDamping),
 * substepped, the stiffening capped. The numbers were derived from the breasts' of 2026-11-05 and
 * are the buttocks' own since: the breasts were retuned afterwards and the two are not kept in
 * step. Nothing of it is in the pose. POSESTUDIO_BREAST_TRACE=2 prints the left
 * cheek per tick beside the breast; POSESTUDIO_BUTTOCK_DOWN / _SIDE (mm per g) and _IMPACT are
 * the levers.
 */

#include "armature.h"
#include "armaturesoftbodyshared.h" // the env levers' reader, the trace switches, "at rest", the delta-field mass's step

#include "ikrig.h"
#include "rigroles.h"
#include "smoothstep.h" // smooth01
#include "softbodysettings.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace pose {

namespace {

// THE BUTTOCKS' NUMBERS ARE THEIR OWN. Each was first derived from the breasts' value of the day
// (2026-11-05) and then approved as it stands; the breasts were retuned five times since, so where
// a comment below names a breast value it is that day's, as history — do not "re-sync" one.
constexpr float kButtockRadius = 0.13f;        ///< The field's reach about a cheek's apex (m, figure-scaled): the glute and the hip's side, fading to nothing at the edge.
constexpr float kButtockBehind = 0.02f;        ///< The field reaches at most this far in front of the hip joint's depth (m, figure-scaled): the belly is not a buttock.
constexpr float kButtockFrontFade = 0.02f;     ///< ... fading out over this much behind that plane (m, figure-scaled), not cut at it.
constexpr float kButtockShare0 = 0.10f;        ///< A vertex takes none of a cheek's field while that cheek's bones hold under this share of its skin weights ...
constexpr float kButtockShare1 = 0.70f;        ///< ... and all of it from this share (the thighs' numbers, kThighShare0 / kThighShare1).
constexpr float kButtockApexBand = 0.25f;      ///< The apex is looked for from this far below the hip joint ... (m, figure-scaled)
constexpr float kButtockApexAbove = 0.10f;     ///< ... to this far above it.
constexpr float kButtockDownDefault = 0.018f;  ///< Compliance along the trunk (m per g): 18, the breasts' at fullness 1 when the buttocks were calibrated (theirs is 30 since) — 9, half of it, at the first look: "side by side looks good, up and down is too subtle".
constexpr float kButtockSideDefault = 0.015f;  ///< Compliance sideways (m per g): half the breasts' 30.
constexpr float kButtockHz = 2.4f;             ///< The bounce's frequency: the breasts' at fullness 1 when the buttocks were calibrated (theirs is 3.2 since).
constexpr float kButtockDamping = 0.6f;        ///< Its damping ratio: one swing past the rest and a settle.
constexpr float kButtockCapDefault = 0.020f;   ///< The stiffening spring's cap (m): the excursion past which the tissue runs out.
constexpr float kButtockStiffenMax = 16.0f;    ///< The stiffening factor is capped here (stability with the substeps).
constexpr int   kButtockSubsteps = 4;          ///< The spring's substeps per tick (semi-implicit Euler: omega × step well under 2). FIXED, where the breasts' and the thighs' count grows with the tick (softBodySubsteps) — left so on purpose: a tick-following rule (four a 60 Hz tick's worth) is the same four at the 60 Hz tick and MORE on every longer one — the fall's and the landing's wall-clock frames — which would change how the cheeks land on a slow frame from the look they were approved with, and stability does not ask for it: at the 1/20 s clamp, the stiffening at its cap, omega × step is 0.75 (the bound is 2).
constexpr float kButtockSplay = 0.3f;          ///< THE FIGURE OF EIGHT: the sideways rest moves outward by this share of the drop.
constexpr float kButtockDetune = 0.985f;       ///< The right cheek's frequency against the left's.
constexpr float kButtockImpactShareDefault = 0.4f; ///< THE LANDING'S KICK: the share of the impact speed the cheeks keep (0.25, half of the breasts' 0.5 of that day, at the first look: the drop read too subtle; the breasts keep 0.6 now).
constexpr float kButtockJoltShare = 0.7f;      ///< The share of the hips' acceleration the mass feels: the breasts' rule and their share of that day (theirs is 0.3 with a gain for fast moves since; the cheeks have no gain).
constexpr float kButtockVelSmooth = 0.4f;      ///< The hip joint's velocity low-passed by this per tick before it is differenced ...
constexpr float kButtockAccelSmooth = 0.3f;    ///< ... and the acceleration by this after (a trembling hand is a g and a half raw) ...
constexpr float kButtockAccelDeadG = 0.15f;    ///< ... and accelerations under this (g) read as none: the breasts' reader as it stood that day (theirs is 0.55 / 0.45 / 0.18 since).
constexpr float kButtockAccelMaxG = 1.5f;      ///< ... and read up to this.
constexpr float kButtockMassShare = 0.6f;      ///< WHERE A CHEEK'S JOLT IS READ: this share of the way from the hip joint to the cheek's apex (the middle of its flesh, not its skin).

const float kButtockDown = envNonEmptyOr("POSESTUDIO_BUTTOCK_DOWN", kButtockDownDefault * 1000.0f) / 1000.0f;
const float kButtockSide = envNonEmptyOr("POSESTUDIO_BUTTOCK_SIDE", kButtockSideDefault * 1000.0f) / 1000.0f;
const float kButtockCap = envNonEmptyOr("POSESTUDIO_BUTTOCK_CAP", kButtockCapDefault * 1000.0f) / 1000.0f;
const float kButtockImpactShare = envNonEmptyOr("POSESTUDIO_BUTTOCK_IMPACT", kButtockImpactShareDefault);

} // namespace

void Armature::setupButtocks() {
    m_buttocks.clear();
    m_buttocksReady = false;
    m_buttockDynamic = false;
    m_buttockRoot = -1;
    m_buttockAllowed.clear();
    if (!m_ikRig || !m_ikRig->roles().built() || m_bones.empty() || m_bodyMesh.empty()) {
        return;
    }
    const RigRoles& roles = m_ikRig->roles();
    const float     scale = m_ikRig->sizeScale() > 0.0f ? m_ikRig->sizeScale() : 1.0f;
    const int       root = m_ikRig->rootNode();
    if (root < 0 || static_cast<std::size_t>(root) >= m_bones.size()) {
        return;
    }
    const std::vector<glm::vec3>& bind = m_ikBindPos; // (model space; binds are translation-only)
    const glm::vec3              hips = bind[static_cast<std::size_t>(root)];
    // THE SKIN THAT MAY CARRY THE FIELD: the hips' and the pelvis bone's (either cheek), each
    // side's thigh and its twist helpers (that side's cheek). 1 = either side, 2 = left, 3 = right.
    m_buttockAllowed.assign(m_bones.size(), 0);
    auto mark = [&](RigRole role, RigSide side, unsigned char value) {
        for (const int b : roles.all(role, side)) {
            if (b >= 0 && static_cast<std::size_t>(b) < m_bones.size()) {
                m_buttockAllowed[static_cast<std::size_t>(b)] = value;
            }
        }
    };
    mark(RigRole::Hips, RigSide::Centre, 1);
    mark(RigRole::Pelvis, RigSide::Centre, 1);
    mark(RigRole::Thigh, RigSide::Left, 2);
    mark(RigRole::ThighTwist, RigSide::Left, 2);
    mark(RigRole::Thigh, RigSide::Right, 3);
    mark(RigRole::ThighTwist, RigSide::Right, 3);
    m_buttockRadius = kButtockRadius * scale;
    m_buttockFront = hips.z + kButtockBehind * scale;
    m_buttockFrontFade = kButtockFrontFade * scale;
    // THE APEX per side: the rearmost skin point of the allowed bones on that side (her left is
    // +x), behind the hip joint and within the glute's band of heights — the cheek's fullest
    // point, which the hamstring never outreaches.
    for (const float side : {1.0f, -1.0f}) {
        Buttock cheek;
        cheek.side = side;
        float zMin = std::numeric_limits<float>::max();
        int   points = 0;
        for (const BodyMeshPoint& p : m_bodyMesh) {
            if (p.bone < 0 || static_cast<std::size_t>(p.bone) >= m_buttockAllowed.size()) {
                continue;
            }
            const unsigned char allowed = m_buttockAllowed[static_cast<std::size_t>(p.bone)];
            const unsigned char want = side > 0.0f ? 2 : 3;
            if (allowed == 0 || (allowed != 1 && allowed != want)) {
                continue;
            }
            if (p.pos.x * side < 0.0f || p.pos.z > hips.z || p.pos.y < hips.y - kButtockApexBand * scale || p.pos.y > hips.y + kButtockApexAbove * scale) {
                continue;
            }
            ++points;
            if (p.pos.z < zMin) {
                zMin = p.pos.z;
                cheek.apexBind = p.pos;
            }
        }
        if (points == 0) {
            continue;
        }
        cheek.massBind = glm::mix(hips, cheek.apexBind, kButtockMassShare);
        if (kSoftBodyTrace) {
            std::fprintf(stderr, "[buttock] %s apex %.1f mm behind and %.1f mm below the hip joint, %.1f mm out (%d points), field radius %.0f mm\n",
                         side > 0.0f ? "L" : "R", (hips.z - cheek.apexBind.z) * 1000.0f, (hips.y - cheek.apexBind.y) * 1000.0f,
                         std::abs(cheek.apexBind.x) * 1000.0f, points, m_buttockRadius * 1000.0f);
        }
        m_buttocks.push_back(cheek);
    }
    if (m_buttocks.size() == 2) {
        m_buttockRoot = root;
        m_buttocksReady = true;
    } else {
        m_buttocks.clear();
    }
}

void Armature::buttockFieldWeights(const glm::vec3& bindPos, const glm::uvec4& joints, const glm::vec4& weights, float out[2]) const {
    out[0] = out[1] = 0.0f;
    if (!m_buttocksReady || m_buttocks.size() > 2) {
        return;
    }
    // THE FRONT: whole kButtockFrontFade behind the plane m_buttockFront, nothing past it (a hard
    // cut there, as it was, stood a step in the field on a slim body whose apex is close behind
    // the hip joint).
    const float front = 1.0f - smooth01(m_buttockFront - m_buttockFrontFade, m_buttockFront, bindPos.z);
    if (front <= 0.0f) {
        return;
    }
    float bump[2] = {0.0f, 0.0f};
    for (std::size_t i = 0; i < m_buttocks.size(); ++i) {
        const Buttock&      cheek = m_buttocks[i];
        const unsigned char want = cheek.side > 0.0f ? 2 : 3;
        // BY SHARE, as the thighs: the skin weights this cheek's bones hold (the hips' and the
        // pelvis bone's, and that side's thigh and its twists). By the vertex's DOMINANT bone, as
        // it was, the field stepped where dominance passed to a bone that is no buttock's (the
        // lower back of a rig whose spine starts at the pelvis).
        float share = 0.0f;
        for (int k = 0; k < 4; ++k) {
            if (weights[k] <= 0.0f || joints[k] >= m_buttockAllowed.size()) {
                continue;
            }
            const unsigned char allowed = m_buttockAllowed[joints[k]];
            if (allowed == 1 || allowed == want) {
                share += weights[k];
            }
        }
        const float eligible = smooth01(kButtockShare0, kButtockShare1, share);
        if (eligible <= 0.0f) {
            continue;
        }
        const float d = glm::length(bindPos - cheek.apexBind) / m_buttockRadius;
        if (d >= 1.0f) {
            continue;
        }
        const float t = 1.0f - d * d;
        bump[i] = t * t * eligible; // (a quartic bump: smooth to the edge)
    }
    // THE TWO CHEEKS SHARE THE CLEFT: as much field in all as the nearer cheek's bump says, split
    // between the two in proportion to their bumps. Given to the nearer cheek alone, as it was,
    // the skin either side of the midline followed masses whose splay goes opposite ways, and a
    // landing stretched the cleft by twice the splay and folded its triangles on the rebound.
    // Away from the cleft one bump is zero and the other is what it was.
    const float most = std::max(bump[0], bump[1]);
    const float sum = bump[0] + bump[1];
    if (most <= 0.0f) {
        return;
    }
    for (int i = 0; i < 2; ++i) {
        out[i] = bump[i] == sum ? most * front : most * front * (bump[i] / sum);
    }
}

void Armature::tickButtocks(float dt, float readDt, bool& movingOut) {
    if (!softbody::buttockMotion() || !m_buttocksReady || m_buttocks.empty() || m_buttockRoot < 0 ||
        static_cast<std::size_t>(m_buttockRoot) >= m_poseGlobal.size()) {
        return;
    }
    if (!m_buttockDynamic) {
        for (Buttock& b : m_buttocks) {
            b.reader.startAtRest(); // (the first tick of a sequence: the body stood still until now)
            b.disp = glm::vec3(0.0f);
            b.vel = glm::vec3(0.0f);
        }
    }
    const std::size_t root = static_cast<std::size_t>(m_buttockRoot);
    // (... by the FIGURE'S SIZE, 2026-12-07: the amounts are a full-size body's millimetres, and on
    // a half-size figure the same millimetres were twice the jiggle on a field half as wide. The
    // rig's scale is 1 for every body within fifteen percent of the reference's, so nothing moves there.)
    const float       sized = m_ikRig ? m_ikRig->sizeScale() : 1.0f;
    const float       strength = softbody::buttockStrength() * sized; // (the tab's Softness of the buttocks' own; the breasts' until 2026-11-07)
    const float       h = dt / static_cast<float>(kButtockSubsteps);
    bool              moving = false;
    float             traceMag = 0.0f;
    glm::vec3         traceRest(0.0f);
    for (Buttock& b : m_buttocks) {
        // THE CHEEK'S OWN ACCELERATION — THE JOLT IS READ AT THE FLESH (2026-12-07): the place of
        // the cheek's flesh, carried by the hips as they stand, its velocity smoothed before it is
        // differenced, the acceleration smoothed after, the dead band, the cap. Read at the hip
        // JOINT, as it was (one reader for both cheeks), a roll or a twist of the pelvis about that
        // joint — a hip sway, a stride's turn, a quick bow from the hips — jolted nothing, and the
        // two cheeks could never move against each other; at the flesh a sway takes one cheek up
        // and the other down, as a walk does.
        const glm::vec3 point = kSoftBodyJoltAtJoint ? glm::vec3(m_transform * m_poseGlobal[root][3])
                                                     : glm::vec3(m_transform * m_poseGlobal[root] * m_bones[root].inverseBind * glm::vec4(b.massBind, 1.0f));
        float           mag = 0.0f;
        const glm::vec3 felt = b.reader.sample(point, readDt, kButtockVelSmooth, kButtockAccelSmooth, kButtockAccelDeadG, kButtockAccelMaxG, mag); // (readDt: the tick's real length — tickSoftBody)
        // Into the hips' frame (the model transform taken off first): the rest the mass is drawn to is
        // the acceleration's alone — a pose changes nothing — sideways and along the trunk.
        const glm::vec3 aFrame = worldInBoneFrame(m_buttockRoot, felt) * kButtockJoltShare;
        const glm::vec3 restBase(-kButtockSide * aFrame.x * strength, -kButtockDown * aFrame.y * strength, 0.0f);
        if (&b == &m_buttocks.front()) {
            traceMag = mag;
            traceRest = restBase;
        }
        const float omega = glm::two_pi<float>() * kButtockHz * (b.side < 0.0f ? kButtockDetune : 1.0f);
        glm::vec3   rest = restBase;
        for (int k = 0; k < kButtockSubsteps; ++k) {
            rest = restBase;
            rest.x += b.side * kButtockSplay * (0.0f - b.disp.y); // (the figure of eight: a drop spreads the cheeks)
            softBodyStiffenedStep(b.disp, b.vel, rest, omega, kButtockDamping, kButtockCap * sized, kButtockStiffenMax, h);
            b.disp.z = 0.0f; // (nothing in and out)
            b.vel.z = 0.0f;
        }
        if (!std::isfinite(b.disp.x + b.disp.y + b.vel.x + b.vel.y)) {
            // (... and the reader starts afresh: a joint place that went wrong once leaves NaN in
            // its smoothed velocity, which glm::mix keeps for good — the mass zeroed every tick and
            // the part dead until the drag ended. The breasts' guard does the same.)
            b.disp = glm::vec3(0.0f);
            b.vel = glm::vec3(0.0f);
            b.reader.reset();
        }
        if (!softBodyAtRest(rest - b.disp, b.vel)) {
            moving = true;
        }
    }
    m_buttockDynamic = true;
    movingOut = movingOut || moving;
    if (kSoftBodyTickTrace) {
        const Buttock& b = m_buttocks.front();
        const Buttock& o = m_buttocks.back(); // (the other cheek: the two read their own jolts, and may move against each other)
        std::fprintf(stderr, "[buttock-tick] accel %.2f g | disp %+.1f %+.1f mm (rest %+.1f %+.1f) | other %+.1f %+.1f mm\n", traceMag * kButtockJoltShare,
                     b.disp.x * 1000.0f, b.disp.y * 1000.0f, traceRest.x * 1000.0f, traceRest.y * 1000.0f, o.disp.x * 1000.0f, o.disp.y * 1000.0f);
    }
}

void Armature::kickButtocks(float impactSpeed) {
    if (!softbody::buttockMotion() || !m_buttocksReady || m_buttocks.empty() || m_buttockRoot < 0 || impactSpeed <= 0.0f ||
        static_cast<std::size_t>(m_buttockRoot) >= m_poseGlobal.size()) {
        return;
    }
    if (!m_buttockDynamic) {
        for (Buttock& b : m_buttocks) {
            b.disp = glm::vec3(0.0f);
            b.vel = glm::vec3(0.0f);
        }
        m_buttockDynamic = true;
    }
    // The kick is the landing's whole deceleration: the readers forget the fall.
    const glm::vec3 downFrame = worldInBoneFrame(m_buttockRoot, glm::vec3(0.0f, -1.0f, 0.0f));
    for (Buttock& b : m_buttocks) {
        b.reader.reset();
        b.vel += glm::vec3(downFrame.x, downFrame.y, 0.0f) *
                 (impactSpeed * kButtockImpactShare * softbody::buttockStrength() * (m_ikRig ? m_ikRig->sizeScale() : 1.0f));
    }
}

void Armature::settleButtocks() {
    m_buttockDynamic = false;
    for (Buttock& b : m_buttocks) {
        b.reader.reset();
        b.disp = glm::vec3(0.0f);
        b.vel = glm::vec3(0.0f);
    }
}

bool Armature::buttocksMoving() const {
    if (!m_buttockDynamic || !softbody::buttockMotion()) {
        return false;
    }
    for (const Buttock& b : m_buttocks) {
        if (!softBodyAtRest(b.disp, b.vel)) {
            return true;
        }
    }
    return false;
}

float Armature::buttockMoveMm(int side) const {
    if (!softbody::buttockMotion() || !m_buttocksReady || !m_buttockDynamic) {
        return 0.0f;
    }
    for (const Buttock& b : m_buttocks) {
        if ((side == 0) == (b.side > 0.0f)) {
            return 1000.0f * glm::length(b.disp);
        }
    }
    return 0.0f;
}

} // namespace pose
