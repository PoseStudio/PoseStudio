// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file groundsampler.h
 * @brief A model's SURFACE ON THE CPU — a compact copy of its vertices and triangles — for the
 *        three questions asked of the posed surface: the CURRENT pose's lowest point (the ground
 *        button / the animated ground drop: lowestY), what a click is ON (pickSurface: the
 *        opaque meshes' triangles, with the joint and the material zone at the hit), and whether
 *        the cursor is on the model at all (pickAnySurface: the see-through meshes too).
 *
 * (The name is its first job's; it has been the model's CPU surface for all three since the
 * picks came.) The GPU vertex buffers are device-local and unreadable, and a posed figure's
 * lowest point is not its bind box's: a knee bend lifts the feet, so grounding by the bind AABB
 * would sink or float the figure. So every render vertex's skinning inputs (position + joints +
 * weights, ~44 bytes/vertex, ~10 MB for a figure) are kept here and CPU-skinned on demand with
 * the armature's live pose. A STATIC model keeps its samples too, up to a triangle cap
 * (Model's constructor) — for the two picks, cast through its transform alone; grounding needs
 * none of them (its bind AABB through the transform is exact, and lowestY() handles that case
 * from the bounds). Qt-free, Vulkan-free.
 */

#ifndef GROUNDSAMPLER_H
#define GROUNDSAMPLER_H

#include "ray.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace pose {

class Armature;
struct Vertex;

class GroundSampler {
public:
    /// Reserves room for @p vertexCount samples. Reserve ONCE, summed across meshes: an
    /// exact-fit reserve per mesh would reallocate-and-copy the whole store every mesh (exact-fit
    /// defeats geometric growth), turning a figure's ~10 MB of samples into O(zones × total)
    /// redundant copying.
    void reserve(std::size_t vertexCount, std::size_t triangleCount);
    /// Appends every vertex of @p vertices (its position, joints, and weights) — and, when
    /// @p pickable, its triangles (@p indices, triples into @p vertices) join the SURFACE that
    /// pickSurface() casts against. Transparent shells and masked cards are not pickable: a click
    /// on a cornea is a click on the eye behind it, one on a lash card's clear part a click on
    /// the lid.
    /// @p mesh is the model's mesh index the triangles belong to — what a click's zone is
    /// (pickSurface's meshOut; the Materials tab shows the zone under the last click).
    void add(const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices, bool pickable, int mesh = 0);
    /// Whether mesh @p mesh (the index add() was given) is HIDDEN (the Materials tab's eye): its
    /// triangles are in no cast — a click passes through a hidden material to what lies behind
    /// it. The samples stay (the Ground button's lowestY still counts its vertices).
    void setMeshHidden(int mesh, bool hidden);

    /// The FIRST point of the CURRENT pose's skin along @p ray (world space) — what a click is ON.
    /// CPU-skins every sample as lowestY() does (once per pose: posedSamples), tests the pickable
    /// triangles (two-sided, as the mesh is drawn) and takes the nearest hit: @p tOut its distance along the ray's direction
    /// (normalized), @p hitWorld the point, @p bone the joint that weighs most on the skin there
    /// (the three corners' weights blended at the hit), @p meshOut (optional) the model's mesh
    /// index the hit triangle belongs to — its material zone. False without samples or when the
    /// ray misses every triangle. A few milliseconds for a figure: a click's worth, never a
    /// frame's. A STATIC model's samples (no skeleton) are cast through the transform alone, and
    /// its hit names no joint: @p bone comes back -1 with the distance, the point and the zone.
    bool pickSurface(const Armature& armature, const Ray& ray, float& tOut, glm::vec3& hitWorld,
                     int& bone, int* meshOut = nullptr) const;

    /// pickSurface's hit and HOW DEEP the body is there: @p tIn the distance to the skin the ray
    /// meets first (with @p bone, the joint that weighs most on it), @p tOut the distance at
    /// which the ray LEAVES what it entered there — through a wrist and out of its far side, not
    /// on into the hip behind it. Between the two lies the part under the cursor: its middle is
    /// where a pin point dragged onto it goes (Armature::setJoinedPinPoint). @p tOut is @p tIn
    /// where no way out is found (a single sheet). @p exitBone, when given, is the joint that
    /// weighs most on the skin where the ray leaves — another than @p bone where the ray runs
    /// ALONG a limb, in through the hand and out by the elbow. False as pickSurface.
    bool pickSurfaceSpan(const Armature& armature, const Ray& ray, float& tIn, float& tOut, int& bone,
                         int* exitBone = nullptr) const;

    /// The first point of the CURRENT pose's surface along @p ray counting EVERY mesh — the
    /// pickable skin and the see-through meshes pickSurface leaves out (hair cards, lashes, the
    /// eye's shells, glass) — for the question "is the cursor on this MODEL" (Model::pickExact):
    /// a click on a character's hair is a click on her, whatever stands behind it. @p tOut is
    /// the distance along the ray's direction (normalized) to the first triangle of either
    /// kind; @p tOpaqueOut to the first OPAQUE one — the first of the model that hides what is
    /// behind it — or the largest float where the ray meets see-through triangles alone. False
    /// without samples or triangles, or when the ray misses them all. (A card's clear texels
    /// count as the card: the cast knows triangles, not textures.)
    /// @p seeThrough says, per mesh of the model (the index add() was given), whether that mesh
    /// is see-through AS ITS MATERIAL STANDS — a zone made translucent on the Materials tab
    /// since the import counts as it is now; a mesh beyond the vector's end counts as it was
    /// imported.
    /// @p meshOut (optional): the mesh (material zone) of that first triangle of either kind.
    bool pickAnySurface(const Armature& armature, const Ray& ray, const std::vector<char>& seeThrough, float& tOut,
                        float& tOpaqueOut, int* meshOut = nullptr) const;

    /// The world height of the CURRENT pose's lowest point: positive = hovering that far above
    /// the floor, negative = sunk into it. With samples, the floor of the posed surface's box
    /// (every sample CPU-skinned with @p armature's live pose, once per pose: the picks' own
    /// pass); without (a static model), uses the bind AABB (@p boundsMin /
    /// @p boundsMax, valid when @p hasBounds) through the transform, which is exact for a model
    /// that can't pose. False when there is nothing to measure.
    bool lowestY(const Armature& armature, const glm::vec3& boundsMin, const glm::vec3& boundsMax,
                 bool hasBounds, float& out) const;
    /// The world height of THE HAIR's lowest point as drawn (the samples only hair joints weigh:
    /// armaturehair.cpp) — no part of lowestY(), since hair rests on the floor and holds nobody
    /// up. False for a model with no such sample.
    bool hairLowestY(const Armature& armature, float& out) const;
    /// THE DIMENSIONS OF THE CURRENT POSE (the Properties tab's Dimensions group): the extent of
    /// the posed samples along each of @p axes (three unit directions, world space) — the
    /// largest projection less the smallest — in @p out. The samples of a mesh @p skip marks
    /// (index = the mesh add() was given; a figure's hair, Model::posedDimensions) are left
    /// out, and so are those no joint weighs (they do not move with her). One skin pass a pose,
    /// shared with the picks (ensurePosed). False when nothing is counted.
    bool posedExtents(const Armature& armature, const glm::vec3 axes[3], const std::vector<char>& skip,
                      float out[3]) const;

private:
    struct GroundSample {
        glm::vec3  pos;
        glm::uvec4 joints;
        glm::vec4  weights;
    };
    std::vector<GroundSample> m_samples;
    /// Which samples each add() appended: the mesh it was given and the run [first, first + count).
    struct SampleRun {
        int         mesh;
        std::size_t first, count;
    };
    std::vector<SampleRun> m_runs;
    struct PickTriangle {
        uint32_t a, b, c; // indices into m_samples
        int      mesh;    // the model's mesh (material zone) the triangle belongs to
    };
    std::vector<PickTriangle> m_triangles; ///< The pickable surface (pickSurface).
    std::vector<PickTriangle> m_softTriangles; ///< The see-through meshes' triangles (pickAnySurface alone).
    std::vector<char>         m_hidden;        ///< Per mesh: 1 = hidden, left out of every cast (setMeshHidden).
    bool                      m_anyHidden = false;
    /// Whether @p tri's mesh is hidden (setMeshHidden).
    bool hiddenTriangle(const PickTriangle& tri) const {
        return m_anyHidden && tri.mesh >= 0 && static_cast<std::size_t>(tri.mesh) < m_hidden.size() &&
               m_hidden[static_cast<std::size_t>(tri.mesh)] != 0;
    }

    /// THE SURFACE AS POSED, the one definition of it: fills m_world (every sample as the current
    /// pose — or, for a static model, the transform alone — has it, in world space) and its box
    /// (m_worldLo / m_worldHi) unless they are of this pose and transform already. Computed once
    /// per pose and kept: the two to four casts of one click, every click until the pose moves,
    /// and the ground scan share one skin pass. A skinned model's sample that NO joint weighs
    /// stands at its bind position, as the shaders draw it: part of the box, and no part of
    /// m_worldLowest (it does not move with the figure, so it says nothing of how high she is).
    void ensurePosed(const Armature& armature) const;
    /// The posed samples (ensurePosed) — or null when @p dir from @p origin misses their box:
    /// most of a click's rays miss the model altogether. Valid until the next call after the
    /// pose or the transform has moved.
    const std::vector<glm::vec3>* posedSamples(const Armature& armature, const glm::vec3& origin,
                                               const glm::vec3& dir) const;
    // The posed samples and their box, for the pose (Armature::skinVersion) and the model
    // transform they were skinned at. Mutable: a cache the const casts fill; the casts run on
    // the GUI thread alone. Costs 12 bytes a sample once a model has been cast against.
    mutable std::vector<glm::vec3> m_world;
    mutable glm::vec3              m_worldLo{0.0f};
    mutable glm::vec3              m_worldHi{0.0f};
    mutable float                  m_worldLowest = 0.0f; ///< The lowest y of the samples a joint weighs (lowestY).
    mutable float                  m_worldLowestHair = 0.0f; ///< The lowest y of the samples hair joints alone weigh.
    mutable bool                   m_worldHasHair = false;   ///< Whether any sample is the hair's.
    mutable std::uint64_t          m_worldSkinVersion = 0;
    mutable glm::mat4              m_worldTransform{1.0f};
    mutable bool                   m_worldValid = false;
    /// The joint that weighs most on the skin at barycentric (@p u, @p v) of @p tri — the three
    /// corners' weights blended there — among the first @p boneCount joints; -1 where none weighs.
    int heaviestJoint(const PickTriangle& tri, float u, float v, std::size_t boneCount) const;
    /// One triangle against the ray (Moller-Trumbore, two-sided): true where the ray meets it
    /// more than a tenth of a millimetre along, with the distance @p t and the hit's barycentric
    /// @p u / @p v — and, in @p winding when given, which way round the ray sees it (the sign of
    /// the determinant: front or back by the mesh's own winding). The one triangle test of every cast.
    static bool hitTriangle(const PickTriangle& tri, const std::vector<glm::vec3>& world, const glm::vec3& origin,
                            const glm::vec3& dir, float& t, float& u, float& v, bool* winding = nullptr);
    /// pickSurface's walk: the nearest triangle of @p triangles along the ray, nearer than
    /// @p best on entry: @p best, @p bestTri (an index into @p triangles) and the hit's
    /// barycentric @p bestU / @p bestV are updated on a nearer hit, else left as they were.
    void nearestTriangle(const std::vector<PickTriangle>& triangles, const std::vector<glm::vec3>& world,
                         const glm::vec3& origin, const glm::vec3& dir, float& best, int& bestTri,
                         float& bestU, float& bestV) const;
    /// pickAnySurface's walk, one pass over @p triangles: the nearest hit among the triangles of
    /// OPAQUE meshes into @p opaque and among those of SEE-THROUGH meshes into @p soft (each
    /// updated only by a nearer hit). @p seeThrough says which mesh is which as its material
    /// stands; @p listIsSoft is what a mesh beyond the flags' end counts as (the list it was
    /// imported into). @p opaqueMesh / @p softMesh: the mesh of each nearest triangle, written
    /// with its distance.
    void nearestOfEachKind(const std::vector<PickTriangle>& triangles, const std::vector<glm::vec3>& world,
                           const glm::vec3& origin, const glm::vec3& dir, const std::vector<char>& seeThrough,
                           bool listIsSoft, float& opaque, float& soft, int& opaqueMesh, int& softMesh) const;
};

} // namespace pose

#endif // GROUNDSAMPLER_H
