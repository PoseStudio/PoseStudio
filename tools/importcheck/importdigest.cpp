// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file importdigest.cpp
 * @brief The import check's --digest mode. See importdigest.h.
 */

#include "importdigest.h"

#include "fbxfigureimporter.h"
#include "gltffigureimporter.h"
#include "modeldata.h"
#include "objimporter.h"
#include "riggedimport.h"
#include "splatimporter.h"
#include "usdfigureimporter.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>

using namespace pose;

namespace importcheck {

namespace {

namespace fs = std::filesystem;

std::string lowerExtension(const std::string& path) {
    std::string ext = fs::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    return ext;
}

std::uint64_t hashBytes(const void* data, std::size_t size, std::uint64_t hash = 0xcbf29ce484222325ull) {
    const auto* at = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < size; ++i) {
        hash = (hash ^ at[i]) * 0x100000001b3ull;
    }
    return hash;
}

void printSource(const char* name, const TextureSource& s) {
    if (!s.path.empty()) {
        std::printf("    %-26s file %s\n", name, s.path.c_str());
    } else if (s.encoded && !s.encoded->empty()) {
        std::printf("    %-26s embedded %zu bytes, hash %016llx\n", name, s.encoded->size(),
                    static_cast<unsigned long long>(hashBytes(s.encoded->data(), s.encoded->size())));
    }
}

void printMesh(std::size_t index, const MeshData& m) {
    glm::vec3 lo(1e30f), hi(-1e30f);
    for (const Vertex& v : m.vertices) {
        lo = glm::min(lo, v.pos);
        hi = glm::max(hi, v.pos);
    }
    std::printf("  mesh %zu '%s': %zu vertices, %zu indices, vertex hash %016llx, index hash %016llx\n", index, m.name.c_str(), m.vertices.size(),
                m.indices.size(), static_cast<unsigned long long>(hashBytes(m.vertices.data(), m.vertices.size() * sizeof(Vertex))),
                static_cast<unsigned long long>(hashBytes(m.indices.data(), m.indices.size() * sizeof(std::uint32_t))));
    std::printf("    bounds (%.9g %.9g %.9g) .. (%.9g %.9g %.9g); base vertices %zu\n", lo.x, lo.y, lo.z, hi.x, hi.y, hi.z, m.baseVertex.size());
    const auto f = [](const char* name, float v) { std::printf("    %-26s %.9g\n", name, static_cast<double>(v)); };
    const auto i = [](const char* name, int v) { std::printf("    %-26s %d\n", name, v); };
    const auto v2 = [](const char* name, const glm::vec2& v) { std::printf("    %-26s %.9g %.9g\n", name, v.x, v.y); };
    const auto v3 = [](const char* name, const glm::vec3& v) { std::printf("    %-26s %.9g %.9g %.9g\n", name, v.x, v.y, v.z); };
    const auto v4 = [](const char* name, const glm::vec4& v) { std::printf("    %-26s %.9g %.9g %.9g %.9g\n", name, v.x, v.y, v.z, v.w); };
    // The values, in modeldata.h's order.
    i("normalsGenerated", m.normalsGenerated);
    i("smoothByAngle", m.smoothByAngle);
    f("smoothAngle", m.smoothAngle);
    v3("baseColor", m.baseColor);
    f("bumpStrength", m.bumpStrength);
    f("coatBumpStrength", m.coatBumpStrength);
    i("normalMode", m.normalMode);
    f("normalStrength", m.normalStrength);
    i("hasOpacityMask", m.hasOpacityMask);
    i("linearSkinning", m.linearSkinning);
    i("roughnessChannel", m.roughnessChannel);
    i("opacityFromDiffuseAlpha", m.opacityFromDiffuseAlpha);
    i("metalnessChannel", m.metalnessChannel);
    i("convertSpecGloss", m.convertSpecGloss);
    v4("diffuseFactor", m.diffuseFactor);
    v3("specularColorFactor", m.specularColorFactor);
    i("glossinessChannel", m.glossinessChannel);
    f("glossinessFactor", m.glossinessFactor);
    f("detailWeight", m.detailWeight);
    f("detailTiles", m.detailTiles);
    f("detailTilesV", m.detailTilesV);
    v2("detailOffset", m.detailOffset);
    f("detailRoughness", m.detailRoughness);
    f("displacementStrength", m.displacementStrength);
    f("displacementMidLevel", m.displacementMidLevel);
    f("displacementSubdiv", m.displacementSubdiv);
    f("aoWeight", m.aoWeight);
    f("coatAnisotropy", m.coatAnisotropy);
    f("coatAnisotropyRotation", m.coatAnisotropyRotation);
    f("uvRotation", m.uvRotation);
    i("doubleSided", m.doubleSided);
    i("topCoatEnabled", m.topCoatEnabled);
    f("roughness", m.roughness);
    f("specularWeight", m.specularWeight);
    f("specularWeightWithMap", m.specularWeightWithMap);
    f("metalness", m.metalness);
    f("lobe1Roughness", m.lobe1Roughness);
    f("lobe2Roughness", m.lobe2Roughness);
    f("lobeRatio", m.lobeRatio);
    f("topCoatWeight", m.topCoatWeight);
    f("topCoatRoughness", m.topCoatRoughness);
    f("translucencyWeight", m.translucencyWeight);
    f("opacity", m.opacity);
    f("diffuseRoughness", m.diffuseRoughness);
    v3("specularColor", m.specularColor);
    f("ior", m.ior);
    f("anisotropy", m.anisotropy);
    f("anisotropyRotation", m.anisotropyRotation);
    f("transmission", m.transmission);
    v3("transmissionColor", m.transmissionColor);
    f("transmissionDepth", m.transmissionDepth);
    f("transmissionRoughness", m.transmissionRoughness);
    f("dispersion", m.dispersion);
    i("thinWalled", m.thinWalled);
    v3("subsurfaceColor", m.subsurfaceColor);
    f("subsurfaceRadius", m.subsurfaceRadius);
    v3("subsurfaceRadiusColor", m.subsurfaceRadiusColor);
    f("subsurfaceAnisotropy", m.subsurfaceAnisotropy);
    f("sheen", m.sheen);
    v3("sheenColor", m.sheenColor);
    f("sheenRoughness", m.sheenRoughness);
    v3("coatColor", m.coatColor);
    f("coatIor", m.coatIor);
    f("thinFilm", m.thinFilm);
    f("thinFilmThickness", m.thinFilmThickness);
    f("thinFilmIor", m.thinFilmIor);
    v3("emissionColor", m.emissionColor);
    f("emission", m.emission);
    v2("uvTiling", m.uvTiling);
    v2("uvOffset", m.uvOffset);
    // The texture slots that hold something.
    printSource("diffuse", m.diffuse);
    printSource("bumpMap", m.bumpMap);
    printSource("emissionMap", m.emissionMap);
    printSource("diffuseRoughnessMap", m.diffuseRoughnessMap);
    printSource("coatWeightMap", m.coatWeightMap);
    printSource("coatColorMap", m.coatColorMap);
    printSource("coatRoughnessMap", m.coatRoughnessMap);
    printSource("coatReflectivityMap", m.coatReflectivityMap);
    printSource("coatBumpMap", m.coatBumpMap);
    printSource("translucencyWeightMap", m.translucencyWeightMap);
    printSource("specularColorSlotMap", m.specularColorSlotMap);
    printSource("anisotropyMap", m.anisotropyMap);
    printSource("anisotropyRotationMap", m.anisotropyRotationMap);
    printSource("lobe2RoughnessMap", m.lobe2RoughnessMap);
    printSource("lobeRatioMap", m.lobeRatioMap);
    printSource("normal", m.normal);
    printSource("opacityMask", m.opacityMask);
    printSource("roughnessMap", m.roughnessMap);
    printSource("specMask", m.specMask);
    printSource("metalnessMap", m.metalnessMap);
    printSource("specularColorMap", m.specularColorMap);
    printSource("glossinessMap", m.glossinessMap);
    printSource("translucencyMap", m.translucencyMap);
    printSource("detailNormalMap", m.detailNormalMap);
    printSource("detailWeightMap", m.detailWeightMap);
    printSource("detailRoughnessMap", m.detailRoughnessMap);
    printSource("displacementMap", m.displacementMap);
    printSource("aoMap", m.aoMap);
    printSource("transmissionColorMap", m.transmissionColorMap);
    printSource("transmissionWeightMap", m.transmissionWeightMap);
    printSource("coatAnisotropyMap", m.coatAnisotropyMap);
    printSource("coatAnisotropyRotationMap", m.coatAnisotropyRotationMap);
    printSource("sheenWeightMap", m.sheenWeightMap);
    printSource("sheenColorMap", m.sheenColorMap);
    printSource("sheenRoughnessMap", m.sheenRoughnessMap);
    printSource("thinFilmWeightMap", m.thinFilmWeightMap);
    printSource("thinFilmThicknessMap", m.thinFilmThicknessMap);
}

void printModel(const ModelData& model) {
    std::printf("  %zu meshes, %zu bones, %zu correctives\n", model.meshes.size(), model.bones.size(), model.correctives.size());
    for (std::size_t m = 0; m < model.meshes.size(); ++m) {
        printMesh(m, model.meshes[m]);
    }
    for (std::size_t b = 0; b < model.bones.size(); ++b) {
        const ModelBone& bone = model.bones[b];
        const glm::vec3  at(bone.bindGlobal[3]);
        std::printf("  bone %zu '%s' parent %d at %.9g %.9g %.9g order %s", b, bone.name.c_str(), bone.parent, at.x, at.y, at.z, bone.rotationOrder.c_str());
        if (bone.hasTip) {
            std::printf(" tip %.9g %.9g %.9g", bone.tip.x, bone.tip.y, bone.tip.z);
        }
        if (!bone.roleHint.empty()) {
            std::printf(" role %s", bone.roleHint.c_str());
        }
        std::printf("\n");
    }
    for (const std::string& note : model.notes) {
        std::printf("  model note: %s\n", note.c_str());
    }
}

void printInfo(const RiggedImportInfo& info) {
    std::printf("  axes '%s'; skinning %s; height %.9g m; yaw %.9g deg; grounded %.9g mm\n", info.sourceAxes.c_str(), info.skinningMethod.c_str(),
                static_cast<double>(info.heightMetres), static_cast<double>(info.yawDegrees), static_cast<double>(info.groundedMm));
    std::printf("  %d bones (%d leaves pruned), %d skinned + %d rigid meshes, %d materials; textures %d embedded, %d files, %d missing\n", info.bones,
                info.prunedLeaves, info.skinnedMeshes, info.rigidMeshes, info.materials, info.embeddedTextures, info.externalTextures, info.missingTextures);
    if (!info.avatar.empty()) {
        std::printf("  avatar %s\n", info.avatar.c_str());
    }
    for (const auto& [bone, role] : info.roleHints) {
        std::printf("  role hint: bone %d is %s\n", bone, role.c_str());
    }
    for (const std::string& note : info.notes) {
        std::printf("  note: %s\n", note.c_str());
    }
}

void printSplats(const SplatData& data) {
    glm::vec3 lo(1e30f), hi(-1e30f);
    for (const glm::vec3& p : data.positions) {
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    std::printf("  %zu splats (%s), harmonics degree %d, y-down %d, %zu left out as not finite\n", data.count(), data.format.c_str(), data.shDegree,
                data.yDown ? 1 : 0, data.droppedNonFinite);
    std::printf("  bounds (%.9g %.9g %.9g) .. (%.9g %.9g %.9g)\n", lo.x, lo.y, lo.z, hi.x, hi.y, hi.z);
    std::printf("  hashes: positions %016llx scales %016llx rotations %016llx opacities %016llx harmonics %016llx\n",
                static_cast<unsigned long long>(hashBytes(data.positions.data(), data.positions.size() * sizeof(glm::vec3))),
                static_cast<unsigned long long>(hashBytes(data.scales.data(), data.scales.size() * sizeof(glm::vec3))),
                static_cast<unsigned long long>(hashBytes(data.rotations.data(), data.rotations.size() * sizeof(glm::vec4))),
                static_cast<unsigned long long>(hashBytes(data.opacities.data(), data.opacities.size() * sizeof(float))),
                static_cast<unsigned long long>(hashBytes(data.sh.data(), data.sh.size() * sizeof(float))));
}

} // namespace

bool digest(const std::string& path) {
    const std::string ext = lowerExtension(path);
    std::printf("%s\n", path.c_str());
    try {
        if (ext == ".obj") {
            printModel(ObjImporter().load(path));
        } else if (ext == ".ply" || ext == ".splat" || ext == ".spz") {
            SplatData data = loadSplatFile(path);
            printSplats(data);
            if (data.yDown) {
                turnOverYDown(data);
                std::printf("  turned over:\n");
                printSplats(data);
            }
        } else {
            RiggedImportInfo info;
            ModelData        model;
            if (ext == ".glb" || ext == ".gltf" || ext == ".vrm") {
                model = GltfFigureImporter().load(path, &info);
            } else if (ext == ".usd" || ext == ".usda" || ext == ".usdc" || ext == ".usdz") {
                model = UsdFigureImporter().load(path, &info);
            } else {
                model = FbxFigureImporter().load(path, &info);
            }
            printInfo(info);
            printModel(model);
        }
    } catch (const std::exception& e) {
        std::printf("  REFUSED: %s\n", e.what());
        return false;
    }
    return true;
}

} // namespace importcheck
