// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturefigureplace.cpp
 * @brief Armature's FIGURE PLACE AND HEADING: where the whole figure stands and which way she
 *        faces and leans, read and set — the Transform tab's Figure group (Left-Right / Up-Down /
 *        Back-Forward, Turn / Tip / Tilt), the scripts' `move`, `turn`, `tip`, `tilt`.
 *
 * THE FIGURE'S PLACE AND HEADING (2026-11-05; the user: "we have to be able to easily position the
 * character (up down left right) and twist the entire character"). Both live in the POSE: the
 * place is the root's pose translation — what the figure move (Ctrl+drag of the hips) and the
 * Ground button write, what a pose file carries as `@trans:` — and the heading is the root's own
 * rotation, which the hips' unlimited channels carry exactly. A turn is applied as a WORLD yaw
 * about the vertical through the root joint, so a lying figure spins on the floor rather than
 * about her spine, and the feet keep their heights.
 *
 * Beside them: figureRoot (the bone both are written on: the rig's root, the hips) and
 * localRotationFor (a bone's local rotation for a wanted world rotation — the heading's inverse,
 * shared with the hanging feet's "level under the shin"). The joint DIALS of the same tab are
 * armaturedials.cpp; the Ground button's drop, the same quantity as the place, is
 * Armature::shiftPoseY (armature.cpp). Qt-free (std + GLM).
 */

#include "armature.h"
#include "ikmath.h" // eulerMatrix, eulerFromMatrixNear
#include "ikrig.h"

#include <glm/glm.hpp>

#include <cstddef>

namespace pose {

int Armature::figureRoot() const {
    if (m_bones.empty()) {
        return -1;
    }
    // The RIG's root, by the rig's own rule (IkRig::build: the first bone with two children or
    // more below the anatomical root — a figure node at the origin with the hips as its lone
    // child — or, on a skeleton that never branches, the anatomical root itself). The rig exists
    // from the import and in the harness; asked before it does, it is built, as a dial read builds
    // it (jointDial) — a second statement of the rule stood here until 2026-12-01, and walked an
    // unbranched skeleton to its LEAF where the rig keeps the root.
    if (m_follow.parent != nullptr) {
        return m_follow.parent->figureRoot(); // (an attached object's: hers — its first bones are hers)
    }
    if (!m_ikRig) {
        const_cast<Armature*>(this)->prepareIkRig();
    }
    return m_ikRig ? m_ikRig->rootNode() : -1;
}

glm::mat3 Armature::localRotationFor(int bone, const glm::mat3& world) const {
    // With W = T * P * OR * R * OR^-1 (T the model transform's rotation, P the parent's posed
    // rotation, OR the bone's orientation frame), R = OR^-1 * P^-1 * T^-1 * W * OR.
    const Bone& b = m_bones[static_cast<std::size_t>(bone)];
    glm::mat3   parentRot(1.0f);
    if (b.parent >= 0 && static_cast<std::size_t>(b.parent) < m_poseGlobal.size()) {
        parentRot = glm::mat3(m_poseGlobal[static_cast<std::size_t>(b.parent)]);
    }
    return glm::mat3(b.invOrient) * glm::transpose(parentRot) * glm::inverse(glm::mat3(m_transform)) * world * glm::mat3(b.orient);
}

glm::vec3 Armature::figurePosition() const {
    const int root = figureRoot();
    if (root < 0 || static_cast<std::size_t>(root) >= m_boneTranslation.size()) {
        return glm::vec3(0.0f);
    }
    // The root's parent frame -> model -> world (the inverse of shiftPoseY's path).
    const Bone& bone = m_bones[static_cast<std::size_t>(root)];
    glm::vec3   t = m_boneTranslation[static_cast<std::size_t>(root)];
    if (bone.parent >= 0 && static_cast<std::size_t>(bone.parent) < m_poseGlobal.size()) {
        t = glm::mat3(m_poseGlobal[static_cast<std::size_t>(bone.parent)]) * t;
    }
    return glm::mat3(m_transform) * t;
}

void Armature::setFigurePosition(const glm::vec3& world) {
    const int root = figureRoot();
    if (root < 0 || static_cast<std::size_t>(root) >= m_boneTranslation.size()) {
        return;
    }
    const Bone& bone = m_bones[static_cast<std::size_t>(root)];
    glm::vec3   t = glm::inverse(glm::mat3(m_transform)) * world;
    if (bone.parent >= 0 && static_cast<std::size_t>(bone.parent) < m_poseGlobal.size()) {
        t = glm::transpose(glm::mat3(m_poseGlobal[static_cast<std::size_t>(bone.parent)])) * t;
    }
    if (t == m_boneTranslation[static_cast<std::size_t>(root)]) {
        return;
    }
    m_boneTranslation[static_cast<std::size_t>(root)] = t;
    recomposePoseLocal(static_cast<std::size_t>(root));
    computeSkinMatrices();
}

glm::vec3 Armature::figureRotationDeg() const {
    const int root = figureRoot();
    if (root < 0 || static_cast<std::size_t>(root) >= m_poseGlobal.size()) {
        return glm::vec3(0.0f);
    }
    // The root's world rotation (binds are translation-only, so poseGlobal's rotation part is the
    // pose's), read as yaw about the world's vertical, then pitch about the figure's own lateral
    // axis, then roll about her own forward axis ("YXZ": leftmost outermost). The tilt is shown
    // with her left side DOWN positive, which is a negative roll about +z.
    const glm::mat3 world = glm::mat3(m_transform) * glm::mat3(m_poseGlobal[static_cast<std::size_t>(root)]);
    // On the branch nearest what was last shown: the plain decomposition keeps the tip within
    // ±90, and a tip carried past 90 read back as 180 - tip with the turn and the tilt flipped.
    const glm::vec3& shown = m_figureRotationShown;
    const glm::vec3  e = eulerFromMatrixNear(world, "YXZ", glm::vec3(shown.y, shown.x, -shown.z)); // (pitch, yaw, roll)
    m_figureRotationShown = glm::vec3(e.y, e.x, -e.z);
    return m_figureRotationShown;
}

void Armature::setFigureRotationDeg(const glm::vec3& turnTipTilt) {
    const int root = figureRoot();
    if (root < 0 || static_cast<std::size_t>(root) >= m_bones.size()) {
        return;
    }
    const glm::vec3 now = figureRotationDeg();
    if (glm::length(now - turnTipTilt) < 1e-4f) {
        return;
    }
    // The wanted world rotation W' from the three angles; the root's local R' from it
    // (localRotationFor: the parent is the figure node, unrotated), read back into the root's
    // channels.
    const Bone&     bone = m_bones[static_cast<std::size_t>(root)];
    const glm::mat3 target(eulerMatrix(glm::vec3(turnTipTilt.y, turnTipTilt.x, -turnTipTilt.z), "YXZ"));
    const glm::mat3 next = localRotationFor(root, target);
    // The root's channels on the branch nearest the ones it has: read plainly, a tilt past 90 (the
    // root's middle channel through its ±90 on the hip's order) put two channels at 180 — the same
    // pose, but the hip's dials jumped to ±100 and back.
    m_boneEuler[static_cast<std::size_t>(root)] =
        eulerFromMatrixNear(next, bone.rotationOrder, m_boneEuler[static_cast<std::size_t>(root)]);
    m_figureRotationShown = turnTipTilt;
    clampBoneEuler(root);
    recomposePoseLocal(static_cast<std::size_t>(root));
    computeSkinMatrices();
}

} // namespace pose
