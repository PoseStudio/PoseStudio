// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materialfill.h
 * @brief The small steps several readers take alike when they fill a MeshData's material: the
 *        values an interchange material starts from, emission as the canonical material holds
 *        it, and the scalar half of the specular / glossiness conversion. Qt-free (std + GLM),
 *        header-only.
 *
 * Each reader (import/obj/, fbx/, gltf/, usd/) reads its own format's material; what they then
 * WRITE is the one canonical material (scene/materialparams.h has the model, modeldata.h the
 * fields), and where two readers wrote the same thing in the same words it is said here once, so
 * that a rule changed for one format is changed for all. Beside the IR, like meshrepair.h and
 * texturefinder.h: none of it is about one format.
 */

#ifndef MATERIALFILL_H
#define MATERIALFILL_H

#include "modeldata.h"
#include "specgloss.h"

#include <glm/glm.hpp>

#include <algorithm>

namespace pose {

/// What a material of an interchange file (FBX, glTF, USD) starts from before the file's own
/// values are read: a little glossier than the IR's default and a specular weight under the
/// standard dielectric's — what such a file's untextured, unauthored surface looked right as.
/// (A native figure's and an OBJ's start from the MeshData defaults.)
inline void startInterchangeMaterial(MeshData& mesh) {
    mesh.roughness = 0.65f;
    mesh.specularWeight = 0.6f;
    mesh.specularWeightWithMap = 0.6f;
}

/// EMISSION as the canonical material holds it: a color at full brightness (its largest channel
/// is 1) and a luminance factor that carries the rest. Sets both from an authored @p color and
/// the @p factor it is scaled by, and returns true; a black color (or one that is not a number)
/// sets nothing and returns false — the caller then decides what a map without a color means.
inline bool setEmission(MeshData& mesh, const glm::vec3& color, float factor) {
    const float peak = std::max(color.x, std::max(color.y, color.z));
    if (!(peak > 0.0f)) {
        return false;
    }
    mesh.emissionColor = color / peak;
    mesh.emission = peak * factor;
    return true;
}

/// THE ONE MATERIAL MODEL (specgloss.h), for a specular / glossiness material whose reader has
/// already resolved its maps (`mesh.diffuse`, `mesh.specularColorMap`): marks the mesh for the
/// decode layer's per-texel bake and, where there is NO map to bake from, puts the scalar solve
/// into the base color and the metalness.
///   @p diffuse        the diffuse color of a surface WITHOUT a diffuse map (with one, the solve
///                     takes a neutral 0.8 and the map's texels do the rest); it becomes the
///                     bake's diffuse factor — left at white, the material's color was lost;
///   @p specular       the reflectance at normal incidence the scalar solve takes;
///   @p specularFactor what multiplies the specular MAP's texels in the bake (the same color, or
///                     white where the map alone carries it);
///   @p glossiness     0 rough .. 1 mirror.
/// (By value: a caller hands the mesh's own base color in as @p diffuse.)
inline void applySpecGloss(MeshData& mesh, glm::vec3 diffuse, glm::vec3 specular, glm::vec3 specularFactor, float glossiness) {
    const MetallicRoughness mr = convertSpecGloss(mesh.diffuse.empty() ? diffuse : glm::vec3(0.8f), specular, glossiness);
    mesh.convertSpecGloss = true;
    if (mesh.diffuse.empty()) {
        mesh.diffuseFactor = glm::vec4(diffuse, 1.0f);
    }
    mesh.specularColorFactor = specularFactor;
    mesh.glossinessFactor = glossiness;
    if (mesh.diffuse.empty() && mesh.specularColorMap.empty()) {
        mesh.baseColor = mr.baseColor; // the scalar solve: no maps to bake
        mesh.metalness = mr.metalness;
    }
    mesh.specularWeight = 1.0f; // (the solve's dielectric is the standard one)
    mesh.specularWeightWithMap = 1.0f;
}

} // namespace pose

#endif // MATERIALFILL_H
