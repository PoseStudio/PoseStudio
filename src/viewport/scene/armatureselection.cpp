// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureselection.cpp
 * @brief The posing UI's state on the Armature: the GRAB POINT (where on the selected bone the user
 *        took hold — setIkGrabPoint, setIkGrabOnSegment, ikGrabPointWorld), THE GROUP (the joints a
 *        Shift+drag pulls together: toggle / primary / remove), and the USER PINS' API (toggle, any,
 *        unpin all).
 *
 * State only: what a drag DOES with the grab point, the group and the pins is beginIkDrag's and the
 * solve's (armatureik.cpp, armatureiksolve.cpp). The selection itself — setSelectedBone and its
 * relatives — is inline in armature.h; what a selection selects (the head for a face bone, the hand
 * for a carpal) is armatureboneclass.cpp. Vulkan-free and Qt-free (std + GLM).
 */

#include "armature.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstddef>

namespace pose {

// --- The grab point (see armature.h) ----------------------------------------------------------

void Armature::setIkGrabPoint(int bone, const glm::vec3& worldPoint) {
    bone = posingBone(bone); // (a point of the face is a point of the HEAD: the face rig is not posed)
    if (bone < 0 || bone >= static_cast<int>(m_bones.size())) {
        m_ikGrabBone = -1;
        return;
    }
    m_ikGrabBone = bone;
    m_ikGrabLocal = glm::vec3(glm::inverse(m_transform * m_poseGlobal[static_cast<std::size_t>(bone)]) *
                              glm::vec4(worldPoint, 1.0f));
}

void Armature::setIkGrabOnSegment(int bone, float share) {
    int nearJoint = -1;
    int farJoint = -1;
    if (bone < 0 || bone >= static_cast<int>(m_bones.size()) || !rigidSegment(bone, nearJoint, farJoint)) {
        m_ikGrabBone = -1;
        return;
    }
    const glm::vec3 from(m_poseGlobal[static_cast<std::size_t>(nearJoint)][3]);
    const glm::vec3 to(m_poseGlobal[static_cast<std::size_t>(farJoint)][3]);
    const glm::vec3 point = glm::mix(from, to, glm::clamp(share, 0.0f, 1.0f));
    m_ikGrabBone = bone;
    m_ikGrabLocal = glm::vec3(glm::inverse(m_poseGlobal[static_cast<std::size_t>(bone)]) * glm::vec4(point, 1.0f));
}

glm::vec3 Armature::ikGrabPointWorld() const {
    if (m_ikGrabBone >= 0 && m_ikGrabBone == m_selectedBone && m_ikGrabBone < static_cast<int>(m_bones.size())) {
        return glm::vec3(m_transform * m_poseGlobal[static_cast<std::size_t>(m_ikGrabBone)] * glm::vec4(m_ikGrabLocal, 1.0f));
    }
    if (m_selectedBone >= 0 && m_selectedBone < static_cast<int>(m_boneWorldPos.size())) {
        return m_boneWorldPos[static_cast<std::size_t>(m_selectedBone)];
    }
    return glm::vec3(0.0f);
}

// --- THE GROUP (see armature.h) ------------------------------------------------------------

bool Armature::inGroup(int bone) const {
    return std::find(m_groupBones.begin(), m_groupBones.end(), bone) != m_groupBones.end();
}

void Armature::clearGroup() {
    if (!m_groupBones.empty()) {
        m_groupBones.clear();
        ++m_groupVersion;
    }
}

bool Armature::toggleGroupBone(int bone) {
    bone = posingBone(bone); // (a point of the face is the HEAD's)
    if (bone < 0 || bone >= static_cast<int>(m_bones.size()) || bone == m_selectedBone ||
        boneClass(bone) == BoneClass::Digit) {
        return false;
    }
    const auto it = std::find(m_groupBones.begin(), m_groupBones.end(), bone);
    if (it != m_groupBones.end()) {
        m_groupBones.erase(it);
        ++m_groupVersion;
        return false;
    }
    m_groupBones.push_back(bone);
    ++m_groupVersion;
    return true;
}

bool Armature::makeGroupPrimary(int bone) {
    bone = posingBone(bone);
    if (bone < 0 || bone >= static_cast<int>(m_bones.size()) || boneClass(bone) == BoneClass::Digit) {
        return false;
    }
    if (bone == m_selectedBone) {
        return true;
    }
    const auto it = std::find(m_groupBones.begin(), m_groupBones.end(), bone);
    if (it != m_groupBones.end()) {
        m_groupBones.erase(it);
    }
    if (m_selectedBone >= 0 && m_selectedBone < static_cast<int>(m_bones.size()) && !inGroup(m_selectedBone)) {
        m_groupBones.insert(m_groupBones.begin(), m_selectedBone);
    }
    m_selectedBone = bone;
    m_ikGrabBone = -1;
    ++m_groupVersion;
    return true;
}

bool Armature::removeFromGroup(int bone) {
    bone = posingBone(bone);
    if (bone >= 0 && bone == m_selectedBone) {
        m_selectedBone = m_groupBones.empty() ? -1 : m_groupBones.front();
        if (!m_groupBones.empty()) {
            m_groupBones.erase(m_groupBones.begin());
        }
        m_ikGrabBone = -1;
        ++m_groupVersion;
        return true;
    }
    const auto it = std::find(m_groupBones.begin(), m_groupBones.end(), bone);
    if (it == m_groupBones.end()) {
        return false;
    }
    m_groupBones.erase(it);
    ++m_groupVersion;
    return true;
}

// --- The user joint pins (see armature.h) -----------------------------------------------------

bool Armature::togglePinSelectedBone() {
    if (m_selectedBone < 0 || m_selectedBone >= static_cast<int>(m_bones.size())) {
        return false;
    }
    if (m_bonePinned.size() != m_bones.size()) {
        m_bonePinned.assign(m_bones.size(), 0);
    }
    // (A bone selected exactly - a face-rig bone's or a carpal's row of the Scene panel - pins the
    // joint it stands for: the head, the hand. The rig holds no pin on a bone it never solves.)
    const int pinned = knownPosingBone(m_selectedBone);
    if (pinned < 0 || pinned >= static_cast<int>(m_bones.size())) {
        return false;
    }
    char& flag = m_bonePinned[static_cast<std::size_t>(pinned)];
    flag = flag ? 0 : 1;
    return flag != 0;
}

bool Armature::hasPinnedBones() const {
    for (const char p : m_bonePinned) {
        if (p) {
            return true;
        }
    }
    return hasJoinedPins(); // (joints pinned to each other are pins too: "Unpin All" takes them)
}

void Armature::unpinAllBones() {
    m_bonePinned.assign(m_bonePinned.size(), 0);
    clearJoinedPins();
}

} // namespace pose
