// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file foldcontactfields.cpp
 * @brief The Model's side of FOLD CONTACT: the bake at import (bakeFoldContactFields) and the
 *        measure of a posed model (Model::foldOverlap). See foldcontactfields.h.
 *
 * THE BAKE, per fold, is three steps — the three functions below, in this order:
 * (1) THE REGION (buildFoldRegion) — every render vertex whose skin weights are partly the
 * fold's two segments' (Armature::foldSegments), vertices at one place welded into one point (a
 * UV seam's two copies must move as one), each point on the side whose bones weigh more, and
 * taking as much of the answer as it is the limb's AND as it is one side's (a point the two
 * segments share equally — the crease itself — does not move: it is where the skin turns over).
 * (2) THE LADDER (solveFoldLadder) — from the fold's limit down in kStepDeg rungs: the armature
 * posed with that fold alone, the pose correctives evaluated for it (a probe CorrectiveSet with no
 * soft fields: the figure's own joint correctives are part of the shape the contact is solved on),
 * the region skinned as the vertex stage skins it (cpuskinning.h), the contact solved
 * (foldcontact.h), and the answer taken back through each point's own skinning rotation into a
 * BIND-space delta — so the GPU, which adds deltas before it skins, moves the point by exactly the
 * solved amount at that rung. The ladder ends at the first rung at which the skins no longer press
 * (the onset), or when it runs out of rungs.
 * (3) THE FIELDS (appendFoldFields) — TWO SoftBodyFields per rung: its PRESS, with the crease's
 * OCCLUSION (foldcontact::Shading; CorrectiveKind::Occlusion), and its SWELL — the spread at the
 * sides and the lips beside the contact's edge — with the NORMAL DELTAS the swell turns, taken
 * back to the bind the same way (CorrectiveKind::Normal: the pressed skin is hidden, so it is the
 * swell's field that carries how the moved skin is lit). Two weights, because the tab's Amount
 * takes the swell on past 100 % and the press no further (Armature::foldContactWeight).
 *
 * THE SOLVER'S NUMBERS are foldcontact::Params' defaults, each with a lever for looking at
 * another value in the application — every one is read in bakeParams below: POSESTUDIO_FOLD_RIM,
 * _LIP_MOST, _LIP_REACH, _LIP_WIDE, _SWELL_FROM, _SWELL_TO, _SPREAD_AWAY and _OCCLUSION_REACH in
 * millimetres; _TURN in degrees; _SMOOTH and _LIP_SMOOTH as counts; _RIM_SHARE, _LIP, _LIP_PEAK,
 * _LIP_TRUST_FROM, _LIP_TRUST_TO, _LIP_WEDGE, _SHADE_GAIN, _SPREAD, _SPREAD_MOST and _OCCLUSION
 * as shares. POSESTUDIO_FOLD_CONTACT_TRACE prints each fold's ladder and a checksum of the fields
 * it stored (two imports of one figure by one build print the same checksum).
 */

#include "foldcontactfields.h"

#include "armature.h"
#include "correctiveset.h"
#include "cpuskinning.h"
#include "envlever.h" // envNonEmptyOr, envSet
#include "foldcontact.h"
#include "ikrig.h"
#include "model.h"
#include "modeldata.h"
#include "parallelfor.h"
#include "smoothstep.h" // smooth01
#include "softbodysettings.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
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

// The soft indices the fields are filed under (appendFoldFields) are what Armature::softBodyWeight
// decodes: a fold's block is kFoldFields wide — its rungs' presses first, their swells
// kFoldSamples further on — and a ladder never has more rungs than a block has places.
static_assert(Armature::kFoldFields == 2 * Armature::kFoldSamples, "a fold's block holds a press and a swell per rung");
static_assert(Armature::kFoldSamples == armaturestate::FoldJoint::kMaxSamples, "a ladder's rungs fit a fold's block");

const bool kOff = envSet("POSESTUDIO_NO_FOLD_CONTACT");
const bool kShade = !envSet("POSESTUDIO_FOLD_CONTACT_NO_SHADING"); ///< The A/B: the skin moved, lit as it was.
const bool kTrace = envSet("POSESTUDIO_FOLD_CONTACT_TRACE");

/// The solver's numbers for a bake: foldcontact::Params' own, each with a lever for looking at
/// another value in the application (read once; the lengths in millimetres).
const foldcontact::Params& bakeParams() {
    static const foldcontact::Params params = [] {
        foldcontact::Params p;
        p.rim = envNonEmptyOr("POSESTUDIO_FOLD_RIM", p.rim * 1000.0f) / 1000.0f;
        p.rimShare = envNonEmptyOr("POSESTUDIO_FOLD_RIM_SHARE", p.rimShare);
        p.smoothPasses = static_cast<int>(envNonEmptyOr("POSESTUDIO_FOLD_SMOOTH", static_cast<float>(p.smoothPasses)));
        p.lip = envNonEmptyOr("POSESTUDIO_FOLD_LIP", p.lip);
        p.lipMost = envNonEmptyOr("POSESTUDIO_FOLD_LIP_MOST", p.lipMost * 1000.0f) / 1000.0f;
        p.lipReach = envNonEmptyOr("POSESTUDIO_FOLD_LIP_REACH", p.lipReach * 1000.0f) / 1000.0f;
        p.lipPeak = envNonEmptyOr("POSESTUDIO_FOLD_LIP_PEAK", p.lipPeak);
        p.lipWide = envNonEmptyOr("POSESTUDIO_FOLD_LIP_WIDE", p.lipWide * 1000.0f) / 1000.0f;
        p.lipTrustFrom = envNonEmptyOr("POSESTUDIO_FOLD_LIP_TRUST_FROM", p.lipTrustFrom);
        p.lipTrustTo = envNonEmptyOr("POSESTUDIO_FOLD_LIP_TRUST_TO", p.lipTrustTo);
        p.lipWedge = envNonEmptyOr("POSESTUDIO_FOLD_LIP_WEDGE", p.lipWedge);
        p.lipSmooth = static_cast<int>(envNonEmptyOr("POSESTUDIO_FOLD_LIP_SMOOTH", static_cast<float>(p.lipSmooth)));
        p.swellFrom = envNonEmptyOr("POSESTUDIO_FOLD_SWELL_FROM", p.swellFrom * 1000.0f) / 1000.0f;
        p.swellTo = envNonEmptyOr("POSESTUDIO_FOLD_SWELL_TO", p.swellTo * 1000.0f) / 1000.0f;
        p.shadeGain = envNonEmptyOr("POSESTUDIO_FOLD_SHADE_GAIN", p.shadeGain);
        p.spread = envNonEmptyOr("POSESTUDIO_FOLD_SPREAD", p.spread);
        p.spreadAway = envNonEmptyOr("POSESTUDIO_FOLD_SPREAD_AWAY", p.spreadAway * 1000.0f) / 1000.0f;
        p.spreadMost = envNonEmptyOr("POSESTUDIO_FOLD_SPREAD_MOST", p.spreadMost);
        p.mostTurnDeg = envNonEmptyOr("POSESTUDIO_FOLD_TURN", p.mostTurnDeg);
        p.occlusionMost = envNonEmptyOr("POSESTUDIO_FOLD_OCCLUSION", p.occlusionMost);
        p.occlusionReach = envNonEmptyOr("POSESTUDIO_FOLD_OCCLUSION_REACH", p.occlusionReach * 1000.0f) / 1000.0f;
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

/// FNV-1a over @p size bytes, continued from @p hash: the trace's checksum of what a fold stored.
std::uint64_t fnv(std::uint64_t hash, const void* data, std::size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < size; ++i) {
        hash = (hash ^ bytes[i]) * 0x100000001B3ull;
    }
    return hash;
}

/// The checksum of one soft-body field as it was stored: its soft index and, mesh by mesh, every
/// (vertex, delta) of its three lists.
std::uint64_t checksumOf(std::uint64_t hash, const SoftBodyField& field) {
    hash = fnv(hash, &field.softIndex, sizeof(field.softIndex));
    for (const auto* lists : {&field.perMesh, &field.perMeshNormal, &field.perMeshOcclusion}) {
        const std::uint64_t meshes = lists->size();
        hash = fnv(hash, &meshes, sizeof(meshes));
        for (const auto& list : *lists) {
            const std::uint64_t count = list.size();
            hash = fnv(hash, &count, sizeof(count));
            for (const auto& entry : list) {
                hash = fnv(hash, &entry.first, sizeof(entry.first));
                hash = fnv(hash, &entry.second, sizeof(entry.second));
            }
        }
    }
    return hash;
}

/// One rung of a fold's ladder: its angle and, per point, the bind-space delta of its place, the
/// bind-space delta of its normal, and its occlusion.
struct Rung {
    float                  deg = 0.0f;
    std::vector<glm::vec3> press;       ///< The PRESS (along the fold's normal) ...
    std::vector<glm::vec3> swell;       ///< ... and the SWELL (the spread along the hinge and the lips along each skin's own normal): two fields, scaled apart by the tab's Amount.
    std::vector<glm::vec3> normalDelta; ///< How the swell turned each point's normal (empty where the bake does not shade).
    std::vector<float>     occlusion;   ///< The crease's contact shadow, per point.
    foldcontact::Report    report;
};

/// What the bake knows of the MODEL while it works, the same for every fold.
struct BakeModel {
    std::vector<const MeshData*>       meshes;  ///< The non-empty meshes, in the Model's order.
    CorrectiveSet                      probe;   ///< The figure's own pose correctives, as the vertex stage will blend them (no soft fields: this set exists for the bake alone — the Model's own is built after, with the fields in).
    std::vector<std::vector<uint32_t>> ranges;  ///< ... each mesh's vertices' packed ranges into ...
    std::vector<CorrectiveEntry>       entries; ///< ... their delta table.
    float                              scale = 1.0f;           ///< The figure's size against the reference.
    bool                               linearSkinning = false; ///< The model is skinned by linear blending (else dual quaternions).
};

/// applyCorrectives (correctives.glsl) for one vertex of the probe: its bind position plus its
/// weighted deltas (correctiveset.h's correctedBind, the bake's own; the probe holds the pose
/// correctives alone: every entry a displacement). A vertex the probe has no range for is as bound.
glm::vec3 correctedBind(const BakeModel& model, uint32_t mesh, uint32_t vertex, const glm::vec3& bindPos, const std::vector<float>& weights) {
    if (mesh >= model.ranges.size() || vertex >= model.ranges[mesh].size()) {
        return bindPos;
    }
    return pose::correctedBind(bindPos, model.ranges[mesh][vertex], model.entries, weights);
}

/// (1) THE REGION of one fold: the points (@p region), the render vertices each stands for
/// (@p copies), and the opaque skin's triangles between them. @p boneSide: per bone, +1 the
/// upper segment's, -1 the lower's (Armature::foldSegments). False where the region has no
/// triangle (the fold has no skin to press).
bool buildFoldRegion(const std::vector<const MeshData*>& meshes, const std::vector<signed char>& boneSide, std::size_t boneCount,
                     FoldRegion& region, std::vector<Copy>& copies) {
    std::unordered_map<Place, uint32_t, PlaceHash> pointAt;
    std::vector<std::vector<int>>                  pointOfVertex(meshes.size());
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
        const std::size_t vertexCount = pointOfVertex[k].size();
        for (std::size_t t = 0; t + 2 < md.indices.size(); t += 3) {
            const std::size_t ia = md.indices[t];
            const std::size_t ib = md.indices[t + 1];
            const std::size_t ic = md.indices[t + 2];
            if (ia >= vertexCount || ib >= vertexCount || ic >= vertexCount) {
                continue; // (an index past the mesh's vertices: the importers repair such a mesh, and a reader that did not must not make this loop read past its list)
            }
            const int a = pointOfVertex[k][ia];
            const int b = pointOfVertex[k][ib];
            const int c = pointOfVertex[k][ic];
            if (a >= 0 && b >= 0 && c >= 0) {
                region.triangles.push_back(static_cast<uint32_t>(a));
                region.triangles.push_back(static_cast<uint32_t>(b));
                region.triangles.push_back(static_cast<uint32_t>(c));
            }
        }
    }
    return !region.triangles.empty();
}

/// (2) THE LADDER of one fold, from its limit down: each rung's solved contact as bind-space
/// deltas, ASCENDING by angle as the armature keeps them. @p onset gets the angle the first rung
/// fades in from; @p posed is set once the armature has been posed (the caller resets it). Empty
/// where the two segments never meet.
std::vector<Rung> solveFoldLadder(BakeModel& model, Armature& armature, int fi, const armaturestate::FoldJoint& fold, const FoldRegion& region,
                                  float& onset, bool& posed) {
    const std::vector<const MeshData*>& meshes = model.meshes;
    CorrectiveSet&                      probe = model.probe;
    const float                         scale = model.scale;
    const bool                          linearSkinning = model.linearSkinning;
    const foldcontact::Params&          params = bakeParams();
    const std::size_t                   pointCount = region.vertex.size();

    std::vector<Rung>      rungs;
    std::vector<glm::vec3> positions(pointCount);
    std::vector<glm::vec3> normals(pointCount);
    std::vector<glm::vec4> reals(pointCount);                          // each point's skinning rotation (dual-quaternion skinning) ...
    std::vector<glm::mat3> linears(linearSkinning ? pointCount : 0);   // ... or its blended matrix (linear skinning)
    std::vector<glm::vec3> displacement;
    std::vector<glm::vec3> sideways;
    foldcontact::Shading   shading;
    onset = fold.mostDeg;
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
        // The region's skin as the vertex stage will pose it: the correctives' deltas, then the skinning.
        constexpr std::size_t kChunk = 2048;
        parallelFor(static_cast<int>((pointCount + kChunk - 1) / kChunk), [&](int chunk) {
            const std::size_t begin = static_cast<std::size_t>(chunk) * kChunk;
            const std::size_t end = std::min(pointCount, begin + kChunk);
            for (std::size_t p = begin; p < end; ++p) {
                const uint32_t               k = region.vertex[p].first;
                const uint32_t               lv = region.vertex[p].second;
                const Vertex&                in = meshes[k]->vertices[lv];
                const glm::vec3              bind = correctedBind(model, k, lv, in.pos, weights);
                const cpuskin::SkinnedVertex skinned = cpuskin::skinVertex(in, bind, in.normal, dq, jointCount, linearSkinning);
                positions[p] = skinned.position;
                normals[p] = skinned.normal;
                if (linearSkinning) {
                    linears[p] = cpuskin::linearSkinMatrix(in, dq, jointCount);
                } else {
                    reals[p] = skinned.real;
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
        rung.press.resize(pointCount);
        rung.swell.resize(pointCount);
        for (std::size_t p = 0; p < pointCount; ++p) {
            rung.press[p] = toBind(p, displacement[p]);
            rung.swell[p] = toBind(p, sideways[p]);
        }
        if (kShade && shading.normal.size() == pointCount) {
            rung.normalDelta.assign(pointCount, glm::vec3(0.0f));
            rung.occlusion = shading.occlusion;
            if (params.mostTurnDeg > 0.0f) {
                // UNDER LINEAR SKINNING THE DELTA IS TAKEN AT THE SKINNED NORMAL'S OWN LENGTH
                // (2026-12-07; POSESTUDIO_FOLD_LINEAR_NORMALS_UNIT=1 is the delta as it was). A
                // dual quaternion turns a normal and keeps its length; a weighted sum of rotations
                // SHRINKS it — to a half and less where two bones share a vertex across a joint
                // folded past 120 degrees — and the shading's normals come back unit only where
                // the surface turned. The difference of that and the unit normal, taken back
                // through the inverse of the blend, was a delta of n(1 - 1/|n|) for a point that
                // had not turned at all: the vertex stage then drew the kneecap and the point of
                // an elbow of every imported (FBX, glTF, USD, VRM) rig lit inside out at a deep
                // fold. The delta is of the normal the vertex stage will HAVE: |n| times the
                // shaded direction, less the skinned normal — nothing where nothing turned, and
                // the shaded direction exactly once the stage has normalized the sum.
                static const bool kLinearUnit = std::getenv("POSESTUDIO_FOLD_LINEAR_NORMALS_UNIT") != nullptr; // A/B probe
                for (std::size_t p = 0; p < pointCount; ++p) {
                    const float     length = glm::length(normals[p]);
                    const glm::vec3 was = length > 1.0e-6f ? normals[p] / length : normals[p];
                    if (linearSkinning && !kLinearUnit) {
                        const float     shadedLength = glm::length(shading.normal[p]);
                        const glm::vec3 shaded = shadedLength > 1.0e-6f ? shading.normal[p] / shadedLength : was;
                        rung.normalDelta[p] = shading.normal[p] == normals[p] ? glm::vec3(0.0f) : toBind(p, length * shaded - normals[p]);
                        continue;
                    }
                    rung.normalDelta[p] = toBind(p, shading.normal[p] - was);
                }
            }
        }
        onset = deg - kStepDeg; // (should the ladder run out of rungs: the last fades in over one step)
        rungs.push_back(std::move(rung));
    }
    std::reverse(rungs.begin(), rungs.end()); // (ascending: the armature's order)
    return rungs;
}

/// (3) THE FIELDS of one fold: two per rung — its swell, with the normals it turns, and its press,
/// with the crease's shadow — on every render vertex of each point that moves, appended to
/// @p softFields. Returns how many deltas were stored; @p checksum (the trace's) takes every byte.
std::size_t appendFoldFields(const std::vector<Rung>& rungs, const std::vector<Copy>& copies, const std::string& boneName, int fi, uint32_t meshCount,
                             float scale, std::vector<SoftBodyField>& softFields, std::uint64_t& checksum) {
    const float least2 = (kLeastDelta * scale) * (kLeastDelta * scale);
    std::size_t stored = 0;
    for (std::size_t r = 0; r < rungs.size(); ++r) {
        const std::string name = "softbody:fold_" + boneName + "_" + std::to_string(static_cast<int>(std::lround(rungs[r].deg)));
        const bool        shaded = !rungs[r].normalDelta.empty();
        SoftBodyField     out;
        out.id = name + "_spread"; // (the id the first cut gave it, kept: the field is the SWELL's — the spread and the lips)
        out.softIndex = Armature::kSoftBodyFoldBase + fi * Armature::kFoldFields + Armature::kFoldSamples + static_cast<int>(r);
        out.perMesh.resize(meshCount);
        if (shaded) {
            out.perMeshNormal.resize(meshCount); // (the normals turn with the swell: its field, its weight)
        }
        for (const Copy& c : copies) {
            if (c.mesh >= meshCount) {
                continue;
            }
            const glm::vec3& delta = rungs[r].swell[c.point];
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
        if (kTrace) {
            checksum = checksumOf(checksum, out);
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
            const glm::vec3& delta = rungs[r].press[c.point];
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
        if (kTrace) {
            checksum = checksumOf(checksum, field);
        }
        softFields.push_back(std::move(field));
    }
    return stored;
}

} // namespace

void bakeFoldContactFields(const ModelData& data, Armature& armature, uint32_t meshCount, bool linearSkinning,
                           std::vector<SoftBodyField>& softFields, std::vector<FoldRegion>& regions) {
    regions.clear();
    if (kOff || armature.foldCount() == 0 || data.bones.empty()) {
        return;
    }
    const auto started = std::chrono::steady_clock::now();
    BakeModel  model;
    model.meshes.reserve(meshCount);
    for (const MeshData& md : data.meshes) {
        if (!md.indices.empty()) {
            model.meshes.push_back(&md);
        }
    }
    if (!data.correctives.empty()) {
        model.probe.build(data, model.ranges, model.entries);
    }
    model.scale = (armature.ikRig() != nullptr && armature.ikRig()->sizeScale() > 0.0f) ? armature.ikRig()->sizeScale() : 1.0f;
    model.linearSkinning = linearSkinning;
    const std::size_t boneCount = armature.boneCount();
    bool              posed = false;
    // THE BREASTS HELD STILL FOR THE BAKE: each rung is posed through computeSkinMatrices, which
    // with the soft breasts on swings the pectorals and reads a limb's contact with them — and a
    // fold's region takes skin with any weight of the arm (the armpit's side of the elbow), so what
    // was baked, and the trace's promise of one checksum for two imports, hung on the Soft Body
    // tab's state at the import. (resetPose at the end forgets what the rungs' contacts read.)
    struct BreastsStill {
        bool was = softbody::g_breastMotion;
        BreastsStill() { softbody::g_breastMotion = false; }
        ~BreastsStill() { softbody::g_breastMotion = was; }
        BreastsStill(const BreastsStill&) = delete;
        BreastsStill& operator=(const BreastsStill&) = delete;
    };
    std::optional<BreastsStill> still;
    still.emplace();

    for (int fi = 0; fi < armature.foldCount(); ++fi) {
        const auto                     foldStarted = std::chrono::steady_clock::now();
        const armaturestate::FoldJoint fold = armature.fold(fi);
        const std::string              boneName = armature.boneName(static_cast<std::size_t>(fold.bone));
        std::vector<signed char>       boneSide;
        armature.foldSegments(fi, boneSide);

        // (1) THE REGION.
        FoldRegion        region;
        std::vector<Copy> copies;
        region.fold = fi;
        if (!buildFoldRegion(model.meshes, boneSide, boneCount, region, copies)) {
            continue;
        }
        const std::size_t pointCount = region.vertex.size();

        // (2) THE LADDER, from the limit down.
        float                   onset = fold.mostDeg;
        const std::vector<Rung> rungs = solveFoldLadder(model, armature, fi, fold, region, onset, posed);
        if (rungs.empty()) {
            if (kTrace) {
                std::fprintf(stderr, "[fold-contact] %s: %zu points, %zu triangles — the two segments never meet\n", boneName.c_str(), pointCount,
                             region.triangles.size() / 3);
            }
            continue;
        }
        float degs[armaturestate::FoldJoint::kMaxSamples] = {};
        for (std::size_t r = 0; r < rungs.size(); ++r) {
            degs[r] = rungs[r].deg;
        }
        armature.setFoldSamples(fi, degs, static_cast<int>(rungs.size()), onset);

        // (3) THE FIELDS: two per rung — its press, with the crease's shadow, and its swell, with
        // the normals it turns — on every render vertex of each point that moves.
        std::uint64_t     checksum = 0xCBF29CE484222325ull; // (the trace's: every byte this fold stores)
        const std::size_t stored = appendFoldFields(rungs, copies, boneName, fi, meshCount, model.scale, softFields, checksum);
        if (kTrace) {
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - foldStarted).count();
            std::fprintf(stderr, "[fold-contact] %s: %zu points, %zu triangles, %zu rungs from %.0f degrees (onset %.0f), %zu deltas, %.1f ms\n",
                         boneName.c_str(), pointCount, region.triangles.size() / 3, rungs.size(), rungs.front().deg, onset, stored, ms);
            for (const Rung& rung : rungs) {
                std::fprintf(stderr, "[fold-contact]   %5.0f deg: %5.1f mm inside each other (%6.1f cm3 over %5.1f cm2) -> pressed %4.1f mm, spread %4.1f mm, lip %4.1f mm, %d points\n",
                             rung.deg, rung.report.overlapDepth * 1000.0f, rung.report.overlapVolume * 1.0e6f, rung.report.overlapArea * 1.0e4f,
                             rung.report.mostPress * 1000.0f, rung.report.mostSpread * 1000.0f, rung.report.mostLip * 1000.0f, rung.report.moved);
            }
            // (Two imports of one figure by one build print the same checksum: what proves a change
            // to the bake or the solver neutral, where the lines above round to a tenth.)
            std::fprintf(stderr, "[fold-contact]   checksum %016llx of the stored fields\n", static_cast<unsigned long long>(checksum));
        }
        regions.push_back(std::move(region));
    }
    // The breasts move again BEFORE the pose is put back: resetPose writes the skin the figure is
    // first drawn with, and written with the breasts held still it was the sculpt's — standing, THE
    // WEIGHT rests a breast a little below the sculpt, and a figure fresh from the import showed
    // the sculpt until the first pose change dropped it there (2026-12-13).
    still.reset();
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
        // no frame is recorded in between, and the weights end as they began: the switch is put
        // back by a guard, whatever the measure in between throws).
        struct SwitchedOff {
            Model&     model;
            const bool was = softbody::g_foldContact;
            explicit SwitchedOff(Model& m) : model(m) {
                softbody::g_foldContact = false;
                model.m_correctives.refresh(model.m_armature);
            }
            ~SwitchedOff() {
                softbody::g_foldContact = was;
                model.m_correctives.refresh(model.m_armature);
            }
        };
        const SwitchedOff guard(*this);
        return foldOverlap(fold, false);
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
