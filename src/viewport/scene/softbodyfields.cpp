// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file softbodyfields.cpp
 * @brief The per-vertex import helpers of a skinned model: its body mesh sample and the
 *        soft-body delta fields the armature lays over its skin. See softbodyfields.h.
 */

#include "softbodyfields.h"

#include "armature.h"  // the fields' weights (buttockFieldWeight, thighFieldWeight, breastFieldWeights) and their indices
#include "modeldata.h" // ModelData / MeshData: the importer's meshes
#include "vertex.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace pose {

namespace {

/// The joint that weighs most on vertex @p v — whose skin it is, for the body mesh sample and
/// the soft-body fields — or -1 for an unweighted vertex or a joint index past @p boneCount.
int dominantJointOf(const Vertex& v, std::size_t boneCount) {
    int best = 0;
    for (int j = 1; j < 4; ++j) {
        if (v.weights[j] > v.weights[best]) {
            best = j;
        }
    }
    return (v.weights[best] > 0.0f && v.joints[best] < boneCount) ? static_cast<int>(v.joints[best]) : -1;
}

} // namespace

/// The BODY MESH SAMPLE for the self-collision volumes (bodymesh.h): every skinned vertex's
/// bind position with the bone that weighs most on it.
std::vector<BodyMeshPoint> bodyMeshOf(const ModelData& data) {
    std::vector<BodyMeshPoint> bodyMesh;
    for (const MeshData& meshData : data.meshes) {
        if (meshData.indices.empty()) {
            continue;
        }
        for (const Vertex& v : meshData.vertices) {
            const int bone = dominantJointOf(v, data.bones.size());
            if (bone >= 0) {
                bodyMesh.push_back({v.pos, bone});
            }
        }
    }
    return bodyMesh;
}

/// THE SOFT-BODY DELTA FIELDS: per cheek two correctives (armaturebuttocks.cpp) — a delta of
/// the field's weight along the lateral axis and one along the trunk — per BONELESS BREAST
/// three (armaturebreastfield.cpp: sideways, along the chest, out along the tether; none on a
/// figure whose breasts ride pectoral bones) and per THIGH three (armaturethighs.cpp: along the
/// bind's x, y and z, the thigh bone's own frame), on every render vertex the field reaches,
/// blended by the GPU at the mass's displacement. The indices are the armature's (softBodyWeight).
/// Per non-empty mesh of @p data (@p meshCount of them, in the Model's order); empty when no
/// field reaches a vertex. @p armature has its rig and its body mesh sample by now.
std::vector<SoftBodyField> softBodyFieldsOf(const ModelData& data, const Armature& armature, uint32_t meshCount) {
    std::vector<SoftBodyField> softFields;
    constexpr std::size_t kButtockFields = Armature::kSoftBodyButtockFields;
    constexpr std::size_t kBreastBase = Armature::kSoftBodyBreastBase;
    // (The thighs' six stand after the breasts' in this list; their soft indices are the
    // armature's own range, after the folds'.)
    const std::size_t kThighFirst = kButtockFields + Armature::kSoftBodyBreastFields;
    // (... and the breasts' squash, six a side, after the thighs' in this list and in the indices.)
    const std::size_t kSquashFirst = kThighFirst + Armature::kSoftBodyThighFields;
    softFields.resize(kSquashFirst + Armature::kSoftBodySquashFields);
    static const char* const kStrainNames[6] = {"xx", "yy", "zz", "xy", "xz", "yz"};
    for (std::size_t f = 0; f < softFields.size(); ++f) {
        softFields[f].softIndex = static_cast<int>(f);
        if (f >= kSquashFirst) {
            const std::size_t q = f - kSquashFirst;
            softFields[f].id = std::string("softbody:breast_squash_") + (q < 6 ? "l_" : "r_") + kStrainNames[q % 6];
            softFields[f].softIndex = Armature::kSoftBodySquashBase + static_cast<int>(q);
            softFields[f].perMeshNormal.resize(meshCount); // (the squashed skin's normals turn with it)
        } else if (f < kButtockFields) {
            softFields[f].id = std::string("softbody:buttock_") + (f < 2 ? "l_" : "r_") + (f % 2 == 0 ? "x" : "y");
        } else if (f < kThighFirst) {
            const std::size_t b = f - kBreastBase;
            softFields[f].id = std::string("softbody:breast_") + (b < 3 ? "l_" : "r_") + "xyz"[b % 3];
        } else {
            const std::size_t t = f - kThighFirst;
            softFields[f].id = std::string("softbody:thigh_") + (t < 3 ? "l_" : "r_") + "xyz"[t % 3];
            softFields[f].softIndex = Armature::kSoftBodyThighBase + static_cast<int>(t);
        }
        softFields[f].perMesh.resize(meshCount);
    }
    // POSESTUDIO_BREAST_SHARE_TRACE=1: the contact's estimate of the skin's share of a breast's
    // motion (the armature's edge grid, made from the dominant bones alone) against the vertices'
    // real weight on the breast's bone — per tenth of real weight, the mean estimate.
    static const bool kShareTrace = std::getenv("POSESTUDIO_BREAST_SHARE_TRACE") != nullptr;
    double            shareSum[2][10] = {};
    int               shareCount[2][10] = {};
    uint32_t k = 0;
    bool     any = false;
    for (const MeshData& meshData : data.meshes) {
        if (meshData.indices.empty()) {
            continue;
        }
        for (uint32_t lv = 0; lv < meshData.vertices.size(); ++lv) {
            const Vertex& v = meshData.vertices[lv];
            const int     bone = dominantJointOf(v, data.bones.size());
            if (kShareTrace) {
                for (int s = 0; s < 2; ++s) {
                    glm::vec3   lever(0.0f);
                    float       normalShare = 0.0f;
                    float       real = 0.0f;
                    armature.breastSquashFieldAt(s, v.pos, v.joints, v.weights, bone, lever, normalShare, nullptr, &real);
                    const float estimate = armature.breastSkinShareOf(s, v.pos);
                    if (real > 0.005f || estimate > 0.005f) {
                        const int bin = std::min(9, static_cast<int>(real * 10.0f));
                        shareSum[s][bin] += static_cast<double>(estimate);
                        ++shareCount[s][bin];
                    }
                }
            }
            int           side = -1;
            const float   w = armature.buttockFieldWeight(v.pos, bone, side);
            if (w > 1e-3f && side >= 0) {
                softFields[static_cast<std::size_t>(side) * 2].perMesh[k].push_back({lv, glm::vec3(w, 0.0f, 0.0f)});
                softFields[static_cast<std::size_t>(side) * 2 + 1].perMesh[k].push_back({lv, glm::vec3(0.0f, w, 0.0f)});
                any = true;
            }
            int         thigh = -1;
            const float thighWeight = armature.thighFieldWeight(v.pos, v.joints, v.weights, thigh);
            if (thighWeight > 1e-3f && thigh >= 0) {
                for (int axis = 0; axis < 3; ++axis) {
                    glm::vec3 delta(0.0f);
                    delta[axis] = thighWeight;
                    softFields[kThighFirst + static_cast<std::size_t>(thigh) * 3 + static_cast<std::size_t>(axis)].perMesh[k].push_back({lv, delta});
                }
                any = true;
            }
            // A BREAST'S SQUASH (armaturebreastsquash.cpp): per component of the strain, what it
            // makes of this vertex's lever from the breast's anchor — by the share of the breast's
            // change of shape the vertex's skin takes — and how it turns the vertex's normal
            // (the inverse transpose of 1 + E, to first order: -E n).
            for (std::size_t s = 0; s < 2; ++s) {
                glm::vec3   lever(0.0f);
                float       normalShare = 0.0f, carry = 0.0f;
                glm::vec3   across(1.0f);
                const float share = armature.breastSquashFieldAt(static_cast<int>(s), v.pos, v.joints, v.weights, bone, lever, normalShare, &carry, nullptr, &across);
                // (THE CARRY of a breast a bone carries — the three displacement fields a boneless
                // breast's field fills: what a limb's push moves this skin by beyond its weight on
                // the breast's bone, so that the breast's body goes as one — by how far it stands
                // out of the chest wall as well, axis by axis: it shears from its base.)
                for (int axis = 0; axis < 3; ++axis) {
                    const float carried = carry + share * (across[axis] - 1.0f);
                    if (std::abs(carried) > 1e-3f) {
                        glm::vec3 delta(0.0f);
                        delta[axis] = carried;
                        softFields[kBreastBase + s * 3 + static_cast<std::size_t>(axis)].perMesh[k].push_back({lv, delta});
                        any = true;
                    }
                }
                if (share <= 1e-3f) {
                    continue;
                }
                for (int c = 0; c < 6; ++c) {
                    float unit[6] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
                    unit[c] = 1.0f;
                    SoftBodyField&  field = softFields[kSquashFirst + s * 6 + static_cast<std::size_t>(c)];
                    const glm::vec3 delta = share * across * Armature::breastSquashMove(unit, lever);
                    if (glm::dot(delta, delta) > 1e-14f) {
                        field.perMesh[k].push_back({lv, delta});
                        any = true;
                    }
                    const glm::vec3 turn = -(share * normalShare) * Armature::breastSquashMove(unit, v.normal);
                    if (glm::dot(turn, turn) > 1e-10f) {
                        field.perMeshNormal[k].push_back({lv, turn});
                        any = true;
                    }
                }
            }
            float breast[2] = {0.0f, 0.0f};
            armature.breastFieldWeights(v.pos, bone, breast);
            for (std::size_t s = 0; s < 2; ++s) {
                if (breast[s] > 1e-3f) {
                    for (int axis = 0; axis < 3; ++axis) {
                        glm::vec3 delta(0.0f);
                        delta[axis] = breast[s];
                        softFields[kBreastBase + s * 3 + static_cast<std::size_t>(axis)].perMesh[k].push_back({lv, delta});
                    }
                    any = true;
                }
            }
        }
        ++k;
    }
    if (kShareTrace) {
        for (int s = 0; s < 2; ++s) {
            std::fprintf(stderr, "[breast-share] %s, the estimate by tenths of the real skin weight:", s == 0 ? "L" : "R");
            for (int bin = 0; bin < 10; ++bin) {
                std::fprintf(stderr, " %.1f:%s", 0.1 * bin, shareCount[s][bin] > 0 ? std::to_string(shareSum[s][bin] / shareCount[s][bin]).substr(0, 4).c_str() : "-");
            }
            std::fprintf(stderr, " (vertices:");
            for (int bin = 0; bin < 10; ++bin) {
                std::fprintf(stderr, " %d", shareCount[s][bin]);
            }
            std::fprintf(stderr, ")\n");
        }
    }
    if (!any) {
        softFields.clear();
    }
    return softFields;
}

} // namespace pose
