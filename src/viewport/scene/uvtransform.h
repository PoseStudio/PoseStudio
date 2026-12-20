// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file uvtransform.h
 * @brief A material's UV TRANSFORM on the CPU — scale, rotate about the UV origin, translate —
 *        exactly as the vertex shader applies it (shaders/mesh.vert):
 *
 *            uv' = R(rotation) · (uv × tiling) + offset,   R · t = (c·t.x + s·t.y, −s·t.x + c·t.y)
 *
 * ONE definition for the code that has to read a zone's maps where the GPU does not: the
 * displacement of a render's capture (scene/meshdisplace.cpp samples the height map at every
 * vertex) and the built-in material ball (scene/materialball.cpp shades it per pixel). The
 * render engine's bridge applies the same transform with its own mapping node, and
 * renderapi::Material::uvRotation carries the same angle: change the rule in mesh.vert and it
 * changes here and there.
 *
 * WHO DECIDES WHETHER IT APPLIES. A zone whose Tiling section is switched off reads its maps as
 * painted (Mesh::packGpu's rule): the caller then builds the identity — UvTransform() — and never
 * hands the material's values over.
 *
 * Header-only, std + GLM: no Vulkan, no Qt.
 */

#ifndef UVTRANSFORM_H
#define UVTRANSFORM_H

#include <glm/glm.hpp>

#include <cmath>

namespace pose {

struct UvTransform {
    glm::vec2 tiling{1.0f};
    glm::vec2 offset{0.0f};
    float     c = 1.0f; ///< cos and …
    float     s = 0.0f; ///< … sin of the rotation
    bool      rotated = false;

    /// The identity: the maps as painted.
    UvTransform() = default;
    /// @param rotationRadians The rotation in RADIANS (MaterialParams::uvRotation is degrees);
    ///        exactly 0 skips the rotation's arithmetic, as mesh.vert does.
    UvTransform(const glm::vec2& uvTiling, float rotationRadians, const glm::vec2& uvOffset) : tiling(uvTiling), offset(uvOffset) {
        if (rotationRadians != 0.0f) {
            c = std::cos(rotationRadians);
            s = std::sin(rotationRadians);
            rotated = true;
        }
    }

    /// The linear part (what a DIFFERENCE of two UVs goes through).
    glm::vec2 linear(const glm::vec2& uv) const {
        const glm::vec2 t = uv * tiling;
        return rotated ? glm::vec2(c * t.x + s * t.y, -s * t.x + c * t.y) : t;
    }
    /// A UV as the maps are read at.
    glm::vec2 apply(const glm::vec2& uv) const { return linear(uv) + offset; }
};

} // namespace pose

#endif // UVTRANSFORM_H
