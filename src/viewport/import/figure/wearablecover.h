// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file wearablecover.h
 * @brief THE COVER: a wearable's zone that lies on her skin (a hair's scalp cap) is made to hide
 *        it — at rest, and in every pose. Qt-free (std + GLM).
 *
 * A hairstyle's cap is modelled a fifth of a millimetre over the base figure's skull, and her skin
 * showed through it as specks of skin colour, in two ways (measured with
 * `PoseStudioFigureCheck --wearable`):
 *
 *  1. AT REST, HER SKIN STOOD UP BETWEEN THE CAP'S VERTICES. The cap is a mesh of flat faces
 *     lying on a curved skin of its own, finer faces: where the skin bulges above the chord of a
 *     cap face, it is outside the cap, and it wins the depth test (on the base figure itself, with
 *     no shape of her own, 216 of her skin's vertices stood up through one hairstyle's cap, and a
 *     thousand more lay within a tenth of a millimetre of its surface). The clearance keep
 *     (followeraddons.h) reads the cap's VERTICES and cannot see it.
 *  2. POSED, HER SKIN MOVED AND THE CAP DID NOT GO WITH IT. Her skin is skinned by her own
 *     weights and carries her joint correctives (the folds her figure sculpts at a bend); the cap
 *     was skinned by its file's weights and carried no corrective, so with the head tilted back her
 *     nape came up through the cap's lower edge in a saw-tooth.
 *
 * So, at the fit (FigureImporter::loadWearable), for every zone of a wearable that COVERS her skin
 * (coverHerSkin: three quarters of its vertices within kCoverBand of it — a cap or a scalp; the
 * cards of a hairstyle read a tenth or less), and for every zone that lies all but wholly within
 * kBaseReach of it without being a cap (a hair BASE, modelled standing a few millimetres off the
 * skull and touching it here and there: the margin alone, its own skinning kept — a base's weights
 * are those of the strands rooted in it):
 *
 *  - THE MARGIN: wherever a vertex of her skin under the cover stands less than kCoverMargin under
 *    its surface, or a vertex of the cover less than that over her skin, the cover is lifted along
 *    her normal until it is clear by the margin — as a smooth field over her skin, and everything
 *    of the wearable lying within kRideFull of her skin there rides up with it (the strands lying
 *    on the cap stay on top of it; their roots stay in it).
 *  - THE TRANSFER: each vertex of the cover takes her SKIN WEIGHTS and her JOINT CORRECTIVES at the
 *    spot of her skin under it (blended over that spot's triangle), so that posed it moves as the
 *    skin it lies on moves. A cap only: a base stands too far off for her skin to carry it.
 *
 * Her skin is the fit basis's surface (FitSurface: her drawn, opaque, unmasked zones, welded by
 * subdivided-cage vertex), with her normals, weights and correctives; native centimetres.
 * readCover is the one reading of a cover against her skin, for the fit and for the scripts'
 * metrics of a posed figure (VulkanWindow's `haircover…`: her skin and the cap as drawn). Levers:
 * POSESTUDIO_WEARABLE_NO_COVER (neither margin nor transfer: the cap is still FOUND and flagged,
 * so the metrics read it as fitted), POSESTUDIO_WEARABLE_COVER_NO_TRANSFER (the margin alone),
 * POSESTUDIO_WEARABLE_COVER_TRACE=1 (what each fit found and did).
 */

#ifndef WEARABLECOVER_H
#define WEARABLECOVER_H

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace pose {

struct FigureData;
struct FigureFitBasis;

/// What a reading of a cover over her skin finds. Lengths in the caller's units.
struct CoverReading {
    std::size_t under = 0;   ///< Her skin's vertices the cover lies over (within reach, facing it).
    std::size_t through = 0; ///< Of them, those standing OUTSIDE its surface: her skin shows there.
    std::size_t within = 0;  ///< Of them, those under it by less than the margin (`through` included).
    float       deepest = 0.0f; ///< How far the furthest of `through` stands outside the cover; 0 with none.
    float       nearest = 0.0f; ///< The least gap under the cover among `under` (negative: through it).
};

/// HER SKIN READ AGAINST A COVER: for each of her skin's vertices (@p skin, with unit normals
/// @p skinNormals), the cover's surface (@p cover, triangles @p coverTriangles — a zone's render
/// vertices: its seams are welded here) nearest to it within the reach, where that surface faces
/// her skin and is no edge of the cover's: the GAP from her skin to it along her normal. A vertex
/// standing further outside the cover than kCoverBeside is BESIDE it (her ear's root where a cap is
/// cut round the ear), not under it. @p unitsPerCm says what the caller's unit is (1 for the native
/// centimetres of a fit, 0.01 × her scale for a posed model in world metres).
CoverReading readCover(const std::vector<glm::vec3>& skin, const std::vector<glm::vec3>& skinNormals,
                       const std::vector<glm::vec3>& cover, const std::vector<uint32_t>& coverTriangles,
                       float unitsPerCm);

/// What THE COVER did at one fit (logged under POSESTUDIO_WEARABLE_COVER_TRACE).
struct CoverReport {
    int          zones = 0;         ///< The wearable's zones found to cover her skin (caps and bases).
    int          bases = 0;         ///< ... of them hair bases (the margin alone: their own skinning).
    int          rounds = 0;        ///< Rounds of the margin's lift.
    std::size_t  lifted = 0;        ///< The wearable's vertices the lift moved (all its zones).
    float        mostLift = 0.0f;   ///< The most any of them moved (cm).
    std::size_t  transferred = 0;   ///< Cover vertices given her skin weights.
    int          correctives = 0;   ///< Her joint correctives carried onto the cover.
    CoverReading before;            ///< Her skin against the covers, before (cm).
    CoverReading after;             ///< ... and after.
};

/// THE COVER (the file comment): the margin and the transfer for every zone of @p wearable (its
/// skeleton hers, in her order: FigureImporter::loadWearable) that covers her skin as @p basis has
/// it. Marks those zones (FigureMesh::coversSkin) and appends the carried correctives to the
/// wearable's own. Nothing where the basis has no surface or no zone covers her.
CoverReport coverHerSkin(FigureData& wearable, const FigureFitBasis& basis);

} // namespace pose

#endif // WEARABLECOVER_H
