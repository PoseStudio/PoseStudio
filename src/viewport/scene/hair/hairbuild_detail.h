// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairbuild_detail.h
 * @brief PRIVATE to the builder's translation units (hairbuild.h is its interface): a CARD — one
 *        strip of a hair zone, with its centerline from the root — the POINT GRID that says how far
 *        the nearest point of the head's skin is, and what the cards' steps and the chains' share:
 *        a place along a line or a guide, what of a guide is held, a vertex's place across its guide
 *        and its binding. haircards.cpp makes the cards (it reads the grid to tell a card's root from
 *        its tip); hairbuild.cpp groups them into locks and binds them; hairchains.cpp makes a guide
 *        of each chain of bones a file hangs hair from, and binds the vertices the chain carries.
 *
 * Everything is in pose::hair::detail; each file opens the namespace for itself. std + GLM.
 */

#ifndef HAIRBUILD_DETAIL_H
#define HAIRBUILD_DETAIL_H

#include "hairbuild.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pose::hair::detail {

/// The skin's points in cubes of one cell, for "how far is the nearest" (tens of thousands of
/// questions: every card's two ends, every guide's nodes). Holds a REFERENCE to the points: they
/// must outlive the grid.
class PointGrid {
public:
    PointGrid(const std::vector<glm::vec3>& points, float cell) : m_points(points), m_cell(cell) {
        for (std::size_t i = 0; i < points.size(); ++i) {
            const glm::ivec3 c = cellOf(points[i]);
            m_cells[key(c)].push_back(static_cast<int>(i));
            m_lo = i == 0 ? points[i] : glm::min(m_lo, points[i]);
            m_hi = i == 0 ? points[i] : glm::max(m_hi, points[i]);
            m_cellLo = i == 0 ? c : glm::min(m_cellLo, c);
            m_cellHi = i == 0 ? c : glm::max(m_cellHi, c);
        }
    }
    bool empty() const { return m_points.empty(); }
    /// The distance from @p q to the nearest point, looked for up to @p reach (m); @p reach when
    /// none is nearer. Ring by ring of cells about @p q's, each ring's SHELL alone and only where
    /// the points' cells are (a cell outside their box holds none), until a ring lies further than
    /// the nearest found; a question whose distance to the points' box is beyond @p reach (a hair's
    /// tip a hand below the head) is answered at once. The same points are looked at as by a walk
    /// of every ring's whole cube (as first built: 167,000 steps for a far question at a 1 cm cell
    /// and a 15 cm reach, and a long hairstyle's 2,700 cards asked 86,000 questions — 16 s of a fit),
    /// so the same distance comes out, to the bit.
    float nearest(const glm::vec3& q, float reach) const {
        if (m_points.empty()) {
            return reach;
        }
        // (Beyond reach of the points' box by a margin no rounding can close: no point is nearer.)
        const glm::vec3 toBox = q - glm::clamp(q, m_lo, m_hi);
        if (glm::length(toBox) > reach * 1.0001f + 1.0e-6f) {
            return reach;
        }
        const glm::ivec3 c = cellOf(q);
        const int        rings = std::max(1, static_cast<int>(std::ceil(reach / m_cell)));
        // The offsets from q's cell that can hold a point (the points' cells' box, as offsets).
        const glm::ivec3 lo = m_cellLo - c, hi = m_cellHi - c;
        float            best = reach;
        const auto       look = [&](int dx, int dy, int dz) {
            const auto it = m_cells.find(key(c + glm::ivec3(dx, dy, dz)));
            if (it == m_cells.end()) {
                return;
            }
            for (const int i : it->second) {
                best = std::min(best, glm::length(m_points[static_cast<std::size_t>(i)] - q));
            }
        };
        for (int r = 0; r <= rings; ++r) {
            // The ring's shell (the cells r away along one axis at least) within the box.
            for (int dx = std::max(-r, lo.x); dx <= std::min(r, hi.x); ++dx) {
                const bool xOnShell = std::abs(dx) == r;
                for (int dy = std::max(-r, lo.y); dy <= std::min(r, hi.y); ++dy) {
                    if (xOnShell || std::abs(dy) == r) {
                        for (int dz = std::max(-r, lo.z); dz <= std::min(r, hi.z); ++dz) {
                            look(dx, dy, dz);
                        }
                    } else {
                        if (-r >= lo.z && -r <= hi.z) {
                            look(dx, dy, -r);
                        }
                        if (r != 0 && r >= lo.z && r <= hi.z) {
                            look(dx, dy, r);
                        }
                    }
                }
            }
            if (best <= static_cast<float>(r) * m_cell) {
                break; // (nothing in a further ring can be nearer)
            }
        }
        return best;
    }

private:
    glm::ivec3 cellOf(const glm::vec3& p) const {
        return glm::ivec3(static_cast<int>(std::floor(p.x / m_cell)), static_cast<int>(std::floor(p.y / m_cell)),
                          static_cast<int>(std::floor(p.z / m_cell)));
    }
    static std::int64_t key(const glm::ivec3& c) {
        return (static_cast<std::int64_t>(c.x + 100000) << 40) ^ (static_cast<std::int64_t>(c.y + 100000) << 20) ^
               static_cast<std::int64_t>(c.z + 100000);
    }
    const std::vector<glm::vec3>&                      m_points;
    float                                              m_cell;
    std::unordered_map<std::int64_t, std::vector<int>> m_cells;
    glm::vec3                                          m_lo{0.0f}, m_hi{0.0f};         ///< The points' box.
    glm::ivec3                                         m_cellLo{0}, m_cellHi{0};       ///< Their cells' box.
};

/// One card: its vertices, its centerline root first, and each vertex's arc length along it.
struct Card {
    int                    mesh = 0;
    std::vector<int>       vertices;
    std::vector<glm::vec3> line;     ///< The centerline, root first.
    std::vector<float>     lineS;    ///< Its arc length at each point.
    std::vector<float>     vertexS;  ///< Per vertex (parallel to `vertices`): its arc length.
    float                  length() const { return lineS.empty() ? 0.0f : lineS.back(); }
};

/// The connected PIECES of a mesh of @p vertexCount vertices (union-find over its triangles
/// @p indices; a triangle that names a vertex out of range joins nothing): per vertex, its piece —
/// the number of one of the piece's vertices. haircards.cpp.
std::vector<int> piecesOf(std::size_t vertexCount, const std::vector<std::uint32_t>& indices);

/// The most vertices a piece may have and still be read as a card: beyond it a piece is a shell or
/// a whole hairstyle in one piece, and a row scan of it is no centreline. The rounding (hairround.h)
/// leaves a card as modelled where cutting it would take it past this.
constexpr std::size_t kMostCardVertices = 4000;

/// A zone's CARDS (hair.h's step 1; haircards.cpp): its connected pieces that are strips, each with
/// its centerline from the root — the end nearer the head's skin @p head: the card's own where its
/// two ends lie clearly apart from the head, else voted over the zone's pieces (@p rootAtMin; without
/// a head: the low v, for the strip test alone). False, and no cards, for a zone that is no card
/// zone: under eight strips, or strips holding under half its vertices (a solid hair shell).
/// @p meshIndex is written into each card (Card::mesh); @p ownRoots, if given, counts the cards
/// whose own ends chose the other root than the zone's vote. A zone with a texture coordinate that
/// is no number is no card zone (its rows cannot be ordered).
bool zoneCards(const MeshIn& mesh, int meshIndex, const PointGrid* head, std::vector<Card>& strips, bool& rootAtMin,
               int* ownRoots = nullptr);

// --- What the cards' steps and the chains' share (hairbuild.cpp) -----------------------------------

/// A place on a centerline @p s metres from its root (held at its tip, or carried on straight
/// past it when @p extrapolate).
glm::vec3 placeAt(const std::vector<glm::vec3>& line, const std::vector<float>& lineS, float s, bool extrapolate);

/// Where along a guide's rest centreline @p rest (in nodes: 2.5 is half way from node 2 to node 3)
/// the point @p p lies nearest, over the segments from @p from to @p to (in nodes) — past the tip
/// carried on along the last segment, so that a card longer than its guide runs on past it.
float nearestOnGuide(const std::vector<glm::vec3>& rest, const glm::vec3& p, float from, float to);

/// What of guide @p g is HELD to the head: from the root for as long as it lies on the @p cranium
/// (within 3 cm, gone by 5) — never rising along the chain — and a lock whose @p typical card is
/// shorter than 8 cm whole (short hair rides the head).
void holdOnCranium(Guide& g, float typical, float scale, const PointGrid& cranium);

/// Adds guide @p g (@p length metres long) to @p out: a guide with a free node gets its joints, a
/// segment each, numbered on from the guides before it; one held whole needs none. Returns its index.
int addGuide(Guide&& g, float length, Build& out);

/// The fixed directions a node's spread is kept along (kSpreadDirections: a cube's faces, edges and
/// corners, unit length).
struct SpreadDirections {
    glm::vec3 d[kSpreadDirections];
    SpreadDirections() {
        int n = 0;
        for (int i = -1; i <= 1; ++i) {
            for (int j = -1; j <= 1; ++j) {
                for (int k = -1; k <= 1; ++k) {
                    if (i != 0 || j != 0 || k != 0) {
                        d[n++] = glm::normalize(glm::vec3(static_cast<float>(i), static_cast<float>(j), static_cast<float>(k)));
                    }
                }
            }
        }
    }
};

/// One node's spread as its cards' vertices are gathered: per direction, the furthest any stands
/// across the lock along it, and that vertex's offset.
struct SpreadAt {
    float     most[kSpreadDirections];
    glm::vec3 point[kSpreadDirections];
};

/// A node's spread before any vertex: nothing along any direction.
inline SpreadAt noSpread() {
    SpreadAt none;
    for (int d = 0; d < kSpreadDirections; ++d) {
        none.most[d] = 0.0f;
        none.point[d] = glm::vec3(0.0f);
    }
    return none;
}

/// Where a vertex at @p vertex (bind space) stands ACROSS its lock: from guide @p g's centreline at
/// its place — @p on nodes along it, in segment @p seg, @p f of the way along — less the part along
/// the segment. What is left along it (a little, at a turn of the lock) the floor does not read:
/// read, a segment standing upright held its node up by it, and the node held the segment upright,
/// a lock's tip propped on its own cards. But a card that runs on PAST THE TIP keeps what it runs
/// on: the guide, an average, is a little shorter than its longest cards, whose ends are carried
/// rigidly by the last segment — pointing down they went through the floor by that much.
glm::vec3 acrossLock(const Guide& g, int seg, float f, float on, int segments, const glm::vec3& vertex);

/// The binding of a card's vertex in segment @p seg of the free guide @p g, @p f of the way along
/// it: THREE joints — the segment's, the one before and the one after — by the quadratic B-spline's
/// weights, so that a strand hung on a bent guide turns smoothly along it (bindingAt's own note in
/// hairbuild.cpp). Before the first segment is the head (kBindToHead); past the last, the last.
Binding bindingAt(const Guide& g, int seg, float f, int segments);

/// The same for a vertex that has TWO slots for its guide (a chain's: its other slots are a second
/// chain's share and the head's): the segment's joint and the nearer neighbour's, by a raised
/// cosine — the segment's alone half way along it, half and half at a node, level at both.
Binding bindingOfTwo(const Guide& g, int seg, float f, int segments);

// --- Steps 1b and 6: braids read from their own shape, and what rides the hair (hairbraids.cpp) ------

/// One ROPE read from the hair's own shape (hair.h's step 1b): a braid modelled as a tube, or as a
/// string of tubes end to end, or as strands wound round each other.
struct TubeRope {
    std::vector<glm::vec3> line;         ///< Its centreline, root first (the end nearer the head's skin).
    float                  length = 0.0f;
    float                  radius = 0.0f;
    /// It LIES ON THE HEAD for most of its length (a scarf wound round the head, a braid pinned up
    /// round it): the head's own — its guide is held whole.
    bool                   onHead = false;
    std::vector<int>       cards;        ///< Its links that are cards (their numbers among the cards read).
    /// Its links that are no cards (pieces too large for one, or no strips in their texture): per
    /// piece its zone and its vertices.
    std::vector<std::pair<int, std::vector<int>>> pieces;
};

/// 1b. THE TUBE ROPES of the hair: among @p cards and the zones' pieces that are no cards, the round,
/// slender ones (links), those that are one strand taken together, joined end to end, and what is
/// then long enough (hairbraids.cpp's file comment). None with POSESTUDIO_HAIR_NO_TUBE_ROPES.
std::vector<TubeRope> tubeRopes(const BuildInput& in, const std::vector<Card>& cards, const PointGrid& head, float scale);

/// Whether @p card FLOATS: both its ends lie well off the head's skin (a hand's width; a card too
/// short to hang by itself, three centimetres) — hair that does not grow from the scalp, and rides
/// what hangs where it lies if anything does. Never with POSESTUDIO_HAIR_NO_RIDERS.
bool cardFloats(const Card& card, const PointGrid& head, float scale);

/// How far @p p lies from the part of the guide line @p rest that HANGS (the segments whose far
/// node is held by less than a half, @p held); the largest float where none does.
float freeDistance(const std::vector<glm::vec3>& rest, const std::vector<float>& held, const glm::vec3& p);
/// The same for a card: the least over its two ends and its middle.
float cardFreeDistance(const std::vector<glm::vec3>& rest, const std::vector<float>& held, const Card& card);

/// Binds @p vertices (of the zone whose @p positions and @p bindings these are) to guide @p g, each
/// where it lies nearest along it (bindingAt; a guide held whole: to the head) — and, where
/// @p spread is given, gathers how far each stands across the guide (a rope's own links: its
/// thickness; what merely rides a guide adds nothing to it).
void bindToGuide(const Guide& g, const std::vector<glm::vec3>& positions, const std::vector<int>& vertices, const SpreadDirections* dirs,
                 std::vector<SpreadAt>* spread, std::vector<Binding>& bindings);
/// Binds @p vertices to guide @p g RIGIDLY: all of them where their middle lies along it.
void bindRigidly(const Guide& g, const std::vector<glm::vec3>& positions, const std::vector<int>& vertices, std::vector<Binding>& bindings);
/// Binds the card @p card that RIDES guide @p g: rigidly where it is short (a bead, a wisp), else
/// vertex by vertex.
void bindRider(const Card& card, const Guide& g, const std::vector<glm::vec3>& positions, float scale, std::vector<Binding>& bindings);

/// 6. THE SOLID RIDERS: every connected piece of the zones that nothing has bound, small, off the
/// head's skin and by a guide that hangs, bound to that guide (a hair tie, a bead: riding the
/// file's bones it stayed in the air when the braid it sits on fell). Returns how many.
int bindSolidRiders(const BuildInput& in, const PointGrid& head, float scale, Build& out);

// --- Step 5: the chains (hairchains.cpp) --------------------------------------------------------------

/// 5. THE CHAINS a file hangs hair from (BuildInput::chains: a VRM avatar's spring bones), a guide
/// each: its nodes along the chain's bones a node every @p spacing or a little less, its tip the
/// file's or where the last bone's own vertices reach, held as a lock's is (holdOnCranium on the
/// @p cranium); then every vertex of a chain zone (MeshIn::bones) that the chains' bones weigh most
/// on placed along its chain where the bones it is weighted to lie, bound there (bindingOfTwo), and how
/// far it stands across the chain gathered into @p spreadOf (one per guide, grown to Build::guides).
/// A chain too short to make a guide binds nothing: its vertices keep their own skin. In a zone
/// read as cards too (MeshIn::cardsToo) the vertices a lock has (@p inLock, per zone per vertex)
/// are left alone: what hangs from the chains there is the cards their bones carry — a braid's
/// links — and whatever of the zone is no card.
/// @p guideOfChain: per chain of the input, the guide made of it, or -1.
void guidesFromChains(const BuildInput& in, float spacing, float scale, const PointGrid& cranium, const std::vector<std::vector<char>>& inLock,
                      std::vector<std::vector<SpreadAt>>& spreadOf, Build& out, std::vector<int>& guideOfChain);

} // namespace pose::hair::detail

#endif // HAIRBUILD_DETAIL_H
