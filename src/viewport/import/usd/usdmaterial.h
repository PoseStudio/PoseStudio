// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file usdmaterial.h
 * @brief A USD material read into the one canonical material (a MeshData's material fields),
 *        and where a USD file's textures come from. Qt-free (std + GLM + LightUSD).
 *
 * The material is a UsdPreviewSurface — diffuse color and map, roughness and metalness (value or
 * map, whichever channel the map's output names), the normal map, opacity (the base map's alpha
 * when that is what the opacity reads), the emissive color and map, the index of refraction, the
 * clearcoat, and the SPECULAR WORKFLOW converted to metallic / roughness (import/specgloss.h) —
 * or, where a material has none, an OpenPBR surface's base color, roughness and metalness. A
 * material with neither (a MaterialX network, say) keeps its color alone.
 */

#ifndef USDMATERIAL_H
#define USDMATERIAL_H

#include "modeldata.h"
#include "riggedimport.h"
#include "texturefinder.h"

#include <lightusd.hh>
#include <tydra/render-data.hh>

#include <string>
#include <unordered_map>

namespace pose {
namespace usd {

/// The textures of a USD file: a USDZ package's come out of the package (its asset map), a plain
/// file's are found beside it through the shared finder. Constructing one for a USDZ reads the
/// package's asset table (LightUSD opens the package a second time for it: its API gives the
/// table no other way) and notes in the import's summary if that fails.
class UsdTextures {
public:
    UsdTextures(const std::string& path, bool usdz, RiggedImportInfo* info);

    /// The source of the texture an asset identifier names: its bytes out of the package, else a
    /// file through the finder; counted in the import's summary.
    TextureSource resolve(const std::string& identifier);

private:
    TextureFinder                                m_finder;
    RiggedImportInfo*                            m_info;
    lightusd::USDZAsset                          m_asset;
    bool                                         m_packaged = false;
    std::unordered_map<std::string, std::string> m_byName;
};

/// Reads material @p materialId of @p scene (a valid index) into @p out's material fields —
/// @p out having been given an interchange material's starting values (materialfill.h) —
/// resolving its textures through @p textures and counting in @p info. @p notedMaterialX: the
/// note about a material without a preview surface is made once a file.
void readUsdMaterial(const lightusd::tydra::RenderScene& scene, int materialId, UsdTextures& textures, RiggedImportInfo* info,
                     bool& notedMaterialX, MeshData& out);

} // namespace usd
} // namespace pose

#endif // USDMATERIAL_H
