// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file gltfmaterial.h
 * @brief A glTF material read into the one canonical material (a MeshData's material fields):
 *        the metallic-roughness model, the older specular-glossiness extension converted to it
 *        (import/specgloss.h), the KHR material extensions the canonical material has channels
 *        for, and the texture transform on the base map. Qt-free (std + GLM + cgltf).
 */

#ifndef GLTFMATERIAL_H
#define GLTFMATERIAL_H

#include "modeldata.h"
#include "riggedimport.h"
#include "texturefinder.h"

#include <cgltf.h>

namespace pose {
namespace gltf {

/// Reads @p mat (not null) into @p out's material fields — @p out having been given an
/// interchange material's starting values (materialfill.h) — resolving its images through
/// @p textures and counting in @p info (the material, its textures, a conversion's note).
/// @p uvSet receives the UV set the BASE map samples: the one set of texture coordinates a
/// primitive's vertices carry.
void readGltfMaterial(const cgltf_material* mat, TextureFinder& textures, RiggedImportInfo* info, MeshData& out, int& uvSet);

} // namespace gltf
} // namespace pose

#endif // GLTFMATERIAL_H
