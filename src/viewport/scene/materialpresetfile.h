// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materialpresetfile.h
 * @brief A content-library MATERIAL PRESET (a `.duf` file of asset type `preset_material` or
 *        `preset_hierarchical_material`) read as the materials of an object's NAMED SURFACES —
 *        what each surface it addresses becomes, in PoseStudio's own material (materialparams.h).
 *
 * Where a shader preset (shaderpresetfile.h) is one surface for whatever it is put on, a
 * material preset is an OBJECT's: a character's skin, eyes and nails, a dress's fabric and
 * trim, a car's paint and glass — each surface named as the object's zones are named ("Torso",
 * "Face", "Lips"…), all in one file. Content libraries ship tens of thousands of them: a
 * character's look, a garment's colour variants, "strands off", "normal maps on".
 *
 * THE FILE: the format's JSON document (gzip-compressed or plain). A surface is said as SETTINGS
 * OF A SHADER: a definition of each surface in the document's `material_library` (or a file it
 * references) that `scene.materials` assigns to its zones, and the preset's own values as single-
 * key TRACKS in `scene.animations`, one a setting: `name://@selection#materials/<zone>:?<setting>`
 * for the object the preset is applied to; in a HIERARCHICAL preset `<node>#materials/<zone>:?…`
 * for each figure of a figure's hierarchy (her body, her eyelashes, a worn item), `scene.nodes`
 * listing the nodes and which geometry each scene material belongs to.
 *
 * WHAT A SURFACE BECOMES. Applying a material preset sets the settings its tracks NAME and
 * leaves every other — a preset of one setting ("the strands off": an opacity) changes that
 * setting alone, a full one every setting of the surface. The settings are not PoseStudio's:
 * one of its values may come from several of them (a roughness from a lobe's roughness, its
 * weight and the dual-lobe switch). So each surface is read THREE TIMES by the figure importer's
 * own reader (materialparser.h, through importedmaterial.h: exactly as an import reads a zone):
 * as the preset says it, and twice with every value its tracks set moved a little — up, then
 * down, each by a different amount, an image swapped for one that is not there, a switch
 * turned over. A PoseStudio value or texture slot the moves change is one the preset SETS
 * (`named`, `mapNamed`); the rest are left to the zone. The definition the tracks are written
 * into is the surface's own (its scene material and the shader definition it extends), so a
 * setting read together with one the preset does not name is read as the preset's shader has
 * it. The scene material's own settings count as named, as tracks do.
 *
 * WHAT IS NOT: a setting no part of PoseStudio's material reads (a shader's overlay layer, a
 * render priority) changes nothing, and is passed over. A surface's UV LAYOUT (`uv_set`) is not
 * switched: the maps are put on the zone as its UVs are. Maps come back as the URIs the file
 * wrote — the caller holds the content roots and finds them; colours come out LINEAR.
 * Like the other material codecs this is BYTES in, values out. Qt-free.
 */

#ifndef MATERIALPRESETFILE_H
#define MATERIALPRESETFILE_H

#include "materialparams.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace pose {

class UriResolver;

/// One SURFACE of an object as a material preset says it.
struct MaterialPresetSurface {
    /// The figure node it is addressed on, decoded — a hierarchical preset's
    /// `<node>#materials/…` (a figure's eyelash follower, a worn item's node) — or "" for "the object the
    /// preset is applied to" (`name://@selection#materials/…`: every plain material preset).
    std::string node;
    /// The surface's (zone's) name, decoded.
    std::string zone;
    /// Every value of the surface as the preset reads (maps are in `maps`). Only the `named` ones
    /// are the preset's to set.
    MaterialParams params;
    /// The values the preset SETS: keys of the material codec (materialjson.h: "baseColor",
    /// "roughness", …), for materialWithNamedValues.
    std::vector<std::string> named;
    /// Per texture slot (MaterialMap) the map's URI as the file wrote it (percent-encoded,
    /// content-root-relative), "" for no map …
    std::array<std::string, kMaterialMapCount> maps{};
    /// … and whether the preset sets the slot: a named slot with no URI is EMPTIED.
    std::array<bool, kMaterialMapCount> mapNamed{};
    /// The Specular value where the slot's specular mask turns out not to be readable (a value
    /// read WITH a mask is the material's undiscounted weight: see the decode layer's rule).
    float specularWithoutMask = 1.0f;
    /// Whether the preset carries the surface's shader DEFINITION (a scene material) — else its
    /// tracks alone, read over the reader's defaults.
    bool definition = false;
    /// How many of the preset's settings for this surface the reading counted.
    int settings = 0;
};

/// A node of a hierarchical preset: its id as the tracks address it, and the name of the figure
/// it was saved from (its `name://@selection/<name>:` url), both decoded.
struct MaterialPresetNode {
    std::string id;
    std::string name;
};

/// A material preset read whole.
struct MaterialPreset {
    /// True for `preset_hierarchical_material`: its surfaces are addressed per figure node.
    bool hierarchical = false;
    std::vector<MaterialPresetNode>    nodes;
    std::vector<MaterialPresetSurface> surfaces; ///< in the order the file first names them
    /// What the reading could not carry, in words for people.
    std::vector<std::string> notes;
};

/// Whether @p bytes — a file's contents or the head of them, compressed or not — are a material
/// preset of either kind: the cheap test a `.duf` is routed by (its first lines alone are read).
bool isMaterialPreset(const std::vector<std::uint8_t>& bytes);

/// isMaterialPreset of the file at @p path (UTF-8), of which only the head is read.
bool isMaterialPresetFile(const std::string& path);

/// Reads a material preset's bytes into @p out. @p resolver (optional) loads the shader
/// definitions a surface takes from ANOTHER file (`/data/…#id`), relative to @p referringDir;
/// without one such a surface is read from its own settings and its tracks. False with a human-
/// readable @p error for bytes that are no material preset or name no surface.
bool readMaterialPreset(const std::vector<std::uint8_t>& bytes, MaterialPreset& out, std::string& error, UriResolver* resolver = nullptr,
                        const std::string& referringDir = std::string());

} // namespace pose

#endif // MATERIALPRESETFILE_H
