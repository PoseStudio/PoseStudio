// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairround.h
 * @brief THE HAIR, ROUNDED (hair.h's step 0): a hair zone's cards cut finer ALONG their length
 *        where they turn, each new point on the smooth curve through the points the card was
 *        modelled with — so that a curl modelled as a few straight pieces flows. Qt-free
 *        (std + GLM).
 *
 * WHY. A hairstyle's cards are strips of a few quads; a curl is eight or ten of them round a turn,
 * each meeting the next at 30 to 60 degrees. In the mass of the hair that reads as a curl. Where a
 * strand hangs alone — at the nape, beside the face — every strand painted on the card bends at
 * the same place by the same angle: a sheet of parallel stair-steps. Hair flows; it does not turn
 * corners.
 *
 * WHAT IS DONE, and what is not. Only the card's LENGTH is cut (its rows of vertices that share a
 * texture v), by one to kRoundMost pieces a row interval, by how sharply the card turns at the
 * interval's two ends — a straight card gains nothing. A new point lies on the CENTRIPETAL
 * CATMULL-ROM curve through the four points of its own rail (the card's column of vertices) about
 * it: the curve passes THROUGH the modelled points, so the card keeps its place, its length and the
 * size of its curls (a smoothing that only approximates the points — Catmull-Clark — draws every
 * curl in toward its middle and every tip toward its root), and it has neither cusp nor loop
 * however unevenly the points are spaced. The modelled vertices themselves are never moved, the
 * card is never cut across, and its triangles keep their winding and their diagonal.
 *
 * WHICH CARDS. One that is a regular GRID in its texture: rows of vertices sharing a v, the same
 * number in every row, every triangle a half of a cell between two rows and two columns next to
 * each other — a ribbon one quad wide, or several. A card that is anything else (its texture at a
 * slant, a tip that ends in one vertex, a seam within it) is left as modelled, and counted.
 *
 * THE CALLER'S SHARE (scene/modelhair.cpp's roundHairCards, before the import bakes occlusion and
 * tangents): roundCards knows places and texture coordinates alone, and hands back a RECIPE — per
 * new vertex the four vertices its place is a weighted sum of, and the two it lies between with
 * how far along — from which the caller makes everything else a vertex carries.
 */

#ifndef HAIRROUND_H
#define HAIRROUND_H

#include "hairbuild.h" // MeshIn

#include <cstdint>
#include <vector>

namespace pose::hair {

/// The turn (degrees) a card may keep at a point without being cut finer: an interval whose ends
/// turn by more is cut into as many pieces as that turn holds this angle, kRoundMost at most.
constexpr float kRoundTurnDeg = 8.0f;
/// The most pieces one row interval is cut into.
constexpr int kRoundMost = 8;
/// A turn sharper than this (degrees) is a FOLD — a card doubled back on itself — and is kept as
/// one: the curve either side of it ends there.
constexpr float kRoundFoldDeg = 115.0f;
/// No piece is made shorter than this (m, times the figure's size).
constexpr float kRoundShortest = 0.0012f;

/// One vertex roundCards adds to a zone.
struct RoundedVertex {
    /// Its PLACE: the sum of weight[i] times the place of the zone's vertex from[i] (the weights sum
    /// to one) — four points of its rail, the two it lies between being from[1] and from[2].
    std::uint32_t from[4] = {0, 0, 0, 0};
    float         weight[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    /// How far it lies from from[1] toward from[2] (0..1): what everything else it carries (its
    /// texture coordinate, its normal, its skin) is blended by.
    float t = 0.0f;
};

/// A zone's cards rounded: what to add to it, and its triangles anew.
struct Rounded {
    std::vector<RoundedVertex> added;   ///< The new vertices, numbered on from the zone's own, in this order.
    std::vector<std::uint32_t> indices; ///< The zone's triangles, the cut cells' in the place of their own (empty: nothing was cut).
    // The report.
    int   cards = 0;             ///< Connected pieces of three vertices or more.
    int   grids = 0;             ///< ... that are regular grids (see the file comment).
    int   rounded = 0;           ///< ... of which were cut somewhere.
    float sharpestBefore = 0.0f; ///< The sharpest turn (degrees) along any grid's rail that is no fold: as modelled,
    float sharpestAfter = 0.0f;  ///< and along the rounded rails.
    bool  changed() const { return !added.empty(); }
};

/// Rounds the cards of the card zone @p mesh (its places, texture coordinates and triangles; a
/// chain zone's bones are not read). @p scale is the figure's size against the reference. Never
/// throws for a mesh it cannot read: such a mesh is left as it is.
Rounded roundCards(const MeshIn& mesh, float scale = 1.0f);

} // namespace pose::hair

#endif // HAIRROUND_H
