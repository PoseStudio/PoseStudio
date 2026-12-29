// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file wearablecover.cpp
 * @brief THE COVER — see wearablecover.h for what it is and why. Native centimetres throughout
 *        but readCover's, which takes the caller's unit.
 *
 * In three steps, at a fit:
 *  1. WHICH ZONES COVER HER (coverZones): three quarters of a zone's vertices within kCoverBand of
 *     her skin, either side.
 *  2. THE MARGIN (liftRound, up to kCoverRounds times): her skin read against each cover — the
 *     gap from each of her vertices under it up to its surface (gapsUnder) and each cover vertex's
 *     own height over her skin — gives what each of her vertices NEEDS the cover to rise by, a
 *     need under a face handed to the face's corners and on to the spot of her skin under each;
 *     the needs are spread over her skin as a field (two rings at the most, then smoothed, never
 *     below a need), and every vertex of the wearable within kRideGone of her skin rises along her
 *     normal by the field at its spot, all of it within kRideFull (a cover; the strands lying on
 *     it), less and less beyond.
 *  3. THE TRANSFER (transferSkinning): each cover vertex's skin weights become the blend of hers
 *     over the spot under it, and each of her joint correctives that moves that spot moves the
 *     vertex as much (a corrective of the wearable's own, with her formulas: the wearable's
 *     skeleton is hers, by name).
 */

#include "wearablecover.h"

#include "figuredata.h"
#include "envlever.h"
#include "parallelfor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace pose {

namespace {

// ================================================================================================
// The numbers (native cm)
// ================================================================================================

/// A zone COVERS her skin when kCoverShare of its vertices lie within kCoverBand of it, either side,
/// and it has kCoverLeastVertices at least (a few stray triangles are no cover). Read on fourteen
/// hairstyles: a cap or a scalp reads 81-100 % (a coarse scalp whose edge stands a few millimetres
/// off at the ears and nape, 81-88 %), a hairstyle's cards 2-8 %, a hair base modelled standing a
/// few millimetres off the skull 21 %.
constexpr float       kCoverBand = 0.3f;
constexpr float       kCoverShare = 0.75f;
/// A zone that is no cover but lies almost wholly over her skin — kBaseShare of its vertices
/// within kBaseReach of it — is a hair BASE modelled standing off the skull (a few millimetres,
/// and touching it at the crown): it gets THE MARGIN, and keeps its own skinning (most of it stands
/// clear; its file's weights are its strands'). Read on fourteen hairstyles: caps and scalps 100 %,
/// a hair base 98 %, a hairstyle's cards at most 89 %.
constexpr float kBaseReach = 1.0f;
constexpr float kBaseShare = 0.95f;
constexpr std::size_t kCoverLeastVertices = 64;
/// How many of a zone's vertices are read to tell (a stride over them).
constexpr std::size_t kCoverSample = 4096;

/// THE MARGIN: no vertex of her skin under a cover stands nearer its surface than this, nor a
/// vertex of the cover nearer her skin. Half a millimetre: at the home view's distance a depth
/// buffer of 32-bit floats over a near plane at 5 cm tells surfaces apart by some sixty steps
/// there (a tenth of a millimetre is twelve, and z-fought), and the cap moves by less than a
/// strand is thick.
constexpr float kCoverMargin = 0.05f;
/// How far from one of her vertices a cover's surface is looked for.
constexpr float kCoverReach = 0.3f;
/// A cover's surface FACES her skin there when |n_cover · n_skin| is at least this (a cap's face
/// lies along her skin; the cap's rim by the ear does not).
constexpr float kCoverFacing = 0.5f;
/// Her skin standing further OUTSIDE a cover's surface than this is beside it, not under it: her
/// ear's root where a cap is cut round the ear stands 5 to 7 mm out, the pokes of the cap's own
/// faces under a tenth of a millimetre.
constexpr float kCoverBeside = 0.15f;
/// What rides up with the lift: a vertex of the wearable at a height over her skin up to
/// kRideFull rises by the whole of the field there, less and less to kRideGone.
constexpr float kRideFull = 0.5f;
constexpr float kRideGone = 1.5f;
/// The lift is made again until nothing needs it, this many rounds at most. A round meets every
/// need it reads (a need is handed to the corners of the cover's face over it), and the next
/// answers what that lift moved: a face's nearest point shifts as it rises, and her skin beside
/// the cover comes within reach of it. Most caps settle in three to five rounds; a coarse scalp
/// can leave a point or two swinging a few hundredths of a millimetre under the margin.
constexpr int kCoverRounds = 8;
/// A need smaller than this is none.
constexpr float kNoNeed = 1.0e-5f;
/// How far from her skin a cover vertex may stand and still take her skinning at its spot.
constexpr float kSpotReach = 1.0f;
/// The cells her skin and a cover are kept in.
constexpr float kCell = 0.5f;

/// Levers.
const bool kNoCover = envSet("POSESTUDIO_WEARABLE_NO_COVER");
const bool kNoTransfer = envSet("POSESTUDIO_WEARABLE_COVER_NO_TRANSFER");
const bool kCoverTrace = envSet("POSESTUDIO_WEARABLE_COVER_TRACE");

// ================================================================================================
// A triangle surface in cells
// ================================================================================================

/// The closest point of triangle (a, b, c) to p, with its barycentric weights (Ericson).
glm::vec3 closestOnTriangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& p, glm::vec3& bary) {
    const glm::vec3 ab = b - a, ac = c - a, ap = p - a;
    const float     d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) { bary = glm::vec3(1.0f, 0.0f, 0.0f); return a; }
    const glm::vec3 bp = p - b;
    const float     d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) { bary = glm::vec3(0.0f, 1.0f, 0.0f); return b; }
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        const float v = d1 / (d1 - d3);
        bary = glm::vec3(1.0f - v, v, 0.0f);
        return a + v * ab;
    }
    const glm::vec3 cp = p - c;
    const float     d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) { bary = glm::vec3(0.0f, 0.0f, 1.0f); return c; }
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        const float w = d2 / (d2 - d6);
        bary = glm::vec3(1.0f - w, 0.0f, w);
        return a + w * ac;
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        bary = glm::vec3(0.0f, 1.0f - w, w);
        return b + w * (c - b);
    }
    const float denom = 1.0f / (va + vb + vc);
    const float v = vb * denom, w = vc * denom;
    bary = glm::vec3(1.0f - v - w, v, w);
    return a + ab * v + ac * w;
}

uint64_t cellKey(int x, int y, int z) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(x + 0x100000)) << 42) ^
           (static_cast<uint64_t>(static_cast<uint32_t>(y + 0x100000)) << 21) ^
           static_cast<uint64_t>(static_cast<uint32_t>(z + 0x100000));
}

/// A surface of triangles over one vertex list, kept in cells, for the nearest point within a
/// reach; with a unit normal per vertex (given, or area-weighted from the triangles) and, for a
/// cover, which vertices lie on its EDGE (welded first: a zone's render vertices are split at its
/// UV seams, which are no edge).
struct Surface {
    std::vector<glm::vec3> pos;
    std::vector<glm::vec3> nrm;
    std::vector<uint32_t>  tri;
    std::vector<uint8_t>   edge;   ///< per vertex: on the surface's edge (a cover's)
    std::vector<uint32_t>  of;     ///< welded(): per INPUT vertex, the welded vertex it became
    std::vector<glm::vec3> lo, hi; ///< per triangle
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
    float cell = kCell;

    int cellOf(float v) const { return static_cast<int>(std::floor(v / cell)); }

    void index() {
        const std::size_t count = tri.size() / 3;
        lo.resize(count);
        hi.resize(count);
        for (std::size_t t = 0; t < count; ++t) {
            const glm::vec3& a = pos[tri[3 * t]];
            const glm::vec3& b = pos[tri[3 * t + 1]];
            const glm::vec3& c = pos[tri[3 * t + 2]];
            lo[t] = glm::min(a, glm::min(b, c));
            hi[t] = glm::max(a, glm::max(b, c));
            for (int x = cellOf(lo[t].x); x <= cellOf(hi[t].x); ++x) {
                for (int y = cellOf(lo[t].y); y <= cellOf(hi[t].y); ++y) {
                    for (int z = cellOf(lo[t].z); z <= cellOf(hi[t].z); ++z) {
                        cells[cellKey(x, y, z)].push_back(static_cast<uint32_t>(t));
                    }
                }
            }
        }
    }

    void areaNormals() {
        nrm.assign(pos.size(), glm::vec3(0.0f));
        for (std::size_t t = 0; t + 2 < tri.size(); t += 3) {
            const glm::vec3 n = glm::cross(pos[tri[t + 1]] - pos[tri[t]], pos[tri[t + 2]] - pos[tri[t]]);
            nrm[tri[t]] += n;
            nrm[tri[t + 1]] += n;
            nrm[tri[t + 2]] += n;
        }
        for (glm::vec3& n : nrm) {
            const float len = glm::length(n);
            n = len > 1e-20f ? n / len : glm::vec3(0.0f, 1.0f, 0.0f);
        }
    }

    /// The cover's own vertices welded by place (to a hundredth of a millimetre: a seam's two
    /// copies are one place, to the bit), its edge found.
    static Surface welded(const std::vector<glm::vec3>& vertices, const std::vector<uint32_t>& triangles, float unit) {
        Surface s;
        s.cell = kCell * unit;
        const float quantum = 1.0e-3f * unit; // (21 bits a coordinate: ±10 m at this quantum)
        std::unordered_map<uint64_t, uint32_t> byPlace;
        std::vector<uint32_t>                  id(vertices.size());
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const glm::ivec3 q(glm::round(vertices[i] / quantum));
            const uint64_t   key = cellKey(q.x, q.y, q.z);
            const auto [it, added] = byPlace.emplace(key, static_cast<uint32_t>(s.pos.size()));
            if (added) {
                s.pos.push_back(vertices[i]);
            }
            id[i] = it->second;
        }
        s.of = id;
        std::unordered_map<uint64_t, int> edges;
        for (std::size_t t = 0; t + 2 < triangles.size(); t += 3) {
            const uint32_t a = id[triangles[t]], b = id[triangles[t + 1]], c = id[triangles[t + 2]];
            if (a == b || b == c || a == c) {
                continue;
            }
            s.tri.insert(s.tri.end(), {a, b, c});
            for (const auto& [u, v] : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}}) {
                ++edges[(static_cast<uint64_t>(std::min(u, v)) << 32) | std::max(u, v)];
            }
        }
        s.edge.assign(s.pos.size(), 0);
        for (const auto& [key, count] : edges) {
            if (count == 1) {
                s.edge[static_cast<std::size_t>(key >> 32)] = 1;
                s.edge[static_cast<std::size_t>(key & 0xffffffffu)] = 1;
            }
        }
        s.areaNormals();
        s.index();
        return s;
    }

    struct Hit {
        bool      found = false;
        float     dist = 0.0f;
        glm::vec3 point{0.0f};
        glm::vec3 bary{0.0f};
        uint32_t  triangle = 0;
    };

    /// The nearest point within @p reach: the cells visited ring by ring until no unvisited cell can
    /// hold a nearer one (a cell r rings out is at least r − 1 cells away).
    Hit nearest(const glm::vec3& p, float reach) const {
        Hit       h;
        float     best = reach;
        const int cx = cellOf(p.x), cy = cellOf(p.y), cz = cellOf(p.z);
        const int rings = static_cast<int>(std::ceil(reach / cell)) + 1;
        for (int r = 0; r <= rings; ++r) {
            if (r >= 1 && best <= static_cast<float>(r - 1) * cell) {
                break;
            }
            for (int x = cx - r; x <= cx + r; ++x) {
                for (int y = cy - r; y <= cy + r; ++y) {
                    for (int z = cz - r; z <= cz + r; ++z) {
                        if (std::max(std::abs(x - cx), std::max(std::abs(y - cy), std::abs(z - cz))) != r) {
                            continue;
                        }
                        const auto it = cells.find(cellKey(x, y, z));
                        if (it == cells.end()) {
                            continue;
                        }
                        for (const uint32_t t : it->second) {
                            const glm::vec3 gap = glm::max(lo[t] - p, glm::max(p - hi[t], glm::vec3(0.0f)));
                            if (glm::dot(gap, gap) >= best * best) {
                                continue;
                            }
                            glm::vec3       bary;
                            const glm::vec3 q = closestOnTriangle(pos[tri[3 * t]], pos[tri[3 * t + 1]], pos[tri[3 * t + 2]], p, bary);
                            const float     d = glm::length(q - p);
                            if (d < best) {
                                best = d;
                                h.found = true;
                                h.dist = d;
                                h.point = q;
                                h.bary = bary;
                                h.triangle = t;
                            }
                        }
                    }
                }
            }
        }
        return h;
    }

    glm::vec3 normalAt(const Hit& h) const {
        const glm::vec3 n = h.bary.x * nrm[tri[3 * h.triangle]] + h.bary.y * nrm[tri[3 * h.triangle + 1]] +
                            h.bary.z * nrm[tri[3 * h.triangle + 2]];
        const float len = glm::length(n);
        return len > 1e-12f ? n / len : nrm[tri[3 * h.triangle]];
    }

    /// Whether the nearest point lies on the surface's EDGE: every corner it leans on is an edge
    /// vertex (a point inside a triangle leans on all three).
    bool onEdge(const Hit& h) const {
        if (edge.empty()) {
            return false;
        }
        for (int k = 0; k < 3; ++k) {
            if (h.bary[k] > 1.0e-5f && !edge[tri[3 * h.triangle + k]]) {
                return false;
            }
        }
        return true;
    }
};

/// The gap from each of HER vertices up to the cover's surface along her normal, where the cover
/// lies over it (readCover's header); NaN where it does not.
std::vector<float> gapsUnder(const std::vector<glm::vec3>& skin, const std::vector<glm::vec3>& skinNormals,
                             const Surface& cover, float unit, std::vector<Surface::Hit>* hits = nullptr) {
    std::vector<float> gaps(skin.size(), std::numeric_limits<float>::quiet_NaN());
    if (hits != nullptr) {
        hits->assign(skin.size(), Surface::Hit{});
    }
    const float        reach = kCoverReach * unit, beside = kCoverBeside * unit;
    parallelFor(static_cast<int>(skin.size()), [&](int i) {
        const Surface::Hit h = cover.nearest(skin[static_cast<std::size_t>(i)], reach);
        if (!h.found || cover.onEdge(h)) {
            return;
        }
        const glm::vec3& n = skinNormals[static_cast<std::size_t>(i)];
        if (std::fabs(glm::dot(cover.normalAt(h), n)) < kCoverFacing) {
            return;
        }
        const float gap = glm::dot(h.point - skin[static_cast<std::size_t>(i)], n);
        if (gap < -beside) {
            return; // beside the cover (her ear's root by a cap's rim)
        }
        gaps[static_cast<std::size_t>(i)] = gap;
        if (hits != nullptr) {
            (*hits)[static_cast<std::size_t>(i)] = h;
        }
    });
    return gaps;
}

CoverReading reduceGaps(const std::vector<float>& gaps, float margin) {
    CoverReading out;
    out.nearest = std::numeric_limits<float>::max();
    for (const float g : gaps) {
        if (std::isnan(g)) {
            continue;
        }
        ++out.under;
        out.nearest = std::min(out.nearest, g);
        if (g < 0.0f) {
            ++out.through;
            out.deepest = std::max(out.deepest, -g);
        }
        if (g < margin) {
            ++out.within;
        }
    }
    if (out.under == 0) {
        out.nearest = 0.0f;
    }
    return out;
}

void addReading(CoverReading& into, const CoverReading& r) {
    if (r.under > 0) {
        into.nearest = into.under == 0 ? r.nearest : std::min(into.nearest, r.nearest);
    }
    into.under += r.under;
    into.through += r.through;
    into.within += r.within;
    into.deepest = std::max(into.deepest, r.deepest);
}

// ================================================================================================
// Her skin
// ================================================================================================

/// Her skin as the fit basis has it, in cells, with its vertex neighbours for the field.
struct Skin {
    Surface                       surface;
    std::vector<uint32_t>         start; ///< (vertices + 1: each vertex's first neighbour in `next`)
    std::vector<uint32_t>         next;

    explicit Skin(const FitSurface& s) {
        surface.pos = s.morphed;
        surface.tri = s.triangles;
        if (s.normals.size() == s.morphed.size()) {
            surface.nrm = s.normals;
            for (glm::vec3& n : surface.nrm) {
                const float len = glm::length(n);
                n = len > 1e-20f ? n / len : glm::vec3(0.0f, 1.0f, 0.0f);
            }
        } else {
            surface.areaNormals();
        }
        surface.index();
        std::vector<std::vector<uint32_t>> around(surface.pos.size());
        for (std::size_t t = 0; t + 2 < surface.tri.size(); t += 3) {
            for (int a = 0; a < 3; ++a) {
                for (int b = 0; b < 3; ++b) {
                    if (a != b) {
                        around[surface.tri[t + a]].push_back(surface.tri[t + b]);
                    }
                }
            }
        }
        start.assign(around.size() + 1, 0);
        for (std::size_t i = 0; i < around.size(); ++i) {
            std::sort(around[i].begin(), around[i].end());
            around[i].erase(std::unique(around[i].begin(), around[i].end()), around[i].end());
            start[i + 1] = start[i] + static_cast<uint32_t>(around[i].size());
        }
        next.reserve(start.back());
        for (const auto& list : around) {
            next.insert(next.end(), list.begin(), list.end());
        }
    }

    /// The field at a spot: its corners' values by the spot's weights.
    float at(const std::vector<float>& field, const Surface::Hit& h) const {
        return h.bary.x * field[surface.tri[3 * h.triangle]] + h.bary.y * field[surface.tri[3 * h.triangle + 1]] +
               h.bary.z * field[surface.tri[3 * h.triangle + 2]];
    }

    /// The needs spread over the skin: dilated two rings (a cover's face over one of her vertices
    /// rises with its corners, whose spots lie in the triangles about it), smoothed once, and never
    /// below a need.
    std::vector<float> spread(const std::vector<float>& need) const {
        std::vector<float> field = need, grown(need.size());
        for (int ring = 0; ring < 2; ++ring) {
            for (std::size_t i = 0; i < field.size(); ++i) {
                float most = field[i];
                for (uint32_t k = start[i]; k < start[i + 1]; ++k) {
                    most = std::max(most, field[next[k]]);
                }
                grown[i] = most;
            }
            field.swap(grown);
        }
        for (std::size_t i = 0; i < field.size(); ++i) {
            float sum = field[i];
            for (uint32_t k = start[i]; k < start[i + 1]; ++k) {
                sum += field[next[k]];
            }
            const float mean = sum / static_cast<float>(1 + start[i + 1] - start[i]);
            grown[i] = std::max(need[i], 0.5f * (field[i] + mean));
        }
        return grown;
    }
};

std::vector<glm::vec3> positionsOf(const FigureMesh& m) {
    std::vector<glm::vec3> out;
    out.reserve(m.vertices.size());
    for (const Vertex& v : m.vertices) {
        out.push_back(v.pos);
    }
    return out;
}

/// 1. Which zones of the wearable cover her skin (the file comment): `all` of them get the margin,
/// the `caps` among them her skinning too (the rest are hair bases).
struct Covers {
    std::vector<std::size_t> all;
    std::vector<std::size_t> caps;
};
Covers coverZones(const FigureData& wearable, const Skin& skin) {
    Covers zones;
    for (std::size_t z = 0; z < wearable.meshes.size(); ++z) {
        const FigureMesh& m = wearable.meshes[z];
        if (m.vertices.size() < kCoverLeastVertices) {
            continue;
        }
        const std::size_t stride = std::max<std::size_t>(1, m.vertices.size() / kCoverSample);
        std::size_t       read = 0, near = 0, over = 0;
        for (std::size_t i = 0; i < m.vertices.size(); i += stride) {
            ++read;
            const Surface::Hit h = skin.surface.nearest(m.vertices[i].pos, kBaseReach);
            if (h.found) {
                ++over;
                near += h.dist <= kCoverBand ? 1 : 0;
            }
        }
        if (read == 0) {
            continue;
        }
        if (static_cast<float>(near) >= kCoverShare * static_cast<float>(read)) {
            zones.all.push_back(z);
            zones.caps.push_back(z);
        } else if (static_cast<float>(over) >= kBaseShare * static_cast<float>(read)) {
            zones.all.push_back(z);
        }
    }
    return zones;
}

/// Her skin read against every cover zone as they stand.
CoverReading readAll(const FigureData& wearable, const std::vector<std::size_t>& zones, const Skin& skin) {
    CoverReading all;
    for (const std::size_t z : zones) {
        const FigureMesh& m = wearable.meshes[z];
        const Surface     cover = Surface::welded(positionsOf(m), m.indices, 1.0f);
        addReading(all, reduceGaps(gapsUnder(skin.surface.pos, skin.surface.nrm, cover, 1.0f), kCoverMargin));
    }
    return all;
}

/// 2. One round of THE MARGIN: returns the most any vertex of her skin needed (0: nothing to do).
float liftRound(FigureData& wearable, const std::vector<std::size_t>& zones, const Skin& skin, CoverReport& report) {
    const std::size_t  n = skin.surface.pos.size();
    std::vector<float> need(n, 0.0f);
    for (const std::size_t z : zones) {
        const FigureMesh&         m = wearable.meshes[z];
        const Surface             cover = Surface::welded(positionsOf(m), m.indices, 1.0f);
        std::vector<Surface::Hit> over;
        const std::vector<float>  gaps = gapsUnder(skin.surface.pos, skin.surface.nrm, cover, 1.0f, &over);
        // What each of the COVER's (welded) vertices must rise by: a vertex of her skin under one of
        // its faces is cleared when the face's three corners rise by its need (a face's point is a
        // blend of its corners), so the need goes to the corners — read where the skin is, it would
        // be met only as far as the field reaches the corners' own spots, a round at a time.
        std::vector<float> coverNeed(cover.pos.size(), 0.0f);
        for (std::size_t i = 0; i < n; ++i) {
            if (std::isnan(gaps[i]) || gaps[i] >= kCoverMargin) {
                continue;
            }
            const float wanted = kCoverMargin - gaps[i];
            need[i] = std::max(need[i], wanted);
            for (int k = 0; k < 3; ++k) {
                if (over[i].bary[k] > 1.0e-5f) {
                    float& corner = coverNeed[cover.tri[3 * over[i].triangle + k]];
                    corner = std::max(corner, wanted);
                }
            }
        }
        // ... each of the cover's own vertices over her skin, and what its faces handed it, put on
        // the spot of her skin under it (the field the cover rides is her skin's) — looked for as
        // far out as the ride reaches: a vertex an earlier round lifted must find its spot again.
        for (std::size_t j = 0; j < m.vertices.size(); ++j) {
            const Vertex&      v = m.vertices[j];
            const Surface::Hit h = skin.surface.nearest(v.pos, kRideGone);
            if (!h.found) {
                continue;
            }
            const float height = glm::dot(v.pos - h.point, skin.surface.normalAt(h));
            const float wanted = std::max(kCoverMargin - height, j < cover.of.size() ? coverNeed[cover.of[j]] : 0.0f);
            if (wanted > 0.0f) {
                for (int k = 0; k < 3; ++k) {
                    if (h.bary[k] > 1.0e-5f) {
                        float& corner = need[skin.surface.tri[3 * h.triangle + k]];
                        corner = std::max(corner, wanted);
                    }
                }
            }
        }
    }
    const float most = *std::max_element(need.begin(), need.end());
    if (most < kNoNeed) {
        return 0.0f;
    }
    const std::vector<float> field = skin.spread(need);
    // What rides: the cells within kRideGone of her lifted skin (a vertex elsewhere is not read).
    std::unordered_set<uint64_t> near;
    const int                    grow = static_cast<int>(std::ceil(kRideGone / kCell));
    for (std::size_t t = 0; t + 2 < skin.surface.tri.size(); t += 3) {
        if (field[skin.surface.tri[t]] < kNoNeed && field[skin.surface.tri[t + 1]] < kNoNeed && field[skin.surface.tri[t + 2]] < kNoNeed) {
            continue;
        }
        const glm::vec3& p = skin.surface.pos[skin.surface.tri[t]];
        const int        cx = skin.surface.cellOf(p.x), cy = skin.surface.cellOf(p.y), cz = skin.surface.cellOf(p.z);
        for (int x = cx - grow; x <= cx + grow; ++x) {
            for (int y = cy - grow; y <= cy + grow; ++y) {
                for (int z = cz - grow; z <= cz + grow; ++z) {
                    near.insert(cellKey(x, y, z));
                }
            }
        }
    }
    for (FigureMesh& m : wearable.meshes) {
        std::vector<float> moved(m.vertices.size(), 0.0f);
        parallelFor(static_cast<int>(m.vertices.size()), [&](int vi) {
            Vertex& v = m.vertices[static_cast<std::size_t>(vi)];
            if (near.count(cellKey(skin.surface.cellOf(v.pos.x), skin.surface.cellOf(v.pos.y), skin.surface.cellOf(v.pos.z))) == 0) {
                return;
            }
            const Surface::Hit h = skin.surface.nearest(v.pos, kRideGone);
            if (!h.found) {
                return;
            }
            const float lift = skin.at(field, h);
            if (lift < kNoNeed) {
                return;
            }
            const glm::vec3 normal = skin.surface.normalAt(h);
            const float     height = glm::dot(v.pos - h.point, normal);
            const float     t = std::clamp((height - kRideFull) / (kRideGone - kRideFull), 0.0f, 1.0f);
            const float     ride = 1.0f - t * t * (3.0f - 2.0f * t);
            if (ride <= 0.0f) {
                return;
            }
            v.pos += normal * (lift * ride);
            moved[static_cast<std::size_t>(vi)] = lift * ride;

        });
        for (const float d : moved) {
            if (d > 0.0f) {
                ++report.lifted;
                report.mostLift = std::max(report.mostLift, d);
            }
        }
    }
    return most;
}

/// 3. THE TRANSFER: her skin weights and her joint correctives at each cover vertex's spot.
void transferSkinning(FigureData& wearable, const std::vector<std::size_t>& zones, const Skin& skin,
                      const FigureFitBasis& basis, CoverReport& report) {
    const FitSurface& s = basis.surface;
    const bool        weights = s.joints.size() == s.morphed.size() && s.weights.size() == s.morphed.size();
    // Her correctives' deltas, by the vertex they move (her welded vertices ARE her subdivided
    // cage's, the correctives' own index).
    std::vector<uint32_t> first(s.morphed.size() + 1, 0);
    for (const PoseCorrective& c : basis.correctives) {
        for (const auto& [index, delta] : c.deltas) {
            if (index < s.morphed.size()) {
                ++first[index + 1];
            }
        }
    }
    for (std::size_t i = 1; i < first.size(); ++i) {
        first[i] += first[i - 1];
    }
    std::vector<std::pair<uint32_t, glm::vec3>> byVertex(first.back()); // (corrective, delta)
    {
        std::vector<uint32_t> fill(first.begin(), first.end() - 1);
        for (uint32_t k = 0; k < basis.correctives.size(); ++k) {
            for (const auto& [index, delta] : basis.correctives[k].deltas) {
                if (index < s.morphed.size()) {
                    byVertex[fill[index]++] = {k, delta};
                }
            }
        }
    }
    std::vector<std::vector<std::pair<uint32_t, glm::vec3>>> carried(basis.correctives.size());
    std::vector<uint8_t>                                     done(wearable.baseVertexCount, 0);
    std::vector<glm::vec3>                                   acc(basis.correctives.size(), glm::vec3(0.0f));
    std::vector<uint32_t>                                    touched;
    for (const std::size_t z : zones) {
        FigureMesh& m = wearable.meshes[z];
        for (std::size_t i = 0; i < m.vertices.size(); ++i) {
            Vertex&            v = m.vertices[i];
            const Surface::Hit h = skin.surface.nearest(v.pos, kSpotReach);
            if (!h.found) {
                continue; // (a vertex this far off her keeps its own skinning)
            }
            const uint32_t corner[3] = {skin.surface.tri[3 * h.triangle], skin.surface.tri[3 * h.triangle + 1],
                                        skin.surface.tri[3 * h.triangle + 2]};
            if (weights) {
                // Her weights over the spot, the four largest kept and made whole again.
                std::pair<uint32_t, float> blend[12];
                int                        count = 0;
                for (int k = 0; k < 3; ++k) {
                    for (int slot = 0; slot < 4; ++slot) {
                        const float w = h.bary[k] * s.weights[corner[k]][slot];
                        if (w <= 0.0f) {
                            continue;
                        }
                        const uint32_t joint = s.joints[corner[k]][slot];
                        int            at = 0;
                        while (at < count && blend[at].first != joint) {
                            ++at;
                        }
                        if (at == count) {
                            blend[count++] = {joint, 0.0f};
                        }
                        blend[at].second += w;
                    }
                }
                std::sort(blend, blend + count, [](const auto& a, const auto& b) { return a.second > b.second; });
                const int kept = std::min(count, 4);
                float     total = 0.0f;
                for (int k = 0; k < kept; ++k) {
                    total += blend[k].second;
                }
                if (total > 1.0e-6f) {
                    for (int slot = 0; slot < 4; ++slot) {
                        v.joints[slot] = slot < kept ? blend[slot].first : 0u;
                        v.weights[slot] = slot < kept ? blend[slot].second / total : 0.0f;
                    }
                    ++report.transferred;
                }
            }
            const uint32_t base = i < m.baseVertex.size() ? m.baseVertex[i] : std::numeric_limits<uint32_t>::max();
            if (base >= done.size() || done[base]) {
                continue; // (a seam's other copy: one place, one spot, one set of deltas)
            }
            done[base] = 1;
            for (int k = 0; k < 3; ++k) {
                if (corner[k] >= s.morphed.size()) {
                    continue;
                }
                for (uint32_t e = first[corner[k]]; e < first[corner[k] + 1]; ++e) {
                    const auto& [c, delta] = byVertex[e];
                    if (acc[c] == glm::vec3(0.0f)) {
                        touched.push_back(c);
                    }
                    acc[c] += h.bary[k] * delta;
                }
            }
            for (const uint32_t c : touched) {
                if (glm::dot(acc[c], acc[c]) > 1.0e-14f) {
                    carried[c].emplace_back(base, acc[c]);
                }
                acc[c] = glm::vec3(0.0f);
            }
            touched.clear();
        }
    }
    for (std::size_t c = 0; c < carried.size(); ++c) {
        if (carried[c].empty()) {
            continue;
        }
        PoseCorrective copy = basis.correctives[c];
        copy.deltas = std::move(carried[c]);
        wearable.correctives.push_back(std::move(copy));
        ++report.correctives;
    }
}

} // namespace

CoverReading readCover(const std::vector<glm::vec3>& skin, const std::vector<glm::vec3>& skinNormals,
                       const std::vector<glm::vec3>& cover, const std::vector<uint32_t>& coverTriangles,
                       float unitsPerCm) {
    if (skin.empty() || skinNormals.size() != skin.size() || cover.empty() || coverTriangles.size() < 3) {
        return CoverReading{};
    }
    const Surface surface = Surface::welded(cover, coverTriangles, unitsPerCm);
    return reduceGaps(gapsUnder(skin, skinNormals, surface, unitsPerCm), kCoverMargin * unitsPerCm);
}

CoverReport coverHerSkin(FigureData& wearable, const FigureFitBasis& basis) {
    CoverReport report;
    if (basis.surface.empty() || wearable.meshes.empty()) {
        return report;
    }
    const Skin                     skin(basis.surface);
    const Covers                   covers = coverZones(wearable, skin);
    const std::vector<std::size_t>& zones = covers.all;
    report.zones = static_cast<int>(zones.size());
    report.bases = static_cast<int>(zones.size() - covers.caps.size());
    if (zones.empty()) {
        return report;
    }
    for (const std::size_t z : zones) {
        wearable.meshes[z].coversSkin = true; // (also under the A/B: the scripts read the cap so)
    }
    report.before = readAll(wearable, zones, skin);
    if (kNoCover) {
        report.after = report.before; // the cap found and left as fitted: the A/B
        return report;
    }
    for (int round = 0; round < kCoverRounds; ++round) {
        const float most = liftRound(wearable, zones, skin, report);
        if (kCoverTrace) {
            const CoverReading now = readAll(wearable, zones, skin);
            std::fprintf(stderr, "[wearable] cover round %d: most need %.3f mm; then through %zu, within %zu, nearest %.3f mm\n",
                         round + 1, 10.0 * most, now.through, now.within, 10.0 * now.nearest);
        }
        if (most <= 0.0f) {
            break;
        }
        report.rounds = round + 1;
    }
    report.after = readAll(wearable, zones, skin);
    if (!kNoTransfer) {
        transferSkinning(wearable, covers.caps, skin, basis, report);
    }
    if (kCoverTrace) {
        std::string names;
        for (const std::size_t z : zones) {
            const bool cap = std::find(covers.caps.begin(), covers.caps.end(), z) != covers.caps.end();
            names += (names.empty() ? "" : ", ") + wearable.meshes[z].materialZone + (cap ? "" : " (a base)");
        }
        std::fprintf(stderr,
                     "[wearable] cover %s: her skin under it %zu, through it %zu (%.2f mm at most), within %.1f mm %zu"
                     " -> after %d round(s) through %zu (%.2f mm), within %zu, nearest %.3f mm; %zu vertices lifted"
                     " (%.2f mm at most); %zu given her weights, %d of her correctives carried\n",
                     names.c_str(), report.before.under, report.before.through, 10.0 * report.before.deepest,
                     10.0 * kCoverMargin, report.before.within, report.rounds, report.after.through,
                     10.0 * report.after.deepest, report.after.within, 10.0 * report.after.nearest, report.lifted,
                     10.0 * report.mostLift, report.transferred, report.correctives);
    }
    return report;
}

} // namespace pose
