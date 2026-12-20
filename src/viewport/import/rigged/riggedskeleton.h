// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file riggedskeleton.h
 * @brief What the rigged-character readers (import/fbx/, gltf/, usd/) do alike WHILE they read:
 *        which nodes of a file are the skeleton's bones and in what order, a vertex's skin
 *        influences cut to the four the vertex layout carries, and the key that makes one
 *        vertex of one polygon corner. Qt-free (std + GLM).
 *
 * The three formats keep their nodes in three libraries' types (ufbx, cgltf, LightUSD), so the
 * steps here work on plain INDICES: a reader lays its nodes out as a SkeletonTree once — parents
 * and children by index, the children in the file's order — and the rules are then said once
 * for all three, where each reader used to carry its own copy:
 *
 *  - PRUNING (pruneSkinlessLeaves, tipChildren): a bone nothing is skinned to and no kept child
 *    hangs from is no joint — an exporter's "_end" marker at a chain's tip, a leaf control. Left
 *    in, a marker standing at ankle height was read as a foot and planted on the floor, and the
 *    leg could not move. It is left out of the skeleton, but still says where its parent's TIP
 *    lies — the one thing a bone with no joint below it (a single-bone toe, a fingertip) does
 *    not say for itself (ModelBone::tip). A skinless bone WITH kept children stays: the hips'
 *    root, a chain's link. WHAT "skinned to" MEANS IS EACH READER'S: the FBX reader counts a
 *    bone a skin cluster names, whatever the cluster weighs; the glTF and USD readers a joint
 *    that carries weight.
 *  - ORDER (orderSkeleton): depth-first with parents before their children — what
 *    finishRiggedModel and the engine's bone list expect — and THE FIGURE'S TREE FIRST: of a
 *    scene's top nodes the one with the most bones below it. The bone list's first root is the
 *    figure's anatomical root to the posing engine, and a shadow-catcher plane with a bone
 *    attribute, listed before the figure, made itself that root and the figure a second tree
 *    outside the body.
 *  - INFLUENCES (normalizeInfluences): the heaviest four, normalized to a sum of one.
 *
 * What the readers settle AFTER reading — units, facing, centre, floor, the skinning mode — is
 * riggedimport.h's.
 */

#ifndef RIGGEDSKELETON_H
#define RIGGEDSKELETON_H

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace pose {

/// One vertex of an INDEXED file as the renderer wants it: a position, a normal and a UV that a
/// file indexes apart are one render vertex only where all three indices agree (a UV seam, a
/// hard edge split it). The readers that de-index (FBX, USD) keep a map from this key to the
/// render vertex made for it.
struct CornerKey {
    uint32_t vertex;
    uint32_t normal;
    uint32_t uv;
    bool operator==(const CornerKey& o) const { return vertex == o.vertex && normal == o.normal && uv == o.uv; }
};
struct CornerKeyHash {
    std::size_t operator()(const CornerKey& k) const {
        std::size_t h = k.vertex;
        h = h * 1000003u ^ k.normal;
        h = h * 1000003u ^ k.uv;
        return h;
    }
};

/// One influence on a vertex, as a reader gathers it: the BONE (an index into the skeleton being
/// built), its weight, and whatever the reader needs to find the influence's bind matrix again
/// afterwards (an FBX cluster's index, a glTF skin joint's; unused by a reader that blends none).
struct SkinInfluence {
    int   bone;
    float weight;
    int   source;
};

/// The @p count influences of one vertex (count >= 1, every weight above zero) cut to the four
/// heaviest and normalized: sorts @p in by weight, heaviest first, writes the kept bones and
/// their normalized weights to @p joints / @p weights — the unused slots repeat the first bone
/// at weight 0, so no slot names a bone the vertex has nothing to do with — and leaves the kept
/// entries of @p in holding their NORMALIZED weights, in that order, for the caller to blend its
/// bind matrices by. Returns how many were kept (1..4).
int normalizeInfluences(SkinInfluence* in, int count, glm::uvec4& joints, glm::vec4& weights);

/// A file's node hierarchy as the skeleton steps see it, whatever the format's own node type:
/// per node its parent (-1: a top node) and its children IN THE FILE'S ORDER. The two must agree
/// (a node is among the children of its parent and of nothing else).
struct SkeletonTree {
    std::vector<int>              parent;
    std::vector<std::vector<int>> children;

    explicit SkeletonTree(std::size_t nodes = 0) : parent(nodes, -1), children(nodes) {}
    std::size_t size() const { return parent.size(); }
};

/// Takes the SKINLESS LEAVES out of @p wanted (the nodes that are to be bones), to a fixpoint: a
/// wanted node that is not @p bound and has no wanted child goes, and so does its parent if that
/// leaves it in the same state. Sets @p prunedLeaf for each node taken out (resized to the
/// tree's size) and returns how many there were. See the file comment for why.
int pruneSkinlessLeaves(const SkeletonTree& tree, const std::vector<char>& bound, std::vector<char>& wanted, std::vector<char>& prunedLeaf);

/// Per node the child that marks its TIP: for a node still wanted, the FIRST of its children (in
/// the file's order) that pruneSkinlessLeaves took out; -1 for every other node.
std::vector<int> tipChildren(const SkeletonTree& tree, const std::vector<char>& wanted, const std::vector<char>& prunedLeaf);

/// The bones in the order the engine wants them: depth-first from @p tops with parents before
/// their children, the top with the most wanted nodes below it first (ties keep the file's
/// order). A node that is not wanted ends the descent: nothing below it is a bone (a wanted node
/// has every ancestor up to its top wanted too — the readers mark them). @p boneNodes receives
/// each bone's node index, @p boneParent its parent as an index INTO @p boneNodes (-1: a root).
void orderSkeleton(const std::vector<int>& tops, const SkeletonTree& tree, const std::vector<char>& wanted, std::vector<int>& boneNodes,
                   std::vector<int>& boneParent);

} // namespace pose

#endif // RIGGEDSKELETON_H
