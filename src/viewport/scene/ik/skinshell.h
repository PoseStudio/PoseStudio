// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file skinshell.h
 * @brief THE SKIN SHELL — a figure's own skin as the self-collision surface: per bone a SIGNED
 *        DISTANCE FIELD of the skin that bone carries (a small grid in the bone's frame, built
 *        from the body mesh sample), and per bone a set of PROBES — points of that skin — which
 *        the other parts' fields are asked about. "Is this hand inside that thigh, by how much,
 *        and which way is out" is then a question put to the figure's own surface, not to a
 *        capsule fitted round it (bodyvolume.h): a foot is as wide as it is, a heel is where the
 *        heel is, a heavy thigh is a heavy thigh.
 *
 * WHY, AND WHAT IT IS FOR. The body volumes (bodyvolume.h) are tapered capsules between joints,
 * tested against the other limbs' joints and segments. They keep an arm out of the torso and a
 * leg out of the other leg; they have no foot, no hand, and nothing between an arm and a leg —
 * and a capsule cannot be a foot. The shell covers the pairs the capsules leave open (an arm
 * against a leg, a foot or a hand against anything, a shin or a foot against the trunk and the
 * head, and every pair between two limbs that are pinned to each other): IkRig decides the pairs
 * (ikrigskin.cpp), the Armature's solve turns each contact into a one-sided row.
 *
 * HOW A FIELD IS MADE (SkinShell::build, once per figure — the result is shared and cached by
 * its inputs, so a second armature of the same figure pays nothing):
 *   1. the skin a bone carries is the mesh sample's points that bone dominates (BodyMeshPoint),
 *      together with those of the bones merged into it (a hand's carpals: one palm) — at bind,
 *      in the bone's frame (every bind is translation-only: the bind frame is the model's);
 *   2. each point's NORMAL is the least-variance direction of its nearest neighbours in the whole
 *      mesh sample, turned to point away from the bone's inner skeleton (its joint and the
 *      segments to its children's), then voted consistent with its neighbours' (a cleft's normals
 *      lie square to that direction and cannot be told by it alone);
 *   3. the field's value at a grid node is the distance to the skin there — the weighted mean of
 *      the tangent-plane distances of the samples about the node's foot point (an implicit
 *      moving-least-squares surface), negative inside — and its VALIDITY says whether the node
 *      projects onto this bone's skin at all: past the open end of a limb's tube the skin is the
 *      next bone's, and that bone's field answers there;
 *   4. past its skin's rim the field CLOSES ITSELF (the zero level turns inward like a cone, and
 *      stands clear at the grid's own faces), and the whole grid is then made a true DISTANCE to
 *      that closed level — every node its distance to it, by fast sweeping (skinshell.cpp's
 *      redistance): the value changes by a metre a metre everywhere, so a contact costs what its
 *      depth is worth wherever on the field it falls.
 *
 * WHAT IS RIGID AND WHAT IS NOT. A bone's skin is carried rigidly with the bone. That is exact
 * away from a joint and an approximation at one (the skin there is blended between two bones);
 * the pairs the shell is asked about are never the two sides of one joint. A field is a
 * snapshot of the skin AT BIND: the pose correctives, the soft body's deltas and the fold
 * contact's press are not in it (millimetres, at joints the shell does not test across).
 *
 * Qt-free, Vulkan-free (std + GLM).
 */

#ifndef SKINSHELL_H
#define SKINSHELL_H

#include <glm/glm.hpp>

#include <cmath>
#include <cstddef>
#include <memory>
#include <vector>

namespace pose {

struct BodyMeshPoint;

/// One bone's skin as a signed-distance grid in the bone's frame (about its joint).
struct SkinField {
    glm::vec3                  origin{0.0f}; ///< Node (0, 0, 0)'s place in the bone's frame (m).
    float                      cell = 0.0f;  ///< The grid's spacing (m).
    int                        nx = 0, ny = 0, nz = 0;
    std::vector<float>         dist;         ///< Per node: the signed distance to the skin (m), + outside.
    std::vector<unsigned char> valid;        ///< Per node: 0..255, how far the node projects onto THIS bone's skin.
    glm::vec3                  centre{0.0f}; ///< The skin's bounding sphere in the bone's frame ...
    float                      radius = 0.0f; ///< ... (the samples', without the grid's padding).
    float                      spacing = 0.0f; ///< The skin samples' typical spacing (m).
    /// An upper bound of the INTERPOLATED field's slope anywhere in the grid (m per m), read off
    /// the node values once the field is made: two points of the grid a distance r apart read
    /// at most `steepest * r` apart. What lets a reader pass over a whole cluster of probes
    /// after asking about its centre (IkRig::walkSkin). 0 until the field is made.
    float                      steepest = 0.0f;
    /// THE FLOOR UNDER THE FIELD: a grid of half the resolution — each of its cells is two of
    /// the field's a side — holding the LEAST node value its cell spans. The interpolated field
    /// is a mean of the eight nodes about a point, so it is nowhere under that least: one
    /// reading of this small grid says "no nearer than", and a probe that is no nearer than a
    /// reader's margin is never put to the field itself (IkRig::walkSkin). Empty until made.
    std::vector<float>         floorUnder;
    int                        floorNx = 0, floorNy = 0, floorNz = 0;
    float                      perCell = 0.0f; ///< 1 / cell: for floorNear alone (a reading of the field itself divides, as it always did)
    int                        samples = 0;  ///< How many skin samples the field was made from.

    bool empty() const { return dist.empty(); }

    /// How far @p p (the bone's frame) stands OUTSIDE the grid's box (m; 0 inside it): a sphere
    /// about p of a lesser radius holds no point that sample() answers for.
    float outsideBy(const glm::vec3& p) const {
        const glm::vec3 top = origin + cell * glm::vec3(static_cast<float>(nx - 1), static_cast<float>(ny - 1), static_cast<float>(nz - 1));
        const glm::vec3 out = glm::max(glm::max(origin - p, p - top), glm::vec3(0.0f));
        return std::sqrt(out.x * out.x + out.y * out.y + out.z * out.z);
    }

    /// A value the field is NOWHERE UNDER in the cell @p p lies in (floorUnder). False outside
    /// the grid — exactly where sample() and distanceAt() are false — or where no floor was made.
    bool noNearerThan(const glm::vec3& p, float& least) const {
        if (floorUnder.empty()) {
            return false;
        }
        const glm::vec3 g = (p - origin) / cell;
        if (!(g.x >= 0.0f && g.y >= 0.0f && g.z >= 0.0f) || g.x >= static_cast<float>(nx - 1) ||
            g.y >= static_cast<float>(ny - 1) || g.z >= static_cast<float>(nz - 1)) {
            return false;
        }
        const std::size_t cx = static_cast<std::size_t>(static_cast<int>(g.x) >> 1), cy = static_cast<std::size_t>(static_cast<int>(g.y) >> 1),
                          cz = static_cast<std::size_t>(static_cast<int>(g.z) >> 1);
        least = floorUnder[cx + static_cast<std::size_t>(floorNx) * (cy + static_cast<std::size_t>(floorNy) * cz)];
        return true;
    }

    /// noNearerThan for a point known only NEARLY — a probe's place worked out the short way, a
    /// few ten-millionths of a metre from where sample() will have it — and made to be cheap (a
    /// multiplication where the field's own readings divide). True with @p least where the floor
    /// can speak: the point lies in the grid by this arithmetic. A reader must leave its own
    /// margin of a hundredth of a millimetre on what it concludes (the cell read may be the one
    /// next to the point's own, across a face the two share), and must take false for "cannot
    /// say", never for "outside".
    bool floorNear(const glm::vec3& p, float& least) const {
        const float gx = (p.x - origin.x) * perCell, gy = (p.y - origin.y) * perCell, gz = (p.z - origin.z) * perCell;
        if (!(gx >= 0.0f && gy >= 0.0f && gz >= 0.0f) || gx >= static_cast<float>(nx - 1) || gy >= static_cast<float>(ny - 1) ||
            gz >= static_cast<float>(nz - 1)) {
            return false;
        }
        const std::size_t cx = static_cast<std::size_t>(static_cast<int>(gx) >> 1), cy = static_cast<std::size_t>(static_cast<int>(gy) >> 1),
                          cz = static_cast<std::size_t>(static_cast<int>(gz) >> 1);
        least = floorUnder[cx + static_cast<std::size_t>(floorNx) * (cy + static_cast<std::size_t>(floorNy) * cz)];
        return true;
    }

    /// The field's VALUE alone at @p p — sample()'s d, without the gradient and the validity:
    /// for a reader that only asks how far. False outside the grid.
    bool distanceAt(const glm::vec3& p, float& d) const {
        if (dist.empty()) {
            return false;
        }
        const glm::vec3 g = (p - origin) / cell;
        if (!(g.x >= 0.0f && g.y >= 0.0f && g.z >= 0.0f) || g.x >= static_cast<float>(nx - 1) ||
            g.y >= static_cast<float>(ny - 1) || g.z >= static_cast<float>(nz - 1)) {
            return false;
        }
        const int   ix = static_cast<int>(g.x), iy = static_cast<int>(g.y), iz = static_cast<int>(g.z);
        const float fx = g.x - static_cast<float>(ix), fy = g.y - static_cast<float>(iy), fz = g.z - static_cast<float>(iz);
        const std::size_t i000 = static_cast<std::size_t>(ix) + static_cast<std::size_t>(nx) * (static_cast<std::size_t>(iy) + static_cast<std::size_t>(ny) * static_cast<std::size_t>(iz));
        const std::size_t dx = 1, dy = static_cast<std::size_t>(nx), dz = static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny);
        const float gx0 = 1.0f - fx, gy0 = 1.0f - fy, gz0 = 1.0f - fz;
        const float c00 = gx0 * dist[i000] + fx * dist[i000 + dx], c10 = gx0 * dist[i000 + dy] + fx * dist[i000 + dx + dy];
        const float c01 = gx0 * dist[i000 + dz] + fx * dist[i000 + dx + dz], c11 = gx0 * dist[i000 + dy + dz] + fx * dist[i000 + dx + dy + dz];
        d = gz0 * (gy0 * c00 + fy * c10) + fz * (gy0 * c01 + fy * c11);
        return true;
    }

    /// The field at @p p (the bone's frame): the signed distance @p d (+ outside), its unit
    /// @p gradient (the way OUT, in the bone's frame) and the @p validity (0..1). False outside
    /// the grid, or where nothing around the point is valid, or where the field is flat (the
    /// middle of a thick part: no way out to name).
    bool sample(const glm::vec3& p, float& d, glm::vec3& gradient, float& validity, float& slope) const {
        if (dist.empty()) {
            return false;
        }
        const glm::vec3 g = (p - origin) / cell;
        if (!(g.x >= 0.0f && g.y >= 0.0f && g.z >= 0.0f) || g.x >= static_cast<float>(nx - 1) ||
            g.y >= static_cast<float>(ny - 1) || g.z >= static_cast<float>(nz - 1)) {
            return false;
        }
        const int   ix = static_cast<int>(g.x), iy = static_cast<int>(g.y), iz = static_cast<int>(g.z);
        const float fx = g.x - static_cast<float>(ix), fy = g.y - static_cast<float>(iy), fz = g.z - static_cast<float>(iz);
        const std::size_t i000 = static_cast<std::size_t>(ix) + static_cast<std::size_t>(nx) * (static_cast<std::size_t>(iy) + static_cast<std::size_t>(ny) * static_cast<std::size_t>(iz));
        const std::size_t dx = 1, dy = static_cast<std::size_t>(nx), dz = static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny);
        const float v000 = valid[i000], v100 = valid[i000 + dx], v010 = valid[i000 + dy], v110 = valid[i000 + dx + dy];
        const float v001 = valid[i000 + dz], v101 = valid[i000 + dx + dz], v011 = valid[i000 + dy + dz], v111 = valid[i000 + dx + dy + dz];
        const float gx0 = 1.0f - fx, gy0 = 1.0f - fy, gz0 = 1.0f - fz;
        validity = (gz0 * (gy0 * (gx0 * v000 + fx * v100) + fy * (gx0 * v010 + fx * v110)) +
                    fz * (gy0 * (gx0 * v001 + fx * v101) + fy * (gx0 * v011 + fx * v111))) * (1.0f / 255.0f);
        const float c000 = dist[i000], c100 = dist[i000 + dx], c010 = dist[i000 + dy], c110 = dist[i000 + dx + dy];
        const float c001 = dist[i000 + dz], c101 = dist[i000 + dx + dz], c011 = dist[i000 + dy + dz], c111 = dist[i000 + dx + dy + dz];
        const float c00 = gx0 * c000 + fx * c100, c10 = gx0 * c010 + fx * c110;
        const float c01 = gx0 * c001 + fx * c101, c11 = gx0 * c011 + fx * c111;
        const float c0 = gy0 * c00 + fy * c10, c1 = gy0 * c01 + fy * c11;
        d = gz0 * c0 + fz * c1;
        glm::vec3 grad((gz0 * (gy0 * (c100 - c000) + fy * (c110 - c010)) + fz * (gy0 * (c101 - c001) + fy * (c111 - c011))),
                       (gz0 * (c10 - c00) + fz * (c11 - c01)), (c1 - c0));
        // (A distance's gradient is one node spacing per node. Where the field is FLAT — the middle
        // of a thick part, no way out to name — the value still stands and the slope says how
        // little the direction is worth: a reader that weighs a row by the slope squared gets a
        // row that costs what the depth costs and asks next to nothing. Nothing vanishes there.)
        const float len = std::sqrt(grad.x * grad.x + grad.y * grad.y + grad.z * grad.z);
        if (len < 1.0e-4f * cell) {
            gradient = glm::vec3(0.0f, 0.0f, 1.0f);
            slope = 1.0e-4f;
            return true;
        }
        gradient = grad / len;
        slope = len / cell; // (1 for a distance, which the field is made at its build; less along a thick part's middle, where two ways out meet)
        return true;
    }
};

/// What a field's readers ask of its finished node values — the slope bound (SkinField::steepest),
/// 1 / cell, and the floor under the field (SkinField::floorUnder) — worked out from `dist`. The
/// build's last step for a field; and for a field DERIVED from one by changing its node values
/// (a soft part's firm core: IkRig::setSkinGive), which must be finished again before it is read.
void finishSkinField(SkinField& field);

/// What SkinShell::build reads. Everything per bone is indexed like the rig's bones.
struct SkinShellInput {
    const std::vector<glm::vec3>*        bindPos = nullptr;  ///< Per bone: the bind joint position (model space).
    const std::vector<std::vector<int>>* children = nullptr; ///< Per bone: its children.
    const std::vector<BodyMeshPoint>*    mesh = nullptr;     ///< The body mesh sample.
    /// Per bone: the bone whose FIELD its skin is part of — itself, the bone it is merged into
    /// (a carpal into its hand) — or -1: its skin is in no field.
    std::vector<int>   fieldOf;
    /// Per bone: > 0 = the bone's own skin is PROBED, its points thinned to this spacing (m).
    std::vector<float> probeCell;
    /// Per bone: the size of a probe CLUSTER (m) — the bone's probes are parted into the cells of
    /// a grid of this size in the bone's frame, once, and a reader may then keep ONE probe a
    /// cluster (the deepest) without its choice of probes ever changing what a pose costs.
    /// 0 or less: all of the bone's probes are one cluster (a finger's).
    std::vector<float> clusterCell;
    /// Per bone (read for a field's OWNER; empty: none): 1 = the field is made of the skin THAT
    /// SHOWS alone — a sample that other skin of the same field covers, along its own normal, is
    /// left out. For a part that carries surfaces INSIDE itself: a head with the face rig's skin
    /// has the eyeballs (whole spheres), the teeth, the tongue and the inside of the mouth, and
    /// taken as its skin they make pockets of "outside" in the middle of the head.
    std::vector<char>  outerOnly;
    float              sizeScale = 1.0f; ///< The figure's size against the reference (IkRig::sizeScale).
};

/**
 * @class SkinShell
 * @brief A figure's skin fields and probes (see the file comment). Immutable once built; shared.
 */
class SkinShell {
public:
    /// The shell of @p in — from the cache when the same inputs were built before (the harness
    /// builds an armature per scenario; a second import of one figure), else built now.
    static std::shared_ptr<const SkinShell> build(const SkinShellInput& in);

    /// Per bone: its field (empty where the bone has none).
    const std::vector<SkinField>& fields() const { return m_fields; }
    const SkinField& field(int bone) const { return m_fields[static_cast<std::size_t>(bone)]; }
    /// Per bone: its probes, in the bone's frame (empty where it has none) ...
    const std::vector<glm::vec3>& probes(int bone) const { return m_probes[static_cast<std::size_t>(bone)]; }
    /// ... the cluster each belongs to (0 .. clusterCount(bone) - 1; see SkinShellInput::clusterCell) ...
    const std::vector<int>& probeClusters(int bone) const { return m_probeCluster[static_cast<std::size_t>(bone)]; }
    int                     clusterCount(int bone) const { return m_clusterCount[static_cast<std::size_t>(bone)]; }
    /// ... each cluster's bounding sphere, in the bone's frame (per cluster: the centre, the radius) ...
    const std::vector<glm::vec3>& clusterCentres(int bone) const { return m_clusterCentre[static_cast<std::size_t>(bone)]; }
    const std::vector<float>&     clusterRadii(int bone) const { return m_clusterRadius[static_cast<std::size_t>(bone)]; }
    /// ... and each cluster's probes, listed: cluster c's are clusterMembers(bone)[clusterStarts(bone)[c]
    /// .. clusterStarts(bone)[c + 1]), in rising order of their index (clusterStarts has one more
    /// entry than there are clusters).
    const std::vector<int>& clusterStarts(int bone) const { return m_clusterStart[static_cast<std::size_t>(bone)]; }
    const std::vector<int>& clusterMembers(int bone) const { return m_clusterMember[static_cast<std::size_t>(bone)]; }
    /// ... and their bounding sphere, in the bone's frame.
    const glm::vec3& probeCentre(int bone) const { return m_probeCentre[static_cast<std::size_t>(bone)]; }
    float            probeRadius(int bone) const { return m_probeRadius[static_cast<std::size_t>(bone)]; }
    std::size_t      boneCount() const { return m_fields.size(); }

    /// For the build's trace and the harness's report: the fields made, their nodes in all, the
    /// probes in all, and how long the build took (ms; 0 from the cache).
    int    fieldCount = 0;
    int    nodeCount = 0;
    int    probeCount = 0;
    double buildMs = 0.0;
    /// The self-check of the build, over every field: of the skin samples a field was NOT made
    /// from (every other mesh point of its bones), the share that reads further than 3 mm from
    /// its surface, and the worst such reading (m) — a field that has its sign or its normals
    /// wrong reads centimetres here.
    float checkOffShare = 0.0f;
    float checkWorst = 0.0f;

private:
    std::vector<SkinField>              m_fields;
    std::vector<std::vector<glm::vec3>> m_probes;
    std::vector<std::vector<int>>       m_probeCluster;
    std::vector<int>                    m_clusterCount;
    std::vector<std::vector<glm::vec3>> m_clusterCentre;
    std::vector<std::vector<float>>     m_clusterRadius;
    std::vector<std::vector<int>>       m_clusterStart;
    std::vector<std::vector<int>>       m_clusterMember;
    std::vector<glm::vec3>              m_probeCentre;
    std::vector<float>                  m_probeRadius;
};

} // namespace pose

#endif // SKINSHELL_H
