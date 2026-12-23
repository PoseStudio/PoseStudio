// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file followeraddons.cpp
 * @brief Implementation of the follower-addon helpers. See followeraddons.h.
 */

#include "followeraddons.h"

#include "figuredata.h"
#include "figureutils.h"
#include "envlever.h"
#include "geometryparser.h"
#include "parallelfor.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <unordered_map>

namespace pose {

// The character-addon declarations in a preset's post-load-script block — fitted follower figures
// (e.g. a stylized character's separate anime eyeballs/lashes/brows, which replace standard surfaces
// the preset deliberately hides). Structure, under scene.extra[]:
//   { "type": "scene_post_load_script", "settings": { "PostLoadAddons": { "value": {
//       "<slot>": { "value": { "AssetFile": "….duf", "Presets": { "value": {
//           "<name>": { "value": { "PresetFile": "….duf" } } } } } } } } }
// The preset key is NOT fixed ("Mat" usually, but e.g. "Brow Mat" for one vendor's brows), so every
// entry carrying a PresetFile is collected; the appliers no-op on documents that aren't materials.
std::vector<AddonRef> findPostLoadAddons(const nlohmann::json& root) {
    std::vector<AddonRef> out;
    const auto scene = root.find("scene");
    if (scene == root.end()) {
        return out;
    }
    const auto extra = scene->find("extra");
    if (extra == scene->end() || !extra->is_array()) {
        return out;
    }
    // Addon references are content-root-relative but inconsistently written with/without the leading
    // '/' (both occur within a single shipping preset); normalize so the resolver treats them alike.
    const auto rootRelative = [](std::string uri) {
        if (!uri.empty() && uri[0] != '/') {
            uri.insert(uri.begin(), '/');
        }
        return uri;
    };
    for (const auto& block : *extra) {
        // extra[] and the addon slots may hold any JSON type, and one malformed block must not
        // abort the whole figure: every read below is a tolerant one (childOf only FINDS, stringOf
        // returns empty for anything that is no string).
        if (stringOf(block, "type") != "scene_post_load_script") {
            continue;
        }
        const nlohmann::json* addons =
            childOf(childOf(childOf(&block, "settings"), "PostLoadAddons"), "value");
        if (!addons || !addons->is_object()) {
            continue;
        }
        for (const auto& item : addons->items()) {
            const nlohmann::json* v = childOf(&item.value(), "value");
            if (!v || !v->is_object()) {
                continue;
            }
            AddonRef ref;
            ref.assetUri = rootRelative(stringOf(*v, "AssetFile"));
            if (ref.assetUri.size() <= 1) {
                continue;
            }
            if (const nlohmann::json* presets = childOf(childOf(v, "Presets"), "value");
                presets && presets->is_object()) {
                for (const auto& preset : presets->items()) {
                    const nlohmann::json* file =
                        childOf(childOf(&preset.value(), "value"), "PresetFile");
                    if (file && file->is_string()) {
                        ref.presetUris.push_back(rootRelative(file->get<std::string>()));
                    }
                }
            }
            out.push_back(std::move(ref));
        }
    }
    return out;
}

AddonProjection buildAddonProjection(const GeometryData& morphedGeo,
                                     const std::vector<glm::vec3>& baseCage,
                                     const std::vector<FigureMesh>& meshes) {
    AddonProjection out;
    const std::vector<glm::vec3>& positions = morphedGeo.positions;

    // The morph deltas the followers must track (morphed − base cage). All-zero for an
    // unmorphed base figure, in which case the projection is skipped entirely.
    out.cageDeltas.assign(baseCage.size(), glm::vec3(0.0f));
    for (std::size_t i = 0; i < baseCage.size() && i < positions.size(); ++i) {
        out.cageDeltas[i] = positions[i] - baseCage[i];
        out.anyDelta = out.anyDelta || glm::dot(out.cageDeltas[i], out.cageDeltas[i]) > 1e-8f;
    }

    // Only VISIBLE zones contribute projection deltas. A stylized preset hides the stock
    // surfaces its addons replace (cutout 0) AND its morph typically stashes that hidden
    // geometry (shrinks the stock eyeballs into the head) — followers near the eye region
    // would sample those garbage deltas and land across the face. Clear shells (opacity
    // ~0.05) are excluded with them; the surrounding visible skin supplies sane deltas.
    out.eligibleCageVerts.assign(baseCage.size(), 0);
    std::unordered_map<std::string, float> zoneOpacity;
    for (const FigureMesh& m : meshes) {
        zoneOpacity[m.materialZone] = m.material.opacity;
    }
    for (const GeometryData::Face& f : morphedGeo.faces) {
        float opacity = 1.0f; // zones without a parsed material default to visible
        if (f.material >= 0 && f.material < static_cast<int>(morphedGeo.materialZones.size())) {
            const auto it = zoneOpacity.find(morphedGeo.materialZones[static_cast<std::size_t>(f.material)]);
            if (it != zoneOpacity.end()) {
                opacity = it->second;
            }
        }
        if (opacity <= 0.06f) {
            continue;
        }
        for (int c = 0; c < f.count; ++c) {
            if (f.v[static_cast<std::size_t>(c)] < out.eligibleCageVerts.size()) {
                out.eligibleCageVerts[f.v[static_cast<std::size_t>(c)]] = 1;
            }
        }
    }
    return out;
}

// Auto-follow (shape projection) for follower addons: a follower is authored against the BASE
// figure, but the character's morphs have moved that surface — a skin-tight follower must move
// with it or it hangs where the base surface used to be (fibermesh eyebrows floating in front of
// a morphed forehead). The format's host projects the parent's active morphs onto conformed
// followers at load; this approximates that projection per render vertex with the morph delta of
// the NEAREST PARENT BASE-CAGE VERTEX — the cage is dense (~16k vertices, sub-centimetre spacing
// on the face), so the quantization is invisible for surface-hugging followers. Every vertex is
// projected by ITS OWN nearest cage vertex: there is no notion of a strand here, so the tip of a
// long strand takes the delta of whatever skin lies nearest the tip, not its root's.
void followParentShape(FigureData& addon, const std::vector<glm::vec3>& baseCage,
                       const std::vector<glm::vec3>& cageDeltas,
                       const std::vector<uint8_t>& eligibleCageVerts) {
    if (baseCage.empty() || addon.meshes.empty()) {
        return;
    }
    // Uniform spatial hash over the base cage for nearest-vertex queries. Only ELIGIBLE vertices
    // enter the grid: the caller excludes hidden zones, whose morph deltas are garbage for
    // projection (a stylized preset stashes the stock surfaces it hides — e.g. shrinks the hidden
    // standard eyeballs into the head — and a follower sampling those deltas is thrown off the
    // face; observed, not hypothetical).
    constexpr float kCell = 2.0f; // native cm; a face-region cell holds a handful of cage verts
    glm::vec3 lo = baseCage[0];
    for (const glm::vec3& p : baseCage) {
        lo = glm::min(lo, p);
    }
    // Cell-coordinate hash. Shifted as UNSIGNED: query points (follower vertices) can lie below
    // the cage's min corner, making cell coords negative, and left-shifting a negative signed
    // value is undefined behavior in C++17. Unsigned conversion + shift is fully defined.
    const auto cellKeyOf = [](const glm::ivec3& c) {
        return (static_cast<uint64_t>(c.x) << 42) ^ (static_cast<uint64_t>(c.y) << 21) ^
               static_cast<uint64_t>(c.z);
    };
    const auto cellOf = [&](const glm::vec3& p) {
        return glm::ivec3(glm::floor((p - lo) / kCell));
    };
    std::unordered_map<uint64_t, std::vector<uint32_t>> grid;
    for (uint32_t i = 0; i < baseCage.size(); ++i) {
        if (eligibleCageVerts.empty() || eligibleCageVerts[i]) {
            grid[cellKeyOf(cellOf(baseCage[i]))].push_back(i);
        }
    }
    if (grid.empty()) {
        return;
    }
    const auto nearestDelta = [&](const glm::vec3& p) -> glm::vec3 {
        const glm::ivec3 center = cellOf(p);
        float best = std::numeric_limits<float>::max();
        uint32_t bestIndex = 0;
        bool found = false;
        // Scans one cell, keeping the closest eligible vertex seen so far.
        const auto scanCell = [&](const glm::ivec3& c) {
            const auto it = grid.find(cellKeyOf(c));
            if (it == grid.end()) {
                return;
            }
            for (const uint32_t i : it->second) {
                const glm::vec3 d = baseCage[i] - p;
                const float dist2 = glm::dot(d, d);
                if (dist2 < best) {
                    best = dist2;
                    bestIndex = i;
                    found = true;
                }
            }
        };
        // Scans the cells whose largest offset from the center is exactly @p radius — the cube
        // of that radius less the cube inside it, which earlier radii covered — in the cube's
        // own order (z, then y, then x: the order decides which of two equally near vertices is
        // kept). A row that lies on one of the shell's four z / y faces is scanned whole; any
        // other row touches the shell at its two ends only, so the walk steps through the
        // shell's cells and no others (it used to step through the whole cube and skip the
        // inside: about 35 million steps for a vertex with nothing within 64 cells).
        const auto scanShell = [&](int radius) {
            for (int dz = -radius; dz <= radius; ++dz) {
                for (int dy = -radius; dy <= radius; ++dy) {
                    if (std::abs(dz) == radius || std::abs(dy) == radius) {
                        for (int dx = -radius; dx <= radius; ++dx) {
                            scanCell(center + glm::ivec3(dx, dy, dz));
                        }
                    } else {
                        scanCell(center + glm::ivec3(-radius, dy, dz));
                        scanCell(center + glm::ivec3(radius, dy, dz));
                    }
                }
            }
        };
        // Expand the search shell-by-shell until a candidate appears. Radius 1 scans the full
        // 3^3 cube (center included); each later radius scans only its new outer shell — the
        // inner cells were covered by earlier radii.
        for (int radius = 1; radius <= 64 && !found; ++radius) {
            if (radius == 1) {
                for (int dz = -1; dz <= 1; ++dz) {
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            scanCell(center + glm::ivec3(dx, dy, dz));
                        }
                    }
                }
            } else {
                scanShell(radius);
            }
            if (found) {
                // One explicit safety shell at radius+1: the first hit may sit just inside its
                // cell's far boundary, so a vertex one shell further out (but spatially nearer)
                // could still beat it — scan that shell before accepting the result. An
                // APPROXIMATION of the nearest, not a guarantee: a hit in the corner of shell r
                // can lie (r+1)·√3 cells away while shell r+2 begins (r+1) cells away. On a dense
                // cage the first hit comes at radius 1 and the difference is a neighbouring
                // vertex's delta.
                scanShell(radius + 1);
                break;
            }
        }
        return found ? cageDeltas[bestIndex] : glm::vec3(0.0f);
    };
    for (FigureMesh& mesh : addon.meshes) {
        parallelFor(static_cast<int>(mesh.vertices.size()), [&](int vi) {
            Vertex& v = mesh.vertices[static_cast<std::size_t>(vi)];
            v.pos += nearestDelta(v.pos);
        });
    }
}

namespace {

/// A/B lever: a fitted wearable follows her shape by its NEAREST cage vertex alone, as a follower
/// does and as it did at first (POSESTUDIO_WEARABLE_FOLLOW_NEAREST; followWearableShape's note).
const bool kWearableFollowNearest = envSet("POSESTUDIO_WEARABLE_FOLLOW_NEAREST");

/// A/B lever: a wearable is fitted by the follow alone, with no clearance kept (POSESTUDIO_WEARABLE_NO_CLEARANCE).
const bool kWearableNoClearance = envSet("POSESTUDIO_WEARABLE_NO_CLEARANCE");
/// POSESTUDIO_WEARABLE_FIT_TRACE=1 prints, per zone, what the clearance keep found and moved.
const bool kWearableFitTrace = envSet("POSESTUDIO_WEARABLE_FIT_TRACE");

/// THE KEEP'S REACH (native cm): a vertex further than this from her skin, as modelled, keeps the
/// follow's place — out there the follow's reach is wide and a strand's own collision keeps it
/// off her; the cap, the roots and the hair lying on her are within it. Also the search's limit.
constexpr float kClearanceReach = 4.0f;
/// The cells her triangles are kept in (native cm).
constexpr float kSurfaceCell = 1.0f;

/// Her skin as triangles in cells, with a vertex normal per welded vertex: the signed distance of
/// a point to it, and the surface's own normal at the nearest point (for the sign, and the way
/// out). The sign is the interpolated vertex normal's: continuous across the triangles' edges,
/// where a face normal alone is ambiguous at a crease.
struct SkinSurface {
    const std::vector<glm::vec3>& pos;
    const std::vector<uint32_t>&  tris;
    std::vector<glm::vec3>        normal; ///< per vertex, unit (area-weighted faces)
    std::vector<glm::vec3>        lo, hi;  ///< per triangle box
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells;

    SkinSurface(const std::vector<glm::vec3>& positions, const std::vector<uint32_t>& triangles,
                const std::vector<glm::vec3>* orientLike)
        : pos(positions), tris(triangles) {
        normal.assign(pos.size(), glm::vec3(0.0f));
        const std::size_t count = tris.size() / 3;
        lo.resize(count);
        hi.resize(count);
        for (std::size_t t = 0; t < count; ++t) {
            const glm::vec3& a = pos[tris[3 * t]];
            const glm::vec3& b = pos[tris[3 * t + 1]];
            const glm::vec3& c = pos[tris[3 * t + 2]];
            glm::vec3 n = glm::cross(b - a, c - a); // area-weighted
            if (orientLike != nullptr) {
                // (The base surface's faces are turned as her morphed surface's normals say: the
                // same triangles, a little moved, so the two never disagree by much.)
                const glm::vec3 ref = (*orientLike)[tris[3 * t]] + (*orientLike)[tris[3 * t + 1]] + (*orientLike)[tris[3 * t + 2]];
                if (glm::dot(n, ref) < 0.0f) {
                    n = -n;
                }
            }
            normal[tris[3 * t]] += n;
            normal[tris[3 * t + 1]] += n;
            normal[tris[3 * t + 2]] += n;
            lo[t] = glm::min(a, glm::min(b, c));
            hi[t] = glm::max(a, glm::max(b, c));
            for (int x = cellOf(lo[t].x); x <= cellOf(hi[t].x); ++x) {
                for (int y = cellOf(lo[t].y); y <= cellOf(hi[t].y); ++y) {
                    for (int z = cellOf(lo[t].z); z <= cellOf(hi[t].z); ++z) {
                        cells[key(x, y, z)].push_back(static_cast<uint32_t>(t));
                    }
                }
            }
        }
        for (glm::vec3& n : normal) {
            const float len = glm::length(n);
            n = len > 1e-20f ? n / len : glm::vec3(0.0f, 1.0f, 0.0f);
        }
    }

    static int cellOf(float x) { return static_cast<int>(std::floor(x / kSurfaceCell)); }
    static uint64_t key(int x, int y, int z) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(x + 0x100000)) << 42) ^
               (static_cast<uint64_t>(static_cast<uint32_t>(y + 0x100000)) << 21) ^
               static_cast<uint64_t>(static_cast<uint32_t>(z + 0x100000));
    }

    /// The closest point of triangle (a, b, c) to p, with its barycentric weights (Ericson).
    static glm::vec3 closestOnTriangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                                       const glm::vec3& p, glm::vec3& bary) {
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

    struct Reading {
        bool      found = false;
        float     signedDistance = 0.0f; ///< + outside her skin, − inside: the height over the spot along its normal
        glm::vec3 normal{0.0f};          ///< the surface's own at the nearest point, unit
        uint32_t  triangle = 0;          ///< the spot: the nearest triangle ...
        glm::vec3 bary{0.0f};            ///< ... and the nearest point's weights on its corners
    };

    /// The SAME SPOT on this surface: the point of @p triangle at @p bary and the interpolated
    /// normal there — where a spot of the base figure's skin stands on hers.
    void spot(uint32_t triangle, const glm::vec3& bary, glm::vec3& point, glm::vec3& unitNormal) const {
        const uint32_t a = tris[3 * triangle], b = tris[3 * triangle + 1], c = tris[3 * triangle + 2];
        point = bary.x * pos[a] + bary.y * pos[b] + bary.z * pos[c];
        glm::vec3   n = bary.x * normal[a] + bary.y * normal[b] + bary.z * normal[c];
        const float len = glm::length(n);
        unitNormal = len > 1e-12f ? n / len : normal[a];
    }

    /// The nearest point of the surface to @p p within kClearanceReach: its signed distance and
    /// the normal there. The cells are visited ring by ring, and the search ends once no unvisited
    /// cell can hold a nearer point (a cell in ring r + 1 is a whole r cells away).
    Reading read(const glm::vec3& p) const {
        Reading  out;
        float    best = std::numeric_limits<float>::max();
        uint32_t bestTri = 0;
        glm::vec3 bestBary(0.0f), bestPoint(0.0f);
        const int cx = cellOf(p.x), cy = cellOf(p.y), cz = cellOf(p.z);
        const int rings = static_cast<int>(std::ceil(kClearanceReach / kSurfaceCell));
        for (int r = 0; r <= rings; ++r) {
            if (best <= static_cast<float>(r) * kSurfaceCell) {
                break; // nothing unvisited can be nearer
            }
            for (int x = cx - r; x <= cx + r; ++x) {
                for (int y = cy - r; y <= cy + r; ++y) {
                    for (int z = cz - r; z <= cz + r; ++z) {
                        if (std::max(std::abs(x - cx), std::max(std::abs(y - cy), std::abs(z - cz))) != r) {
                            continue; // (the ring's shell alone)
                        }
                        const auto it = cells.find(key(x, y, z));
                        if (it == cells.end()) {
                            continue;
                        }
                        for (const uint32_t t : it->second) {
                            // (A triangle whose box stands further than the best so far cannot win.)
                            const glm::vec3 gap = glm::max(lo[t] - p, glm::max(p - hi[t], glm::vec3(0.0f)));
                            if (glm::dot(gap, gap) >= best * best) {
                                continue;
                            }
                            glm::vec3       bary;
                            const glm::vec3 q = closestOnTriangle(pos[tris[3 * t]], pos[tris[3 * t + 1]], pos[tris[3 * t + 2]], p, bary);
                            const float     d = glm::length(q - p);
                            if (d < best) {
                                best = d;
                                bestTri = t;
                                bestBary = bary;
                                bestPoint = q;
                            }
                        }
                    }
                }
            }
        }
        if (best > kClearanceReach) {
            return out;
        }
        glm::vec3 n = bestBary.x * normal[tris[3 * bestTri]] + bestBary.y * normal[tris[3 * bestTri + 1]] + bestBary.z * normal[tris[3 * bestTri + 2]];
        const float len = glm::length(n);
        if (len < 1e-12f) {
            return out;
        }
        n /= len;
        out.found = true;
        out.normal = n;
        out.signedDistance = glm::dot(p - bestPoint, n);
        out.triangle = bestTri;
        out.bary = bestBary;
        return out;
    }
};


/// THE SMOOTH FOLLOW'S REACH (native cm): a point's shift is the weighted mean of the cage vertices
/// within kFollowSpread times its distance from the nearest one, plus kFollowLeast — a centimetre
/// and a half on the skin itself (two or three cage vertices on a head), wider the further off the
/// skin the point stands, where "the nearest vertex" changes most from point to point; no wider
/// than kFollowMost — except that the reach always takes in the nearest vertex with a little to
/// spare (kFollowBeyond times its distance, plus kFollowBeyondLeast), so there is no distance
/// from her at which a point stops following: capped outright, a point 16 cm off went with her
/// and one a millimetre further kept its place.
constexpr float kFollowLeast = 1.5f;
constexpr float kFollowSpread = 1.25f;
constexpr float kFollowMost = 16.0f;
constexpr float kFollowBeyond = 1.05f;
constexpr float kFollowBeyondLeast = 0.5f;
/// The cells the cage's vertices are kept in for it (native cm).
constexpr float kFollowCell = 2.0f;

/// The eligible cage vertices in a dense grid of cells over the cage's box, for two questions: how
/// far the nearest is from a point, and which lie within a reach of it.
struct CageCells {
    glm::vec3             lo{0.0f};
    glm::ivec3            n{1};
    std::vector<uint32_t> start; ///< (cells + 1: each cell's first entry in items)
    std::vector<uint32_t> items; ///< (cage vertex indices, cell by cell)

    CageCells(const std::vector<glm::vec3>& cage, const std::vector<uint8_t>& eligible) {
        glm::vec3 hi(0.0f);
        bool      any = false;
        for (std::size_t i = 0; i < cage.size(); ++i) {
            if (!eligible.empty() && !eligible[i]) {
                continue;
            }
            lo = any ? glm::min(lo, cage[i]) : cage[i];
            hi = any ? glm::max(hi, cage[i]) : cage[i];
            any = true;
        }
        if (!any) {
            return;
        }
        n = glm::max(glm::ivec3(glm::floor((hi - lo) / kFollowCell)) + 1, glm::ivec3(1));
        start.assign(static_cast<std::size_t>(n.x) * static_cast<std::size_t>(n.y) * static_cast<std::size_t>(n.z) + 1, 0);
        for (std::size_t i = 0; i < cage.size(); ++i) {
            if (eligible.empty() || eligible[i]) {
                ++start[index(cellOf(cage[i])) + 1];
            }
        }
        for (std::size_t c = 1; c < start.size(); ++c) {
            start[c] += start[c - 1];
        }
        items.resize(start.back());
        std::vector<uint32_t> next(start.begin(), start.end() - 1);
        for (std::size_t i = 0; i < cage.size(); ++i) {
            if (eligible.empty() || eligible[i]) {
                items[next[index(cellOf(cage[i]))]++] = static_cast<uint32_t>(i);
            }
        }
    }

    bool empty() const { return items.empty(); }
    /// The cell a point lies in, which may be outside the grid (a point beyond the cage's box).
    glm::ivec3 cellOf(const glm::vec3& p) const { return glm::ivec3(glm::floor((p - lo) / kFollowCell)); }
    std::size_t index(const glm::ivec3& c) const {
        return (static_cast<std::size_t>(c.z) * static_cast<std::size_t>(n.y) + static_cast<std::size_t>(c.y)) * static_cast<std::size_t>(n.x) +
               static_cast<std::size_t>(c.x);
    }

    /// Calls @p each(vertex) for every vertex in the cells within @p ring cells of @p centre (every
    /// axis), or — @p shellOnly — in the cells exactly that far.
    template <typename F> void visit(const glm::ivec3& centre, int ring, bool shellOnly, F&& each) const {
        const glm::ivec3 from = glm::max(centre - ring, glm::ivec3(0)), to = glm::min(centre + ring, n - 1);
        for (int z = from.z; z <= to.z; ++z) {
            for (int y = from.y; y <= to.y; ++y) {
                const bool face = std::abs(z - centre.z) == ring || std::abs(y - centre.y) == ring;
                for (int x = from.x; x <= to.x; ++x) {
                    if (shellOnly && !face && std::abs(x - centre.x) != ring) {
                        continue;
                    }
                    const std::size_t c = index(glm::ivec3(x, y, z));
                    for (uint32_t k = start[c]; k < start[c + 1]; ++k) {
                        each(items[k]);
                    }
                }
            }
        }
    }

    /// How far the nearest vertex is from @p p (exact: the rings go on until none nearer can come).
    float nearest(const std::vector<glm::vec3>& cage, const glm::vec3& p) const {
        const glm::ivec3 centre = cellOf(p);
        // (A point outside the box starts as many rings out as it stands outside it.)
        const glm::ivec3 outside = glm::max(glm::max(-centre, centre - (n - 1)), glm::ivec3(0));
        const int        first = std::max({outside.x, outside.y, outside.z});
        const int        last = first + std::max({n.x, n.y, n.z});
        float            best = std::numeric_limits<float>::max();
        for (int ring = first; ring <= last; ++ring) {
            // (A cell `ring` cells off holds nothing nearer than ring - 1 cells.)
            if (static_cast<float>(ring - 1) * kFollowCell > best) {
                break;
            }
            visit(centre, ring, ring > first, [&](uint32_t i) { best = std::min(best, glm::distance(cage[i], p)); });
        }
        return best;
    }
};

} // namespace

// THE SMOOTH FOLLOW — a wearable fitted onto a figure (hair) made to follow her shape.
//
// followParentShape gives every vertex the shift of its ONE nearest cage vertex. For what lies ON
// the skin (lashes, brows) that is right. Hair stands centimetres off it, and from there "the
// nearest vertex" is a different one for points a millimetre apart, with a shift of its own: a
// strand of a lock hanging by the neck of a character with a shape of her own came out RIPPLED —
// each of its points shifted a little differently — and parts of it were pushed under her skin.
//
// Here a point's shift is the weighted MEAN of the shifts of the cage vertices within a reach of it
// that grows with how far off the skin it stands (kFollowLeast, kFollowSpread), each weighted
// (1 - (r / reach)^2)^2 — nothing at the reach's edge, so the shift is a CONTINUOUS function of the
// place: neighbouring points of a strand move alike, and a strand keeps its line. On the skin the
// reach is a centimetre and a half: a cap follows the skull as before, to the cage's own detail.
void followWearableShape(FigureData& addon, const std::vector<glm::vec3>& baseCage,
                         const std::vector<glm::vec3>& cageDeltas,
                         const std::vector<uint8_t>& eligibleCageVerts,
                         const FitSurface* keepClearanceOf) {
    if (kWearableFollowNearest) {
        followParentShape(addon, baseCage, cageDeltas, eligibleCageVerts);
        return;
    }
    if (baseCage.empty() || addon.meshes.empty()) {
        return;
    }
    const CageCells cells(baseCage, eligibleCageVerts);
    if (cells.empty()) {
        return;
    }
    const auto shiftAt = [&](const glm::vec3& p) -> glm::vec3 {
        const float      nearest = cells.nearest(baseCage, p);
        const float      reach = std::max(std::min(kFollowSpread * nearest + kFollowLeast, kFollowMost), kFollowBeyond * nearest + kFollowBeyondLeast);
        const int        ring = static_cast<int>(std::ceil(reach / kFollowCell));
        glm::dvec3       sum(0.0);
        double           total = 0.0;
        cells.visit(cells.cellOf(p), ring, false, [&](uint32_t i) {
            const glm::vec3 d = baseCage[i] - p;
            const float     t = glm::dot(d, d) / (reach * reach);
            if (t < 1.0f) {
                const double w = static_cast<double>((1.0f - t) * (1.0f - t));
                sum += w * glm::dvec3(cageDeltas[i]);
                total += w;
            }
        });
        // (Nothing within the reach: there is no such point — the reach takes in the nearest.)
        return total > 1.0e-12 ? glm::vec3(sum / total) : glm::vec3(0.0f);
    };
    // THE CLEARANCE KEPT (the header): her skin as two sets of positions over one set of triangles,
    // her render surface welded by subdivided-cage vertex — as the base figure's, and as hers — so
    // a vertex's modelled clearance and its clearance now are measured alike, and the push is along
    // her skin's own normal at the nearest point: out of a crease, never across it.
    const bool keep = !kWearableNoClearance && keepClearanceOf != nullptr && !keepClearanceOf->empty() &&
                      keepClearanceOf->morphed.size() == keepClearanceOf->base.size();
    std::unique_ptr<SkinSurface> now, modelled;
    if (keep) {
        now = std::make_unique<SkinSurface>(keepClearanceOf->morphed, keepClearanceOf->triangles, nullptr);
        modelled = std::make_unique<SkinSurface>(keepClearanceOf->base, keepClearanceOf->triangles, &now->normal);
    }
    for (FigureMesh& mesh : addon.meshes) {
        std::vector<float> pushed(keep && kWearableFitTrace ? mesh.vertices.size() : 0, 0.0f);
        std::vector<float> deficit(keep && kWearableFitTrace ? mesh.vertices.size() : 0, 0.0f);
        parallelFor(static_cast<int>(mesh.vertices.size()), [&](int vi) {
            Vertex& v = mesh.vertices[static_cast<std::size_t>(vi)];
            // (Read where it was MODELLED, before it moves.)
            const SkinSurface::Reading was = keep ? modelled->read(v.pos) : SkinSurface::Reading{};
            v.pos += shiftAt(v.pos);
            if (!was.found) {
                return; // no clearance to keep: modelled out of reach of the skin
            }
            // The spot of skin the vertex was modelled over, where HER skin has it: the vertex's
            // height over it now, along its normal, against its modelled height. One reading of
            // one spot — read against the nearest point of each surface in turn, the two heights
            // carried the triangulation's own scallop (a smooth card over facets) at different
            // places, and the push varied a tenth of a millimetre from vertex to vertex: a card
            // lying on the forehead came out faintly rumpled (the rounding cut it a fifth more).
            glm::vec3 spotNow, normalNow;
            now->spot(was.triangle, was.bary, spotNow, normalNow);
            const float short_ = was.signedDistance - glm::dot(v.pos - spotNow, normalNow);
            if (!deficit.empty()) {
                deficit[static_cast<std::size_t>(vi)] = short_;
            }
            if (short_ <= 0.0f) {
                return; // as clear as modelled, or clearer
            }
            v.pos += normalNow * short_;
            if (!pushed.empty()) {
                pushed[static_cast<std::size_t>(vi)] = short_;
            }
        });
        if (!pushed.empty()) {
            std::size_t moved = 0;
            double      sum = 0.0;
            float       most = 0.0f, deepest = 0.0f;
            for (std::size_t i = 0; i < pushed.size(); ++i) {
                deepest = std::max(deepest, deficit[i]);
                if (pushed[i] > 0.0f) {
                    ++moved;
                    sum += pushed[i];
                    most = std::max(most, pushed[i]);
                }
            }
            std::fprintf(stderr, "[wearable] %s: %zu of %zu vertices came nearer her skin than modelled, pushed out %.2f mm on average, %.2f at most\n",
                         mesh.materialZone.c_str(), moved, mesh.vertices.size(), moved ? 10.0 * sum / static_cast<double>(moved) : 0.0,
                         static_cast<double>(10.0f * most));
        }
    }
}

// Merges a follower figure (an addon: anime eyeballs, lashes, …) into the parent's FigureData.
//
// The geometry is kept EXACTLY where the vendor authored it — no re-fitting. A post-load character
// addon ships pre-fitted to the character its preset dials (the format's addon-loader script just
// loads and parents it; there is no auto-fit step to replicate), so the authored rest positions ARE
// the right ones. Do not "correct" them by snapping to the parent's joints: these rigs deliberately
// place bones away from the base figure's (a flat anime eye pivots from deep inside the head so it
// can slide across the face like a curved screen) — re-fitting by joint deltas shoved the eyes off
// the face. At bind pose the skin matrices are identity, so authored positions render as authored.
//
// The skeleton is merged by NAME: shared bones resolve to the parent's (so the follower tracks the
// figure's pose), and follower-only bones (e.g. extra lens joints) are appended as-is. Pose-time
// caveat: a shared bone uses the PARENT's pivot, not the follower's own — fine at rest, and close
// enough for a first pass at posed attachments.
//
// "Name" is the node's `name` FIELD (FigureBone::nodeName), not its id: one figure generation's
// base file renames thirty ids away from the bones' names, and its followers use the names. Matched
// by id, a whole generation's eyelash follower failed to find twelve of its bones and they were
// APPENDED as follower-only: an invisible second spine (upper abdomen to upper neck, five bones
// with no limits) hanging off the figure's lower abdomen plus six face bones — pickable, riding
// the lower abdomen rigidly while the real spine bent away from them, and splitting the trunk's
// mass share in the balance model. An id match is the fallback, for a bone without a name match.
void mergeAddonFigure(FigureData& parent, FigureData&& addon) {
    if (addon.meshes.empty()) {
        return;
    }
    std::unordered_map<std::string, int> parentIndexByName; // by the node's `name` (see above)
    std::unordered_map<std::string, int> parentIndexById;
    for (int i = 0; i < static_cast<int>(parent.bones.size()); ++i) {
        const FigureBone& bone = parent.bones[i];
        parentIndexByName.emplace(bone.nodeName.empty() ? bone.name : bone.nodeName, i);
        parentIndexById.emplace(bone.name, i);
    }

    const int addonBoneCount = static_cast<int>(addon.bones.size());
    std::vector<int> mergedIndex(addonBoneCount, -1);
    // First pass: bones the parent already has resolve to the parent's own.
    for (int i = 0; i < addonBoneCount; ++i) {
        const FigureBone& bone = addon.bones[i];
        const auto byName = parentIndexByName.find(bone.nodeName.empty() ? bone.name : bone.nodeName);
        if (byName != parentIndexByName.end()) {
            mergedIndex[i] = byName->second;
            continue;
        }
        const auto byId = parentIndexById.find(bone.name);
        if (byId != parentIndexById.end()) {
            mergedIndex[i] = byId->second;
        }
    }
    // Second pass: append the follower-only bones in the addon's order, assigning every one its
    // merged slot before any parent link is resolved. The addon's list is PARENTS FIRST
    // (parseSkeleton sees to it), and that order survives the append — an appended bone's parent
    // is either one of the figure's own bones, all of which lie below the first appended slot, or
    // a follower-only bone appended before it — so the merged list keeps the engine's contract.
    std::vector<int> appended; // merged indices of the appended bones (parents still addon-space)
    for (int i = 0; i < addonBoneCount; ++i) {
        if (mergedIndex[i] >= 0) {
            continue;
        }
        mergedIndex[i] = static_cast<int>(parent.bones.size());
        appended.push_back(mergedIndex[i]);
        parent.bones.push_back(addon.bones[i]);
    }
    // Third pass: with every slot known, remap the appended bones' parent links into the merged
    // skeleton (-1 stays the root; an out-of-range index degrades to the root rather than UB).
    for (const int mergedIdx : appended) {
        const int p = parent.bones[mergedIdx].parent;
        parent.bones[mergedIdx].parent = (p >= 0 && p < addonBoneCount) ? mergedIndex[p] : -1;
    }

    // Keep the follower's render vertices out of the parent correctives' base-vertex space
    // (corrective deltas index base vertices; a colliding index would let a parent corrective
    // deform the follower on the GPU). The offset is the parent's whole CAGE size, not the highest
    // index its meshes happen to reference: a corrective can carry a delta on a cage vertex no
    // face uses (subdivision keeps such a vertex's delta verbatim), and that index sat above the
    // referenced maximum — where the first follower vertex used to land.
    const uint32_t baseVertexOffset = static_cast<uint32_t>(parent.baseVertexCount);

    for (FigureMesh& mesh : addon.meshes) {
        for (Vertex& v : mesh.vertices) {
            for (int s = 0; s < 4; ++s) {
                const int j = static_cast<int>(v.joints[s]);
                if (j < addonBoneCount) {
                    v.joints[s] = static_cast<uint32_t>(mergedIndex[j]); // remap into the merged skeleton
                }
            }
        }
        for (uint32_t& b : mesh.baseVertex) {
            b += baseVertexOffset;
        }
        parent.meshes.push_back(std::move(mesh));
    }
    // The merged space now spans the follower's cage too, so a further addon lands past it.
    parent.baseVertexCount += addon.baseVertexCount;
    parent.skipped.insert(parent.skipped.end(), addon.skipped.begin(), addon.skipped.end());
    // The follower's own correctives (rare, and addressed to ITS base cage) are dropped with `addon`:
    // their delta indices have no meaning in the merged base-vertex space.
}

} // namespace pose
