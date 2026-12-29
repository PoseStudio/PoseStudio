// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figuremodel.cpp
 * @brief Implementation of toModelData — FigureData into the engine's ModelData. See figuremodel.h.
 */

#include "figuremodel.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace pose {

// (The contract is in figuremodel.h.)
void copyZoneMaterial(const FigureMaterial& material, MeshData& mesh) {
    mesh.baseColor = material.baseColor;
    mesh.diffuse.path = material.diffuseMapPath;
    mesh.opacityMask.path = material.opacityMapPath;
    mesh.roughness = material.roughness;
    mesh.specularWeight = material.specularWeight;
    mesh.specularWeightWithMap = material.specularWeightWithMap;
    mesh.metalness = material.metallic;
    mesh.lobe1Roughness = material.lobe1Roughness;
    mesh.lobe2Roughness = material.lobe2Roughness;
    mesh.lobeRatio = material.lobeRatio;
    mesh.topCoatWeight = material.topCoatWeight;
    mesh.topCoatEnabled = material.topCoatEnabled;
    mesh.topCoatRoughness = material.topCoatRoughness;
    mesh.translucencyWeight = material.translucencyWeight;
    mesh.roughnessMap.path = material.roughnessMapPath;
    mesh.specMask.path = material.specMaskMapPath;
    mesh.translucencyMap.path = material.translucencyMapPath;
    mesh.translucencyWeightMap.path = material.translucencyWeightMapPath;
    mesh.detailNormalMap.path = material.detailNormalMapPath;
    mesh.detailWeight = material.detailWeight;
    mesh.detailTiles = material.detailTiles;
    mesh.detailTilesV = material.detailTilesV;
    mesh.detailOffset = material.detailOffset;
    mesh.detailRoughness = material.detailRoughness;
    mesh.detailWeightMap.path = material.detailWeightMapPath;
    mesh.detailRoughnessMap.path = material.detailRoughnessMapPath;
    mesh.opacity = material.opacity;
    // The canonical material's further channels (figuredata.h).
    mesh.emissionColor = material.emissionColor;
    mesh.emission = material.emission;
    mesh.emissionMap.path = material.emissionMapPath;
    mesh.ior = material.ior;
    mesh.transmission = material.transmission;
    mesh.transmissionColor = material.transmissionColor;
    mesh.transmissionDepth = material.transmissionDepth;
    mesh.transmissionRoughness = material.transmissionRoughness;
    mesh.thinWalled = material.thinWalled;
    mesh.subsurfaceColor = material.subsurfaceColor;
    mesh.subsurfaceRadiusColor = material.subsurfaceRadiusColor;
    mesh.subsurfaceRadius = material.subsurfaceRadius;
    mesh.subsurfaceAnisotropy = material.subsurfaceAnisotropy;
    mesh.anisotropy = material.anisotropy;
    mesh.anisotropyRotation = material.anisotropyRotation;
    mesh.diffuseRoughness = material.diffuseRoughness;
    mesh.diffuseRoughnessMap.path = material.diffuseRoughnessMapPath;
    mesh.coatColor = material.coatColor;
    mesh.coatIor = material.coatIor;
    mesh.coatWeightMap.path = material.coatWeightMapPath;
    mesh.coatColorMap.path = material.coatColorMapPath;
    mesh.coatRoughnessMap.path = material.coatRoughnessMapPath;
    mesh.coatReflectivityMap.path = material.coatReflectivityMapPath;
    mesh.coatBumpMap.path = material.coatBumpMapPath;
    mesh.coatBumpStrength = material.coatBumpStrength;
    mesh.specularColorSlotMap.path = material.specularColorMapPath;
    mesh.displacementMap.path = material.displacementMapPath;
    mesh.transmissionColorMap.path = material.transmissionColorMapPath;
    mesh.transmissionWeightMap.path = material.transmissionWeightMapPath;
    mesh.coatAnisotropy = material.coatAnisotropy;
    mesh.coatAnisotropyRotation = material.coatAnisotropyRotation;
    mesh.coatAnisotropyMap.path = material.coatAnisotropyMapPath;
    mesh.coatAnisotropyRotationMap.path = material.coatAnisotropyRotationMapPath;
    mesh.sheen = material.sheen;
    mesh.sheenColor = material.sheenColor;
    mesh.sheenRoughness = material.sheenRoughness;
    mesh.sheenWeightMap.path = material.sheenWeightMapPath;
    mesh.sheenColorMap.path = material.sheenColorMapPath;
    mesh.sheenRoughnessMap.path = material.sheenRoughnessMapPath;
    mesh.thinFilm = material.thinFilm;
    mesh.thinFilmThickness = material.thinFilmThickness;
    mesh.thinFilmIor = material.thinFilmIor;
    mesh.thinFilmThicknessMap.path = material.thinFilmThicknessMapPath;
    mesh.displacementStrength = material.displacementStrength;
    mesh.displacementMidLevel = material.displacementMidLevel;
    mesh.displacementSubdiv = material.displacementSubdiv;
    mesh.anisotropyMap.path = material.anisotropyMapPath;
    mesh.anisotropyRotationMap.path = material.anisotropyRotationMapPath;
    mesh.lobe2RoughnessMap.path = material.lobe2RoughnessMapPath;
    mesh.lobeRatioMap.path = material.lobeRatioMapPath;
    mesh.uvTiling = material.uvTiling;
    mesh.uvOffset = material.uvOffset;
    // Detail map: prefer a true tangent-space normal map (mode 1); else the grayscale bump/height
    // map (mode 2, applied via a texture-space central difference in the shader). The base figure
    // ships bump maps, so this is what gives its skin surface grain. Either way the AUTHORED
    // strength rides along — heavily-detailed skins dial e.g. Normal Map 2.5 / Bump 4, and
    // rendering them at 1x left the surface too coherent (broad sheen read as wet plastic).
    if (!material.normalMapPath.empty()) {
        mesh.normal.path = material.normalMapPath;
        mesh.normalMode = 1;
        mesh.normalStrength = material.normalStrength;
        // A bump map BESIDE the normal map rides its own slot (mesh.frag applies both): until
        // 2026-11-09 a skin with both lost its bump's grain.
        mesh.bumpMap.path = material.bumpMapPath;
        mesh.bumpStrength = material.bumpStrength;
    } else if (!material.bumpMapPath.empty()) {
        mesh.normal.path = material.bumpMapPath;
        mesh.normalMode = 2;
        mesh.normalStrength = material.bumpStrength;
    }
}

// (The contract is in figuremodel.h; the floor rule's reasons are at the end of the function.)
ModelData toModelData(FigureData&& fig, FigureModelReport* report, const FigureFitBasis* fitTo) {
    // cm -> world, times the character's overall scale (height). Applied to vertices AND bone
    // origins so the skeleton stays consistent with the mesh. (A wearable fitted onto a figure: in
    // HER units.)
    const float kCmToWorld = 0.01f * (fitTo != nullptr ? fitTo->figureScale : fig.figureScale);
    ModelData model;
    model.meshes.reserve(fig.meshes.size());
    for (FigureMesh& zone : fig.meshes) {
        if (zone.indices.empty()) {
            continue;
        }
        MeshData mesh;
        mesh.name = zone.materialZone; // the Materials tab's zone name
        mesh.wearable = std::move(zone.wearable); // (a fitted wearable's zone: its file)
        mesh.figureNode = std::move(zone.figureNode);         // (whose zone: a material preset's address)
        mesh.figureNodeName = std::move(zone.figureNodeName);
        mesh.coversSkin = zone.coversSkin; // (a wearable's cap: THE COVER, wearablecover.h)
        mesh.vertices = std::move(zone.vertices);
        mesh.indices = std::move(zone.indices);
        mesh.baseVertex = std::move(zone.baseVertex); // source base index per vertex (for correctives)
        for (Vertex& v : mesh.vertices) {
            v.pos *= kCmToWorld;
        }
        copyZoneMaterial(zone.material, mesh);
        model.meshes.push_back(std::move(mesh));
    }

    // Skeleton: apply the same cm->world scale to bone origins as to the vertices, so skin matrices
    // operate in the figure's rendered space. The bind transform is deliberately translation-only
    // (bind pose reproduces the rest geometry regardless of orientation); the orientation and
    // rotation order travel separately, and the posing runtime applies pose rotations in the
    // joint's oriented frame (see Armature::setBoneRotation).
    model.bones.reserve(fig.bones.size());
    for (const FigureBone& bone : fig.bones) {
        ModelBone modelBone;
        modelBone.name = bone.name;
        modelBone.parent = bone.parent;
        // Rest transform is translation-only (the joint orientation cancels at rest); the orientation
        // + rotation order travel separately so pose rotations act in the joint's true frame.
        modelBone.bindGlobal = glm::translate(glm::mat4(1.0f), bone.origin * kCmToWorld);
        modelBone.orientation = bone.orientation;
        modelBone.rotationOrder = bone.rotationOrder;
        // Rotation limits are angles (degrees), unit-independent — pass through unscaled.
        modelBone.rotationMin = bone.rotationMin;
        modelBone.rotationMax = bone.rotationMax;
        modelBone.rotationLimited = bone.rotationLimited;
        model.bones.push_back(modelBone);
    }

    // Pose correctives: their deltas are in the same native-centimetre base-vertex space as the
    // geometry, so scale them by the same cm->world factor. The formulas (driven by joint angles in
    // degrees) are unit-independent and pass through unchanged.
    model.correctives = std::move(fig.correctives);
    for (PoseCorrective& c : model.correctives) {
        for (auto& [index, delta] : c.deltas) {
            delta *= kCmToWorld;
        }
    }

    // THE FIGURE STANDS ON THE FLOOR AT REST. A base figure's soles are at y = 0, and everything
    // that reasons about the floor from the bind pose — the posing rig's foot contacts (a joint's
    // standing height IS its bind height), the ball of the foot (found by its bind height against
    // the ankle's), what counts as a foot at all — takes that for granted. A custom CHARACTER
    // need not oblige: a morph that shortens the legs commonly does it by lifting the FEET, not
    // by lowering the hips, and the character then rests a few centimetres in the air (3.9 on the
    // one that showed it). She hovered over the grid; her toes, 5.8cm up against an ankle at
    // 10.3, no longer read as the ball of a foot, so her ankles were pinned rigidly — no heel
    // lift, no pivot — and she could not kneel, crouch deep, stride or walk by her hips (23 of
    // the IK harness's 114 phases failed on her skeleton); and the knees, whose floor is the
    // world's, had 4cm further to go than the feet they were kneeling beside. So the figure is
    // put on the floor here, mesh and skeleton together: the lowest point of its skin at y = 0.
    // (Only when it is more than a millimetre off: a figure that already stands there is left
    // bit for bit as it was.)
    // A WEARABLE fitted onto a figure is moved by HER floor shift, never by its own lowest point:
    // her hair must not move where she stands, and the bones it shares with her come out as hers.
    if (fitTo != nullptr) {
        if (fitTo->floorShift != 0.0f) {
            for (MeshData& mesh : model.meshes) {
                for (Vertex& v : mesh.vertices) {
                    v.pos.y -= fitTo->floorShift;
                }
            }
            for (ModelBone& bone : model.bones) {
                bone.bindGlobal[3][1] -= fitTo->floorShift;
            }
        }
        if (report != nullptr) {
            report->grounded = false;
            report->restedAboveFloor = 0.0f;
        }
        return model;
    }
    float lowest = std::numeric_limits<float>::max();
    for (const MeshData& mesh : model.meshes) {
        for (const Vertex& v : mesh.vertices) {
            lowest = std::min(lowest, v.pos.y);
        }
    }
    const bool hasSkin = lowest < std::numeric_limits<float>::max();
    const bool grounded = hasSkin && std::abs(lowest) > 0.001f;
    if (grounded) {
        for (MeshData& mesh : model.meshes) {
            for (Vertex& v : mesh.vertices) {
                v.pos.y -= lowest;
            }
        }
        for (ModelBone& bone : model.bones) {
            bone.bindGlobal[3][1] -= lowest;
        }
    }
    if (report != nullptr) {
        report->grounded = grounded;
        report->restedAboveFloor = hasSkin ? lowest : 0.0f;
    }
    // What a wearable fitted onto her later needs of her: her floor shift with the rest
    // (FigureFitBasis), carried on to the model.
    if (fig.fitBasis) {
        fig.fitBasis->floorShift = grounded ? lowest : 0.0f;
        model.fitBasis = std::move(fig.fitBasis);
    }
    return model;
}

} // namespace pose
