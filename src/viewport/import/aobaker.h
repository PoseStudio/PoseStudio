// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file aobaker.h
 * @brief Bakes per-vertex ambient occlusion for an imported model at import time.
 *
 * For every render vertex, hemisphere rays (cosine-weighted, distance-attenuated) are cast against
 * a BVH of the model's own opaque triangles; the visible fraction lands in Vertex::ao (1 = fully
 * open, 0 = fully occluded). The PBR shader multiplies the ENVIRONMENT terms by it — cavities (eye
 * sockets, nostrils, under the chin, between fingers) stop receiving full sky light, which is what
 * separates "waxy" from grounded; the key light is left alone (it has real shadow mapping).
 *
 * Baked on the FINAL render mesh (post-morph, post-subdivision, all zones together — occlusion is
 * cross-zone: the eyelid occludes the eyeball). See-through meshes (eye shells, glass — a low
 * opacity or a transmission above a half) receive AO but never occlude: a clear cornea must not
 * darken the iris behind it. A CUTOUT CARD — hair, its scalp cap, lashes, brows: a zone whose
 * opacity mask is a shape and not a gradient (opacitymask.h) — occludes where its mask is SOLID:
 * a ray that meets a card is stopped only if the mask is half or more at the point it meets it
 * (the hit's UV, through the zone's UV transform, read in the decoded base color's alpha, where
 * the decode layer baked the mask), so a head of hair darkens its inner layers and the cap
 * under it as its strands do and its gaps do not (2026-12-18: until then cards cast nothing, and
 * a viewport's hair was lit as if every strand stood alone in the room). A card's OWN occlusion is
 * read off its more open side — both hemispheres are sampled and the more open one kept — since a
 * card is drawn two-sided and shows its open side: an outer strand whose normal happens to point
 * into the head is not taken for an inner one. A triangle may say which way is OUT of the body it
 * belongs to (the figure a wearable is fitted onto: her skin): a ray that LEAVES such a triangle
 * from inside started in her and was never in the open, and counts as fully blocked (2026-12-18:
 * a scalp cap lies within the rays' 3 mm start offset of her skull, its inner side's rays started
 * inside her head and read the room beyond her skull — a quarter open — and the cap, a card,
 * took that side for its more open one). A card's rays start HALF A MILLIMETRE off it, not 3 mm:
 * a hair's innermost strands lie within a millimetre or two of its cap, and the cap's rays began
 * above them. Bind
 * pose only: the bake is static, so a deep pose change won't update it (SSAO later supersedes
 * this dynamically). Pure std + GLM (parallelFor across vertices) — no Qt, no Vulkan.
 *
 * THE SHADE OF A WEARABLE ON HER (AoCaster, aoOpenness): what a model blocks can be kept as a
 * caster and asked how open other points are to it — the figure a hair is fitted onto, whose skin
 * under the hair it darkens (Model::refreshAttachmentOcclusion). Those rays start 0.2 mm off her
 * skin, and each point's are turned about its normal by a share of a turn of its own, so that
 * neighbours sample different directions and the caller's smoothing takes the error out.
 *
 * ITS COST, AND HOW A CHANGE TO IT IS PROVEN (2026-12-21): a head of hair is hundreds of
 * thousands of card triangles lying on each other, and a ray through it meets dozens whose
 * mask must be read. Three things keep that quick, each exact — the same answer to the bit:
 * a card's mask is kept as ONE BIT A TEXEL (solid or not at the half level: what the walk
 * asks), built once an image; the walk visits the NEARER child of a node first (by the sign
 * of the ray along the node's split axis), so a blocking hit is found before the far side is
 * opened; and the tree is PACKED — 32-byte nodes with the left child next in line, and the
 * three numbers a ray test reads (a corner and two edges) apart from what only a hit reads
 * (the mask, the UVs, which way is out). POSESTUDIO_AO_TRACE=1 prints a HASH of every bake's
 * result beside its time; POSESTUDIO_AO_WALK_AS_BUILT=1 walks left child first over byte
 * masks, as first built. A change to this file is neutral when the hashes do not move.
 */

#ifndef AOBAKER_H
#define AOBAKER_H

#include <glm/glm.hpp>

#include <atomic>
#include <cstddef>
#include <memory>
#include <vector>

namespace pose {

struct ModelData;

/// THE BAKE'S SIZE LIMIT, in triangles that block light (the model's own and the extra ones): a
/// model past it is not baked at all — every vertex stays fully open — since the bake's time
/// grows with it and a scan of tens of millions of triangles must not stall its import.
/// A WEARABLE (a hair fitted onto a figure) gets five times the room: a dense hairstyle is a
/// million triangles of cards and more, and left unbaked it has no shade of its own — every
/// layer of it, the scalp cap under it and her skin beneath as bright as its outermost lock,
/// which reads as thin hair with the scalp showing through (found 2026-12-23 on a hairstyle of
/// 1.2 million triangles; its bake takes some ten seconds).
constexpr std::size_t kAoMostTriangles = 600000;
constexpr std::size_t kAoMostWearableTriangles = 3000000;
/// (A bake past the ordinary limit casts HALF the rays a vertex, 16 for 32: it is a head of hair
/// of a million triangles, whose shade is strand noise anyway, and its time is the rays'.)

/// Fills every mesh vertex's `ao` in place. Skipped (all vertices stay 1.0) when the model has no
/// light-blocking geometry or exceeds @p mostTriangles (above).
/// A triangle with an index past its mesh's vertices, or with a corner at a position that is not
/// a number, casts no occlusion (the readers hand over neither — meshrepair.h takes such
/// vertices out — but the bake does not rely on it).
/// @p extraOccluders are more triangles that block light — three corners each, in the model's
/// own space — and receive nothing: the figure a wearable is fitted onto (her head under a
/// hair's scalp cap and inner locks; FigureImportService::attachInto). Corners that are not
/// numbers are passed over, as the model's own. @p extraOutward, when it has one entry per extra
/// triangle, is each one's OUTWARD normal (zero: no side is out): a ray that leaves such a
/// triangle from inside counts as fully blocked (the file comment). Sets @p data.occlusionBaked.
/// @p cancel, when given and set while the bake runs, ends it early: the occlusion is then
/// part old, part new, and occlusionBaked stays false (a bake on a worker thread for a model
/// that has gone, or an application that is closing).
void bakeVertexAO(ModelData& data, const std::vector<glm::vec3>& extraOccluders = {},
                  const std::vector<glm::vec3>& extraOutward = {}, std::size_t mostTriangles = kAoMostTriangles,
                  const std::atomic<bool>* cancel = nullptr);

/// What a model BLOCKS for the bake — its opaque triangles, and its cards through their masks — in
/// a tree, the images its masks are read from kept with it. Made once and asked many times.
class AoCaster;

/// The caster of @p data's meshes (null when nothing of it blocks light, or past @p mostTriangles).
/// The masks are read from the decoded base colors, so the textures are decoded first.
std::shared_ptr<const AoCaster> makeAoCaster(const ModelData& data, std::size_t mostTriangles = kAoMostTriangles);

/// How open each point is to the light @p caster blocks — and nothing else: one hemisphere about
/// its normal, read as bakeVertexAO reads a vertex (1 open … 0 occluded). @p normals runs with
/// @p positions; across the cores.
std::vector<float> aoOpenness(const AoCaster& caster, const std::vector<glm::vec3>& positions,
                              const std::vector<glm::vec3>& normals);

} // namespace pose

#endif // AOBAKER_H
