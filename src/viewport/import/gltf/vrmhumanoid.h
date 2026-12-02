// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vrmhumanoid.h
 * @brief A VRM avatar's HUMANOID MAP, read out of a glTF file's root extension: which node is
 *        the hips, the left upper arm, the right thumb's second joint — as the rig standard's
 *        names (docs/RIG_STANDARD.md). A `.vrm` is a GLB with this map; the glTF reader names
 *        the mapped bones by it and hands each on as a role hint (ModelBone::roleHint), which
 *        the rig's role inference takes as GIVEN over its own structural reading.
 *        Qt-free (std + cgltf; the one user of the JSON library in the glTF reader).
 */

#ifndef VRMHUMANOID_H
#define VRMHUMANOID_H

#include <cgltf.h>

#include <string>
#include <unordered_map>

namespace pose {
namespace gltf {

/// A VRM avatar's HUMANOID MAP: the file says outright which node is the hips, the left upper
/// arm, the right thumb's second joint — in VRM 1.0 (`VRMC_vrm`: humanBones is an object keyed
/// by the bone's name) or VRM 0.x (`VRM`: an array of {bone, node}; the thumb's joints named one
/// step differently). Returned as node index -> the rig standard's name for that role; the
/// avatar's version and title in @p avatar. Empty for a plain glTF.
std::unordered_map<cgltf_size, std::string> vrmHumanoidMap(const cgltf_data* data, std::string& avatar);

} // namespace gltf
} // namespace pose

#endif // VRMHUMANOID_H
