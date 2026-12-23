// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file importedmaterial.h
 * @brief A zone's material AS AN IMPORT HANDS IT OVER (MeshData) in the Materials tab's terms
 *        (MaterialParams): every value, and which file or image each texture slot holds.
 *
 * Two callers read a MeshData this way and must read it ALIKE: the Mesh, when a model is built
 * (its imported material, the tab's restore target), and a MATERIAL PRESET put on a zone
 * (scene/materialpresetfile.h), whose surfaces are read by the figure importer's own material
 * reader into the same MeshData fields. Said once here, the two cannot drift: a value a reader
 * gains reaches both.
 *
 * Two things are the caller's: the NORMAL MODE (which detail map drives the normal slot: the
 * Mesh asks whether the image decoded, a preset whether the file names one) and, for the slots,
 * whether a slot holds anything (the Mesh: the decoded image; a preset: the path).
 * Pure std + GLM — no Qt, no Vulkan.
 */

#ifndef IMPORTEDMATERIAL_H
#define IMPORTEDMATERIAL_H

#include "materialparams.h"
#include "modeldata.h"

#include <array>
#include <memory>
#include <string>

namespace pose {

/// One texture slot as an import hands it over: the plain decoded image (null where none was
/// decoded — a preset's surfaces have none), the file it came from, and the channel its value
/// is read from.
struct ImportedSlot {
    std::shared_ptr<const DecodedImage> image;
    std::string                         path;
    int                                 channel = 0;
};

/// Every slot of @p data by MaterialMap, with @p normalMode — 0 none, 1 a normal map (a bump
/// map may ride its own slot beside it), 2 a bump map alone, carried on the normal image —
/// deciding which of the two detail maps is the Normal slot's and which the Bump slot's.
/// The base color's image is the decode layer's plain one, or the bound image where no cutout
/// was baked into it (an older ModelData, a mesh with no mask).
std::array<ImportedSlot, kMaterialMapCount> importedSlots(const MeshData& data, int normalMode);

/// Every VALUE of @p data written into @p out (its maps are left as they are): the material a
/// mesh is imported with. @p normalMode as importedSlots: the normal map's strength is the
/// Normal Strength under mode 1, the bump map's the Bump Strength under mode 2.
void importedMaterialValues(const MeshData& data, int normalMode, MaterialParams& out);

} // namespace pose

#endif // IMPORTEDMATERIAL_H
