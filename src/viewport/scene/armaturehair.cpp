// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturehair.cpp
 * @brief THE HAIR, the Armature's side: the guides taken in (their joints after the bones, each
 *        node's margin from the skin measured at bind), the hair stepped with the soft body's
 *        tick and kept out of the figure's own skin (the skin shell's fields, as the pose has
 *        them) and the floor, put at rest again after a pose that jumped, and its joints written
 *        after the bones' (hair.h has the model). Qt-free (std + GLM).
 *
 * BETWEEN STEPS THE HAIR RIDES THE HEAD: a hair joint's skin transform is the head's times the
 * joint's transform RELATIVE TO THE HEAD as the last step left it — so a pose change the soft body
 * is not ticked for (a pose set with nothing ticking: a scripted `fk`, a pose file before its
 * settle) carries the hair with the head, and the next step goes on from what was DRAWN
 * (noteHairDrawn): the hair is carried rigidly to where the head stood when the last frame drew
 * it, then swings from there. WHILE A TICK SEQUENCE RUNS nothing is carried: a drag changes the
 * pose and steps the hair in one tick, and a dial's change (a Transform dial, B / S / T, the
 * Figure group: primed, then ticked by the window's soft tail) is followed by its tick — the hair
 * lags the head and swings after it, as hair does, whether or not a frame was drawn between.
 *
 * OFF (softbody::hairMotion false) the hair is rigid with the head: the shape it was modelled in.
 *
 * HER HAIR AND WHAT SHE WEARS: a hair attached to a figure is an armature of its own that follows
 * hers (Armature::follow). The soft body's entry points (armaturesoftbody.cpp) ask both as one,
 * through the six functions at this file's end.
 *
 * THE FILES: this one is the LIFECYCLE (setHair, tickHair, reposeHair, the settings, the joints);
 * armaturehaircollide.cpp what the hair is kept out of (the skin's fields, the floor);
 * armaturehairtrace.cpp what is read of it (the traces, the scripts' measures);
 * armaturehair_detail.h what the three share.
 */

#include "armature.h"
#include "armaturehair_detail.h"
#include "envlever.h"

#include "ikmath.h" // normalizedFrame
#include "ikrig.h"
#include "rigroles.h"
#include "skinshell.h"
#include "softbodysettings.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace pose {

using namespace hairdetail;

namespace {

/// The most a node keeps from the head's skin (its rest distance, capped: m) and from the body's.
/// The head's is no more than its skin field reads all round the skin: the field's grid reaches
/// 30 mm beyond the skin's box (skinshell.cpp's kPad), and past the grid it reads nothing. At 4 cm,
/// as first built (POSESTUDIO_HAIR_HEAD_MARGIN_WIDE), a node resting beyond the grid drifted in
/// unpushed and was shoved back out across the grid's edge at each crossing: a lock hanging in
/// front of a bowed figure's face flickered 1 to 3 mm a tick for over a second.
const float     kHairHeadMarginMost = pose::envSet("POSESTUDIO_HAIR_HEAD_MARGIN_WIDE") ? 0.04f : 0.025f;
constexpr float kHairBodyMarginMost = 0.01f;

/// A ROPE's radius at node @p n of @p guide (Guide::rope: a braid — m), or 0 for a lock: how far the
/// hair on it stands across it there (the mean of its spread's reaches, over the node and its two
/// neighbours), no more than kRopeRadiusMost at the reference's size. What a rope's node keeps from
/// the body beyond a lock's centimetre, so that a braid comes to rest ON her and not half in her.
/// POSESTUDIO_HAIR_ROPE_NO_RADIUS=1: a rope keeps a lock's centimetre (the A/B).
constexpr float kRopeRadiusMost = 0.04f;
const bool      kRopeNoRadius = pose::envSet("POSESTUDIO_HAIR_ROPE_NO_RADIUS");
float ropeRadiusAt(const hair::Guide& guide, std::size_t n, float scale) {
    if (!guide.rope || kRopeNoRadius) {
        return 0.0f;
    }
    float sum = 0.0f;
    int   count = 0;
    for (std::size_t k = n > 0 ? n - 1 : 0; k <= n + 1 && k < guide.spread.size(); ++k) {
        for (const glm::vec3& reach : guide.spread[k]) {
            sum += glm::length(reach);
            ++count;
        }
    }
    return count > 0 ? std::min(sum / static_cast<float>(count), kRopeRadiusMost * scale) : 0.0f;
}

/// POSESTUDIO_HAIR_MARGIN_VALID_ONLY=1: a node's margin from the fields that read it where they
/// name its bone's skin alone (the A/B of measureRestDistances' rim readings: a lock at the nape,
/// past the head's skin as modelled, kept the cap (4 cm then) from it, was pushed 13 mm off its styled
/// place where the head's field took over, and shook there against its style for good).
const bool kHairMarginValidOnly = pose::envSet("POSESTUDIO_HAIR_MARGIN_VALID_ONLY");
/// Any frame drawn since the last step counting as "the hair was carried", as before 2026-12-19
/// (POSESTUDIO_HAIR_ANY_FRAME_CARRIES; tickHair's note).
const bool kHairAnyFrameCarries = pose::envSet("POSESTUDIO_HAIR_ANY_FRAME_CARRIES");
/// The hair carried to where a frame drew it also in the MIDDLE of a tick sequence, as before
/// 2026-12-21 (POSESTUDIO_HAIR_CARRIED_MID_SEQUENCE; tickHair's note).
const bool kHairCarriedMidSequence = pose::envSet("POSESTUDIO_HAIR_CARRIED_MID_SEQUENCE");
/// Every pose that arrives re-poses the hair from rigid, as before 2026-12-21
/// (POSESTUDIO_HAIR_REPOSE_ALWAYS; Armature::hairRestsHere).
const bool kHairReposeAlways = pose::envSet("POSESTUDIO_HAIR_REPOSE_ALWAYS");
/// POSESTUDIO_HAIR_DIALS_REPOSE=1: the A/B — a Style Hold or Weight turned re-poses the hair from
/// scratch at once, as first built (applyHairSettings' note).
const bool kHairDialsRepose = pose::envSet("POSESTUDIO_HAIR_DIALS_REPOSE");
/// A skin's turn read off its quaternions' dot product, as before 2026-12-19
/// (POSESTUDIO_HAIR_WAKE_BY_DOT; skinMoved's note): the hair woken at nearly every tick.
const bool kHairWakeByDot = pose::envSet("POSESTUDIO_HAIR_WAKE_BY_DOT");

/// The Hair group's settings, and the floor (world y = 0) in the model's frame of @p transform.
hair::Settings hairSettings(const glm::mat4& transform) {
    hair::Settings s;
    s.hold = softbody::hairHold();
    s.weight = softbody::hairWeight();
    s.sway = softbody::hairSway();
    s.floor = glm::vec4(transform[0][1], transform[1][1], transform[2][1], transform[3][1]);
    s.floorMargin = kHairFloorMargin;
    return s;
}

/// Whether two readings of the head are one pose (to a float's rounding of it).
bool sameHead(const glm::mat4& a, const glm::mat4& b) {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (std::abs(a[c][r] - b[c][r]) > 1.0e-6f) {
                return false;
            }
        }
    }
    return true;
}

/// Whether a skin's field moved or turned over the tick by more than the hair's wake marks (a
/// hundredth of a millimetre, a ten-thousandth of a radian). The turn is read off the quaternions'
/// DIFFERENCE: their dot product is one less a rounding error for any turn that small, and
/// compared with "1 - 1e-8" — which is 1 in single precision — it woke the hair at every tick in
/// which some quaternion's own length read an ulp under one.
bool skinMoved(const glm::vec3& atWas, const glm::vec3& atNow, const glm::quat& turnWas, const glm::quat& turnNow) {
    if (glm::length(atNow - atWas) > 1.0e-5f) {
        return true;
    }
    if (kHairWakeByDot) {
        return std::abs(glm::dot(turnNow, turnWas)) < 1.0f - 1.0e-8f;
    }
    const float     side = glm::dot(turnNow, turnWas) < 0.0f ? -1.0f : 1.0f;
    const glm::quat d = turnNow + (-side) * turnWas;
    return glm::dot(d, d) > 0.25f * 1.0e-4f * 1.0e-4f; // (half the turn's angle, squared)
}

} // namespace

glm::mat4 Armature::hairHeadSkin() const {
    if (m_hairHead < 0 || static_cast<std::size_t>(m_hairHead) >= m_bones.size()) {
        return glm::mat4(1.0f);
    }
    const std::size_t h = static_cast<std::size_t>(m_hairHead);
    return m_poseGlobal[h] * m_bones[h].inverseBind;
}

glm::vec3 Armature::hairGravity() const {
    // The world's down in the model's frame (a figure's model transform is the identity).
    const glm::vec3 down = glm::inverse(glm::mat3(m_transform)) * glm::vec3(0.0f, -1.0f, 0.0f);
    const float     l = glm::length(down);
    return l > 1.0e-9f ? down / l : glm::vec3(0.0f, -1.0f, 0.0f);
}

const IkRig* Armature::hairRig() const {
    return m_follow.parent != nullptr ? m_follow.parent->m_ikRig.get() : m_ikRig.get();
}

void Armature::setHairFloorFlesh(std::vector<glm::vec3> points) {
    m_hairFloorFlesh = std::move(points);
    // (A follower's hair is flesh of HER head, on her rig — its own there, taken off when it goes:
    // unfollow.)
    IkRig* rig = m_follow.parent != nullptr ? m_follow.parent->m_ikRig.get() : m_ikRig.get();
    if (rig != nullptr && !m_hairFloorFlesh.empty()) {
        rig->addFloorFlesh(rig->headNode(), m_hairFloorFlesh, m_follow.parent != nullptr ? this : nullptr);
    }
}

void Armature::setHair(const std::vector<hair::Guide>& guides, int jointCount) {
    m_hair = hair::Sim();
    m_hairFieldBones.clear();
    m_hairFieldHead.clear();
    m_hairRestHead.clear();
    m_hairRestBody.clear();
    // (A follower — a hair attached to a figure — hangs from HER rig: her head, her skin's fields.
    // It builds no rig of its own.)
    if (jointCount <= 0 || guides.empty() || m_bones.empty() || (m_follow.parent == nullptr && !ensureIkRig()) || hairRig() == nullptr) {
        return;
    }
    const IkRig& rig = *hairRig();
    m_hairHead = rig.headNode();
    if (m_hairHead < 0 || static_cast<std::size_t>(m_hairHead) >= m_bones.size()) {
        m_hairHead = -1;
        return;
    }
    // The fields the hair keeps out of: every bone's that has one; the head's apart (rigRoleIsHeadSkin),
    // since the hair lies on it.
    const SkinShell* shell = rig.skin();
    if (shell != nullptr) {
        pickHairFields(*shell, rig.roles(), m_bones.size(), m_hairFieldBones, m_hairFieldHead);
    }
    // Each node's rest distance to the head's skin and to the body's, and what it KEEPS from each:
    // its rest distance (so the layers keep their depth and a lock that lies a hair's breadth off
    // the shoulder lies there), capped (a lock hanging far from the body keeps a centimetre) — and
    // where it stands INSIDE the skin as modelled, it may stay as deep as it is.
    // (What the fields READ at a node's rest place, its rim readings included: measureRestDistances'
    // note.)
    std::vector<std::vector<float>> readHead, readBody;
    measureRestDistances(guides, shell, m_hairFieldBones, m_hairFieldHead, m_ikBindPos, m_hairRestHead, m_hairRestBody, readHead, readBody);
    const float                     scale = rig.sizeScale();
    std::vector<std::vector<float>> marginHead(guides.size()), marginBody(guides.size());
    int                             byRim = 0;
    float                           byRimMost = 0.0f;
    for (std::size_t g = 0; g < guides.size(); ++g) {
        for (std::size_t n = 0; n < m_hairRestHead[g].size(); ++n) {
            const float head = kHairMarginValidOnly ? m_hairRestHead[g][n] : readHead[g][n];
            const float body = kHairMarginValidOnly ? m_hairRestBody[g][n] : readBody[g][n];
            marginHead[g].push_back(std::min(head, kHairHeadMarginMost * scale));
            // (A ROPE keeps its own thickness from the body: a braid lies ON her, not half in her.)
            const float bodyMost = std::max(kHairBodyMarginMost * scale, ropeRadiusAt(guides[g], n, scale));
            marginBody[g].push_back(std::min(body, bodyMost));
            const float was = std::min(m_hairRestHead[g][n], kHairHeadMarginMost * scale) - marginHead[g].back();
            const float wasBody = std::min(m_hairRestBody[g][n], kHairBodyMarginMost * scale) - marginBody[g].back();
            if (was > 1.0e-4f || wasBody > 1.0e-4f) {
                ++byRim;
                byRimMost = std::max({byRimMost, was, wasBody});
            }
        }
    }
    if (kHairTrace) {
        std::fprintf(stderr, "[hair] %d nodes keep less from the skin by the fields' rim readings (at most %.1f mm less)\n", byRim,
                     static_cast<double>(byRimMost * 1000.0f));
    }
    m_hair.setup(guides, jointCount, std::move(marginHead), std::move(marginBody));
    m_hairAtRest = false;
    // The joints after the bones: two vec4s each, written by computeSkinMatrices.
    const std::uint32_t joints = this->jointCount();
    m_skinDualQuats.assign(std::size_t{2} * joints, glm::vec4(0.0f));
    for (std::uint32_t j = 0; j < joints; ++j) {
        m_skinDualQuats[2 * j] = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    }
    m_hair.rigid(hairHeadSkin());
    computeSkinMatrices();
    if (kHairTrace) {
        reportHair(guides, jointCount, m_hairHead, m_hairFieldBones.size(), m_hairRestHead, m_hairRestBody);
    }
}

void Armature::tickHair(float dt, bool& moving) {
    if (!softbody::hairMotion() || m_hair.empty() || m_hairHead < 0) {
        return;
    }
    // CARRIED: a frame drew the hair riding a head that is NOT where the last step left it — a
    // dial, a pose file — so the step goes on from what was drawn. (A frame that drew the step's own
    // result carried nothing: every frame of a drag does, and read as "carried" — as it was until
    // 2026-12-19, any frame at all counting — the skin's fields below started every tick where they
    // END it: never put between, a tick's motion ahead of the hair they pushed, still to the
    // friction, and nothing the body did woke a sleeping lock.)
    // AND NOT IN THE MIDDLE OF A SEQUENCE (2026-12-21): a dial's change is followed by the soft
    // tail's tick, 16 ms later at most, and whether a frame was drawn in between is the event
    // loop's affair — drawn, the hair rode the head to the new pose and the tick had nothing to
    // lag; not drawn, it lagged and swung. The same scrub of a dial moved the hair one way or the
    // other tick by tick. A sequence that runs steps the hair from where its last step left it.
    const bool drawnElsewhere = m_hairDrawnSinceStep && !sameHead(m_hairDrawnHead, m_hair.headPrev());
    const bool carried = kHairAnyFrameCarries ? m_hairDrawnSinceStep : drawnElsewhere && (!m_hairDynamic || kHairCarriedMidSequence);
    if (carried) {
        m_hair.transport(m_hairDrawnHead); // (what was drawn since the last step: the hair riding the head)
    }
    m_hairDrawnSinceStep = false;
    // (Carried with the head since the last step, the hair is where the pose drew it: the fields
    // start the tick where they stand now. Else from where the last step left them.)
    refreshHairFields(!carried && m_hairDynamic);
    // (What the hair lies on moved since the last step: a sleeping lock wakes. The head's own
    // motion wakes it in the step.)
    for (const HairField& f : m_hairFields) {
        if (skinMoved(f.atWas, f.atNow, f.turnWas, f.turnNow)) {
            m_hair.wake();
            break;
        }
    }
    if (kHairTrace >= 2) {
        traceHeadMove(m_hair.headPrev(), hairHeadSkin());
    }
    const bool timed = kHairTrace >= 2; // (the clock is the trace's alone)
    const auto stepStart = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
    const bool still = !m_hair.step(hairHeadSkin(), hairGravity(), dt, hairCollide(), hairSettings(m_transform), hairSkin());
    if (!still) {
        moving = true;
    }
    m_hairDynamic = true;
    if (timed) {
        const float stepMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - stepStart).count();
        float       mean = 0.0f, most = 0.0f;
        hairSwingMm(mean, most);
        traceHairTick(m_hair, dt, stepMs, mean, most, still);
    }
}

void Armature::reposeHair() {
    // HER HAIR, AND A HAIR ATTACHED TO HER (at rest in her pose with hers) — each left where it lies
    // if it rests there and the pose that came moved nothing it hangs from or lies on.
    int kept = 0, reposed = 0;
    const auto one = [&](Armature& a) {
        if (a.m_hair.empty() || a.m_hairHead < 0) {
            return;
        }
        if (a.hairRestsHere()) {
            ++kept;
        } else {
            a.reposeOwnHair();
            ++reposed;
        }
    };
    one(*this);
    for (Armature* follower : m_follow.followers) {
        one(*follower);
    }
    m_hairKeptAtJump = kept > 0 && reposed == 0;
    if (kHairTrace && kept + reposed > 0) {
        std::fprintf(stderr, "[hair] a pose arrived: %d hair left where it lies, %d put at rest anew\n", kept, reposed);
    }
}

bool Armature::hairRestsHere() const {
    // WHAT AN ARRIVING POSE LEAVES ALONE (2026-12-21). Until then every pose that arrived — an undo
    // of a finger's curl, Reset Joint on a toe, a pose file that moves a hand — put the hair back
    // rigid with the head and settled it from there: a settle's time for nothing, and a lock that
    // had come to lie on a shoulder by the way it got there could come to rest on its other side.
    // The hair as it lies IS at rest in this pose when it came to rest there (m_hairAtRest: a
    // settle, or a sequence that ended still — an arriving pose ends a running sequence first,
    // Armature::settleSoftBody, and hair stopped in mid-swing by that is put at rest anew), under
    // the settings it was put at rest with, and the pose moved neither its head nor the bone of
    // any skin it keeps out of since its last step.
    if (kHairReposeAlways || !softbody::hairMotion() || !m_hairAtRest || m_hairDynamic) {
        return false;
    }
    if (m_hairSettingOn != softbody::hairMotion() || m_hairSettingHold != softbody::hairHold() || m_hairSettingWeight != softbody::hairWeight()) {
        return false;
    }
    if (!sameHead(hairHeadSkin(), m_hair.headPrev()) || m_hairFields.size() != m_hairFieldBones.size()) {
        return false;
    }
    for (const HairField& f : m_hairFields) {
        const std::size_t b = static_cast<std::size_t>(f.bone);
        if (b >= m_poseGlobal.size()) {
            return false;
        }
        const glm::quat turnNow = glm::normalize(glm::quat_cast(normalizedFrame(m_poseGlobal[b])));
        if (skinMoved(f.atNow, glm::vec3(m_poseGlobal[b][3]), f.turnNow, turnNow)) {
            return false;
        }
    }
    return true;
}

void Armature::reposeOwnHair() {
    if (m_hair.empty() || m_hairHead < 0) {
        return;
    }
    m_hairDrawnSinceStep = false;
    m_hairDynamic = false;
    // (The settings the hair is put at rest under — at the import too: a dial turned after it is
    // then a dial, not the switch, to applySoftBodySettings.)
    m_hairSettingOn = softbody::hairMotion();
    m_hairSettingHold = softbody::hairHold();
    m_hairSettingWeight = softbody::hairWeight();
    if (!softbody::hairMotion()) {
        m_hair.rigid(hairHeadSkin());
    } else {
        refreshHairFields(false);
        const auto start = std::chrono::steady_clock::now();
        const int  ticks = m_hair.settle(hairHeadSkin(), hairGravity(), hairCollide(), hairSettings(m_transform), hairSkin());
        m_hairAtRest = true; // (where the settle left it is where it rests)
        if (kHairTrace) {
            std::fprintf(stderr, "[hair] settled in %d ticks (%.1f ms)\n", ticks,
                         static_cast<double>(std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count()));
        }
    }
    writeHairJoints(); // (the bones' joints are as the pose has them: the hair's after them)
}

bool Armature::wakeHair() {
    if (m_hair.empty() || m_hairHead < 0) {
        return false;
    }
    // (Where it lies, as the last step or settle left it: the Sim's next step reads the new Style
    // Hold and Weight — a new stiffness, a new weight — and the hair moves from here into the rest
    // they give it. Woken, nothing of the rest damping holds it back: Sim::wake.)
    m_hair.wake();
    return true;
}

void Armature::writeHairJoints() {
    if (m_hair.empty() || m_hairHead < 0) {
        return;
    }
    const glm::mat4                head = hairHeadSkin();
    const std::vector<glm::mat4>&  relative = m_hair.headRelative();
    const std::size_t              first = m_bones.size();
    for (std::size_t j = 0; j < relative.size(); ++j) {
        const std::size_t slot = first + j;
        if (2 * slot + 1 >= m_skinDualQuats.size()) {
            break;
        }
        const glm::mat4 skin = head * relative[j];
        const glm::quat q = glm::normalize(glm::quat_cast(glm::mat3(skin)));
        const glm::vec3 t = glm::vec3(skin[3]);
        const glm::quat d = glm::quat(0.0f, t.x, t.y, t.z) * q;
        m_skinDualQuats[2 * slot] = glm::vec4(q.x, q.y, q.z, q.w);
        m_skinDualQuats[2 * slot + 1] = 0.5f * glm::vec4(d.x, d.y, d.z, d.w);
    }
}

glm::mat4 Armature::jointSkinTransform(std::size_t j) const {
    if (j < m_bones.size()) {
        return m_poseGlobal[j] * m_bones[j].inverseBind;
    }
    const std::size_t k = j - m_bones.size();
    if (k < m_hair.headRelative().size()) {
        return hairHeadSkin() * m_hair.headRelative()[k];
    }
    return glm::mat4(1.0f);
}

void Armature::noteHairDrawn() {
    if (m_hair.empty()) {
        return;
    }
    // (At rest too: a pose set with nothing ticking that turned the head since the last step drew
    // the hair riding it, and the next step goes on from that, not from where the hair hung before
    // the turn. In a running sequence the note is taken and not used: tickHair.)
    m_hairDrawnHead = hairHeadSkin();
    m_hairDrawnSinceStep = true;
}

// --- The hair's settings ---------------------------------------------------------------------------

bool Armature::applyHairSettings() {
    bool hairWoken = false;
    const bool hairSwitch = softbody::hairMotion() != m_hairSettingOn;
    if (hairSwitch || softbody::hairHold() != m_hairSettingHold || softbody::hairWeight() != m_hairSettingWeight) {
        // ITS OWN SETTINGS MOVED (a dial of the breasts must move nothing of the hair: re-posed
        // from scratch, a lock resting on a shoulder may come to rest on the other side of it).
        // The SWITCH re-poses it at once — hanging, or rigid with the head. A STYLE HOLD or a
        // WEIGHT turned with the switch on wakes it where it lies and it moves into the rest it
        // now has, ticked by the window's soft tail: a scrub of the dial is live, and costs a
        // tick a frame. (Re-posed from scratch at every step of a scrub, as first built, each step
        // waited for the hair to come to rest — 40 to 150 ms a step on a test figure lying down,
        // the scrub at a handful of frames a second.) Where the drag ticks the soft body (the
        // harness; POSESTUDIO_SOFTBODY_TAIL_IN_DRAG) nothing would tick it: re-posed. The Sway moves
        // nothing of where the hair rests: it re-poses nothing.
        m_hairSettingOn = softbody::hairMotion();
        m_hairSettingHold = softbody::hairHold();
        m_hairSettingWeight = softbody::hairWeight();
        // (Whose tail ticks a follower is the figure's: her flag, the window's soft tail or the drag.)
        const bool tailOutside = m_follow.parent != nullptr ? m_follow.parent->m_softBodyTailOutside : m_softBodyTailOutside;
        if (hairSwitch || !tailOutside || !softbody::hairMotion() || kHairDialsRepose) {
            reposeOwnHair();
        } else {
            hairWoken = wakeHair();
        }
    }
    return hairWoken;
}

// --- Her hair and what she wears, as one (armaturesoftbody.cpp's entry points) ---------------------

bool Armature::anyHairToTick() const {
    if (!softbody::hairMotion()) {
        return false;
    }
    if (!m_hair.empty()) {
        return true;
    }
    for (const Armature* follower : m_follow.followers) {
        if (!follower->m_hair.empty()) {
            return true;
        }
    }
    return false;
}

void Armature::tickAllHair(float dt, bool& moving) {
    tickHair(dt, moving);
    // (A follower's bones are hers as of her last pose change — the pose this tick is of: its hair
    // steps from them, and the caller's skin matrices write its joints with hers.)
    for (Armature* follower : m_follow.followers) {
        follower->tickHair(dt, moving);
    }
}

void Armature::stopAllHair() {
    const auto one = [](Armature& a) {
        if (a.m_hairDynamic) {
            a.m_hairAtRest = !a.m_hair.moving(); // (a sequence that ends still leaves the hair at rest; one cut short does not)
        }
        a.m_hair.stop();
        a.m_hairDynamic = false;
    };
    one(*this);
    for (Armature* follower : m_follow.followers) {
        one(*follower);
    }
}

bool Armature::anyHairRunning() const {
    if (m_hairDynamic) {
        return true;
    }
    for (const Armature* follower : m_follow.followers) {
        if (follower->m_hairDynamic) {
            return true;
        }
    }
    return false;
}

bool Armature::anyHairMoving() const {
    if (m_hairDynamic && m_hair.moving()) {
        return true;
    }
    for (const Armature* follower : m_follow.followers) {
        if (follower->m_hairDynamic && follower->m_hair.moving()) {
            return true;
        }
    }
    return false;
}

bool Armature::applyAllHairSettings() {
    bool woken = applyHairSettings();
    for (Armature* follower : m_follow.followers) {
        woken = follower->applyHairSettings() || woken;
    }
    return woken;
}


} // namespace pose
