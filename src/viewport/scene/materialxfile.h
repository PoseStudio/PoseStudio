// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materialxfile.h
 * @brief A MaterialX document (`.mtlx`) read as MATERIALS: each material of the file as the
 *        values and texture maps of PoseStudio's own material (materialparams.h), to be put on
 *        a zone as a saved material is.
 *
 * MaterialX is the interchange format material libraries are published in: an XML document
 * that describes a surface as a shading node — one of a few standard models — whose inputs
 * are values or small graphs of nodes ending in image files. This reader does not evaluate
 * graphs; it TRACES each input of the shading node to what it is, and that is one of two
 * things PoseStudio's material can hold: a VALUE, or an IMAGE FILE (with the channel it is
 * read from, a constant it is multiplied by, and the tiling it is placed with).
 *
 * WHAT IS READ:
 *   - The shading models `standard_surface` (Autodesk's — what most libraries publish),
 *     `open_pbr_surface` (OpenPBR), `gltf_pbr` and `UsdPreviewSurface`, each input mapped to
 *     the material's own (PoseStudio's material IS the OpenPBR parameter set, so the mapping
 *     is nearly one to one), in the material's own units.
 *   - Materials named by `surfacematerial` nodes, by the older `material` / `shaderref` /
 *     `bindinput` form, or — a file with shading nodes and no material — one per shading node.
 *   - Texture nodes `image`, `tiledimage`, the glTF library's `gltf_image` / `gltf_colorimage`
 *     / `gltf_normalmap` and `UsdUVTexture`; `normalmap`, `bump` and `heighttonormal` (which
 *     slot a map goes to, and its strength); `extract`, `separate2/3/4` and `swizzle` (which
 *     channel); `multiply` by a constant (the value the map scales); `place2d`, a multiplied
 *     `texcoord` and `tiledimage`'s own inputs (the tiling, offset and rotation); `constant`,
 *     `convert` and arithmetic on constants; nodegraphs and their outputs; `fileprefix` and
 *     `colorspace` as inherited; `xi:include`; and a `displacement` shader's map and scale.
 *
 * WHAT IS NOT: a procedural node (noise, a ramp, a brick pattern) has no image to name, and
 * arithmetic between two textures is not one image — the input then keeps what else is known
 * of it, and the material's `notes` say so, in words for people. Looks, geometry assignments,
 * lights and node definitions are passed over.
 *
 * Like materialfile.h this is a codec of TEXT: the caller reads the bytes (and hands a reader
 * for includes), so a path outside the system code page is no obstacle. A file a material
 * names comes back with its fileprefix and the folder of any included document applied,
 * relative to the read document's folder or absolute: finding it is the caller's,
 * who knows where the read document is. Qt-free.
 */

#ifndef MATERIALXFILE_H
#define MATERIALXFILE_H

#include "materialparams.h"

#include <functional>
#include <string>
#include <vector>

namespace pose {

/// One texture map of a material read from a MaterialX document.
struct MaterialXTexture {
    MaterialMap slot = MaterialMap::BaseColor;
    std::string file;  ///< With fileprefix and include folder applied: relative to the read document's folder, or absolute.
    int         channel = 0; ///< The channel of the image the value is read from: 0 red … 3 alpha.
    bool        inverted = false; ///< The document inverts the image (an `invert` node: a glossiness map as the roughness): the slot's source is to say so (textureSourceWithChannel's third argument).
};

struct MaterialXMaterial {
    std::string                   name;   ///< The material's name in the document.
    std::string                   model;  ///< The shading model it was read from ("standard_surface", …).
    MaterialParams                params; ///< The values (no map sources: `textures` has the maps).
    std::vector<MaterialXTexture> textures;
    std::vector<std::string>      notes;  ///< What the document says that the material does not carry.
};

struct MaterialXDocument {
    std::string                    version;
    std::vector<MaterialXMaterial> materials;
};

/// Hands back the text of a document named by an `xi:include`. @p href is relative to the
/// document being READ (the one whose text readMaterialXText was given), or absolute: an include
/// of that document is handed over as written; a NESTED one — which its own document writes
/// relative to itself — with the folders of the documents that led to it in front
/// ("lib/shared.mtlx" for a "shared.mtlx" that "lib/b.mtlx" includes). So the caller resolves
/// every href against one folder, the read document's. False when the document cannot be had;
/// the include is then passed over.
using MaterialXInclude = std::function<bool(const std::string& href, std::string& text)>;

/// Reads the text of a MaterialX document. False with a human-readable @p error when the text
/// is not XML, is not a MaterialX document, or holds no material this reader knows how to read
/// (@p out then lists none).
bool readMaterialXText(const std::string& text, MaterialXDocument& out, std::string& error, const MaterialXInclude& include = {});

} // namespace pose

#endif // MATERIALXFILE_H
