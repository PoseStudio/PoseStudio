// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairchains.cpp
 * @brief THE HAIR, step 5 (hair.h): hair a file hangs from CHAINS OF BONES of its own — a VRM
 *        avatar's spring bones — made into guides, a chain each, and the vertices the chains'
 *        bones carry bound to them. Qt-free (std + GLM).
 *
 * WHY A CHAIN AND NOT CARDS. An avatar made for real-time posing hangs its strands from bones its
 * artist placed — a ponytail's six, a twin tail's eight, a bang's two — and weighted each strand to
 * them by hand. That says more than any reading of the mesh can: the strand's line is the bones',
 * and which vertices hang from it is the weights'. Such hair is not read as cards (its strands are
 * mostly solid shells, not strips): each chain IS a guide, and moves as a card lock's does.
 *
 * guidesFromChains, in order:
 *   chainLines     each chain's line: its joints, and its tip — the file's, or where the last bone's
 *                  own vertices reach along it (a leaf bone the file marked no end for);
 *   chainGuide     a guide along the line, a node every spacing or a little less, held as a lock's
 *                  is (holdOnCranium: from the root while on the cranium; a chain under 8 cm whole),
 *                  numbered on after the cards' guides (addGuide);
 *   bindChainZone  each vertex of a chain zone that a chain's bones carry placed along that chain's
 *                  guide where the bones it is weighted to lie, and bound there (bindingOfTwo) for the
 *                  share the chain's bones have of it — the rest of it stays the head's (most of a
 *                  strand's root is weighted to the head as well); how far it stands across the
 *                  chain is gathered into its node's spread.
 */

#include "hairbuild.h"
#include "hairbuild_detail.h"

#include "envlever.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pose::hair::detail {

namespace {

/// POSESTUDIO_HAIR_CHAIN_TRACE=1 prints each chain as the step reads it: its bones, its line (the
/// file's tip or the one read off its vertices), its length, and the guide made of it, or why none.
const bool kChainTrace = pose::envSet("POSESTUDIO_HAIR_CHAIN_TRACE");

// --- The numbers ---------------------------------------------------------------------------------

/// A vertex hangs from a chain when the chain's bones carry at least this share of it; under it, it
/// keeps the skin its file gave it (a strand's root, the head's in all but a hair).
constexpr float kChainShareLeast = 0.02f;
/// What the chain's bones carry of a vertex at least this share of it counts in the chain's spread
/// (what keeps the strand, not only its line, off the floor and the body).
constexpr float kChainSpreadShare = 0.5f;
/// A tip read off a leaf bone's vertices is at least this far past its joint, or the chain has none
/// (m, at the reference's size).
constexpr float kLeastTipReach = 0.005f;

/// One chain's line: its points, root first (the joints, then the tip), and the arc length at each.
struct ChainLine {
    std::vector<glm::vec3> points;
    std::vector<float>     s;
    float                  length() const { return s.empty() ? 0.0f : s.back(); }
};

/// Which chain each bone is in, and where along it (its place in the chain's bones); a bone in two
/// chains (a VRM 0.x root that branches) is the first's.
using ChainOfBone = std::unordered_map<int, std::pair<int, int>>;

/// The bone the four bones @p bones are weighted most to (@p weights), or -1.
int dominantBone(const glm::uvec4& bones, const glm::vec4& weights) {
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

/// Each chain's LINE (@p in.chains): its joints, and where the file marked no end for its last bone,
/// a tip — the last bone carried on the way it points (from the joint before it; for a chain of one
/// bone, from the joint of the bone it hangs from) as far as the vertices it carries most reach along it.
std::vector<ChainLine> chainLines(const BuildInput& in, float scale) {
    std::vector<ChainLine>                 lines(in.chains.size());
    std::vector<glm::vec3>                 way(in.chains.size(), glm::vec3(0.0f));
    std::vector<float>                     reach(in.chains.size(), 0.0f);
    std::unordered_map<int, std::size_t>   tipless; // the last bone of a chain with no tip -> the chain
    for (std::size_t c = 0; c < in.chains.size(); ++c) {
        const ChainIn& chain = in.chains[c];
        if (chain.bones.empty() || chain.joints.size() != chain.bones.size()) {
            continue;
        }
        const glm::vec3 from = chain.joints.size() >= 2 ? chain.joints[chain.joints.size() - 2] : chain.above;
        const glm::vec3 d = chain.joints.back() - from;
        if (glm::length(d) > 1.0e-6f) {
            way[c] = glm::normalize(d);
            tipless.emplace(chain.bones.back(), c);
        }
    }
    if (!tipless.empty()) {
        for (const MeshIn& mesh : in.meshes) {
            if (mesh.bones == nullptr || mesh.weights == nullptr || mesh.positions == nullptr) {
                continue;
            }
            const std::size_t count = std::min({mesh.positions->size(), mesh.bones->size(), mesh.weights->size()});
            for (std::size_t v = 0; v < count; ++v) {
                const auto it = tipless.find(dominantBone((*mesh.bones)[v], (*mesh.weights)[v]));
                if (it != tipless.end()) {
                    const std::size_t c = it->second;
                    reach[c] = std::max(reach[c], glm::dot((*mesh.positions)[v] - in.chains[c].joints.back(), way[c]));
                }
            }
        }
    }
    for (std::size_t c = 0; c < in.chains.size(); ++c) {
        const ChainIn& chain = in.chains[c];
        ChainLine&     line = lines[c];
        line.points = chain.joints;
        if (chain.joints.size() == chain.bones.size() && !chain.joints.empty() && reach[c] >= kLeastTipReach * scale) {
            line.points.push_back(chain.joints.back() + way[c] * reach[c]);
        }
        line.s.assign(line.points.size(), 0.0f);
        for (std::size_t k = 1; k < line.points.size(); ++k) {
            line.s[k] = line.s[k - 1] + glm::length(line.points[k] - line.points[k - 1]);
        }
    }
    return lines;
}

/// The GUIDE of a chain's @p line: its nodes along it, a node every @p spacing or a little less, and
/// what of it is held (holdOnCranium: a chain shorter than 8 cm whole). False — no guide — for a line
/// of one point, or shorter than half a node's spacing.
bool chainGuide(const ChainLine& line, float spacing, float scale, const PointGrid& cranium, Guide& g) {
    const float length = line.length();
    if (line.points.size() < 2 || length < 0.5f * spacing) {
        return false;
    }
    const int nodes = std::max(2, static_cast<int>(std::ceil(length / spacing)) + 1);
    g.spacing = length / static_cast<float>(nodes - 1);
    g.rest.resize(static_cast<std::size_t>(nodes));
    for (int n = 0; n < nodes; ++n) {
        g.rest[static_cast<std::size_t>(n)] = placeAt(line.points, line.s, static_cast<float>(n) * g.spacing, false);
    }
    holdOnCranium(g, length, scale, cranium);
    return true;
}

/// One chain's share of a vertex: what its bones weigh of it, and the first and last of them along
/// the chain (their places in its bones).
struct ChainShare {
    int   chain = -1;
    float weight = 0.0f;
    int   first = 0;
    int   last = 0;
};

/// The two chains that carry most of a vertex weighted to @p bones by @p weights, with their shares,
/// the more first (a vertex between two strands is weighted to both); an empty share has chain -1.
std::pair<ChainShare, ChainShare> chainSharesOf(const glm::uvec4& bones, const glm::vec4& weights, const ChainOfBone& chainOfBone) {
    ChainShare shares[4];
    int        count = 0;
    for (int k = 0; k < 4; ++k) {
        if (weights[k] <= 0.0f) {
            continue;
        }
        const auto it = chainOfBone.find(static_cast<int>(bones[k]));
        if (it == chainOfBone.end()) {
            continue;
        }
        const int c = it->second.first;
        const int at = it->second.second;
        int       i = 0;
        while (i < count && shares[i].chain != c) {
            ++i;
        }
        if (i == count) {
            shares[count++] = ChainShare{c, 0.0f, at, at};
        }
        shares[i].weight += weights[k];
        shares[i].first = std::min(shares[i].first, at);
        shares[i].last = std::max(shares[i].last, at);
    }
    std::sort(shares, shares + count, [](const ChainShare& a, const ChainShare& b) { return a.weight > b.weight; });
    return {count > 0 ? shares[0] : ChainShare{}, count > 1 ? shares[1] : ChainShare{}};
}

/// Where along free guide @p g, in nodes, a vertex at @p p lies that @p share of its chain's bones
/// (along @p line) carry: the nearest place to it from the joint of the first of those bones to the
/// end of the last (the joint after it, or the tip), half a node either side. A line with fewer
/// points than its chain has bones (a file that gave some bones no joint) is read to its last point.
float placeOnChain(const Guide& g, const ChainLine& line, const ChainShare& share, const glm::vec3& p) {
    const int         segments = static_cast<int>(g.rest.size()) - 1;
    const std::size_t lastPoint = line.s.size() - 1; // a guide's line has two points or more
    const std::size_t startAt = std::min(static_cast<std::size_t>(share.first), lastPoint);
    const std::size_t endAt = std::min(static_cast<std::size_t>(share.last) + 1, lastPoint);
    const float       from = std::max(0.0f, line.s[startAt] / g.spacing - 0.5f);
    const float       to = std::min(static_cast<float>(segments), line.s[endAt] / g.spacing + 0.5f);
    return std::clamp(nearestOnGuide(g.rest, p, from, to), 0.0f, static_cast<float>(segments));
}

/// Binds the vertices of chain zone @p mesh (@p bindings, per vertex) to the guides of the chains
/// their bones are in (@p guideOfChain, -1: none), and gathers how far each stands across its chain
/// into @p spreadOf.
void bindChainZone(const MeshIn& mesh, const std::vector<ChainLine>& lines, const std::vector<int>& guideOfChain,
                   const ChainOfBone& chainOfBone, const SpreadDirections& dirs, const std::vector<char>* inLock,
                   std::vector<std::vector<SpreadAt>>& spreadOf, const Build& out, std::vector<Binding>& bindings) {
    const std::size_t count = std::min({mesh.positions->size(), mesh.bones->size(), mesh.weights->size(), bindings.size()});
    for (std::size_t v = 0; v < count; ++v) {
        if (inLock != nullptr && v < inLock->size() && (*inLock)[v] != 0) {
            continue; // (a card of a lock's, in a zone read as cards too: the cards' step bound it)
        }
        const auto [share, second] = chainSharesOf((*mesh.bones)[v], (*mesh.weights)[v], chainOfBone);
        if (share.chain < 0 || share.weight < kChainShareLeast) {
            continue; // (keeps its own skin)
        }
        const int gi = guideOfChain[static_cast<std::size_t>(share.chain)];
        if (gi < 0) {
            continue;
        }
        const Guide& g = out.guides[static_cast<std::size_t>(gi)];
        Binding&     b = bindings[v];
        if (!g.free()) {
            b.joint[0] = kBindToHead; // (a chain held whole rides the head, as a lock held whole does)
            b.weight[0] = 1.0f;
            continue;
        }
        const glm::vec3& p = (*mesh.positions)[v];
        const int        segments = static_cast<int>(g.rest.size()) - 1;
        const float      on = placeOnChain(g, lines[static_cast<std::size_t>(share.chain)], share, p);
        const int        seg = std::min(static_cast<int>(on), segments - 1);
        const float      f = on - static_cast<float>(seg);
        if (share.weight >= kChainSpreadShare) {
            std::vector<SpreadAt>& spread = spreadOf[static_cast<std::size_t>(gi)];
            if (spread.empty()) {
                spread.assign(g.rest.size(), noSpread());
            }
            const glm::vec3 o = acrossLock(g, seg, f, on, segments, p);
            SpreadAt&       at = spread[static_cast<std::size_t>(std::clamp(static_cast<int>(std::lround(on)), 0, segments))];
            for (int d = 0; d < kSpreadDirections; ++d) {
                const float along = glm::dot(o, dirs.d[d]);
                if (along > at.most[d]) {
                    at.most[d] = along;
                    at.point[d] = o;
                }
            }
        }
        // Its chain's share on the guide (the blend across a node); a second chain's share on that
        // chain's segment where it lies; the rest on the head (most of a strand's root is the head's).
        b = bindingOfTwo(g, seg, f, segments);
        float whole = std::min(share.weight, 1.0f);
        for (int k = 0; k < 2; ++k) {
            b.weight[k] *= whole;
        }
        int next = b.joint[1] >= 0 ? 2 : 1;
        if (second.chain >= 0 && second.weight >= kChainShareLeast && whole < 0.999f) {
            const int gj = guideOfChain[static_cast<std::size_t>(second.chain)];
            if (gj >= 0) {
                const Guide& h = out.guides[static_cast<std::size_t>(gj)];
                const float  w = std::min(second.weight, 1.0f - whole);
                if (h.free()) {
                    const float hon = placeOnChain(h, lines[static_cast<std::size_t>(second.chain)], second, p);
                    const int   hsegs = static_cast<int>(h.rest.size()) - 1;
                    b.joint[next] = h.firstJoint + std::min(static_cast<int>(hon), hsegs - 1);
                } else {
                    b.joint[next] = kBindToHead;
                }
                b.weight[next++] = w;
                whole += w;
            }
        }
        if (whole < 0.999f) {
            b.joint[next] = kBindToHead;
            b.weight[next] = 1.0f - whole;
        }
    }
}

} // namespace

void guidesFromChains(const BuildInput& in, float spacing, float scale, const PointGrid& cranium, const std::vector<std::vector<char>>& inLock,
                      std::vector<std::vector<SpreadAt>>& spreadOf, Build& out, std::vector<int>& guideOfChain) {
    guideOfChain.assign(in.chains.size(), -1);
    if (in.chains.empty()) {
        return;
    }
    // Each chain's line, and a guide along it (numbered on after the cards' guides).
    const std::vector<ChainLine> lines = chainLines(in, scale);
    ChainOfBone                  chainOfBone;
    for (std::size_t c = 0; c < in.chains.size(); ++c) {
        Guide      g;
        const bool made = chainGuide(lines[c], spacing, scale, cranium, g);
        g.rope = in.chains[c].rope;
        if (kChainTrace) {
            const int held = static_cast<int>(std::count_if(g.held.begin(), g.held.end(), [](float h) { return h >= 0.999f; }));
            std::fprintf(stderr, "[hair-chain] %zu: %zu bone(s) from %d, %zu joint(s)%s, line %zu point(s) %.1f mm: %s (%zu nodes, %d held)\n", c,
                         in.chains[c].bones.size(), in.chains[c].bones.empty() ? -1 : in.chains[c].bones.front(), in.chains[c].joints.size(),
                         in.chains[c].joints.size() > in.chains[c].bones.size() ? " with the file's tip" : "", lines[c].points.size(),
                         static_cast<double>(lines[c].length() * 1000.0f), made ? "a guide" : "no guide", g.rest.size(), held);
        }
        if (!made) {
            continue;
        }
        guideOfChain[c] = addGuide(std::move(g), lines[c].length(), out);
        ++out.chains;
        for (std::size_t k = 0; k < in.chains[c].bones.size(); ++k) {
            chainOfBone.emplace(in.chains[c].bones[k], std::make_pair(static_cast<int>(c), static_cast<int>(k)));
        }
    }
    if (out.chains == 0) {
        return;
    }
    // Each chain zone's vertices bound to the chains their bones are in.
    spreadOf.resize(out.guides.size());
    const SpreadDirections dirs;
    for (std::size_t m = 0; m < in.meshes.size() && m < out.bindings.size(); ++m) {
        const MeshIn& mesh = in.meshes[m];
        if (mesh.bones == nullptr || mesh.weights == nullptr || mesh.positions == nullptr) {
            continue;
        }
        bindChainZone(mesh, lines, guideOfChain, chainOfBone, dirs, m < inLock.size() && !inLock[m].empty() ? &inLock[m] : nullptr, spreadOf, out,
                      out.bindings[m]);
    }
}

} // namespace pose::hair::detail
