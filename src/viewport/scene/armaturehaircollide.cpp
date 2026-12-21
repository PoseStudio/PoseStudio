// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturehaircollide.cpp
 * @brief THE HAIR, the Armature's side: WHAT THE HAIR IS KEPT OUT OF — the figure's own skin (the
 *        skin shell's fields, each put where the pose has its bone at the substep in hand) and the
 *        floor. Which fields (pickHairFields), what each guide node keeps from them as modelled
 *        (measureRestDistances), the fields over a tick (refreshHairFields, placeHairFields), and
 *        the push itself (collideHair: the hair::Collide the simulation is handed).
 *        armaturehair.cpp has the lifecycle, hair.h the model. Qt-free (std + GLM).
 */

#include "armature.h"
#include "armaturehair_detail.h"

#include "ikmath.h" // normalizedFrame
#include "ikrig.h"
#include "rigroles.h"
#include "skinshell.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace pose {

using namespace hairdetail;

namespace {

/// POSESTUDIO_HAIR_FLOOR_LAST=1: the body's skin pushes first and the floor after, with no limit
/// on how far down the skin's push may go (the A/B: hair between the head and the floor went
/// round under it and never came to rest).
const bool kHairFloorLast = pose::envSet("POSESTUDIO_HAIR_FLOOR_LAST");
/// POSESTUDIO_HAIR_NO_CARD_REACH=1: the floor keeps the guides' centrelines off it, not their
/// cards (the A/B: a lock lying on the floor had its cards spread up to 6 cm under it).
const bool kHairNoCardReach = pose::envSet("POSESTUDIO_HAIR_NO_CARD_REACH");
/// A field whose gradient is flatter than this (the middle of a thick part) names no way out.
constexpr float kHairLeastSlope = 0.1f;

/// POSESTUDIO_HAIR_NO_RIM_FADE=1: a push in full wherever a field is read (the A/B of the fade).
const bool kHairNoRimFade = pose::envSet("POSESTUDIO_HAIR_NO_RIM_FADE");

} // namespace

namespace hairdetail {

void pickHairFields(const SkinShell& shell, const RigRoles& roles, std::size_t boneCount, std::vector<int>& bones, std::vector<char>& head) {
    for (std::size_t b = 0; b < shell.boneCount() && b < boneCount; ++b) {
        if (shell.field(static_cast<int>(b)).empty()) {
            continue;
        }
        bones.push_back(static_cast<int>(b));
        head.push_back(rigRoleIsHeadSkin(roles.tag(static_cast<int>(b)).role) ? 1 : 0); // (the skin the hair lies on: a node keeps its own margin from it)
    }
}

void measureRestDistances(const std::vector<hair::Guide>& guides, const SkinShell* shell, const std::vector<int>& fieldBones,
                          const std::vector<char>& fieldHead, const std::vector<glm::vec3>& bindPos, std::vector<std::vector<float>>& restHead,
                          std::vector<std::vector<float>>& restBody, std::vector<std::vector<float>>& readHead,
                          std::vector<std::vector<float>>& readBody) {
    restHead.assign(guides.size(), {});
    restBody.assign(guides.size(), {});
    readHead.assign(guides.size(), {});
    readBody.assign(guides.size(), {});
    for (std::size_t g = 0; g < guides.size(); ++g) {
        for (const glm::vec3& p : guides[g].rest) {
            float head = 1.0e9f, body = 1.0e9f, headRead = 1.0e9f, bodyRead = 1.0e9f;
            for (std::size_t f = 0; shell != nullptr && f < fieldBones.size(); ++f) {
                const int        b = fieldBones[f];
                const SkinField& field = shell->field(b);
                float            d = 0.0f, validity = 0.0f, slope = 1.0f;
                glm::vec3        out(0.0f);
                if (!field.sample(p - bindPos[static_cast<std::size_t>(b)], d, out, validity, slope)) {
                    continue;
                }
                float& read = fieldHead[f] ? headRead : bodyRead;
                read = std::min(read, d);
                if (validity < kHairFieldValidity) {
                    continue;
                }
                float& nearest = fieldHead[f] ? head : body;
                nearest = std::min(nearest, d);
            }
            restHead[g].push_back(head);
            restBody[g].push_back(body);
            readHead[g].push_back(headRead);
            readBody[g].push_back(bodyRead);
        }
    }
}

float skinDistanceIn(const SkinField& field, const glm::vec3& local) {
    float d = 0.0f;
    if (field.distanceAt(local, d)) {
        return d;
    }
    const float     box = field.outsideBy(local) + 1.0e-4f;
    const float     inset = 1.0e-3f * field.cell;
    const glm::vec3 top = field.origin + field.cell * glm::vec3(static_cast<float>(field.nx - 1), static_cast<float>(field.ny - 1), static_cast<float>(field.nz - 1));
    const glm::vec3 inside = glm::clamp(local, field.origin + glm::vec3(inset), top - glm::vec3(inset));
    float           there = 0.0f;
    if (!field.distanceAt(inside, there)) {
        return box;
    }
    return there + glm::length(local - inside);
}

float skinNearAtBind(const glm::vec3& p, const SkinShell* shell, const std::vector<int>& fieldBones, const std::vector<glm::vec3>& bindPos,
                     float most) {
    float nearest = most;
    for (std::size_t f = 0; shell != nullptr && f < fieldBones.size(); ++f) {
        const int        b = fieldBones[f];
        const SkinField& field = shell->field(b);
        const glm::vec3  local = p - bindPos[static_cast<std::size_t>(b)];
        if (field.empty() || glm::length(local - field.centre) - field.radius > nearest) {
            continue; // (its skin lies within its sphere: no nearer than what is found)
        }
        nearest = std::min(nearest, skinDistanceIn(field, local));
    }
    return nearest;
}

} // namespace hairdetail

float Armature::hairSkinNear(const glm::vec3& p, float most) const {
    // Her nearest skin at @p p as the pose has it (the fields at the tick's end: refreshHairFields),
    // by skinNearAtBind's own reading.
    const IkRig*     rig = hairRig();
    const SkinShell* shell = rig != nullptr ? rig->skin() : nullptr;
    float            nearest = most;
    for (std::size_t f = 0; shell != nullptr && f < m_hairFields.size(); ++f) {
        const HairField& hf = m_hairFields[f];
        const SkinField& field = shell->field(hf.bone);
        const glm::vec3  local = glm::conjugate(hf.turnNow) * (p - hf.atNow);
        if (field.empty() || glm::length(local - hf.centreLocal) - hf.radius > nearest) {
            continue;
        }
        nearest = std::min(nearest, skinDistanceIn(field, local));
    }
    return nearest;
}

hair::Skin Armature::hairSkin() const {
    hair::Skin skin;
    skin.now = [this](const glm::vec3& p, float most) { return hairSkinNear(p, most); };
    skin.modelled = [this](const glm::vec3& p, float most) {
        const IkRig* rig = hairRig();
        return skinNearAtBind(p, rig != nullptr ? rig->skin() : nullptr, m_hairFieldBones, m_ikBindPos, most);
    };
    return skin;
}

void Armature::refreshHairFields(bool fromLastStep) {
    // (Each field as the pose has it now, and as the last step left it — the substeps put it
    // between, as they put the head: read at the end pose from the first substep on, a field ran a
    // tick's motion ahead of the hair it pushed, and a fast drag shoved the hair by all of it at once.)
    const IkRig*     rig = hairRig();
    const SkinShell* shell = rig != nullptr ? rig->skin() : nullptr;
    const bool       keep = fromLastStep && m_hairFields.size() == m_hairFieldBones.size();
    if (shell == nullptr) {
        m_hairFields.clear();
        return;
    }
    m_hairFields.resize(m_hairFieldBones.size());
    for (std::size_t f = 0; f < m_hairFieldBones.size(); ++f) {
        const std::size_t b = static_cast<std::size_t>(m_hairFieldBones[f]);
        const SkinField&  field = shell->field(static_cast<int>(b));
        HairField&        hf = m_hairFields[f];
        const glm::quat   turnNow = glm::normalize(glm::quat_cast(normalizedFrame(m_poseGlobal[b])));
        const glm::vec3   atNow(m_poseGlobal[b][3]);
        hf.turnWas = keep ? hf.turnNow : turnNow;
        hf.atWas = keep ? hf.atNow : atNow;
        hf.turnNow = turnNow;
        hf.atNow = atNow;
        hf.bone = static_cast<int>(b);
        hf.head = m_hairFieldHead[f] != 0;
        hf.centreLocal = field.centre;
        hf.radius = field.radius;
    }
    m_hairFieldPhase = -1.0f;
    m_hairFieldPhasePrev = -1.0f;
}

void Armature::placeHairFields(float phasePrev, float phase) {
    // (Every node of a substep asks at the same phase: the fields are put there once.)
    if (phase != m_hairFieldPhase || phasePrev != m_hairFieldPhasePrev) {
        m_hairFieldPhase = phase;
        m_hairFieldPhasePrev = phasePrev;
        for (HairField& f : m_hairFields) {
            const glm::quat q = phase >= 1.0f ? f.turnNow : glm::slerp(f.turnWas, f.turnNow, phase);
            f.turn = glm::mat3_cast(q);
            f.at = phase >= 1.0f ? f.atNow : glm::mix(f.atWas, f.atNow, phase);
            f.centre = f.at + f.turn * f.centreLocal;
            f.turnPrev = glm::mat3_cast(glm::slerp(f.turnWas, f.turnNow, std::clamp(phasePrev, 0.0f, 1.0f)));
            f.atPrev = glm::mix(f.atWas, f.atNow, std::clamp(phasePrev, 0.0f, 1.0f));
        }
    }
}

int Armature::collideHair(glm::vec3& p, float marginHead, float marginBody, float floorReach, float phasePrev, float phase, glm::vec3& carried) {
    // IN ORDER: the skin fields put where they stand at this substep (placeHairFields); THE FLOOR
    // first; then each skin field near enough to matter, its push faded in over the field's rim and
    // never taking the node back under the floor's line; what the pushing surfaces moved, weighed.
    const IkRig*     rig = hairRig();
    const SkinShell* shell = rig != nullptr ? rig->skin() : nullptr;
    int              moved = 0;
    carried = glm::vec3(0.0f);
    placeHairFields(phasePrev, phase);
    // (What the surfaces that push the node moved at its place since the substep before, weighed
    // by how far each pushed: the floor's share moves nothing.)
    float carriedWeight = 0.0f;
    // THE FLOOR FIRST (world y = 0, read through the model transform): kept clear of by the
    // node's margin AND by how far its cards reach below it as they lie (@p floorReach, model
    // space) — a lock lying on the floor lies on its cards, not on its centreline with half of
    // them under. Then the body's skin, whose push never takes the node back under that line: a
    // node between the back of the head and the floor (she lies on her back) was pushed down by
    // the head's margin and up by the floor at every substep, and since the floor undid only the
    // vertical part of the head's push, what was left shoved the node sideways along the floor —
    // the hair went round under her head at metres a second and never came to rest. A margin is
    // the style's (how far the hair stands off the skin as modelled); the floor is the floor.
    const glm::vec4 row(m_transform[0][1], m_transform[1][1], m_transform[2][1], m_transform[3][1]);
    const glm::vec3 up(row);
    const float     upLen2 = glm::dot(up, up);
    const float     keep = kHairFloorMargin + (kHairNoCardReach ? 0.0f : std::max(0.0f, floorReach) * std::sqrt(upLen2));
    const auto      floorPush = [&]() {
        const float y = glm::dot(up, p) + row.w;
        if (upLen2 > 1.0e-12f && y < keep) {
            p += up * ((keep - y) / upLen2);
            carriedWeight += (keep - y) / std::sqrt(upLen2);
            moved |= hair::kPushedByFloor;
            if (kHairTrace >= 2) {
                ++g_pushFloor;
            }
        }
    };
    if (!kHairFloorLast) {
        floorPush();
    }
    if (shell != nullptr) {
        for (const HairField& f : m_hairFields) {
            const float     margin = f.head ? marginHead : marginBody;
            const glm::vec3 fromCentre = p - f.centre;
            const float     reach = f.radius + std::max(margin, 0.0f) + 0.01f;
            if (glm::dot(fromCentre, fromCentre) > reach * reach) {
                continue; // (further from the skin's bounding sphere than the margin: clear of it)
            }
            const SkinField& field = shell->field(f.bone);
            float            d = 0.0f, validity = 0.0f, slope = 1.0f;
            glm::vec3        out(0.0f);
            if (!field.sample(glm::transpose(f.turn) * (p - f.at), d, out, validity, slope) || validity < kHairFieldValidity ||
                slope < kHairLeastSlope) {
                continue;
            }
            // (A field reads its own bone's skin from a validity of a half; between a half and
            // kHairFieldFirm it is coming off the skin's rim, where the field closes itself off and
            // names no real skin: the push fades in over that band, so a node near the rim is not
            // shoved by a reading that stands for nothing.)
            const float firm = std::clamp((validity - kHairFieldValidity) / (kHairFieldFirm - kHairFieldValidity), 0.0f, 1.0f);
            const float share = kHairNoRimFade ? 1.0f : firm * firm * (3.0f - 2.0f * firm);
            if (d < margin && share > 0.0f) {
                const bool traced = kHairPushTraceFrom >= 0 ? (g_traceTick >= kHairPushTraceFrom && g_traceTick < kHairPushTraceFrom + 2)
                                                            : (g_traceTick < 2 && margin - d > 0.005f);
                if (kHairTrace >= 3 && traced) {
                    std::fprintf(stderr, "[hair-push] tick %d %s field %s: d %.1f mm, margin %.1f, validity %.2f, slope %.2f, at (%.3f %.3f %.3f)\n",
                                 g_traceTick, f.head ? "head" : "body", boneName(static_cast<std::size_t>(f.bone)).c_str(),
                                 static_cast<double>(d * 1000.0f), static_cast<double>(margin * 1000.0f), static_cast<double>(validity),
                                 static_cast<double>(slope), static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(p.z));
                }
                glm::vec3 push = (f.turn * out) * ((margin - d) * share);
                const float down = glm::dot(up, push);
                if (!kHairFloorLast && down < 0.0f) {
                    // (No deeper than the floor allows: the push shortened, never turned.)
                    const float room = std::max(0.0f, glm::dot(up, p) + row.w - keep);
                    push *= std::min(1.0f, room / -down);
                }
                p += push;
                moved |= hair::kPushedBySkin;
                {
                    // (The skin's point now at p stood here at the substep before.)
                    const float     w = glm::length(push);
                    const glm::vec3 was = f.atPrev + f.turnPrev * (glm::transpose(f.turn) * (p - f.at));
                    carried += w * (p - was);
                    carriedWeight += w;
                }
                if (kHairTrace >= 2) {
                    ++(f.head ? g_pushHead : g_pushBody);
                    g_pushMost = std::max(g_pushMost, (margin - d) * share);
                }
            }
        }
    }
    if (kHairFloorLast) {
        floorPush();
    }
    if (carriedWeight > 1.0e-9f) {
        carried /= carriedWeight;
    }
    return moved;
}

hair::Collide Armature::hairCollide() {
    return [this](glm::vec3& p, float marginHead, float marginBody, float floorReach, float phasePrev, float phase, glm::vec3& carried) {
        return collideHair(p, marginHead, marginBody, floorReach, phasePrev, phase, carried);
    };
}

} // namespace pose
