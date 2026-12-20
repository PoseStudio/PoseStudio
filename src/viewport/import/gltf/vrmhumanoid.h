// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vrmhumanoid.h
 * @brief A VRM avatar's HUMANOID MAP, read out of a glTF file's root extension: which node is
 *        the hips, the left upper arm, the right thumb's second joint — as the rig standard's
 *        names (docs/RIG_STANDARD.md). A `.vrm` is a GLB with this map; the glTF reader names
 *        the mapped bones by it and hands each on as a role hint (ModelBone::roleHint), which
 *        the rig's role inference takes as GIVEN over its own structural reading.
 *        The avatar's SPRING BONES are read here too (vrmSpringChains): the chains its hair, its
 *        ribbons and its skirt hang from, which the hair takes as its guides.
 *        Qt-free (std + cgltf; the one user of the JSON library in the glTF reader).
 */

#ifndef VRMHUMANOID_H
#define VRMHUMANOID_H

#include <cgltf.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace pose {
namespace gltf {

/// A VRM avatar's HUMANOID MAP: the file says outright which node is the hips, the left upper
/// arm, the right thumb's second joint — in VRM 1.0 (`VRMC_vrm`: humanBones is an object keyed
/// by the bone's name) or VRM 0.x (`VRM`: an array of {bone, node}; the thumb's joints named one
/// step differently). Returned as node index -> the rig standard's name for that role; the
/// avatar's version and title in @p avatar. Empty for a plain glTF.
std::unordered_map<cgltf_size, std::string> vrmHumanoidMap(const cgltf_data* data, std::string& avatar);

/// One SPRING-BONE CHAIN of a VRM avatar: its nodes ROOT FIRST, each the parent of the next, and the
/// file's settings for it (VRM's own units, kept as read).
struct VrmSpringChain {
    std::string             name;  ///< The spring's name (1.0) or its group's comment (0.x); may be empty.
    std::vector<cgltf_size> nodes; ///< Node indices, root first.
    float                   stiffness = 1.0f;
    float                   gravity = 0.0f;
    float                   drag = 0.5f;
};

/// A VRM avatar's SPRING BONES as chains: VRM 1.0 (`VRMC_springBone`) lists each spring's joints
/// root first — a chain as it stands; VRM 0.x (`VRM.secondaryAnimation.boneGroups`) names the ROOTS
/// whose whole subtree swings — a chain for every way down from a root to a leaf (a root listed
/// under another listed root is part of that one's chains, and is not read twice). Empty for a plain
/// glTF and for an avatar with no spring bones. At most 512 chains of at most 64 nodes.
std::vector<VrmSpringChain> vrmSpringChains(const cgltf_data* data);

} // namespace gltf
} // namespace pose

#endif // VRMHUMANOID_H
