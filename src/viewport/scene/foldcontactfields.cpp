// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file foldcontactfields.cpp
 * @brief The Model's side of FOLD CONTACT: the bake at import (bakeFoldContactFields) and the
 *        measure of a posed model (Model::foldOverlap). See foldcontactfields.h.
 *
 * THE BAKE, per fold: (1) THE REGION — every render vertex whose skin weights are partly the
 * fold's two segments' (Armature::foldSegments), vertices at one place welded into one point (a
 * UV seam's two copies must move as one), each point on the side whose bones weigh more, and
 * taking as much of the answer as it is the limb's AND as it is one side's (a point the two
 * segments share equally — the crease itself — does not move: it is where the skin turns over).
 * (2) THE LADDER — from the fold's limit down in kStepDeg rungs: the armature posed with that fold
 * alone, the pose correctives evaluated for it (a probe CorrectiveSet with no soft fields: the
 * figure's own joint correctives are part of the shape the contact is solved on), the region
 * skinned as the vertex stage skins it (cpuskinning.h), the contact solved (foldcontact.h), and
 * the answer taken back through each point's own skinning rotation into a BIND-space delta — so
 * the GPU, which adds deltas before it skins, moves the point by exactly the solved amount at that
 * rung. The ladder ends at the first rung at which the skins no longer press (the onset), or when
 * it runs out of rungs. (3) TWO SoftBodyFields per rung — its PRESS, with how the crease is LIT
 * (foldcontact::Shading: each point's occlusion and, where the solver's parameters ask for turned
 * normals, its normal delta taken back to the bind the same way; CorrectiveKind), and its SPREAD:
 * two weights, because the tab's Amount takes the spread on past 100 % and the press no further
 * (Armature::foldContactWeight).
 *
 * THE SOLVER'S NUMBERS are foldcontact::Params' defaults, each with a lever for looking at
 * another value in the application (bakeParams: POSESTUDIO_FOLD_RIM / _OCCLUSION_REACH in mm,
 * _RIM_SHARE, _SMOOTH, _SPREAD, _SPREAD_MOST, _OCCLUSION, _TURN in degrees).
 */

#include "foldcontactfields.h"

#include "armature.h"
#include "correctiveset.h"
#include "cpuskinning.h"
#include "foldcontact.h"
#include "ikrig.h"
#include "model.h"
#include "modeldata.h"
#include "parallelfor.h"
#include "softbodysettings.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>

namespace pose {

namespace {

constexpr float kStepDeg = 8.0f;        ///< The ladder's rungs are this far apart: the skin moves linearly between two solved contacts.
constexpr float kLeastDeg = 24.0f;      ///< No rung under this fold (a limb all but straight has no frame to solve in).
constexpr float kLeastShare = 0.02f;    ///< A vertex less than this the limb's is not part of the fold's region.
constexpr float kLimbFrom = 0.05f;      ///< A point takes none of the answer while it is under this much the limb's ...
constexpr float kLimbTo = 0.60f;        ///< ... and all of it from here.
constexpr float kOneSideTo = 0.30f;     ///< ... and all of it once one segment outweighs the other by this share of the two (none where they are equal: the crease).
constexpr float kLeastPress = 0.0003f;  ///< A rung that presses no point further than this (m, figure-scaled) is no contact: the onset.
constexpr float kLeastDelta = 0.00005f; ///< A delta under this (m, figure-scaled) is not stored.
constexpr float kLeastTurn = 0.02f;     ///< A normal that turned by less than this (the delta's length: about a degree) is not stored.
constexpr float kLeastOcclusion = 0.02f; ///< An occlusion under this is not stored.
constexpr float kWeld = 100000.0f;      ///< Vertices within a hundredth of a millimetre are one point.

const bool kOff = std::getenv("POSESTUDIO_NO_FOLD_CONTACT") != nullptr;
const bool kShade = std::getenv("POSESTUDIO_FOLD_CONTACT_NO_SHADING") == nullptr; ///< The A/B: the skin moved, lit as it was.
const bool kTrace = std::getenv("POSESTUDIO_FOLD_CONTACT_TRACE") != nullptr;

float smooth01(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float envOr(const char* name, float fallback) {
    const char* text = std::getenv(name);
    return (text != nullptr && *text != '\0') ? static_cast<float>(std::atof(text)) : fallback;
}

/// The solver's numbers for a bake: foldcontact::Params' own, each with a lever for looking at
/// another value in the application (read once; the lengths in millimetres).
const foldcontact::Params& bakeParams() {
    static const foldcontact::Params params = [] {
        foldcontact::Params p;
        p.rim = envOr("POSESTUDIO_FOLD_RIM", p.rim * 1000.0f) / 1000.0f;
        p.rimShare = envOr("POSESTUDIO_FOLD_RIM_SHARE", p.rimShare);
        p.smoothPasses = static_cast<int>(envOr("POSESTUDIO_FOLD_SMOOTH", static_cast<float>(p.smoothPasses)));
        p.lip = envOr("POSESTUDIO_FOLD_LIP", p.lip);
        p.lipMost = envOr("POSESTUDIO_FOLD_LIP_MOST", p.lipMost * 1000.0f) / 1000.0f;
        p.lipReach = envOr("POSESTUDIO_FOLD_LIP_REACH", p.lipReach * 1000.0f) / 1000.0f;
        p.lipPeak = envOr("POSESTUDIO_FOLD_LIP_PEAK", p.lipPeak);
        p.lipWide = envOr("POSESTUDIO_FOLD_LIP_WIDE", p.lipWide * 1000.0f) / 1000.0f;
        p.lipTrustFrom = envOr("POSESTUDIO_FOLD_LIP_TRUST_FROM", p.lipTrustFrom);
        p.lipTrustTo = envOr("POSESTUDIO_FOLD_LIP_TRUST_TO", p.lipTrustTo);
        p.lipWedge = envOr("POSESTUDIO_FOLD_LIP_WEDGE", p.lipWedge);
        p.lipSmooth = static_cast<int>(envOr("POSESTUDIO_FOLD_LIP_SMOOTH", static_cast<float>(p.lipSmooth)));
        p.swellFrom = envOr("POSESTUDIO_FOLD_SWELL_FROM", p.swellFrom * 1000.0f) / 1000.0f;
        p.swellTo = envOr("POSESTUDIO_FOLD_SWELL_TO", p.swellTo * 1000.0f) / 1000.0f;
        p.shadeGain = envOr("POSESTUDIO_FOLD_SHADE_GAIN", p.shadeGain);
        p.spread = envOr("POSESTUDIO_FOLD_SPREAD", p.spread);
        p.spreadAway = envOr("POSESTUDIO_FOLD_SPREAD_AWAY", p.spreadAway * 1000.0f) / 1000.0f;
        p.spreadMost = envOr("POSESTUDIO_FOLD_SPREAD_MOST", p.spreadMost);
        p.mostTurnDeg = envOr("POSESTUDIO_FOLD_TURN", p.mostTurnDeg);
        p.occlusionMost = envOr("POSESTUDIO_FOLD_OCCLUSION", p.occlusionMost);
        p.occlusionReach = envOr("POSESTUDIO_FOLD_OCCLUSION_REACH", p.occlusionReach * 1000.0f) / 1000.0f;
        return p;
    }();
    return params;
}

/// A welded place: the position on a hundredth-of-a-millimetre lattice.
struct Place {
    int x, y, z;
    bool operator==(const Place& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct PlaceHash {
    std::size_t operator()(const Place& p) const {
        std::uint64_t h = static_cast<std::uint32_t>(p.x) * 0x9E3779B97F4A7C15ull;
        h ^= (static_cast<std::uint32_t>(p.y) + 0x7F4A7C15ull) * 0xC2B2AE3D27D4EB4Full + (h << 6) + (h >> 2);
        h ^= (static_cast<std::uint32_t>(p.z) + 0x165667B1ull) * 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        return static_cast<std::size_t>(h);
    }
};

/// One render vertex of a region and the point it is.
struct Copy {
    uint32_t mesh;
    uint32_t vertex;
    uint32_t point;
};

/// One rung of a fold's ladder: its angle and, per point, the bind-space delta of its place, the
/// bind-space delta of its normal, and its occlusion.
struct Rung {
    float                  deg = 0.0f;
    std::vector<glm::vec3> delta;       ///< The PRESS (along the fold's normal) ...
    std::vector<glm::vec3> spread;      ///< ... and the SPREAD (along the hinge): two fields, scaled apart by the tab's Amount.
    std::vector<glm::vec3> normalDelta;
    std::vector<float>     occlusion;
    foldcontact::Report    report;
};

} // namespace

void bakeFoldContactFields(const ModelData& data, Armature& armature, uint32_t meshCount, bool linearSkinning,
                           std::vector<SoftBodyField>& softFields, std::vector<FoldRegion>& regions) {
    regions.clear();
    if (kOff || armature.foldCount() == 0 || data.bones.empty()) {
        return;
    }
    const auto started = std::chrono::steady_clock::now();
    std::vector<const MeshData*> meshes;
    meshes.reserve(meshCount);
    for (const MeshData& md : data.meshes) {
        if (!md.indices.empty()) {
            meshes.push_back(&md);
        }
    }
    // The figure's own pose correctives, as the vertex stage will blend them (no soft fields: this
    // set exists for the bake alone — the Model's own is built after, with the fields in).
    CorrectiveSet                      probe;
    std::vector<std::vector<uint32_t>> ranges;
    std::vector<CorrectiveEntry>       entries;
    if (!data.correctives.empty()) {
        probe.build(data, ranges, entries);
    }
    const float       scale = (armature.ikRig() != nullptr && armature.ikRig()->sizeScale() > 0.0f) ? armature.ikRig()->sizeScale() : 1.0f;
    const std::size_t boneCount = armature.boneCount();
    const foldcontact::Params& params = bakeParams();
    bool                       posed = false;

    for (int fi = 0; fi < armature.foldCount(); ++fi) {
        const auto foldStarted = std::chrono::steady_clock::now();
        const armaturestate::FoldJoint fold = armature.fold(fi);
        std::vector<signed char>       boneSide;
        armature.foldSegments(fi, boneSide);

        // (1) THE REGION.
        FoldRegion                                    region;
        std::vector<Copy>                             copies;
        std::unordered_map<Place, uint32_t, PlaceHash> pointAt;
        std::vector<std::vector<int>>                 pointOfVertex(meshes.size());
        region.fold = fi;
        for (uint32_t k = 0; k < meshes.size(); ++k) {
            const std::vector<Vertex>& vertices = meshes[k]->vertices;
            for (uint32_t lv = 0; lv < vertices.size(); ++lv) {
                const Vertex& v = vertices[lv];
                float         upper = 0.0f;
                float         lower = 0.0f;
                for (int j = 0; j < 4; ++j) {
                    if (v.weights[j] <= 0.0f || v.joints[j] >= boneCount) {
                        continue;
                    }
                    const signed char s = boneSide[v.joints[j]];
                    if (s > 0) {
                        upper += v.weights[j];
                    } else if (s < 0) {
                        lower += v.weights[j];
                    }
                }
                const float limb = upper + lower;
                if (limb < kLeastShare) {
                    continue;
                }
                const Place place{static_cast<int>(std::lround(v.pos.x * kWeld)), static_cast<int>(std::lround(v.pos.y * kWeld)),
                                  static_cast<int>(std::lround(v.pos.z * kWeld))};
                const auto [it, added] = pointAt.try_emplace(place, static_cast<uint32_t>(region.vertex.size()));
                if (added) {
                    region.vertex.emplace_back(k, lv);
                    region.side.push_back(upper >= lower ? 1 : -1);
                    region.weight.push_back(smooth01(kLimbFrom, kLimbTo, limb) * smooth01(0.0f, kOneSideTo, std::abs(upper - lower) / limb));
                }
                if (pointOfVertex[k].empty()) {
                    pointOfVertex[k].assign(vertices.size(), -1);
                }
                pointOfVertex[k][lv] = static_cast<int>(it->second);
                copies.push_back({k, lv, it->second});
            }
        }
        for (uint32_t k = 0; k < meshes.size(); ++k) {
            const MeshData& md = *meshes[k];
            if (pointOfVertex[k].empty() || md.opacity < 0.999f || md.hasOpacityMask) {
                continue; // (the opaque skin is the surface: a lash card or a clear shell is carried, never a collider)
            }
            for (std::size_t t = 0; t + 2 < md.indices.size(); t += 3) {
                const int a = pointOfVertex[k][md.indices[t]];
                const int b = pointOfVertex[k][md.indices[t + 1]];
                const int c = pointOfVertex[k][md.indices[t + 2]];
                if (a >= 0 && b >= 0 && c >= 0) {
                    region.triangles.push_back(static_cast<uint32_t>(a));
                    region.triangles.push_back(static_cast<uint32_t>(b));
                    region.triangles.push_back(static_cast<uint32_t>(c));
                }
            }
        }
        if (region.triangles.empty()) {
            continue;
        }
        const std::size_t pointCount = region.vertex.size();

        // (2) THE LADDER, from the limit down.
        std::vector<Rung>      rungs;
        std::vector<glm::vec3> positions(pointCount);
        std::vector<glm::vec3> normals(pointCount);
        std::vector<glm::vec4> reals(pointCount);                          // each point's skinning rotation (dual-quaternion skinning) ...
        std::vector<glm::mat3> linears(linearSkinning ? pointCount : 0);   // ... or its blended matrix (linear skinning)
        std::vector<glm::vec3> displacement;
        std::vector<glm::vec3> sideways;
        foldcontact::Shading   shading;
        float                  onset = fold.mostDeg;
        for (int s = 0; s < armaturestate::FoldJoint::kMaxSamples; ++s) {
            const float deg = fold.mostDeg - static_cast<float>(s) * kStepDeg;
            if (deg < kLeastDeg) {
                break;
            }
            armature.poseFoldSample(fi, deg);
            posed = true;
            probe.evaluateIfMoved(armature);
            const std::vector<float>&     weights = probe.weights();
            const std::vector<glm::vec4>& dq = armature.skinDualQuats();
            const std::size_t             jointCount = dq.size() / 2;
            if (jointCount == 0) {
                break;
            }
            constexpr std::size_t kChunk = 2048;
            parallelFor(static_cast<int>((pointCount + kChunk - 1) / kChunk), [&](int chunk) {
                const std::size_t begin = static_cast<std::size_t>(chunk) * kChunk;
                const std::size_t end = std::min(pointCount, begin + kChunk);
                for (std::size_t p = begin; p < end; ++p) {
                    const uint32_t k = region.vertex[p].first;
                    const uint32_t lv = region.vertex[p].second;
                    const Vertex&  in = meshes[k]->vertices[lv];
                    // applyCorrectives: the bind position plus the vertex's weighted deltas.
                    glm::vec3 bind = in.pos;
                    if (k < ranges.size() && lv < ranges[k].size()) {
                        const uint32_t count = ranges[k][lv] & 0xFFu;
                        const uint32_t first = ranges[k][lv] >> 8;
                        for (uint32_t e = first; e < first + count && e < entries.size(); ++e) {
                            // (The probe holds the pose correctives alone: every entry a displacement.)
                            const uint32_t index = correctiveIndex(entries[e].corrective);
                            if (index < weights.size() && correctiveKind(entries[e].corrective) == CorrectiveKind::Position) {
                                bind += weights[index] * entries[e].delta;
                            }
                        }
                    }
                    if (linearSkinning) {
                        glm::vec3 position(0.0f);
                        glm::vec3 normal(0.0f);
                        glm::mat3 m(0.0f);
                        for (int j = 0; j < 4; ++j) {
                            const float       w = in.weights[j];
                            const std::size_t jt = cpuskin::jointIndex(in.joints[j], jointCount);
                            position += w * cpuskin::dualQuatTransform(dq[2 * jt], dq[2 * jt + 1], bind);
                            normal += w * cpuskin::quatRotate(dq[2 * jt], in.normal);
                            for (int c = 0; c < 3; ++c) {
                                glm::vec3 axis(0.0f);
                                axis[c] = 1.0f;
                                m[c] += w * cpuskin::quatRotate(dq[2 * jt], axis);
                            }
                        }
                        positions[p] = position;
                        normals[p] = normal;
                        linears[p] = m;
                    } else {
                        glm::vec4 real;
                        glm::vec4 dual;
                        cpuskin::blendDualQuat(in, dq, jointCount, real, dual);
                        positions[p] = cpuskin::dualQuatTransform(real, dual, bind);
                        normals[p] = cpuskin::quatRotate(real, in.normal);
                        reals[p] = real;
                    }
                }
            });
            foldcontact::Input in;
            in.positions = &positions;
            in.normals = &normals;
            in.side = &region.side;
            in.weight = &region.weight;
            in.triangles = &region.triangles;
            in.scale = scale;
            in.frame = foldcontact::makeFrame(glm::vec3(armature.poseGlobal(static_cast<std::size_t>(fold.bone))[3]),
                                              glm::vec3(armature.poseGlobal(static_cast<std::size_t>(fold.upper))[3]),
                                              glm::vec3(armature.poseGlobal(static_cast<std::size_t>(fold.end))[3]));
            Rung rung;
            rung.deg = deg;
            if (!foldcontact::solve(in, params, displacement, rung.report, kShade ? &shading : nullptr, &sideways) ||
                rung.report.mostPress < kLeastPress * scale) {
                onset = deg; // (the skins do not press at this rung: the one above fades in from here)
                break;
            }
            // Back through each point's own skinning rotation: the delta the vertex stage adds
            // BEFORE it skins, for the solved move after — of the point's place, and of its normal
            // (the vertex stage normalizes the sum, so the delta of two unit normals is enough).
            const auto toBind = [&](std::size_t p, const glm::vec3& d) {
                if (d == glm::vec3(0.0f)) {
                    return glm::vec3(0.0f);
                }
                if (linearSkinning) {
                    const float det = glm::determinant(linears[p]);
                    return std::abs(det) > 1.0e-3f ? glm::inverse(linears[p]) * d : glm::transpose(linears[p]) * d;
                }
                return cpuskin::quatRotate(glm::vec4(-glm::vec3(reals[p]), reals[p].w), d);
            };
            rung.delta.resize(pointCount);
            rung.spread.resize(pointCount);
            for (std::size_t p = 0; p < pointCount; ++p) {
                rung.delta[p] = toBind(p, displacement[p]);
                rung.spread[p] = toBind(p, sideways[p]);
            }
            if (kShade && shading.normal.size() == pointCount) {
                rung.normalDelta.assign(pointCount, glm::vec3(0.0f));
                rung.occlusion = shading.occlusion;
                if (params.mostTurnDeg > 0.0f) {
                    for (std::size_t p = 0; p < pointCount; ++p) {
                        const float     length = glm::length(normals[p]);
                        const glm::vec3 was = length > 1.0e-6f ? normals[p] / length : normals[p];
                        rung.normalDelta[p] = toBind(p, shading.normal[p] - was);
                    }
                }
            }
            onset = deg - kStepDeg; // (should the ladder run out of rungs: the last fades in over one step)
            rungs.push_back(std::move(rung));
        }
        if (rungs.empty()) {
            if (kTrace) {
                std::fprintf(stderr, "[fold-contact] %s: %zu points, %zu triangles — the two segments never meet\n",
                             armature.boneName(static_cast<std::size_t>(fold.bone)).c_str(), pointCount, region.triangles.size() / 3);
            }
            continue;
        }
        std::reverse(rungs.begin(), rungs.end()); // (ascending: the armature's order)
        float degs[armaturestate::FoldJoint::kMaxSamples] = {};
        for (std::size_t r = 0; r < rungs.size(); ++r) {
            degs[r] = rungs[r].deg;
        }
        armature.setFoldSamples(fi, degs, static_cast<int>(rungs.size()), onset);

        // (3) THE FIELDS: two per rung — its press, with how the crease is lit, and its spread —
        // on every render vertex of each point that moves.
        const float least2 = (kLeastDelta * scale) * (kLeastDelta * scale);
        std::size_t stored = 0;
        for (std::size_t r = 0; r < rungs.size(); ++r) {
            const std::string name = "softbody:fold_" + armature.boneName(static_cast<std::size_t>(fold.bone)) + "_" +
                                     std::to_string(static_cast<int>(std::lround(rungs[r].deg)));
            const bool shaded = !rungs[r].normalDelta.empty();
            SoftBodyField out;
            out.id = name + "_spread";
            out.softIndex = Armature::kSoftBodyFoldBase + fi * Armature::kFoldFields + Armature::kFoldSamples + static_cast<int>(r);
            out.perMesh.resize(meshCount);
            if (shaded) {
                out.perMeshNormal.resize(meshCount); // (the normals turn with the swell: its field, its weight)
            }
            for (const Copy& c : copies) {
                if (c.mesh >= meshCount) {
                    continue;
                }
                const glm::vec3& delta = rungs[r].spread[c.point];
                if (glm::dot(delta, delta) > least2) {
                    out.perMesh[c.mesh].emplace_back(c.vertex, delta);
                    ++stored;
                }
                if (shaded) {
                    const glm::vec3& turn = rungs[r].normalDelta[c.point];
                    if (glm::dot(turn, turn) > kLeastTurn * kLeastTurn) {
                        out.perMeshNormal[c.mesh].emplace_back(c.vertex, turn);
                        ++stored;
                    }
                }
            }
            softFields.push_back(std::move(out));

            SoftBodyField field;
            field.id = name;
            field.softIndex = Armature::kSoftBodyFoldBase + fi * Armature::kFoldFields + static_cast<int>(r);
            field.perMesh.resize(meshCount);
            if (shaded) {
                field.perMeshOcclusion.resize(meshCount); // (the crease's shadow is the contact's: the press field's)
            }
            for (const Copy& c : copies) {
                if (c.mesh >= meshCount) {
                    continue;
                }
                const glm::vec3& delta = rungs[r].delta[c.point];
                if (glm::dot(delta, delta) > least2) {
                    field.perMesh[c.mesh].emplace_back(c.vertex, delta);
                    ++stored;
                }
                if (shaded) {
                    const float occlusion = rungs[r].occlusion[c.point];
                    if (occlusion > kLeastOcclusion) {
                        field.perMeshOcclusion[c.mesh].emplace_back(c.vertex, glm::vec3(occlusion, 0.0f, 0.0f));
                        ++stored;
                    }
                }
            }
            softFields.push_back(std::move(field));
        }
        if (kTrace) {
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - foldStarted).count();
            std::fprintf(stderr, "[fold-contact] %s: %zu points, %zu triangles, %zu rungs from %.0f degrees (onset %.0f), %zu deltas, %.1f ms\n",
                         armature.boneName(static_cast<std::size_t>(fold.bone)).c_str(), pointCount, region.triangles.size() / 3, rungs.size(),
                         rungs.front().deg, onset, stored, ms);
            for (const Rung& rung : rungs) {
                std::fprintf(stderr, "[fold-contact]   %5.0f deg: %5.1f mm inside each other (%6.1f cm3 over %5.1f cm2) -> pressed %4.1f mm, spread %4.1f mm, lip %4.1f mm, %d points\n",
                             rung.deg, rung.report.overlapDepth * 1000.0f, rung.report.overlapVolume * 1.0e6f, rung.report.overlapArea * 1.0e4f,
                             rung.report.mostPress * 1000.0f, rung.report.mostSpread * 1000.0f, rung.report.mostLip * 1000.0f, rung.report.moved);
            }
        }
        regions.push_back(std::move(region));
    }
    if (posed) {
        armature.resetPose();
    }
    if (kTrace) {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        std::fprintf(stderr, "[fold-contact] %zu of %d folds baked in %.1f ms\n", regions.size(), armature.foldCount(), ms);
    }
}

foldcontact::Report Model::foldOverlap(int fold, bool bare) {
    if (bare) {
        // The same pose with the fields' weights at 0: the part switched off for this one
        // measure, the correctives' weights re-evaluated either side of it (a test's reading —
        // no frame is recorded in between, and the weights end as they began).
        const bool was = softbody::g_foldContact;
        softbody::g_foldContact = false;
        m_correctives.refresh(m_armature);
        const foldcontact::Report report = foldOverlap(fold, false);
        softbody::g_foldContact = was;
        m_correctives.refresh(m_armature);
        return report;
    }
    for (const FoldRegion& region : m_foldRegions) {
        if (region.fold != fold || fold >= m_armature.foldCount()) {
            continue;
        }
        // The region's skin as it is drawn: each mesh it reaches, posed by the vertex stage's twin.
        std::unordered_map<uint32_t, PosedMesh> posed;
        const std::size_t                       count = region.vertex.size();
        std::vector<glm::vec3>                  positions(count);
        std::vector<glm::vec3>                  normals(count);
        for (std::size_t p = 0; p < count; ++p) {
            const uint32_t mesh = region.vertex[p].first;
            auto           it = posed.find(mesh);
            if (it == posed.end()) {
                it = posed.emplace(mesh, PosedMesh()).first;
                bakePosedMesh(mesh, it->second);
            }
            const uint32_t lv = region.vertex[p].second;
            if (lv < it->second.positions.size()) {
                positions[p] = it->second.positions[lv];
                normals[p] = it->second.normals[lv];
            }
        }
        const armaturestate::FoldJoint& f = m_armature.fold(fold);
        foldcontact::Input              in;
        in.positions = &positions;
        in.normals = &normals;
        in.side = &region.side;
        in.weight = &region.weight;
        in.triangles = &region.triangles;
        in.scale = (m_armature.ikRig() != nullptr && m_armature.ikRig()->sizeScale() > 0.0f) ? m_armature.ikRig()->sizeScale() : 1.0f;
        in.frame = foldcontact::makeFrame(m_armature.boneWorldPosition(static_cast<std::size_t>(f.bone)),
                                          m_armature.boneWorldPosition(static_cast<std::size_t>(f.upper)),
                                          m_armature.boneWorldPosition(static_cast<std::size_t>(f.end)));
        return foldcontact::measure(in, foldcontact::Params());
    }
    return foldcontact::Report();
}

} // namespace pose
