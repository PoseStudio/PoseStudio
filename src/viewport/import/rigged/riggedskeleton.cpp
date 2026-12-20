// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file riggedskeleton.cpp
 * @brief The rigged-character readers' shared skeleton and skinning steps. See riggedskeleton.h.
 *        (Each was three readers' own copy until 2026-12-01; the rules are unchanged.)
 */

#include "riggedskeleton.h"

#include <algorithm>
#include <utility>

namespace pose {

int normalizeInfluences(SkinInfluence* in, int count, glm::uvec4& joints, glm::vec4& weights) {
    if (count <= 0) {
        return 0;
    }
    std::sort(in, in + count, [](const SkinInfluence& a, const SkinInfluence& b) { return a.weight > b.weight; });
    const int kept = std::min(count, 4);
    float     total = 0.0f;
    for (int k = 0; k < kept; ++k) {
        total += in[k].weight;
    }
    for (int k = 0; k < 4; ++k) {
        joints[k] = static_cast<unsigned>(k < kept ? in[k].bone : in[0].bone);
        weights[k] = k < kept ? in[k].weight / total : 0.0f;
    }
    for (int k = 0; k < kept; ++k) {
        in[k].weight = in[k].weight / total;
    }
    return kept;
}

int pruneSkinlessLeaves(const SkeletonTree& tree, const std::vector<char>& bound, std::vector<char>& wanted, std::vector<char>& prunedLeaf) {
    const std::size_t n = tree.size();
    prunedLeaf.assign(n, 0);
    // How many wanted children each node has; a wanted, unbound node with none is a leaf to
    // prune, and taking it out may leave its parent one. (One pass and a work list — the result
    // does not depend on the order: a node goes exactly when nothing bound is left at or below
    // it.)
    std::vector<int> wantedChildren(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        for (const int child : tree.children[i]) {
            wantedChildren[i] += wanted[static_cast<std::size_t>(child)] ? 1 : 0;
        }
    }
    std::vector<int> leaves;
    for (std::size_t i = 0; i < n; ++i) {
        if (wanted[i] && !bound[i] && wantedChildren[i] == 0) {
            leaves.push_back(static_cast<int>(i));
        }
    }
    int pruned = 0;
    while (!leaves.empty()) {
        const std::size_t i = static_cast<std::size_t>(leaves.back());
        leaves.pop_back();
        wanted[i] = 0;
        prunedLeaf[i] = 1;
        ++pruned;
        const int parent = tree.parent[i];
        if (parent < 0) {
            continue;
        }
        const std::size_t p = static_cast<std::size_t>(parent);
        if (--wantedChildren[p] == 0 && wanted[p] && !bound[p]) {
            leaves.push_back(parent);
        }
    }
    return pruned;
}

std::vector<int> tipChildren(const SkeletonTree& tree, const std::vector<char>& wanted, const std::vector<char>& prunedLeaf) {
    std::vector<int> tip(tree.size(), -1);
    for (std::size_t i = 0; i < tree.size(); ++i) {
        if (!wanted[i]) {
            continue;
        }
        for (const int child : tree.children[i]) {
            if (prunedLeaf[static_cast<std::size_t>(child)]) {
                tip[i] = child;
                break;
            }
        }
    }
    return tip;
}

void orderSkeleton(const std::vector<int>& tops, const SkeletonTree& tree, const std::vector<char>& wanted, std::vector<int>& boneNodes,
                   std::vector<int>& boneParent) {
    boneNodes.clear();
    boneParent.clear();
    // The FIGURE's tree first: the tops by how many wanted nodes lie at or below each.
    std::vector<std::pair<std::size_t, int>> sortedTops;
    for (const int top : tops) {
        std::size_t      count = 0;
        std::vector<int> walk{top};
        while (!walk.empty()) {
            const std::size_t node = static_cast<std::size_t>(walk.back());
            walk.pop_back();
            count += wanted[node] ? 1 : 0;
            for (const int child : tree.children[node]) {
                walk.push_back(child);
            }
        }
        sortedTops.emplace_back(count, top);
    }
    std::stable_sort(sortedTops.begin(), sortedTops.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    // Depth-first, parents before children, each node's children in the file's order.
    struct Frame {
        int node;
        int parent;
    };
    std::vector<Frame> stack;
    for (std::size_t c = sortedTops.size(); c-- > 0;) {
        stack.push_back({sortedTops[c].second, -1});
    }
    while (!stack.empty()) {
        const Frame f = stack.back();
        stack.pop_back();
        if (!wanted[static_cast<std::size_t>(f.node)]) {
            // (an unwanted node's subtree may still hold wanted nodes only through a wanted
            // ancestor, which this one is not: nothing below it is a bone)
            continue;
        }
        const int index = static_cast<int>(boneNodes.size());
        boneNodes.push_back(f.node);
        boneParent.push_back(f.parent);
        const std::vector<int>& children = tree.children[static_cast<std::size_t>(f.node)];
        for (std::size_t c = children.size(); c-- > 0;) {
            stack.push_back({children[c], index});
        }
    }
}

} // namespace pose
