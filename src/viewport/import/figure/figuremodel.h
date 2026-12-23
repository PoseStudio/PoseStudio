// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figuremodel.h
 * @brief Turns an imported figure (FigureData) into the engine's model (ModelData): the unit
 *        scale, each zone's material in the renderer's terms, and THE FIGURE ON THE FLOOR.
 *
 * FigureImporter::load returns a figure as its files describe it — native centimetres, the
 * character's own height as a separate scale, materials as FigureMaterial. The engine wants
 * ModelData: world units (metres), MeshData per zone, a skeleton of bind transforms. This is
 * that last step of the import, and three rules live in it:
 *
 *  - THE UNIT SCALE: positions, bone origins and corrective deltas times 0.01 (cm → world) times
 *    FigureData::figureScale, mesh and skeleton alike.
 *  - WHICH MAP DRIVES THE NORMAL SLOT: a tangent-space normal map where the zone has one (the
 *    bump map then rides its own slot), else the bump map, each with its authored strength.
 *  - FIGURES STAND ON THE FLOOR: the lowest point of the skin is put at y = 0, mesh and skeleton
 *    together — the posing rig reads the floor off the figure's own bind (see toModelData).
 *
 * It was part of the Qt-facing import service until the refactoring round of 2026-12-01, with no
 * Qt in it but three log calls — and out of reach of tools/figurecheck, which cannot link a file
 * that needs a QApplication. Here the service logs from the report this returns, and the check
 * tool holds the scale and the grounding. Pure std + GLM — no Qt, no Vulkan device.
 */

#ifndef FIGUREMODEL_H
#define FIGUREMODEL_H

#include "figuredata.h"
#include "modeldata.h"

namespace pose {

/// What toModelData did beyond copying, for the caller's log.
struct FigureModelReport {
    /// True when the figure was moved onto the floor (it stood more than a millimetre off it).
    bool  grounded = false;
    /// Where the lowest point of its skin stood as authored, in world units (metres): positive
    /// above the floor, negative below. Set whether or not the figure was moved (0 for a figure
    /// with no vertices).
    float restedAboveFloor = 0.0f;
};

/// Copies one zone's material into the renderer's mesh: every value, and every map as the path
/// (or, before the caller resolves them, the URI) the material reader left — which detail map
/// drives the mesh's normal slot decided here (a normal map wins; a bump map then rides its own
/// slot; a bump map alone is carried on the normal image, MeshData::normalMode 2). The figure
/// import's and a MATERIAL PRESET's reading (scene/materialpresetfile.h) of a FigureMaterial.
void copyZoneMaterial(const FigureMaterial& material, MeshData& mesh);

/// Converts a FigureData into the renderer's ModelData, moving the geometry out of @p fig: one
/// mesh per material zone with its whole material (every value, every map's path), the skeleton,
/// and the pose correctives. Positions, bone origins and corrective deltas are scaled from the
/// figure's native centimetres to world units (÷100, times the character's own scale), so a
/// ~180 cm figure lands at a grid-friendly ~1.8 units; and the figure is put ON THE FLOOR, mesh
/// and skeleton together. A zone with no triangles is left out. @p report (optional) says what
/// was done about the floor. A figure's fit basis (FigureData::fitBasis) is completed with her
/// floor shift and carried on (ModelData::fitBasis).
/// A WEARABLE fitted onto a figure (FigureImporter::loadWearable) is converted with @p fitTo, the
/// figure's basis: in HER units and moved by HER floor shift, never put on the floor by its own
/// lowest point — so that the bones it shares with her come out exactly as hers (the same
/// arithmetic on the same numbers) and the hair lies where it would on her.
ModelData toModelData(FigureData&& fig, FigureModelReport* report = nullptr, const FigureFitBasis* fitTo = nullptr);

} // namespace pose

#endif // FIGUREMODEL_H
