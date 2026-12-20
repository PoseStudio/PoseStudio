// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file foldcontact_detail.h
 * @brief PRIVATE to the fold contact solver's translation units (foldcontact.h is its interface):
 *        the lattice the height fields live on, the fields themselves, a segment's slices, and
 *        the state the steps of one solve share.
 *
 * THE FILES (foldcontact.h has the geometry, in words):
 *   foldcontactlattice.cpp  THE LATTICE TOOLKIT: rasterizing a segment's skin into height fields
 *                           (buildFields), reading a field between its cells, the distance sweeps
 *                           from a contact's edge, closing its holes, the blur. None of it knows
 *                           what a press is.
 *   foldcontact.cpp         makeFrame, measure, and solve — an ORCHESTRATOR over one SolveState:
 *                           findContact, pressField, swellTrust, lipFields, buildSlices,
 *                           warpPoints, finishLips, in that order.
 *   foldcontactshading.cpp  how the moved skin is lit: shadeNormals, shadeOcclusion.
 *
 * Everything is in pose::foldcontact::detail; each file opens the namespace for itself. std + GLM.
 *
 * THE SOLVER'S OUTPUT IS COMPARED BYTE FOR BYTE between builds (PoseStudioFoldContactCheck --hash,
 * and the checksum the bake's trace prints): when a step is moved or split, its arithmetic stays
 * in its order.
 */

#ifndef FOLDCONTACT_DETAIL_H
#define FOLDCONTACT_DETAIL_H

#include "foldcontact.h"
#include "smoothstep.h" // smooth01

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pose::foldcontact::detail {

// ---------------------------------------------------------------------------------------------
// The lattice and the fields on it (foldcontactlattice.cpp).
// ---------------------------------------------------------------------------------------------

constexpr float kNone = 1.0e30f; ///< A height-field cell nothing covers (its sign says which field).

// (The solver's ramps are smooth01 of util/smoothstep.h — WITH its step where the two edges
// coincide or cross, which the solver relies on: Params::spreadAway 0 is "whole right up to
// the line".)

/// The (u, v) lattice the height fields live on: cell (i, j) is centred at uOf(i), vOf(j).
struct Grid {
    float u0 = 0.0f;
    float v0 = 0.0f;
    float cell = 0.004f;
    int   nu = 0;
    int   nv = 0;

    std::size_t size() const { return static_cast<std::size_t>(nu) * static_cast<std::size_t>(nv); }
    std::size_t at(int i, int j) const { return static_cast<std::size_t>(j) * static_cast<std::size_t>(nu) + static_cast<std::size_t>(i); }
    float       uOf(int i) const { return u0 + (static_cast<float>(i) + 0.5f) * cell; }
    float       vOf(int j) const { return v0 + (static_cast<float>(j) + 0.5f) * cell; }
    /// The cell a coordinate falls in, as a real number of cells from cell 0's centre.
    float       iOf(float u) const { return (u - u0) / cell - 0.5f; }
    float       jOf(float v) const { return (v - v0) / cell - 0.5f; }
};

/// A field that keeps the least value written to a cell (the upper segment's lowest skin) or the
/// greatest (the lower segment's highest).
struct Field {
    std::vector<float> value;
    bool               keepLeast = true;

    void reset(const Grid& g, bool least) {
        keepLeast = least;
        value.assign(g.size(), least ? kNone : -kNone);
    }
    bool has(std::size_t k) const { return keepLeast ? value[k] < 0.5f * kNone : value[k] > -0.5f * kNone; }
    void put(std::size_t k, float z) { value[k] = keepLeast ? std::min(value[k], z) : std::max(value[k], z); }
};

/// Rasterizes the triangle (a, b, c) — (u, v, z) each — into @p field: every cell whose centre it
/// covers takes its height there, and each corner's own cell takes the corner's (a triangle smaller
/// than a cell covers no centre).
void rasterize(const Grid& g, Field& field, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c);

/// A plain scalar field's value at (u, v), bilinear between cell centres, clamped at the edges.
float sample(const Grid& g, const std::vector<float>& f, float u, float v);

/// The contact surface's height at (u, v) from the cells that have one, or false where fewer than
/// half the surrounding weight does (the point is not under a contact).
bool sampleSurface(const Grid& g, const std::vector<float>& zStar, const std::vector<unsigned char>& inContact, float u, float v,
                   float& out);

/// Per cell of the contact (@p in), how far it lies INSIDE the contact's edge, in cells (0 for a
/// cell outside it; a cell beside the edge reads 1): a two-pass chamfer sweep. What lies beyond the
/// lattice is outside. Returns the greatest of them — the contact's inradius.
float insideDistance(const Grid& g, const std::vector<unsigned char>& in, std::vector<float>& d);

/// Closes the small HOLES of the contact @p in (a hole up to twice @p reach cells wide joins the
/// contact), each filled cell taking @p fields' values from the contact cells about it.
void closeHoles(const Grid& g, std::vector<unsigned char>& in, const std::vector<std::vector<float>*>& fields, int reach);

/// Per cell, how far it lies OUTSIDE the contact @p in, in cells (0 for a cell of it), and the
/// contact cell nearest to it (@p nearest; a contact cell is its own): a two-pass chamfer sweep.
void outsideDistance(const Grid& g, const std::vector<unsigned char>& in, std::vector<float>& d, std::vector<std::size_t>& nearest);

/// A 3 x 3 binomial blur of @p f, @p passes times.
void blur(const Grid& g, std::vector<float>& f, int passes);

/// Everything the height fields say about a fold in a pose.
struct Fields {
    Grid                       grid;
    std::vector<glm::vec3>     local;      ///< Per point: (u, v, z).
    Field                      upperFace;  ///< The upper segment's skin facing the lower one: its least z.
    Field                      lowerFace;  ///< The lower segment's skin facing the upper one: its greatest z.
    Field                      upperSure, lowerSure; ///< The least WEIGHT of each segment's facing skin over a cell (see WHAT THE SWELL TRUSTS).
    Field                      upperLow, upperHigh; ///< The upper segment's whole extent in z.
    Field                      lowerLow, lowerHigh; ///< The lower segment's.
    bool                       any = false;
};

/// The points in the fold's frame, the lattice over them, and the eight fields. False — nothing
/// built — for an invalid frame, an input with a pointer missing or a size that does not agree,
/// or a region no triangle of which is one segment's alone.
bool buildFields(const Input& in, const Params& params, Fields& f);

/// The overlap measure, one cell at a time: where the lower segment's facing skin stands @p depth
/// over the upper one's (positive: inside each other) the cell counts into @p report's depth,
/// volume and area. measure() and solve() add their cells through this, in the lattice's order.
inline void addOverlap(Report& report, float depth, float cellArea) {
    if (depth > 0.0f) {
        report.overlapDepth = std::max(report.overlapDepth, depth);
        report.overlapVolume += depth * cellArea;
        report.overlapArea += cellArea;
    }
}

// ---------------------------------------------------------------------------------------------
// One solve's state (foldcontact.cpp fills it step by step; foldcontactshading.cpp reads it).
// ---------------------------------------------------------------------------------------------

/// One segment's cross-section along the fold, slice by slice of u: where its pressed side and its
/// far side stand (z), its extent across (v), and how far its sides spread.
struct Slices {
    std::vector<float>         pressedZ; ///< The side that meets the other segment (the upper's least z, the lower's greatest).
    std::vector<float>         farZ;     ///< The far side.
    std::vector<float>         vLow;
    std::vector<float>         vHigh;
    std::vector<float>         spread;   ///< How far each side comes out (m).
    std::vector<unsigned char> valid;

    void reset(int n) {
        pressedZ.assign(static_cast<std::size_t>(n), 0.0f);
        farZ.assign(static_cast<std::size_t>(n), 0.0f);
        vLow.assign(static_cast<std::size_t>(n), 0.0f);
        vHigh.assign(static_cast<std::size_t>(n), 0.0f);
        spread.assign(static_cast<std::size_t>(n), 0.0f);
        valid.assign(static_cast<std::size_t>(n), 0);
    }
};

/// A slice profile @p a read at the real slice index @p fi (linear between slices, clamped).
inline float sliceAt(const std::vector<float>& a, float fi) {
    const int   n = static_cast<int>(a.size());
    const float c = std::clamp(fi, 0.0f, static_cast<float>(n - 1));
    const int   i0 = std::min(n - 1, static_cast<int>(c));
    const int   i1 = std::min(n - 1, i0 + 1);
    const float t = c - static_cast<float>(i0);
    return a[static_cast<std::size_t>(i0)] * (1.0f - t) + a[static_cast<std::size_t>(i1)] * t;
}

/// Everything the steps of one solve share. The comments say which step fills a member; a later
/// step only reads it unless it says otherwise.
struct SolveState {
    const Input&  in;
    const Params& params;
    Fields        f;               ///< buildFields: the points in the fold's frame, the lattice, the height fields.
    float         scale = 1.0f;    ///< The figure's size (Input::scale, 1 where it is not positive).
    float         gap = 0.0f;      ///< Params::gap, scaled.
    float         minFlesh = 0.0f; ///< Params::minFlesh, scaled.

    // findContact — per cell of the lattice:
    std::vector<float>         pressUpper; ///< How far the upper segment's skin is pressed (pressField: times the rim, blurred).
    std::vector<float>         pressLower; ///< ... and the lower one's.
    std::vector<float>         surface;    ///< Where the two skins meet, per contact cell.
    std::vector<float>         room;       ///< The upper skin's height over the lower's where both face each other (negative in the overlap; kNone where one does not).
    std::vector<unsigned char> inContact;  ///< The cell is the contact's (pressField: with its small holes closed).

    // pressField:
    std::vector<float> sure;      ///< The lesser weight of the two facing skins, per contact cell (see WHAT THE SWELL TRUSTS).
    std::vector<float> needUpper; ///< What each side gives where the two meet, BEFORE the rim ...
    std::vector<float> needLower; ///< ... (the lips' amount is read off these).
    std::vector<float> inner;     ///< The rim's share: 0 at the contact's edge and outside it, 1 a rim inside.
    float              inradius = 0.0f; ///< The contact's inradius (m).

    // swellTrust (lipFields carries it outward from the contact):
    std::vector<float> trust; ///< 0..1: how far the swell may be trusted at a cell.

    // lipFields:
    std::vector<float>       outside;    ///< How far a cell lies outside the contact, in cells.
    std::vector<std::size_t> nearest;    ///< ... and the contact cell nearest to it.
    std::vector<float>       rimHeight;  ///< The height the two skins meet at on the nearest part of the contact's edge.
    std::vector<float>       swellUpper; ///< How much the upper skin's lip swells beside the contact (empty with Params::lip 0) ...
    std::vector<float>       swellLower; ///< ... and the lower one's.
    float                    lipReach = 0.0f; ///< The lips' reach from the edge (m); 0 = no lips.

    // buildSlices:
    Slices upper; ///< The upper segment's cross-section along the fold ...
    Slices lower; ///< ... and the lower one's.

    // warpPoints — per point of the input (finishLips adds the lips to swell):
    std::vector<glm::vec3> swell;    ///< The spread and the lip: what is seen.
    std::vector<glm::vec3> pressed3; ///< The press.
    std::vector<glm::vec3> lipRaw;   ///< The lip before it is smoothed over the skin ...
    std::vector<float>     lipSeen;  ///< ... and the share of it a point may take (its weight, and whether it is seen).

    SolveState(const Input& input, const Params& numbers) : in(input), params(numbers) {}

    /// The room between the two skins at (u, v) — bilinear over the cells in which they face each
    /// other — and the share of the four cells about the point that have one (@p share: 0 where
    /// neither skin faces the other there). Continuous in the point: read as the least of the cells
    /// about it, it stepped from cell to cell and the lips it bounds came out notched.
    float roomAt(float u, float v, float& share) const;
};

// ---------------------------------------------------------------------------------------------
// THE SHADING (foldcontactshading.cpp).
// ---------------------------------------------------------------------------------------------

/// (1) The normals: each point's own, turned as its surface turned under the SWELL (the state's swell).
/// @p shading.normal comes in as the input's normals.
void shadeNormals(const SolveState& state, Shading& shading);

/// (2) The occlusion: the two skins as PRESSED, and how much room each facing point has left to
/// the other segment's. @p displacement: each point's whole move.
void shadeOcclusion(const SolveState& state, const std::vector<glm::vec3>& displacement, Shading& shading);

} // namespace pose::foldcontact::detail

#endif // FOLDCONTACT_DETAIL_H
