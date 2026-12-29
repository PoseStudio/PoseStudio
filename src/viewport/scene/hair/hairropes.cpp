// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairropes.cpp
 * @brief THE HAIR, ROPES: the chains of a fitted hairstyle's own bones that carry a braid. See
 *        hairropes.h. Qt-free (std + GLM).
 *
 * findRopeChains, in order:
 *   ownChains    the unbranched chains of the hair's own bones: a chain begins at an own bone whose
 *                parent is the figure's, or has other own children beside it, and runs on while
 *                each bone has one own child;
 *   carried      per chain the vertices its bones carry most (their heaviest bone is one of its),
 *                and the zone that holds most of them;
 *   the line     its joints, and on past the last along the way the chain ends as far as the last
 *                bone's vertices reach (a braid's last bone carries its end and its tuft);
 *   the test     hairropes.h's.
 */

#include "hairropes.h"

#include "envlever.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <unordered_map>

namespace pose::hair {

namespace {

/// POSESTUDIO_HAIR_ROPE_TRACE=1 prints every chain of the hair's own bones as the test reads it.
const bool kRopeTrace = pose::envSet("POSESTUDIO_HAIR_ROPE_TRACE");

// --- The numbers (m, at the reference's size) ---------------------------------------------------
// Read on a library of hairstyles: a braid's chains run 28 bones over half a metre with nine
// tenths of their hair within 8 mm of the line; posing handles carry sheets 5 to 12 cm wide on one
// to four bones; a loose pigtail's ten bones a tail 2.1 to 2.4 cm about them; a fringe's two bones
// 1.3 to 2.2 cm over a hand's length.

/// A rope's chain has at least this many bones (a fringe's two are a handle, not a rope) ...
constexpr std::size_t kRopeLeastBones = 3;
/// ... is at least this long ...
const float kRopeLeastLength = pose::envOr("POSESTUDIO_HAIR_ROPE_LEAST_LENGTH", 0.15f);
/// ... and carries at least this many vertices.
constexpr int kRopeLeastVertices = 24;
/// Nine tenths of what a rope's chain carries lie within this of its line ...
const float kRopeThin = pose::envOr("POSESTUDIO_HAIR_ROPE_THIN", 0.015f);
/// ... or within this, where the chain or its zone is named for a braid.
const float kRopeThinNamed = pose::envOr("POSESTUDIO_HAIR_ROPE_THIN_NAMED", 0.045f);
/// A rope is at least this many times as long as that radius.
constexpr float kRopeSlender = 6.0f;

/// The distance from @p p to the polyline @p line (two points or more).
float distanceToLine(const std::vector<glm::vec3>& line, const glm::vec3& p) {
    float best = std::numeric_limits<float>::max();
    for (std::size_t k = 0; k + 1 < line.size(); ++k) {
        const glm::vec3 d = line[k + 1] - line[k];
        const float     len2 = glm::dot(d, d);
        const float     f = len2 > 1.0e-12f ? std::clamp(glm::dot(p - line[k], d) / len2, 0.0f, 1.0f) : 0.0f;
        const glm::vec3 off = p - (line[k] + f * d);
        best = std::min(best, glm::dot(off, off));
    }
    return std::sqrt(best);
}

/// The bone the four bones @p bones are weighted most to (@p weights), or -1.
int heaviestBone(const glm::uvec4& bones, const glm::vec4& weights) {
    int   best = -1;
    float most = 0.0f;
    for (int k = 0; k < 4; ++k) {
        if (weights[k] > most) {
            most = weights[k];
            best = static_cast<int>(bones[k]);
        }
    }
    return best;
}

} // namespace

std::vector<RopeChain> findRopeChains(const RopeInput& in) {
    std::vector<RopeChain> ropes;
    const std::size_t      boneCount = std::min({in.parent.size(), in.joint.size(), in.name.size()});
    if (in.firstOwn >= boneCount) {
        return ropes;
    }
    const float scale = std::max(0.25f, in.sizeScale);
    const auto  own = [&](int b) { return b >= 0 && static_cast<std::size_t>(b) >= in.firstOwn && static_cast<std::size_t>(b) < boneCount; };

    // The own bones' own children, and the unbranched chains.
    std::vector<std::vector<int>> children(boneCount);
    for (std::size_t b = in.firstOwn; b < boneCount; ++b) {
        if (own(in.parent[b])) {
            children[static_cast<std::size_t>(in.parent[b])].push_back(static_cast<int>(b));
        }
    }
    std::vector<std::vector<int>> chains;
    std::vector<int>              chainOf(boneCount, -1);
    for (std::size_t b = in.firstOwn; b < boneCount; ++b) {
        const int parent = in.parent[b];
        if (own(parent) && children[static_cast<std::size_t>(parent)].size() == 1) {
            continue; // (the next bone of its parent's chain)
        }
        std::vector<int> chain;
        for (int at = static_cast<int>(b);;) {
            chainOf[static_cast<std::size_t>(at)] = static_cast<int>(chains.size());
            chain.push_back(at);
            if (children[static_cast<std::size_t>(at)].size() != 1 || chain.size() > boneCount) {
                break;
            }
            at = children[static_cast<std::size_t>(at)].front();
        }
        chains.push_back(std::move(chain));
    }

    // What each chain carries: its vertices (zone and index), and how many of them each zone holds.
    struct Carried {
        std::vector<std::pair<int, int>> vertices; // (zone, vertex)
        std::unordered_map<int, int>     perZone;
    };
    std::vector<Carried> carried(chains.size());
    for (std::size_t m = 0; m < in.meshes.size(); ++m) {
        const MeshIn& mesh = in.meshes[m];
        if (mesh.positions == nullptr || mesh.bones == nullptr || mesh.weights == nullptr) {
            continue;
        }
        const std::size_t count = std::min({mesh.positions->size(), mesh.bones->size(), mesh.weights->size()});
        for (std::size_t v = 0; v < count; ++v) {
            const int bone = heaviestBone((*mesh.bones)[v], (*mesh.weights)[v]);
            if (!own(bone) || chainOf[static_cast<std::size_t>(bone)] < 0) {
                continue;
            }
            Carried& c = carried[static_cast<std::size_t>(chainOf[static_cast<std::size_t>(bone)])];
            c.vertices.emplace_back(static_cast<int>(m), static_cast<int>(v));
            ++c.perZone[static_cast<int>(m)];
        }
    }

    for (std::size_t c = 0; c < chains.size(); ++c) {
        const std::vector<int>& chain = chains[c];
        RopeChain               rope;
        rope.bones = chain;
        rope.vertices = static_cast<int>(carried[c].vertices.size());
        const char* why = nullptr;
        // Its name: a bone's, or the zone's that holds most of what it carries.
        for (const int b : chain) {
            rope.named = rope.named || nameIsBraid(in.name[static_cast<std::size_t>(b)]);
        }
        int most = -1, mostCount = 0;
        for (const auto& [zone, count] : carried[c].perZone) {
            if (count > mostCount || (count == mostCount && zone < most)) {
                most = zone;
                mostCount = count;
            }
        }
        if (most >= 0 && static_cast<std::size_t>(most) < in.meshNames.size()) {
            rope.named = rope.named || nameIsBraid(in.meshNames[static_cast<std::size_t>(most)]);
        }
        if (chain.size() < kRopeLeastBones) {
            why = "fewer than three bones";
        } else if (rope.vertices < kRopeLeastVertices) {
            why = "carries next to nothing";
        }
        if (why == nullptr) {
            // Its line: the joints, and on past the last as far as the last bone's vertices reach.
            std::vector<glm::vec3> line;
            for (const int b : chain) {
                line.push_back(in.joint[static_cast<std::size_t>(b)]);
            }
            const glm::vec3 end = line.back() - line[line.size() - 2];
            if (glm::length(end) > 1.0e-6f) {
                const glm::vec3 way = glm::normalize(end);
                float           reach = 0.0f;
                for (const auto& [zone, v] : carried[c].vertices) {
                    const MeshIn& mesh = in.meshes[static_cast<std::size_t>(zone)];
                    if (heaviestBone((*mesh.bones)[static_cast<std::size_t>(v)], (*mesh.weights)[static_cast<std::size_t>(v)]) == chain.back()) {
                        reach = std::max(reach, glm::dot((*mesh.positions)[static_cast<std::size_t>(v)] - line.back(), way));
                    }
                }
                if (reach > 0.0f) {
                    line.push_back(line.back() + way * reach);
                }
            }
            for (std::size_t k = 1; k < line.size(); ++k) {
                rope.length += glm::length(line[k] - line[k - 1]);
            }
            // How far what it carries stands from the line: the radius nine tenths lie within.
            std::vector<float> off;
            off.reserve(carried[c].vertices.size());
            for (const auto& [zone, v] : carried[c].vertices) {
                off.push_back(distanceToLine(line, (*in.meshes[static_cast<std::size_t>(zone)].positions)[static_cast<std::size_t>(v)]));
            }
            const std::size_t at = std::min(off.size() - 1, static_cast<std::size_t>(0.9 * static_cast<double>(off.size())));
            std::nth_element(off.begin(), off.begin() + static_cast<std::ptrdiff_t>(at), off.end());
            rope.radius = off[at];
            if (rope.length < kRopeLeastLength * scale) {
                why = "too short";
            } else if (rope.radius > (rope.named ? kRopeThinNamed : kRopeThin) * scale) {
                why = rope.named ? "too wide, even for a named braid" : "too wide (a sheet of hair on handles)";
            } else if (rope.length < kRopeSlender * rope.radius) {
                why = "not slender";
            }
        }
        if (kRopeTrace) {
            std::fprintf(stderr, "[hair-rope] chain %zu from %s: %zu bone(s), %d vertices, %.0f mm long, radius %.1f mm%s: %s\n", c,
                         in.name[static_cast<std::size_t>(chain.front())].c_str(), chain.size(), rope.vertices,
                         static_cast<double>(rope.length * 1000.0f), static_cast<double>(rope.radius * 1000.0f), rope.named ? ", named for a braid" : "",
                         why != nullptr ? why : "A ROPE");
        }
        if (why == nullptr) {
            ropes.push_back(std::move(rope));
        }
    }
    return ropes;
}

} // namespace pose::hair
