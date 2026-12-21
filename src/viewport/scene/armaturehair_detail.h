// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturehair_detail.h
 * @brief THE HAIR, the Armature's side: what its three translation units share — the numbers two
 *        of them read, the trace switch and its counters, and the free functions one defines for
 *        another. Nobody else includes it.
 *
 *   armaturehair.cpp         the lifecycle: the guides taken in, the tick, the settle, the joints
 *   armaturehaircollide.cpp  the skin's fields and the floor the hair is kept out of
 *   armaturehairtrace.cpp    what is READ of the hair: the traces, and the scripts' measures
 *
 * Qt-free (std + GLM).
 */

#ifndef ARMATURE_HAIR_DETAIL_H
#define ARMATURE_HAIR_DETAIL_H

#include "envlever.h"
#include "hair.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstddef>
#include <vector>

namespace pose {

class RigRoles;
class SkinShell;

namespace hairdetail {

// --- The numbers more than one file reads ---------------------------------------------------------

/// A field reads its own bone's skin from this validity on (IkRig's kMeasuredValidity), and
/// stands for it wholly from kHairFieldFirm (a push fades in between: collideHair).
constexpr float kHairFieldValidity = 0.5f;
constexpr float kHairFieldFirm = 0.75f;
/// How far over the floor the hair keeps (m).
constexpr float kHairFloorMargin = 0.005f;

// --- The traces' switch and what the collision counts for them (armaturehairtrace.cpp) -----------

/// POSESTUDIO_HAIR_TRACE=1: what setHair took in; =2 also, every tick, how the chains stand (the
/// most-folded guide, the widest swing) and what the collision did.
inline const int kHairTrace = pose::envSet("POSESTUDIO_HAIR_TRACE") ? std::max(1, pose::envIntOr("POSESTUDIO_HAIR_TRACE", 1)) : 0;
/// POSESTUDIO_HAIR_PUSH_TRACE_FROM=<tick> (with POSESTUDIO_HAIR_TRACE=3): every push of the skin over
/// that tick and the next, however small, with the field that made it (else the first two ticks'
/// pushes of over 5 mm).
inline const int kHairPushTraceFrom = pose::envIntOr("POSESTUDIO_HAIR_PUSH_TRACE_FROM", -1);

/// The collision's pushes since the last trace line (level 2): by the head's skin, the body's, the floor.
inline int   g_pushHead = 0, g_pushBody = 0, g_pushFloor = 0;
inline float g_pushMost = 0.0f;
inline int   g_traceTick = 0;


// --- The skin's fields (armaturehaircollide.cpp) --------------------------------------------------

/// The skin's fields the hair keeps out of: every bone's of @p shell that has one, in bone order
/// (@p bones), each marked in @p head when it is the head's skin (isHeadSkin).
void pickHairFields(const SkinShell& shell, const RigRoles& roles, std::size_t boneCount, std::vector<int>& bones, std::vector<char>& head);

/// Each guide node's REST DISTANCE (m) to the head's skin (@p restHead) and to the body's
/// (@p restBody), per guide, per node — read off the fields at BIND (every bind frame is the
/// model's: a point's place in a field is its offset from the joint, @p bindPos), where they name
/// their bone's skin (a validity of kHairFieldValidity). 1e9 where no field reads the node.
/// ... and what the fields READ there wherever they read at all (@p readHead, @p readBody): past a
/// bone's rim too, where a field names no skin of its bone but rises smoothly away from it — the
/// reading a node's margin is taken from (Armature::setHair), so that no field pushes a node off
/// its own styled place: the collision reads the same field there, fading its push in from the
/// rim (collideHair). (Taken where the field names the skin alone, a lock at the nape — past the
/// head's skin as modelled, over the neck's — kept the cap from the head (4 cm then); moved a centimetre
/// up, its place came over the head's skin, was pushed 13 mm off its styled place by a push that
/// faded in and out as it went, and the lock shook there, 16 times a second, for good.)
void measureRestDistances(const std::vector<hair::Guide>& guides, const SkinShell* shell, const std::vector<int>& fieldBones,
                          const std::vector<char>& fieldHead, const std::vector<glm::vec3>& bindPos, std::vector<std::vector<float>>& restHead,
                          std::vector<std::vector<float>>& restBody, std::vector<std::vector<float>>& readHead,
                          std::vector<std::vector<float>>& readBody);

/// HOW FAR A POINT STANDS FROM ONE BONE'S SKIN (m; negative inside it), @p local in the bone's
/// frame — the field's own value inside its grid, and outside it the field at the nearest place
/// inside plus the way there (a distance changes by no more than the way, and at the grid's face
/// the two agree: one continuous reading however far the point stands). What "HAIR FALLS STRAIGHT
/// DOWN" asks (hair::Sim::support): the same function at bind and posed, so a lock whose skin has
/// not moved under it reads the same number.
float skinDistanceIn(const SkinField& field, const glm::vec3& local);

/// How far @p p stands from her NEAREST skin AS MODELLED (m, capped at @p most; negative inside
/// it) — over every field of @p fieldBones at bind (every bind frame is the model's: a point's
/// place in a field is its offset from the joint, @p bindPos), by skinDistanceIn: what a lock
/// leaned on, or hung clear of, as it was styled (hair::Skin::modelled).
float skinNearAtBind(const glm::vec3& p, const SkinShell* shell, const std::vector<int>& fieldBones, const std::vector<glm::vec3>& bindPos,
                     float most);

// --- The traces (armaturehairtrace.cpp) -----------------------------------------------------------

/// POSESTUDIO_HAIR_TRACE: what setHair took in — the guides and their joints, how many free nodes
/// stand inside the skin as modelled (@p restHead, @p restBody), how far the cards stand off their
/// centrelines, and (=3 with every node) the guides that turn sharply as modelled.
void reportHair(const std::vector<hair::Guide>& guides, int jointCount, int headBone, std::size_t fieldCount,
                const std::vector<std::vector<float>>& restHead, const std::vector<std::vector<float>>& restBody);

/// POSESTUDIO_HAIR_TRACE=2, before a step: how far the head moved and turned since the last one
/// (@p was) to now (@p now).
void traceHeadMove(const glm::mat4& was, const glm::mat4& now);

/// POSESTUDIO_HAIR_TRACE=2, after a step of @p dt that took @p stepMs: the fastest node and how
/// many move, the most any travelled ([hair-fast]); the swing (@p swingMean, @p swingMost, mm),
/// the most-folded chain and the collision's pushes since the last line ([hair-tick]) — which it
/// then counts afresh.
void traceHairTick(const hair::Sim& sim, float dt, float stepMs, float swingMean, float swingMost, bool still);

} // namespace hairdetail

} // namespace pose

#endif // ARMATURE_HAIR_DETAIL_H
