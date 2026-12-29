// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file modelhair.h
 * @brief THE HAIR, the Model's side: which of an imported model's zones are HAIR — CARD hair, or
 *        hair the file hangs from chains of bones of its own (a VRM avatar's spring bones: CHAIN
 *        zones) — the hair built from them and handed to the armature, and each hair vertex bound
 *        to the hair's own joints as the meshes upload.
 *
 * WHERE IT FITS: the import rounds the cards first, before the model exists (roundHairCards:
 * ModelImportService::uploadModelData); then the Model's constructor (model.cpp) calls the rest in its order — the hair zones
 * first (hairZonesOf: they are no skin of the body's, so the body mesh sample, the breasts' dent
 * and the soft body's fields leave them out), the hair built once the rig knows the head
 * (buildHairOf), the soft-body fields kept off the hair (keepSoftFieldsOffHair), and each hair
 * zone bound as it uploads (boundToHair). The hair itself — the guides, the binding, the motion —
 * is scene/hair/ (hair/hair.h is its map); the Armature's side, its joints after the bones and
 * the soft-body tick that moves them, is armaturehair.cpp.
 *
 * POSESTUDIO_NO_HAIR=1 builds no hair: every hair zone keeps the skin its file gave it (the A/B).
 *
 * No device: std + GLM and the importer's own types (Qt-free, like all of scene/).
 */

#ifndef MODELHAIR_H
#define MODELHAIR_H

#include "hairbuild.h" // hair::Binding

#include <glm/glm.hpp>

#include <cstddef>
#include <vector>

namespace pose {

class Armature;
class IkRig;
struct MeshData;
struct ModelData;
struct SoftBodyField;

/// Per zone of @p data, what of it is hair: 2 where it is a CHAIN ZONE — where the file hangs strands
/// from chains of bones of its own (ModelSpringChain::fromHead), the zones those bones carry most of
/// (named for hair, or carried by them for half their vertices); else 1 where it is CARD HAIR —
/// named for hair, or a zone of a hair WEARABLE fitted onto the figure (MeshData::wearable,
/// whatever its zone is called: "Back1", "Bangs"), and made of strips (hair::nameIsHair,
/// hair::isCardZone); else 3 where it is a fitted hair wearable's zone that is NO cards — a cap, a
/// lock modelled solid — hair that keeps the skin it was imported with (never built into guides,
/// and, as every hair zone, no skin of the body's; a cap that lies on her skin was given HER
/// skinning at the fit: THE COVER, import/figure/wearablecover.h). A model with chain zones has no card zones: its
/// file's chains are its hair. All 0 for a model with no bones, or under POSESTUDIO_NO_HAIR.
std::vector<char> hairZonesOf(const ModelData& data);

/// What roundHairCards did (the import's log line).
struct HairRoundReport {
    int         zones = 0;            ///< Card zones read.
    int         cards = 0;            ///< Their cards,
    int         grids = 0;            ///< ... those that are regular grids (hair/hairround.h),
    int         rounded = 0;          ///< ... and those cut somewhere.
    std::size_t added = 0;            ///< Vertices added in all.
    float       sharpestBefore = 0.0f; ///< The sharpest turn along a card (degrees), as modelled and rounded.
    float       sharpestAfter = 0.0f;
};

/// THE CARDS ROUNDED (hair/hairround.h: hair.h's step 0): every CARD zone of @p data (hairZonesOf's
/// 1) has its cards cut finer along their length where they turn, so that a curl modelled as a few
/// straight pieces flows. A new vertex's place is the curve's (hair::RoundedVertex); its texture
/// coordinate, normal, occlusion and skin are blended between the two vertices it lies between (its
/// skin's four heaviest influences kept), and it shares the pose correctives of the nearer of the two.
/// Called by the import BEFORE it smooths, bakes occlusion and makes tangents (ModelImportService::
/// uploadModelData), so that all three are made for the rounded cards; a zone whose file geometry
/// is already kept apart (MeshData::fileVertices) is left as it is. POSESTUDIO_HAIR_AS_MODELLED=1
/// rounds nothing (the A/B).
HairRoundReport roundHairCards(ModelData& data);

/// THE ROPES OF A FITTED HAIRSTYLE (hair/hairropes.h): the chains of @p data's own bones — those
/// from @p hostBones on; the bones before are the figure's it is fitted onto — that carry a BRAID
/// are added to its spring chains (ModelSpringChain::rope), so that the hair hangs the braid from
/// its chain as one body. @p sizeScale is the figure's size against the reference. Called at the
/// fit, before the cards are rounded and the model made; returns how many ropes it found.
/// POSESTUDIO_HAIR_NO_BONE_ROPES=1 finds none (the A/B: a braid read as loose hair).
int findHairRopes(ModelData& data, std::size_t hostBones, float sizeScale);

/// THE HEAD'S SKIN: @p data's opaque zones' vertices (no hair zone's, @p hairZone) the head of
/// @p rig — or its face rig — weighs most on: where the hair grows from, and the skull it lies on.
std::vector<glm::vec3> headSkinOf(const ModelData& data, const std::vector<char>& hairZone, const IkRig& rig);

/// THE HAIR, built (hair::buildGuides) from @p data's card and chain zones (@p hairZone 1 and 2), hung from the rig's
/// head (Armature::hairRig: a hair attached to a figure hangs from hers) and handed to @p armature
/// (Armature::setHair; the part that rides the head is handed on as the head's flesh for the floor:
/// Armature::setHairFloorFlesh). @p headSkin, given, is the head's skin it grows from (headSkinOf: a
/// figure's own, or — for a hair attached to her — hers); else it is read off @p data. Logs one
/// "[hair]" line. Returns, per zone of @p data, where each of its vertices goes — empty for a zone
/// that is no hair, and for every zone where the rig knows no head or the head has no skin.
std::vector<std::vector<hair::Binding>> buildHairOf(const ModelData& data, const std::vector<char>& hairZone, Armature& armature,
                                                    const std::vector<glm::vec3>* headSkin = nullptr);

/// Every soft-body field's entries on the hair zones taken out: a hair vertex hangs from the
/// hair's own joints, and no field (the buttocks', the thighs', a breast's, a fold's) moves it.
/// @p softFields' per-mesh lists are indexed by the model's non-empty meshes, in order.
void keepSoftFieldsOffHair(const ModelData& data, const std::vector<char>& hairZone, std::vector<SoftBodyField>& softFields);

/// @p md with its vertices bound to the hair (@p bindings, per vertex: up to hair::kBindSlots
/// influences, in their slots' order): a hair joint is the joint after the @p boneCount bones; THE
/// HEAD (hair::kBindToHead) is bone @p head; a vertex with no binding keeps the skin its file gave it. The file's own geometry, where the import smoothed the
/// zone (fileVertices, corner for corner with the vertices), is bound alike.
MeshData boundToHair(const MeshData& md, const std::vector<hair::Binding>& bindings, std::size_t boneCount, int head);

} // namespace pose

#endif // MODELHAIR_H
