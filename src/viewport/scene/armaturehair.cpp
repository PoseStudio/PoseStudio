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
 * is not ticked for (a dial, a pose file before its settle) carries the hair with the head, and
 * the next step goes on from what was DRAWN (noteHairDrawn): the hair is carried rigidly to where
 * the head stood when the last frame drew it, then swings from there. In a drag, where the pose
 * changes and the hair steps in one tick, nothing was drawn between: the hair lags the head and
 * swings after it, as hair does.
 *
 * OFF (softbody::hairMotion false) the hair is rigid with the head: the shape it was modelled in.
 *
 * THE FILES: this one is the LIFECYCLE (setHair, tickHair, reposeHair, the joints);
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
/// POSESTUDIO_HAIR_MARGIN_VALID_ONLY=1: a node's margin from the fields that read it where they
/// name its bone's skin alone (the A/B of measureRestDistances' rim readings: a lock at the nape,
/// past the head's skin as modelled, kept the cap (4 cm then) from it, was pushed 13 mm off its styled
/// place where the head's field took over, and shook there against its style for good).
const bool kHairMarginValidOnly = pose::envSet("POSESTUDIO_HAIR_MARGIN_VALID_ONLY");
/// Any frame drawn since the last step counting as "the hair was carried", as before 2026-12-19
/// (POSESTUDIO_HAIR_ANY_FRAME_CARRIES; tickHair's note).
const bool kHairAnyFrameCarries = pose::envSet("POSESTUDIO_HAIR_ANY_FRAME_CARRIES");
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
    // The fields the hair keeps out of: every bone's that has one; the head's apart (isHeadSkin),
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
            marginBody[g].push_back(std::min(body, kHairBodyMarginMost * scale));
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
    const bool carried = !kHairAnyFrameCarries ? m_hairDrawnSinceStep && !sameHead(m_hairDrawnHead, m_hair.headPrev()) : m_hairDrawnSinceStep;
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
    const auto stepStart = std::chrono::steady_clock::now();
    const bool still = !m_hair.step(hairHeadSkin(), hairGravity(), dt, hairCollide(), hairSettings(m_transform));
    const float stepMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - stepStart).count();
    if (!still) {
        moving = true;
    }
    m_hairDynamic = true;
    if (kHairTrace >= 2) {
        float mean = 0.0f, most = 0.0f;
        hairSwingMm(mean, most);
        traceHairTick(m_hair, dt, stepMs, mean, most, still);
    }
}

void Armature::reposeHair() {
    reposeOwnHair();
    for (Armature* follower : m_follow.followers) {
        follower->reposeOwnHair(); // (a hair attached to her: at rest in her pose with hers)
    }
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
        const int  ticks = m_hair.settle(hairHeadSkin(), hairGravity(), hairCollide(), hairSettings(m_transform));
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
    // (At rest too: a dial that turned the head since the last step drew the hair riding it, and
    // the next step — the dial's own soft tail, or a drag — goes on from that, not from where the
    // hair hung before the turn.)
    m_hairDrawnHead = hairHeadSkin();
    m_hairDrawnSinceStep = true;
}

} // namespace pose
