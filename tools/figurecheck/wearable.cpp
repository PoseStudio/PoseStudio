// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file wearable.cpp
 * @brief PoseStudioFigureCheck --wearable: a real figure and a real wearable fitted onto her
 *        through the real importer, and where her skin and the wearable's surface cross, zone by
 *        zone. See report.h.
 *
 * Two ways her skin shows through a wearable lying on it (a hair's cap), and the two are read
 * apart: (a) a VERTEX of the wearable inside her skin (the signed distance of the vertex to her
 * surface), and (b) a vertex of HER SKIN outside the wearable's surface where the wearable lies
 * over it (the signed distance of her vertex to the wearable's nearest triangle, along her own
 * normal) — the skin poking up between the wearable's vertices, which no reading of the
 * wearable's vertices alone can see. Native centimetres in, millimetres out. Her surface is what
 * is drawn of her at rest: her own opaque, unmasked zones as imported.
 */

#include "report.h"

#include "figureimporter.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace figurecheck {

namespace {

/// A triangle mesh in cells, for the nearest point within a reach (native cm).
struct Triangles {
    std::vector<glm::vec3> pos;
    std::vector<glm::vec3> nrm;
    std::vector<uint32_t>  tri;
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
    float                  cell = 0.5f;

    static uint64_t key(int x, int y, int z) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(x + 0x100000)) << 42) ^
               (static_cast<uint64_t>(static_cast<uint32_t>(y + 0x100000)) << 21) ^
               static_cast<uint64_t>(static_cast<uint32_t>(z + 0x100000));
    }
    int cellOf(float v) const { return static_cast<int>(std::floor(v / cell)); }

    void add(const pose::FigureMesh& m) {
        const uint32_t base = static_cast<uint32_t>(pos.size());
        for (const pose::Vertex& v : m.vertices) {
            pos.push_back(v.pos);
            nrm.push_back(v.normal);
        }
        for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
            tri.push_back(base + m.indices[i]);
            tri.push_back(base + m.indices[i + 1]);
            tri.push_back(base + m.indices[i + 2]);
        }
    }
    void index() {
        for (uint32_t t = 0; t * 3 + 2 < tri.size(); ++t) {
            const glm::vec3 a = pos[tri[3 * t]], b = pos[tri[3 * t + 1]], c = pos[tri[3 * t + 2]];
            const glm::vec3 lo = glm::min(a, glm::min(b, c)), hi = glm::max(a, glm::max(b, c));
            for (int x = cellOf(lo.x); x <= cellOf(hi.x); ++x)
                for (int y = cellOf(lo.y); y <= cellOf(hi.y); ++y)
                    for (int z = cellOf(lo.z); z <= cellOf(hi.z); ++z) cells[key(x, y, z)].push_back(t);
        }
    }

    static glm::vec3 closest(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& p, glm::vec3& bary) {
        const glm::vec3 ab = b - a, ac = c - a, ap = p - a;
        const float d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
        if (d1 <= 0.0f && d2 <= 0.0f) { bary = {1, 0, 0}; return a; }
        const glm::vec3 bp = p - b;
        const float d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
        if (d3 >= 0.0f && d4 <= d3) { bary = {0, 1, 0}; return b; }
        const float vc = d1 * d4 - d3 * d2;
        if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) { const float v = d1 / (d1 - d3); bary = {1 - v, v, 0}; return a + v * ab; }
        const glm::vec3 cp = p - c;
        const float d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
        if (d6 >= 0.0f && d5 <= d6) { bary = {0, 0, 1}; return c; }
        const float vb = d5 * d2 - d1 * d6;
        if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) { const float w = d2 / (d2 - d6); bary = {1 - w, 0, w}; return a + w * ac; }
        const float va = d3 * d6 - d5 * d4;
        if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
            const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
            bary = {0, 1 - w, w};
            return b + w * (c - b);
        }
        const float den = 1.0f / (va + vb + vc), v = vb * den, w = vc * den;
        bary = {1 - v - w, v, w};
        return a + ab * v + ac * w;
    }

    struct Hit {
        bool      found = false;
        float     dist = 0.0f;
        glm::vec3 point{0.0f}, normal{0.0f}, bary{0.0f};
        uint32_t  tri = 0;
    };
    Hit nearest(const glm::vec3& p, float reach) const {
        Hit h;
        float best = reach;
        const int r = static_cast<int>(std::ceil(reach / cell));
        const int cx = cellOf(p.x), cy = cellOf(p.y), cz = cellOf(p.z);
        for (int x = cx - r; x <= cx + r; ++x)
            for (int y = cy - r; y <= cy + r; ++y)
                for (int z = cz - r; z <= cz + r; ++z) {
                    const auto it = cells.find(key(x, y, z));
                    if (it == cells.end()) continue;
                    for (const uint32_t t : it->second) {
                        glm::vec3 bary;
                        const glm::vec3 q = closest(pos[tri[3 * t]], pos[tri[3 * t + 1]], pos[tri[3 * t + 2]], p, bary);
                        const float d = glm::length(q - p);
                        if (d < best) {
                            best = d;
                            h.found = true;
                            h.dist = d;
                            h.point = q;
                            h.bary = bary;
                            h.tri = t;
                        }
                    }
                }
        if (h.found) {
            const glm::vec3 n = h.bary.x * nrm[tri[3 * h.tri]] + h.bary.y * nrm[tri[3 * h.tri + 1]] + h.bary.z * nrm[tri[3 * h.tri + 2]];
            const float     len = glm::length(n);
            h.normal = len > 1e-12f ? n / len : glm::vec3(0, 1, 0);
        }
        return h;
    }
};

} // namespace

int wearable(const std::string& figurePreset, const std::string& wearablePreset, std::vector<std::string> roots) {
    if (roots.empty()) {
        const std::string root = pose::FigureImporter::contentRootOf(figurePreset);
        if (!root.empty()) roots.push_back(root);
    }
    pose::FigureData fig, hair;
    try {
        fig = pose::FigureImporter().load(figurePreset, roots);
        if (!fig.fitBasis) {
            std::printf("FAILED the figure keeps no fit basis\n");
            return 1;
        }
        hair = pose::FigureImporter().loadWearable(wearablePreset, roots, *fig.fitBasis);
    } catch (const std::exception& e) {
        std::printf("FAILED %s\n", e.what());
        return 1;
    }
    Triangles skin;
    for (const pose::FigureMesh& m : fig.meshes) {
        if (m.figureNode != fig.figureNodeId || m.material.opacity <= 0.06f || !m.material.opacityMapPath.empty()) continue;
        skin.add(m);
    }
    skin.index();
    std::printf("her skin: %zu vertices, %zu triangles; morphed %d\n", skin.pos.size(), skin.tri.size() / 3,
                fig.fitBasis->anyDelta ? 1 : 0);
    constexpr float kReach = 1.0f; // cm
    for (const pose::FigureMesh& z : hair.meshes) {
        // (a) the zone's vertices against her skin
        std::size_t near3 = 0, near10 = 0, inside = 0, under01 = 0;
        float       deepest = 0.0f;
        for (const pose::Vertex& v : z.vertices) {
            const Triangles::Hit h = skin.nearest(v.pos, kReach);
            if (!h.found) continue;
            ++near10; // (within kReach of her skin, either side)
            const float d = glm::dot(v.pos - h.point, h.normal); // + outside her skin
            if (d < 0.3f) ++near3;
            if (d < 0.0f) { ++inside; deepest = std::min(deepest, d); }
            if (d < 0.01f) ++under01;
        }
        // (b) her vertices against the zone's surface, where it lies over them
        Triangles zone;
        zone.add(z);
        zone.index();
        std::size_t over = 0, poke = 0, touch = 0;
        float       poked = 0.0f;
        for (std::size_t i = 0; i < skin.pos.size(); ++i) {
            const Triangles::Hit h = zone.nearest(skin.pos[i], 0.8f);
            if (!h.found) continue;
            const glm::vec3 b = h.bary;
            if (b.x < 1e-4f || b.y < 1e-4f || b.z < 1e-4f) continue; // (past the zone's edge)
            ++over;
            const float d = glm::dot(skin.pos[i] - h.point, skin.nrm[i]); // + her skin outside the zone
            if (d > 0.0f) {
                ++poke;
                poked = std::max(poked, d);
                if (std::getenv("FIGURECHECK_POKES") != nullptr) {
                    const float facing = std::fabs(glm::dot(h.normal, skin.nrm[i]));
                    std::printf("    poke %s %.3f mm facing %.2f at %.2f %.2f %.2f\n", z.materialZone.c_str(),
                                static_cast<double>(10.0f * d), static_cast<double>(facing),
                                static_cast<double>(skin.pos[i].x), static_cast<double>(skin.pos[i].y), static_cast<double>(skin.pos[i].z));
                }
            }
            if (d > -0.01f) ++touch;
        }
        std::printf("zone %-12s verts %7zu  within 1cm %6.1f%%  within 3mm %6.1f%%  inside her %6zu (deepest %.2f mm) <0.1mm %6zu | "
                    "her verts under it %6zu poke through %5zu (most %.2f mm) within 0.1mm %5zu\n",
                    z.materialZone.c_str(), z.vertices.size(),
                    z.vertices.empty() ? 0.0 : 100.0 * static_cast<double>(near10) / static_cast<double>(z.vertices.size()),
                    z.vertices.empty() ? 0.0 : 100.0 * static_cast<double>(near3) / static_cast<double>(z.vertices.size()),
                    inside, static_cast<double>(10.0f * deepest), under01, over, poke,
                    static_cast<double>(10.0f * poked), touch);
    }
    return 0;
}

} // namespace figurecheck
