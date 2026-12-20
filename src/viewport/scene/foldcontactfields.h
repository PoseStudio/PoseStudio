// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file foldcontactfields.h
 * @brief FOLD CONTACT, the Model's side: at import each limb fold the armature names (a knee, an
 *        elbow) is folded through a ladder of angles, the contact of its two segments' skins is
 *        solved at each rung (foldcontact.h) on the skin as the shaders will pose it, and each
 *        answer becomes TWO soft-body delta fields the GPU blends by the joint's angle — the
 *        rung's PRESS, with the crease's shadow, and its SWELL (the spread at the sides and the
 *        lips beside the contact's edge), with the normals the swell turns — which the tab's
 *        Amount scales apart (correctiveset.h; the weights are Armature::foldContactWeight's).
 *
 * See armaturefoldcontact.cpp for the whole design and foldcontact.h for the geometry.
 * Qt-free (Vulkan through correctiveset.h's buffers only).
 */

#ifndef FOLDCONTACTFIELDS_H
#define FOLDCONTACTFIELDS_H

#include <cstdint>
#include <utility>
#include <vector>

namespace pose {

class Armature;
struct ModelData;
struct SoftBodyField;

/// The skin of one fold as the Model keeps it after the bake — the points (render vertices that
/// stand at one place are one point), whose segment each is, how much of the answer it takes, and
/// the triangles between them — so that the scripted tests can ask how far the two segments stand
/// inside each other in the pose as it is drawn (Model::foldOverlap).
///
/// `vertex` names vertices of the mesh AS IMPORTED. A zone whose vertices are rebuilt afterwards
/// (Smooth by Angle switched on or off on the Materials tab: Model::applySmoothing) has other
/// vertices under those numbers, and foldOverlap then reads the wrong ones for that zone: the
/// measure is a test's reading, taken on figures as imported — the region is not rebuilt.
struct FoldRegion {
    int                                        fold = -1; ///< The armature's fold (Armature::fold).
    std::vector<std::pair<uint32_t, uint32_t>> vertex;    ///< Per point: a render vertex that stands there (the Model's mesh index, the vertex in it).
    std::vector<signed char>                   side;      ///< Per point: +1 the upper segment's skin, -1 the lower's.
    std::vector<float>                         weight;    ///< Per point: 0..1, foldcontact::Input::weight.
    std::vector<uint32_t>                      triangles; ///< Point indices, three a triangle (the opaque skin's).
};

/// Bakes the contact fields of every fold @p armature has (set up, with its rig) for the model
/// @p data describes: appends TWO SoftBodyFields per rung to @p softFields — the rung's press,
/// with its crease's occlusion, at soft index Armature::kSoftBodyFoldBase + fold * kFoldFields +
/// rung, and its swell, with the normals it turns, kFoldSamples further on; their deltas per
/// non-empty mesh of @p data
/// (@p meshCount of them, the Model's order) — tells the armature each fold's ladder
/// (setFoldSamples), and keeps each fold's skin in @p regions. Poses @p armature while it works
/// and leaves it at the bind. Nothing is appended for a figure whose limbs never meet themselves,
/// or with POSESTUDIO_NO_FOLD_CONTACT set (the A/B: the import as it was).
/// POSESTUDIO_FOLD_CONTACT_TRACE prints each fold's ladder, a checksum of the fields it stored
/// (the same for two imports of one figure by one build) and what the bake cost.
void bakeFoldContactFields(const ModelData& data, Armature& armature, uint32_t meshCount, bool linearSkinning,
                           std::vector<SoftBodyField>& softFields, std::vector<FoldRegion>& regions);

} // namespace pose

#endif // FOLDCONTACTFIELDS_H
