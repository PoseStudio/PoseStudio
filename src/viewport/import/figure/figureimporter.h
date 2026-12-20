// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figureimporter.h
 * @brief Imports a native figure (a character preset .duf, or a base figure .dsf) into a FigureData.
 *
 * This is the top-level orchestrator of the import/figure/ subsystem. Given a file and the content-
 * library roots, it: loads the preset, locates and loads the referenced base figure geometry, bakes
 * the dialed character morphs (with joint-center adjustment), parses the skeleton + per-vertex skin
 * weights, discovers the pose correctives, resolves and parses the UV sets (the geometry's default
 * and each material zone's own), subdivides the cage,
 * assembles the per-zone meshes, attaches each zone's material, and merges any post-load follower
 * addons. Unlike the static MeshImporter (which returns ModelData and needs no external context), a
 * figure spans many files and needs the content roots to resolve its cross-file URIs — so it is its
 * own class, invoked directly by the Qt import service rather than through ImporterRegistry.
 * Pure std + GLM + nlohmann — no Qt, no Vulkan.
 */

#ifndef FIGUREIMPORTER_H
#define FIGUREIMPORTER_H

#include "figuredata.h"

#include <stdexcept>
#include <string>
#include <vector>

namespace pose {

/**
 * @class FigureImportError
 * @brief An import failure the CALLER can do something about, told apart by its kind.
 *
 * Most failures of an import are what they say — a file that cannot be opened, is not JSON, has
 * no geometry in its library — and are thrown as plain std::runtime_error. Two are different,
 * because the application answers each in its own way, and it used to tell them apart by
 * searching the message for words ("no geometry reference", "resolve"): a message that embeds
 * the file's PATH matched by accident (every failure of a file under a folder called "Resolved
 * Content" was "content not found"), and a reworded message would have switched the recovery
 * prompt off in silence. The kind is the contract now; the text is for the person reading it.
 */
class FigureImportError : public std::runtime_error {
public:
    enum class Kind {
        /// The file is a scene document that names no figure: a pose, material, shape or light
        /// preset — they share the `.duf` extension and lie beside the characters.
        NotAFigure,
        /// The file IS a figure, and the base geometry it names is under none of the content
        /// roots: its "data" library lies elsewhere (a presets-only folder). Recoverable — the
        /// application asks where the content folder is and tries again.
        ContentNotFound,
    };

    FigureImportError(Kind kind, const std::string& what) : std::runtime_error(what), m_kind(kind) {}

    Kind kind() const { return m_kind; }

private:
    Kind m_kind;
};

/**
 * @class FigureImporter
 * @brief Assembles a FigureData from a native figure file and the content roots.
 */
class FigureImporter {
public:
    /// Imports @p path (a `.duf` preset or a base `.dsf`). @p contentRoots are the library roots the
    /// figure's `/data/...` and `/Runtime/...` URIs resolve against (each directly containing the
    /// `data/` folder). Throws FigureImportError where the file names no figure (NotAFigure) or
    /// its base geometry is under none of the roots (ContentNotFound), and std::runtime_error on
    /// every other failure (the file cannot be read or parsed, its geometry is malformed).
    /// Texture paths that don't resolve are left empty (the zone renders with its base color), so
    /// a missing map degrades gracefully rather than failing the import. The figure comes with
    /// what a wearable fitted onto her later needs of her (FigureData::fitBasis).
    FigureData load(const std::string& path, const std::vector<std::string>& contentRoots) const;

    /// Loads the WEARABLE @p path (hair, today: VulkanWindow::fitHairFile) fitted onto the figure
    /// @p basis was kept from (FigureData::fitBasis): every fitted figure of its scene, each loaded
    /// as a post-load follower is, its shape made to follow her morphs (followParentShape) and its
    /// bones matched to hers by name (mergeAddonFigure) — a FigureData whose skeleton is HERS, in her
    /// order, with the wearable's own bones after hers, ready to be brought into the scene as a model
    /// of its own attached to her (toModelData's `fitTo`). Its zones are marked with the file
    /// (FigureMesh::wearable). A piece that cannot be loaded is left out with a line in `skipped`.
    /// A file that names no FITTED figure is loaded by its first figure (a hair accessory that hangs
    /// from a bone of hers rather than being fitted: fittedFigureNodes); one that names no figure
    /// at all throws FigureImportError (NotAFigure), and std::runtime_error is thrown when no piece
    /// of it could be fitted. (Which files are hair is the caller's: VulkanWindow::fitHairFile.)
    FigureData loadWearable(const std::string& path, const std::vector<std::string>& contentRoots,
                            const FigureFitBasis& basis) const;

    /// The content root the file at @p path lies in: the first folder above it that contains
    /// "data" — the anchor its "/data/…" and "/Runtime/…" references resolve against — or empty
    /// when there is none within 16 levels (a presets-only folder: the roots must then come from
    /// elsewhere). What the application detects for an imported file, and what the check tool
    /// uses so that it imports the same thing.
    static std::string contentRootOf(const std::string& path);
};

} // namespace pose

#endif // FIGUREIMPORTER_H
