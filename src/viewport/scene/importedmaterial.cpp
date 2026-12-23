// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file importedmaterial.cpp
 * @brief Implementation of importedSlots / importedMaterialValues. See importedmaterial.h.
 */

#include "importedmaterial.h"

namespace pose {

std::array<ImportedSlot, kMaterialMapCount> importedSlots(const MeshData& data, int normalMode) {
    std::array<ImportedSlot, kMaterialMapCount> out;
    const auto set = [&out](MaterialMap map, const std::shared_ptr<const DecodedImage>& image, const std::string& path, int channel = 0) {
        ImportedSlot& slot = out[static_cast<std::size_t>(map)];
        slot.image = image;
        slot.path = path;
        slot.channel = channel;
    };
    // The base color's plain image: the decode layer's, or the uploaded image itself where no
    // cutout was baked (an older ModelData, a mesh with no mask).
    set(MaterialMap::BaseColor, data.diffusePlainImage ? data.diffusePlainImage : (data.hasOpacityMask ? nullptr : data.diffuseImage),
        data.diffuse.path);
    set(MaterialMap::Opacity, data.opacityMaskImage, data.opacityMask.path);
    set(MaterialMap::Normal, normalMode == 1 ? data.normalImage : nullptr, normalMode == 1 ? data.normal.path : std::string());
    set(MaterialMap::Bump, normalMode == 2 ? data.normalImage : data.bumpImage, normalMode == 2 ? data.normal.path : data.bumpMap.path);
    set(MaterialMap::Roughness, data.roughnessPlainImage, data.roughnessMap.path, data.roughnessChannel);
    set(MaterialMap::Metalness, data.metalnessPlainImage, data.metalnessMap.path, data.metalnessChannel);
    set(MaterialMap::SpecularMask, data.specMaskImage, data.specMask.path);
    set(MaterialMap::Translucency, data.translucencyImage, data.translucencyMap.path);
    set(MaterialMap::PoreDetail, data.detailNormalImage, data.detailNormalMap.path);
    set(MaterialMap::Emission, data.emissionImage, data.emissionMap.path);
    // The slots after this line are stored-only (kept for the tab and the project, no texture) but
    // the seven materialMapIsRendered names.
    set(MaterialMap::DiffuseRoughness, data.diffuseRoughnessImage, data.diffuseRoughnessMap.path);
    set(MaterialMap::CoatWeight, data.coatWeightImage, data.coatWeightMap.path);
    set(MaterialMap::CoatColor, data.coatColorImage, data.coatColorMap.path);
    set(MaterialMap::CoatRoughness, data.coatRoughnessImage, data.coatRoughnessMap.path);
    set(MaterialMap::CoatReflectivity, data.coatReflectivityImage, data.coatReflectivityMap.path);
    set(MaterialMap::CoatBump, data.coatBumpImage, data.coatBumpMap.path);
    set(MaterialMap::TranslucencyWeight, data.translucencyWeightImage, data.translucencyWeightMap.path);
    set(MaterialMap::SpecularColor, data.specularColorSlotImage, data.specularColorSlotMap.path);
    set(MaterialMap::Anisotropy, data.anisotropyImage, data.anisotropyMap.path);
    set(MaterialMap::AnisotropyRotation, data.anisotropyRotationImage, data.anisotropyRotationMap.path);
    set(MaterialMap::Lobe2Roughness, data.lobe2RoughnessImage, data.lobe2RoughnessMap.path);
    set(MaterialMap::LobeRatio, data.lobeRatioImage, data.lobeRatioMap.path);
    set(MaterialMap::DetailWeight, data.detailWeightImage, data.detailWeightMap.path);
    set(MaterialMap::DetailRoughness, data.detailRoughnessImage, data.detailRoughnessMap.path);
    set(MaterialMap::Displacement, data.displacementImage, data.displacementMap.path);
    set(MaterialMap::AmbientOcclusion, data.aoImage, data.aoMap.path);
    set(MaterialMap::TransmissionColor, data.transmissionColorImage, data.transmissionColorMap.path);
    set(MaterialMap::TransmissionWeight, data.transmissionWeightImage, data.transmissionWeightMap.path);
    set(MaterialMap::CoatAnisotropy, data.coatAnisotropyImage, data.coatAnisotropyMap.path);
    set(MaterialMap::CoatAnisotropyRotation, data.coatAnisotropyRotationImage, data.coatAnisotropyRotationMap.path);
    set(MaterialMap::SheenWeight, data.sheenWeightImage, data.sheenWeightMap.path);
    set(MaterialMap::SheenColor, data.sheenColorImage, data.sheenColorMap.path);
    set(MaterialMap::SheenRoughness, data.sheenRoughnessImage, data.sheenRoughnessMap.path);
    set(MaterialMap::ThinFilmWeight, data.thinFilmWeightImage, data.thinFilmWeightMap.path);
    set(MaterialMap::ThinFilmThickness, data.thinFilmThicknessImage, data.thinFilmThicknessMap.path);
    return out;
}

void importedMaterialValues(const MeshData& data, int normalMode, MaterialParams& out) {
    // specularWeight is the per-material specular (F0) weight the material parser derived from the
    // active specular lobe's reflectivity (1 = the standard 4% dielectric; skin ~0.5 → ~2%; OBJ
    // meshes default to 1), or an importer's conversion of a specular / glossiness source.
    out.baseColor = data.baseColor;
    out.opacity = data.opacity;
    out.roughness = data.roughness;
    out.metalness = data.metalness;
    out.specular = data.specularWeight;
    out.normalStrength = normalMode == 1 ? data.normalStrength : 1.0f;
    out.bumpStrength = normalMode == 2 ? data.normalStrength : data.bumpStrength;
    out.translucency = data.translucencyWeight;
    out.topCoat = data.topCoatWeight;
    out.topCoatRoughness = data.topCoatRoughness;
    out.detailWeight = data.detailWeight;
    out.detailTiles = data.detailTiles;
    out.detailTilesV = data.detailTilesV;
    out.detailOffset = data.detailOffset;
    out.detailRoughness = data.detailRoughness;
    out.displacementStrength = data.displacementStrength;
    out.displacementMidLevel = data.displacementMidLevel;
    out.displacementSubdiv = data.displacementSubdiv;
    out.aoWeight = data.aoWeight;
    out.lobe1Roughness = data.lobe1Roughness;
    out.lobe2Roughness = data.lobe2Roughness;
    out.lobeRatio = data.lobeRatio;
    // The canonical model's further channels, as the reader filled them (neutral defaults else).
    out.diffuseRoughness = data.diffuseRoughness;
    out.specularColor = data.specularColor;
    out.ior = data.ior;
    out.anisotropy = data.anisotropy;
    out.anisotropyRotation = data.anisotropyRotation;
    out.transmission = data.transmission;
    out.transmissionColor = data.transmissionColor;
    out.transmissionDepth = data.transmissionDepth;
    out.transmissionRoughness = data.transmissionRoughness;
    out.dispersion = data.dispersion;
    out.thinWalled = data.thinWalled;
    out.subsurfaceColor = data.subsurfaceColor;
    out.subsurfaceRadius = data.subsurfaceRadius;
    out.subsurfaceRadiusColor = data.subsurfaceRadiusColor;
    out.subsurfaceAnisotropy = data.subsurfaceAnisotropy;
    out.sheen = data.sheen;
    out.sheenColor = data.sheenColor;
    out.sheenRoughness = data.sheenRoughness;
    out.coatColor = data.coatColor;
    out.coatIor = data.coatIor;
    out.coatBumpStrength = data.coatBumpStrength;
    out.topCoatEnabled = data.topCoatEnabled;
    out.coatAnisotropy = data.coatAnisotropy;
    out.coatAnisotropyRotation = data.coatAnisotropyRotation;
    out.uvRotation = data.uvRotation;
    out.doubleSided = data.doubleSided;
    out.smoothByAngle = data.smoothByAngle;
    out.smoothAngle = data.smoothAngle;
    out.thinFilm = data.thinFilm;
    out.thinFilmThickness = data.thinFilmThickness;
    out.thinFilmIor = data.thinFilmIor;
    out.emissionColor = data.emissionColor;
    out.emission = data.emission;
    out.uvTiling = data.uvTiling;
    out.uvOffset = data.uvOffset;
}

} // namespace pose
