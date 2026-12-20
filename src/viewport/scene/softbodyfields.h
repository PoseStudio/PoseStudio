// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file softbodyfields.h
 * @brief What a skinned model's VERTICES are to its armature, worked out once at import: the
 *        body mesh sample (every skinned vertex with the bone that weighs most on it) and the
 *        SOFT-BODY DELTA FIELDS the armature lays over the skin — the buttocks', a boneless
 *        breast's or a bone-carried breast's carry, the thighs' and each breast's squash — as the
 *        lists the GPU's corrective blend takes.
 *
 * WHERE IT FITS: Model's constructor (model.cpp) calls bodyMeshOf() to hand the armature its
 * body mesh sample (the self-collision volumes, the floor clearances and the soft body's own
 * readings are fitted to it: scene/ik/bodymesh.h), builds the rig, and then calls
 * softBodyFieldsOf() for the fields; FOLD CONTACT's bake (foldcontactfields.h) appends its own to
 * the same list, and CorrectiveSet::build (correctiveset.h) turns the whole list into per-vertex
 * ranges of the delta table before the meshes upload. WHERE a field lies and how much of it a
 * vertex takes is the Armature's to say (armaturebuttocks.cpp, armaturebreastfield.cpp,
 * armaturebreastsquash.cpp, armaturethighs.cpp); this file only walks the vertices and asks.
 *
 * No device: std + GLM and the importer's own types (Qt-free, like all of scene/).
 */

#ifndef SOFTBODYFIELDS_H
#define SOFTBODYFIELDS_H

#include "bodymesh.h" // BodyMeshPoint: one point of the body mesh sample (scene/ik)

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace pose {

struct Vertex;

class Armature;
struct ModelData;

/// A SOFT-BODY DELTA FIELD (armaturebuttocks.cpp), blended as a corrective is: per non-empty mesh
/// (the Model's order) the render vertices it touches with their bind-space deltas at weight 1,
/// and its weight each frame is Armature::softBodyWeight(softIndex) — a displacement in metres —
/// rather than a driver formula of the pose.
/// A field may also carry how its moved skin is to be LIT, blended by the same weight: per mesh
/// the vertices' bind-space NORMAL deltas (`perMeshNormal`) and their OCCLUSION, 0..1, in the
/// delta's x (`perMeshOcclusion`). Empty for a field that only moves the skin a little (the
/// buttocks', the thighs', a breast's move or carry); the squash's twelve carry normals (a breast
/// that changes shape is lit as it is shaped), the fold contact's normals and occlusion.
struct SoftBodyField {
    std::string                                                    id;
    int                                                            softIndex = 0;
    std::vector<std::vector<std::pair<uint32_t, glm::vec3>>>       perMesh;
    std::vector<std::vector<std::pair<uint32_t, glm::vec3>>>       perMeshNormal;
    std::vector<std::vector<std::pair<uint32_t, glm::vec3>>>       perMeshOcclusion;
};

/// The BODY MESH SAMPLE for the self-collision volumes (bodymesh.h): every skinned vertex's
/// bind position with the bone that weighs most on it — but those of a zone @p skipMesh marks
/// (indexed as data.meshes: THE HAIR's card zones, which are no body's skin and move by
/// themselves).
std::vector<BodyMeshPoint> bodyMeshOf(const ModelData& data, const std::vector<char>* skipMesh = nullptr);

/// The joint that weighs most on a render vertex (the first of equals), or -1 when that joint is no
/// bone of @p boneCount or nothing weighs on it — the one reading of "the vertex's bone" for the
/// body mesh sample, the soft-body fields and the dent (breastdent.cpp), so a vertex is the same
/// bone's to all three.
int dominantJointOf(const Vertex& v, std::size_t boneCount);

/// THE SOFT-BODY DELTA FIELDS of the model @p data describes, per non-empty mesh of it
/// (@p meshCount of them, in the Model's order): the buttocks', a boneless breast's (or a
/// bone-carried breast's carry), the thighs' and each breast's squash, on every render vertex each
/// reaches. Empty when no field reaches a vertex.
/// @p armature has its rig and its body mesh sample by now (softbodyfields.cpp says what each
/// field is and which soft index it carries).
std::vector<SoftBodyField> softBodyFieldsOf(const ModelData& data, const Armature& armature, uint32_t meshCount);

} // namespace pose

#endif // SOFTBODYFIELDS_H
