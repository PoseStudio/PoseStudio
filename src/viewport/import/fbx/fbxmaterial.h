// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file fbxmaterial.h
 * @brief An FBX material read into the one canonical material (a MeshData's material fields):
 *        base color and maps from ufbx's unified PBR view of the material (it maps the vendor
 *        shaders it knows onto one set of channels), the classic FBX channels as the fallback, a
 *        specular / glossiness material converted (import/specgloss.h), a Phong or Lambert
 *        specular read as a weight. Qt-free (std + GLM + ufbx).
 */

#ifndef FBXMATERIAL_H
#define FBXMATERIAL_H

#include "modeldata.h"
#include "riggedimport.h"
#include "texturefinder.h"

#include <ufbx.h>

namespace pose {
namespace fbx {

/// Reads @p mat (not null) into @p out's material fields — @p out having been given an
/// interchange material's starting values (materialfill.h) — resolving its textures through
/// @p textures (embedded content as bytes, a file through the finder) and counting in @p info
/// (the material, its textures, a conversion's note).
void readFbxMaterial(const ufbx_material* mat, TextureFinder& textures, RiggedImportInfo* info, MeshData& out);

} // namespace fbx
} // namespace pose

#endif // FBXMATERIAL_H
