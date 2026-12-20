// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figurescope.h
 * @brief WHICH NODE of a scene is the figure, what of the scene belongs to it, and what kind of
 *        figure file a document is.
 *
 * A preset's scene is a list of nodes, modifiers and materials. One of the nodes carries a
 * geometry: that is the figure the importer loads (findFigureNode / findGeometryUri). Where the
 * scene holds SEVERAL figures - a character saved with her eyelashes, her hair and a ring - every
 * figure's dials and materials are listed side by side, and FigureScope says which of them are the
 * loaded figure's. The same reading, done on a file's raw bytes, tells the Asset Manager whether a
 * file is a character at all (figureFileKind).
 *
 * These lived in figureutils.h until the refactoring round of 2026-12-01: they are a concern of
 * their own - the scene's STRUCTURE - beside that file's JSON / URI helpers, and the file sniff
 * was the one thing that made a helpers file reach for the gzip reader.
 *
 * Pure std + nlohmann - no Qt, no Vulkan.
 */

#ifndef FIGURESCOPE_H
#define FIGURESCOPE_H

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace pose {

/// Scans a preset's scene.nodes for the FIRST node carrying a geometries[] entry and returns its
/// geometries[0].url ("…dsf#geometry"), or empty. That first geometry-bearing node is taken to be
/// the figure instance — the same criterion morphresolver uses to identify the figure node; a
/// preset with several geometry-bearing nodes (a figure plus props) imports the first listed.
std::string findGeometryUri(const nlohmann::json& root);

/// The scene node findGeometryUri reads the geometry url from — the figure instance — or nullptr.
/// A node whose geometry is a placeholder for whatever is selected when the file is loaded
/// ("name://@selection…": the figure a wearable saved "to be added" lists before itself) is no
/// figure of the file and is passed over.
const nlohmann::json* findFigureNode(const nlohmann::json& root);

/// The figure node of @p root's scene whose id is @p nodeId (nullptr when there is none); with an
/// empty @p nodeId, findFigureNode(root). How one figure of a scene of several is loaded — a
/// wearable preset that fits several pieces (FigureImporter::loadWearable).
const nlohmann::json* findFigureNode(const nlohmann::json& root, const std::string& nodeId);

/// findGeometryUri for the figure node findFigureNode(root, nodeId) names.
std::string findGeometryUri(const nlohmann::json& root, const std::string& nodeId);

/// The FITTED figures of a wearable preset's scene, by node id in scene order: every figure node
/// that names a conform_target — fitted onto the figure the wearable is put on, or onto another
/// figure of the same preset (a hairstyle fitted onto its own cap, which is fitted onto her). A
/// figure that only hangs from a bone (a "parent" of "name://@selection/head:" and no
/// conform_target: a prop, the hidden shield a simulation keeps hair off the face with) is not
/// one. A scene whose figures name no conform_target gives its first figure (a prop on a bone, as
/// such a preset loads on its own); a scene with no figure, nothing.
std::vector<std::string> fittedFigureNodes(const nlohmann::json& root);

/// Whether @p root's scene holds STRAND-BASED hair: a modifier that generates the strands from
/// guide curves when the scene is rendered ("studio/modifier/dynamic_generate_hair"). Such hair's
/// geometry is the guide curves alone, no surface to draw.
bool hasGeneratedStrands(const nlohmann::json& root);

/// WHICH FIGURE of a scene something belongs to. A preset's scene can hold several figures — a
/// character, her eyelashes, her hair, a ring, a second character — and it lists every one's
/// modifiers and materials side by side. A modifier names its figure through `parent` (the
/// figure's node, "#Figure", or its geometry instance, "#geometry"), a material through
/// `geometry`. Read without that, a character took the dials of everything saved with her: the
/// eyelashes' "EyeMoisture" material replaced her own eye's, a suit's "Lips" her lips, a second
/// character's whole skin hers, and a morph dialed on a follower was baked into HER cage by vertex
/// index (found 2026-11-10 on user-saved scene subsets, which is how most custom characters are
/// distributed).
struct FigureScope {
    /// False for a scene with ONE figure: everything in it is that figure's, whatever it names.
    bool                     scoped = false;
    std::string              nodeId;      ///< The figure's scene node id.
    std::string              assetId;     ///< Its asset url's fragment, decoded — what a formula's output names the figure by.
    std::string              assetFile;   ///< Its asset url's file part as written ("/data/…/Figure.dsf"): where the figure's own files live.
    std::vector<std::string> geometryIds; ///< Its geometry instances' ids.
    /// The node ids and asset ids of the scene's OTHER figures (never one this figure shares).
    std::vector<std::string> otherFigures;

    /// True when @p reference — a modifier's `parent` or a material's `geometry`, written "#id"
    /// percent-encoded — names this figure. An empty reference names nobody in particular and is
    /// everyone's; so is every reference of a scene with one figure.
    bool owns(const std::string& reference) const;

    /// True when @p name — the "Name:" a channel reference is prefixed with, decoded — is one of
    /// the scene's other figures: a control saved on a character can drive a morph of her clothes
    /// ("Suit:/…/Suit.dsf#Expand?value"), which is the clothes' shape and none of hers.
    bool namesAnotherFigure(const std::string& name) const;
};

/// The scope of @p figureNode within @p root's scene (the first figure when @p figureNode is
/// null); an unscoped, empty scope for a document with no figure node (a bare base file).
FigureScope figureScopeOf(const nlohmann::json& root, const nlohmann::json* figureNode = nullptr);

/// True when @p root is a document the figure importer can load: a base figure file (it carries a
/// non-empty geometry_library) or a preset whose scene names a figure's geometry (findFigureNode).
/// A pose, material or shape preset is neither. This is figureFileKind's test — "is it worth
/// offering to the importer" — not the importer's own, which asks the figure node first and only
/// then the geometry_library (see loadFigureFile), so the two can differ on a document that
/// carries an EMPTY geometry_library beside a figure node.
bool isFigureRoot(const nlohmann::json& root);

/// What a figure file holds, as far as opening it goes.
enum class FigureFileKind {
    NotAFigure, ///< isFigureRoot is false: a pose, material or shape preset, or not a scene file
    Character,  ///< a figure that stands on its own with a skeleton: a character preset, a base
                ///< figure file
    Prop,       ///< a figure that stands on its own with no skeleton to speak of (a wand, a chair)
    Wearable,   ///< a figure fitted onto another one or attached to it (its figure node names a
                ///< conform_target or a parent): clothing, hair, an accessory, a prop on a bone
};

/// isFigureRoot over a file's raw bytes (plain or gzip-compressed), for a caller that has not
/// parsed it — the Asset Manager asking which file in a folder is THE character — and what kind
/// of figure it is. A preset lists its figure's bones as scene nodes (each with a parent in the
/// file); a figure with at least kCharacterMinBones of them is a character. A file that names no
/// geometry at all skips the JSON parse (the textual prefilter), so a folder of pose or material
/// presets costs its reads; anything unreadable is NotAFigure, never an exception.
/// @p figureName (optional) receives the figure node's label, else its name ("" for a base file):
/// what a caller names the figure by in a message, and one more thing it may read the kind of
/// wearable off (the hair test, VulkanWindow::isWearableFile). @p generatedStrands (optional)
/// receives hasGeneratedStrands: hair whose strands only a render makes.
FigureFileKind figureFileKind(std::vector<std::uint8_t> bytes, std::string* figureName = nullptr,
                              bool* generatedStrands = nullptr);

} // namespace pose

#endif // FIGURESCOPE_H
