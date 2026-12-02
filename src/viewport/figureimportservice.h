// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figureimportservice.h
 * @brief The Qt-facing orchestration that imports a native figure into the scene.
 *
 * The figure analogue of ModelImportService. It resolves the content roots for the file
 * (auto-detected, unioned with the user-configured roots, with a "Locate Content Folder" recovery
 * prompt whose answer is remembered once the import has succeeded with it), runs the Qt-free FigureImporter (import/figure/) to assemble a FigureData — materials,
 * skeleton, rotation limits, correctives, subdivision, follower addons — converts it to the
 * renderer's ModelData (applying the cm->world unit scale × the figure's driven scale), and
 * hands that to the post-parse pipeline every import shares (ModelImportService::uploadModelData:
 * texture decode, import smoothing, AO + tangents, GPU upload) — driving a modal progress dialog.
 * As with the model path, all Qt lives here so the importer core stays Qt-free.
 */

#ifndef FIGUREIMPORTSERVICE_H
#define FIGUREIMPORTSERVICE_H

#include <QString>

namespace pose {

class VulkanRenderer;

/**
 * @class FigureImportService
 * @brief Stateless helper: load a native figure file into a renderer's scene. See file header.
 */
class FigureImportService {
public:
    /// Loads @p path (a figure preset `.duf` or base `.dsf`) into @p renderer's scene. The content
    /// roots are the folder above the file that contains `data/` (auto-detected) and then the
    /// folders the user has located before (FigureContentRoots). Logs and returns false on
    /// failure. @p showProgress marks an INTERACTIVE import: it drives a modal staged dialog and
    /// lets a failure be answered — "Locate Content Folder…" where the figure's data was not
    /// found, a message otherwise; false for the startup / command-line drain, which shows nothing.
    static bool importInto(VulkanRenderer& renderer, const QString& path, bool showProgress);
};

} // namespace pose

#endif // FIGUREIMPORTSERVICE_H
