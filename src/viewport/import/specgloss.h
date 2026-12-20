// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file specgloss.h
 * @brief The specular / glossiness → metallic / roughness conversion every importer applies to a
 *        file authored in the older convention (2026-11-09). Qt-free (GLM + std).
 *
 * PoseStudio has ONE material model — metallic / roughness with a specular weight (mesh.frag:
 * F0 = mix(0.04 × specular, albedo, metalness)) — and the Materials tab is sliders over it. A
 * source that gives a surface a DIFFUSE color, a SPECULAR color (its reflectance at normal
 * incidence, F0) and a GLOSSINESS instead — glTF's KHR_materials_pbrSpecularGlossiness, a USD
 * preview surface with useSpecularWorkflow on, a 3ds Max "PBR spec/gloss" material — is converted
 * at import by the standard solve the Khronos glTF tools use: roughness = 1 − glossiness; the
 * metalness is the solution of the quadratic that makes a metallic-roughness material's diffuse
 * and specular come out as the source's, with 4 % as the dielectric baseline; the base color is
 * the diffuse un-attenuated for a dielectric, the specular color for a metal, blended by the
 * metalness squared. It is exact for a physically plausible material (a dielectric's specular is
 * a grey near 4 %; a metal's diffuse is black and its specular its color). What it cannot
 * represent — a tinted specular on a non-metal, a dielectric far brighter than 4 % — is
 * non-physical, and such a material comes out as the nearest metallic-roughness one.
 *
 * convertSpecGloss is the whole solve for one color triple: the readers call it once for an
 * untextured material, and the decode layer calls it per texel when the source carries maps (a
 * diffuse map, a specular color map, a glossiness map), baking a base-color map and a metalness
 * map — decodeModelTextures (viewport/texturedecode.h), which has the decoded pixels.
 *
 * A PHONG material's specular color is NOT a reflectance (Blender exports Ks 0.5 for every
 * default material, Maya 0.5 grey) and is not solved: the readers take only its grey level as
 * the specular weight (phongSpecularWeight) — a black Ks is a matte surface, the default grey the
 * standard dielectric — and leave the metalness at 0.
 */

#ifndef SPECGLOSS_H
#define SPECGLOSS_H

#include <glm/glm.hpp>

namespace pose {

/// A specular / glossiness material's metallic / roughness equivalent.
struct MetallicRoughness {
    glm::vec3 baseColor{1.0f}; ///< Linear.
    float     metalness = 0.0f;
    float     roughness = 0.5f;
};

/// The Khronos solve on LINEAR colors: @p diffuse and @p specular (F0) in 0..1, @p glossiness
/// 0 (rough) .. 1 (mirror).
MetallicRoughness convertSpecGloss(const glm::vec3& diffuse, const glm::vec3& specular, float glossiness);

/// A PHONG specular color × factor read as a specular WEIGHT (1 = the standard 4 % dielectric,
/// the cap): its grey level over 0.5, the grey every modelling package exports for a default
/// material. Black = matte (0).
float phongSpecularWeight(const glm::vec3& specularColor, float factor = 1.0f);

} // namespace pose

#endif // SPECGLOSS_H
