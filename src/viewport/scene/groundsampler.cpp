// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file groundsampler.cpp
 * @brief The sample store, the posed lowest-point scan, and the two surface casts (what a click
 *        is on; whether the cursor is on the model). See groundsampler.h.
 */

#include "groundsampler.h"

#include "armature.h"
#include "vertex.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace pose {

void GroundSampler::reserve(std::size_t vertexCount, std::size_t triangleCount) {
    m_samples.reserve(vertexCount);
    m_triangles.reserve(triangleCount);
}

void GroundSampler::add(const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices, bool pickable, int mesh) {
    const uint32_t base = static_cast<uint32_t>(m_samples.size());
    m_runs.push_back({mesh, m_samples.size(), vertices.size()});
    for (const Vertex& v : vertices) {
        m_samples.push_back({v.pos, v.joints, v.weights});
    }
    // (A see-through mesh's triangles are kept apart: no click picks a JOINT through them, but
    // they are part of the model a click is on — pickAnySurface.)
    std::vector<PickTriangle>& into = pickable ? m_triangles : m_softTriangles;
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        if (indices[i] < vertices.size() && indices[i + 1] < vertices.size() && indices[i + 2] < vertices.size()) {
            into.push_back({base + indices[i], base + indices[i + 1], base + indices[i + 2], mesh});
        }
    }
    m_worldValid = false; // (the posed copy is of the samples as they were)
}

void GroundSampler::ensurePosed(const Armature& armature) const {
    // ONE SKIN PASS A POSE: the posed positions and their box depend on the pose and the model
    // transform alone, and a click casts the same figure two to four times (the joint pick, its
    // fallback's occlusion cast, the model pick, the zone pick). They are kept until either
    // moves — Armature::skinVersion counts every change of the pose AND of the transform (both
    // end in computeSkinMatrices); the transform is compared as well, for what it costs.
    if (m_worldValid && m_worldSkinVersion == armature.skinVersion() && m_worldTransform == armature.transform()) {
        return;
    }
    // The skin as it stands: every sample CPU-skinned with the current pose's skin matrices
    // (poseGlobal · inverseBind — the armature's poseGlobal always holds the last pose update),
    // through the model transform. LINEAR blending, though the GPU skins with dual quaternions:
    // the two agree to millimetres — a pick's tolerance — and exactly where the ground is
    // found, since contact regions (feet, knees) are near-single-joint weighted. The pose
    // correctives' deltas are ignored (they move contact regions by millimetres at most).
    // (A STATIC model — an OBJ, a prop — has no skeleton: its samples go through the transform
    // alone, so a click can find its material zone as it finds a figure's.)
    const bool        skinned = armature.hasSkeleton() && armature.boneCount() > 0;
    // (Past the bones, THE HAIR's joints: armaturehair.cpp. Hair is drawn where they put it and is
    // part of the box a cast tests — but the hair that HANGS is no part of the lowest point: it
    // rests on the floor, it holds nobody up, and the Ground button sets her down on her own body.
    // The hair that rides the head is the head's: lying down, she rests on it.)
    const std::size_t jointCount = skinned ? static_cast<std::size_t>(armature.jointCount()) : 0;
    std::vector<glm::mat4> skin(jointCount);
    for (std::size_t i = 0; i < jointCount; ++i) {
        skin[i] = armature.transform() * armature.jointSkinTransform(i);
    }
    // A SAMPLE NO JOINT WEIGHS (a skinned model's vertex whose weights are all zero — the native
    // skin reader gives one to a vertex no joint's map lists — or whose joints are all past the
    // skeleton) is NOT at the origin, where a sum of nothing leaves it: the shaders' blend of no
    // joint normalizes a zero quaternion and leaves the vertex AT BIND (cpuskinning.h), whatever
    // the pose. So it is put there, through the model transform, and is part of the box the
    // casts test first (it is drawn there) — but NOT of the lowest point the ground scan reads:
    // it does not move with the figure, so it says nothing of how high she stands. (Summed to
    // the origin, the floor's own height, a figure lifted off the floor read "already on the
    // floor" and the Ground button did nothing; her pick box reached from her to the origin.)
    m_world.resize(m_samples.size());
    glm::vec3 lo(std::numeric_limits<float>::max());
    glm::vec3 hi(std::numeric_limits<float>::lowest());
    float     lowest = std::numeric_limits<float>::max();
    float     lowestHair = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < m_samples.size(); ++i) {
        const GroundSample& s = m_samples[i];
        const glm::vec4 p(s.pos, 1.0f);
        glm::vec3 posed(0.0f);
        bool      weighed = !skinned;
        float     weight = 0.0f, bodyWeight = 0.0f; // (all its weight, and the share that moves with the body)
        if (!skinned) {
            posed = glm::vec3(armature.transform() * p);
        }
        for (int j = 0; j < 4 && skinned; ++j) {
            const float w = s.weights[j];
            if (w > 0.0f && s.joints[j] < skin.size()) {
                posed += w * glm::vec3(skin[s.joints[j]] * p);
                weighed = true;
                weight += w;
                bodyWeight += armature.jointRidesBody(s.joints[j]) ? w : 0.0f;
            }
        }
        if (weighed) {
            if (!skinned || bodyWeight >= 0.5f * weight) {
                lowest = std::min(lowest, posed.y);
            } else {
                lowestHair = std::min(lowestHair, posed.y);
            }
        } else {
            posed = glm::vec3(armature.transform() * p);
        }
        m_world[i] = posed;
        lo = glm::min(lo, posed);
        hi = glm::max(hi, posed);
    }
    m_worldLo = lo;
    m_worldHi = hi;
    // (A model of nothing but unweighed samples stands where they do.)
    m_worldLowest = lowest != std::numeric_limits<float>::max() ? lowest : lo.y;
    m_worldHasHair = lowestHair != std::numeric_limits<float>::max();
    m_worldLowestHair = m_worldHasHair ? lowestHair : 0.0f;
    m_worldSkinVersion = armature.skinVersion();
    m_worldTransform = armature.transform();
    m_worldValid = true;
}

const std::vector<glm::vec3>* GroundSampler::posedSamples(const Armature& armature, const glm::vec3& origin,
                                                          const glm::vec3& dir) const {
    static const bool kTrace = std::getenv("POSESTUDIO_PICK_TRACE") != nullptr;
    ensurePosed(armature);
    // The posed box first: most of a click's rays miss the figure altogether.
    float tEnter = 0.0f;
    if (!rayHitsBox(origin, dir, m_worldLo, m_worldHi, tEnter)) {
        if (kTrace) {
            std::fprintf(stderr, "[pick] box miss: lo(%.3f %.3f %.3f) hi(%.3f %.3f %.3f)\n", m_worldLo.x, m_worldLo.y, m_worldLo.z,
                         m_worldHi.x, m_worldHi.y, m_worldHi.z);
        }
        return nullptr;
    }
    return &m_world;
}

bool GroundSampler::hitTriangle(const PickTriangle& tri, const std::vector<glm::vec3>& world, const glm::vec3& origin,
                                const glm::vec3& dir, float& t, float& u, float& v, bool* winding) {
    // Moller-Trumbore, two-sided: the mesh is drawn without back-face culling, and a click on a
    // surface seen from inside is still a click on it.
    const glm::vec3& a = world[tri.a];
    const glm::vec3 e1 = world[tri.b] - a;
    const glm::vec3 e2 = world[tri.c] - a;
    const glm::vec3 p = glm::cross(dir, e2);
    const float det = glm::dot(e1, p);
    if (std::abs(det) < 1.0e-12f) {
        return false;
    }
    if (winding != nullptr) {
        *winding = det > 0.0f; // which way round the ray sees the triangle (pickSurfaceSpan)
    }
    const float inv = 1.0f / det;
    const glm::vec3 s = origin - a;
    u = glm::dot(s, p) * inv;
    if (u < 0.0f || u > 1.0f) {
        return false;
    }
    const glm::vec3 q = glm::cross(s, e1);
    v = glm::dot(dir, q) * inv;
    if (v < 0.0f || u + v > 1.0f) {
        return false;
    }
    t = glm::dot(e2, q) * inv;
    return t > 1.0e-4f;
}

void GroundSampler::setMeshHidden(int mesh, bool hidden) {
    if (mesh < 0) {
        return;
    }
    if (static_cast<std::size_t>(mesh) >= m_hidden.size()) {
        if (!hidden) {
            return;
        }
        m_hidden.resize(static_cast<std::size_t>(mesh) + 1, 0);
    }
    m_hidden[static_cast<std::size_t>(mesh)] = hidden ? 1 : 0;
    m_anyHidden = std::any_of(m_hidden.begin(), m_hidden.end(), [](char h) { return h != 0; });
}

void GroundSampler::nearestTriangle(const std::vector<PickTriangle>& triangles, const std::vector<glm::vec3>& world,
                                    const glm::vec3& origin, const glm::vec3& dir, float& best, int& bestTri,
                                    float& bestU, float& bestV) const {
    for (std::size_t k = 0; k < triangles.size(); ++k) {
        float t = 0.0f, u = 0.0f, v = 0.0f;
        if (hiddenTriangle(triangles[k]) || !hitTriangle(triangles[k], world, origin, dir, t, u, v) || t >= best) {
            continue;
        }
        best = t;
        bestTri = static_cast<int>(k);
        bestU = u;
        bestV = v;
    }
}

void GroundSampler::nearestOfEachKind(const std::vector<PickTriangle>& triangles, const std::vector<glm::vec3>& world,
                                      const glm::vec3& origin, const glm::vec3& dir, const std::vector<char>& seeThrough,
                                      bool listIsSoft, float& opaque, float& soft, int& opaqueMesh, int& softMesh) const {
    for (const PickTriangle& tri : triangles) {
        float t = 0.0f, u = 0.0f, v = 0.0f;
        if (hiddenTriangle(tri) || !hitTriangle(tri, world, origin, dir, t, u, v)) {
            continue;
        }
        // By the mesh's material as it stands; a mesh beyond the flags' end, as it was imported.
        const bool isSoft = tri.mesh >= 0 && static_cast<std::size_t>(tri.mesh) < seeThrough.size()
                                ? seeThrough[static_cast<std::size_t>(tri.mesh)] != 0
                                : listIsSoft;
        float& best = isSoft ? soft : opaque;
        if (t < best) {
            best = t;
            (isSoft ? softMesh : opaqueMesh) = tri.mesh;
        }
    }
}

bool GroundSampler::pickAnySurface(const Armature& armature, const Ray& ray, const std::vector<char>& seeThrough,
                                   float& tOut, float& tOpaqueOut, int* meshOut) const {
    tOpaqueOut = std::numeric_limits<float>::max();
    if (m_samples.empty() || (m_triangles.empty() && m_softTriangles.empty())) {
        return false;
    }
    const float dirLen = glm::length(ray.direction);
    if (dirLen < 1.0e-9f) {
        return false;
    }
    const glm::vec3                     dir = ray.direction / dirLen;
    const std::vector<glm::vec3>* const posed = posedSamples(armature, ray.origin, dir);
    if (posed == nullptr) {
        return false;
    }
    const std::vector<glm::vec3>& world = *posed;
    // The nearest opaque and the nearest see-through triangle, each list walked once (a triangle
    // is of the one kind or the other by its mesh's material as it stands).
    float opaque = std::numeric_limits<float>::max();
    float soft = std::numeric_limits<float>::max();
    int   opaqueMesh = -1;
    int   softMesh = -1;
    nearestOfEachKind(m_triangles, world, ray.origin, dir, seeThrough, /*listIsSoft=*/false, opaque, soft, opaqueMesh,
                      softMesh);
    nearestOfEachKind(m_softTriangles, world, ray.origin, dir, seeThrough, /*listIsSoft=*/true, opaque, soft, opaqueMesh,
                      softMesh);
    if (!(opaque < std::numeric_limits<float>::max()) && !(soft < std::numeric_limits<float>::max())) {
        return false; // the ray meets no triangle of either kind
    }
    tOut = std::min(opaque, soft);
    tOpaqueOut = opaque;
    if (meshOut != nullptr) {
        *meshOut = soft < opaque ? softMesh : opaqueMesh;
    }
    return true;
}

bool GroundSampler::pickSurface(const Armature& armature, const Ray& ray, float& tOut, glm::vec3& hitWorld,
                                int& bone, int* meshOut) const {
    static const bool kTrace = std::getenv("POSESTUDIO_PICK_TRACE") != nullptr;
    if (kTrace) {
        std::fprintf(stderr, "[pick] skeleton=%d samples=%zu triangles=%zu origin(%.3f %.3f %.3f) dir(%.3f %.3f %.3f)\n",
                     armature.hasSkeleton() ? 1 : 0, m_samples.size(), m_triangles.size(), ray.origin.x, ray.origin.y, ray.origin.z,
                     ray.direction.x, ray.direction.y, ray.direction.z);
    }
    if (m_samples.empty() || m_triangles.empty()) {
        return false;
    }
    const float dirLen = glm::length(ray.direction);
    if (dirLen < 1.0e-9f) {
        return false;
    }
    const glm::vec3 dir = ray.direction / dirLen;
    const bool        skinned = armature.hasSkeleton() && armature.boneCount() > 0;
    const std::size_t boneCount = skinned ? armature.boneCount() : 0;
    const std::vector<glm::vec3>* const posed = posedSamples(armature, ray.origin, dir);
    if (posed == nullptr) {
        return false;
    }
    const std::vector<glm::vec3>& world = *posed;
    // The nearest triangle of the pickable skin along the ray.
    float best = std::numeric_limits<float>::max();
    int   bestTri = -1;
    float bestU = 0.0f, bestV = 0.0f;
    nearestTriangle(m_triangles, world, ray.origin, dir, best, bestTri, bestU, bestV);
    if (kTrace) {
        std::fprintf(stderr, "[pick] best t %.4f tri %d\n", best, bestTri);
    }
    if (bestTri < 0) {
        return false;
    }
    if (meshOut != nullptr) {
        *meshOut = m_triangles[static_cast<std::size_t>(bestTri)].mesh;
    }
    if (!skinned) {
        // A STATIC model has no joint to name: the hit itself — where, and on which zone — is
        // the answer (a click on a prop selects that zone on the Materials tab). Left to the
        // weight vote below, which no joint of a boneless model can win, the hit was reported
        // as a miss and the tab stayed on the first zone.
        tOut = best;
        hitWorld = ray.origin + dir * best;
        bone = -1;
        return true;
    }
    const int pick = heaviestJoint(m_triangles[static_cast<std::size_t>(bestTri)], bestU, bestV, boneCount);
    if (pick < 0) {
        return false;
    }
    tOut = best;
    hitWorld = ray.origin + dir * best;
    bone = pick;
    return true;
}

int GroundSampler::heaviestJoint(const PickTriangle& tri, float u, float v, std::size_t boneCount) const {
    // The joint that weighs most on the skin at the hit — the corners' weights blended by the
    // hit's barycentric coordinates.
    const uint32_t corners[3] = {tri.a, tri.b, tri.c};
    const float    bary[3] = {1.0f - u - v, u, v};
    unsigned       joints[12];
    float          weights[12];
    int            count = 0;
    for (int c = 0; c < 3; ++c) {
        const GroundSample& s = m_samples[corners[c]];
        for (int j = 0; j < 4; ++j) {
            const float w = s.weights[j] * bary[c];
            if (w <= 0.0f) {
                continue;
            }
            int found = -1;
            for (int k = 0; k < count; ++k) {
                if (joints[k] == s.joints[j]) {
                    found = k;
                    break;
                }
            }
            if (found >= 0) {
                weights[found] += w;
            } else {
                joints[count] = s.joints[j];
                weights[count] = w;
                ++count;
            }
        }
    }
    int   pick = -1;
    float most = -1.0f;
    for (int k = 0; k < count; ++k) {
        if (weights[k] > most && joints[k] < boneCount) {
            most = weights[k];
            pick = static_cast<int>(joints[k]);
        }
    }
    return pick;
}

bool GroundSampler::pickSurfaceSpan(const Armature& armature, const Ray& ray, float& tIn, float& tOut, int& bone,
                                    int* exitBone) const {
    glm::vec3 hit(0.0f);
    if (!pickSurface(armature, ray, tIn, hit, bone)) {
        return false;
    }
    tOut = tIn; // (until an exit is found: no depth known)
    if (exitBone != nullptr) {
        *exitBone = bone;
    }
    const std::size_t boneCount = armature.hasSkeleton() ? armature.boneCount() : 0;
    const float dirLen = glm::length(ray.direction);
    const glm::vec3 dir = ray.direction / dirLen; // (pickSurface refused a ray with no direction)
    const std::vector<glm::vec3>* const posed = posedSamples(armature, ray.origin, dir);
    if (posed == nullptr) {
        return true;
    }
    // Every triangle of the pickable skin the ray meets from the entry on, with the way round the
    // ray sees it. (The posed samples are the cast's own, kept from pickSurface: one more walk
    // of the triangles, no skin pass.)
    struct Crossing {
        float       t;
        bool        winding;
        std::size_t triangle;
        float       u, v;
    };
    std::vector<Crossing> crossings;
    for (std::size_t k = 0; k < m_triangles.size(); ++k) {
        float t = 0.0f, u = 0.0f, v = 0.0f;
        bool  winding = false;
        if (!hiddenTriangle(m_triangles[k]) && hitTriangle(m_triangles[k], *posed, ray.origin, dir, t, u, v, &winding) &&
            t >= tIn - 1.0e-5f) {
            crossings.push_back(Crossing{t, winding, k, u, v});
        }
    }
    // (The joint that weighs most on the skin where the ray LEAVES: a ray that runs along a limb
    // goes in through the hand and comes out by the elbow.)
    const auto leaveAt = [&](const Crossing& c) {
        tOut = c.t;
        if (exitBone != nullptr) {
            const int joint = boneCount > 0 ? heaviestJoint(m_triangles[c.triangle], c.u, c.v, boneCount) : -1;
            *exitBone = joint >= 0 ? joint : bone;
        }
    };
    if (crossings.empty()) {
        return true;
    }
    std::sort(crossings.begin(), crossings.end(), [](const Crossing& l, const Crossing& r) { return l.t < r.t; });
    // The entry is seen from OUTSIDE, so its winding is what "going in" looks like on this mesh
    // (whichever way round the mesh is wound): each crossing of that winding goes one surface
    // deeper, each of the other comes one out, and the ray has LEFT what it entered when the
    // count is back at nothing — through a sleeve and the arm inside it, out of the arm, out of
    // the sleeve. (A ray through an edge two triangles share crosses both at one place: counted
    // once.)
    const bool      inward = crossings.front().winding;
    int             depth = 0;
    const Crossing* firstOutward = nullptr;
    float           last = -1.0f;
    bool            lastWinding = false;
    for (const Crossing& c : crossings) {
        if (last >= 0.0f && c.t - last < 1.0e-5f && c.winding == lastWinding) {
            continue;
        }
        last = c.t;
        lastWinding = c.winding;
        depth += c.winding == inward ? 1 : -1;
        if (c.winding != inward && firstOutward == nullptr) {
            firstOutward = &c;
        }
        if (depth <= 0) {
            leaveAt(c);
            return true;
        }
    }
    // (An open surface — a single sheet, a mesh with a hole behind the entry — never comes back
    // to nothing: the first crossing the other way round is the best there is, the entry itself
    // where there is none.)
    if (firstOutward != nullptr) {
        leaveAt(*firstOutward);
    }
    return true;
}

bool GroundSampler::posedExtents(const Armature& armature, const glm::vec3 axes[3], const std::vector<char>& skip,
                                 float out[3]) const {
    if (m_samples.empty()) {
        return false;
    }
    ensurePosed(armature);
    const bool        skinned = armature.hasSkeleton() && armature.boneCount() > 0;
    const std::size_t jointCount = skinned ? static_cast<std::size_t>(armature.jointCount()) : 0;
    float             lo[3], hi[3];
    for (int a = 0; a < 3; ++a) {
        lo[a] = std::numeric_limits<float>::max();
        hi[a] = std::numeric_limits<float>::lowest();
    }
    bool counted = false;
    for (const SampleRun& run : m_runs) {
        if (run.mesh >= 0 && static_cast<std::size_t>(run.mesh) < skip.size() && skip[static_cast<std::size_t>(run.mesh)] != 0) {
            continue;
        }
        for (std::size_t i = run.first; i < run.first + run.count && i < m_samples.size(); ++i) {
            if (skinned) {
                // (A sample no joint of the pose weighs stands at bind: it says nothing of the pose.)
                const GroundSample& s = m_samples[i];
                bool                weighed = false;
                for (int j = 0; j < 4 && !weighed; ++j) {
                    weighed = s.weights[j] > 0.0f && s.joints[j] < jointCount;
                }
                if (!weighed) {
                    continue;
                }
            }
            const glm::vec3& p = m_world[i];
            for (int a = 0; a < 3; ++a) {
                const float d = glm::dot(p, axes[a]);
                lo[a] = std::min(lo[a], d);
                hi[a] = std::max(hi[a], d);
            }
            counted = true;
        }
    }
    if (!counted) {
        return false;
    }
    for (int a = 0; a < 3; ++a) {
        out[a] = hi[a] - lo[a];
    }
    return true;
}

bool GroundSampler::lowestY(const Armature& armature, const glm::vec3& boundsMin,
                            const glm::vec3& boundsMax, bool hasBounds, float& out) const {
    float minY = std::numeric_limits<float>::max();
    if (armature.hasSkeleton() && !m_samples.empty()) {
        // Posed lowest point: the lowest of the posed samples a joint weighs — the floor of the
        // posed surface's box, but for a sample that follows no joint — from the one skin pass
        // the picks share (ensurePosed: a few milliseconds for a figure, kept until the pose
        // moves, which under the animated drop it does every tick).
        ensurePosed(armature);
        minY = m_worldLowest;
    } else if (hasBounds) {
        // Static model: the bind AABB through the transform is exact (it can't pose).
        for (int i = 0; i < 8; ++i) {
            const glm::vec3 c((i & 1) ? boundsMax.x : boundsMin.x, (i & 2) ? boundsMax.y : boundsMin.y,
                              (i & 4) ? boundsMax.z : boundsMin.z);
            minY = std::min(minY, (armature.transform() * glm::vec4(c, 1.0f)).y);
        }
    } else {
        return false; // no geometry to ground
    }
    if (!(minY < std::numeric_limits<float>::max())) {
        return false; // nothing sampled
    }
    out = minY;
    return true;
}

bool GroundSampler::hairLowestY(const Armature& armature, float& out) const {
    if (!armature.hasSkeleton() || m_samples.empty()) {
        return false;
    }
    ensurePosed(armature);
    if (!m_worldHasHair) {
        return false;
    }
    out = m_worldLowestHair;
    return true;
}

} // namespace pose
