// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file foldcontactshading.cpp
 * @brief FOLD CONTACT's shading: how the skin a solve moved is to be LIT (foldcontact::Shading) —
 *        each point's normal turned as its surface turned under the SWELL, and the crease's
 *        contact shadow. Called by solve (foldcontact.cpp) when a caller asks for it; reads the
 *        solve's state (foldcontact_detail.h: SolveState). See foldcontact.h, THE SHADING.
 */

#include "foldcontact_detail.h"

namespace pose::foldcontact::detail {

namespace {

/// Each point's SURFACE normal — the area-weighted sum of its triangles' — for the points at
/// @p pos (unnormalized; zero for a point no triangle reaches).
void surfaceNormals(const std::vector<glm::vec3>& pos, const std::vector<uint32_t>& tris, std::vector<glm::vec3>& out) {
    out.assign(pos.size(), glm::vec3(0.0f));
    for (std::size_t t = 0; t + 2 < tris.size(); t += 3) {
        const uint32_t a = tris[t], b = tris[t + 1], c = tris[t + 2];
        if (a >= pos.size() || b >= pos.size() || c >= pos.size()) {
            continue;
        }
        const glm::vec3 n = glm::cross(pos[b] - pos[a], pos[c] - pos[a]);
        out[a] += n;
        out[b] += n;
        out[c] += n;
    }
}

/// @p v turned by the least rotation that takes the unit vector @p from onto the unit vector @p to.
glm::vec3 turned(const glm::vec3& v, const glm::vec3& from, const glm::vec3& to) {
    const glm::vec3 axis = glm::cross(from, to);
    const float     c = glm::dot(from, to);
    if (c < -0.999f) {
        return v; // (a surface turned inside out: no least rotation — leave the normal)
    }
    // Rodrigues with the axis unnormalized: v c + axis x v + axis (axis . v) / (1 + c).
    return v * c + glm::cross(axis, v) + axis * (glm::dot(axis, v) / (1.0f + c));
}

} // namespace

// (1) The normals: each point's own, turned as its surface turned under the SWELL — the spread
// and the lip, which are what is seen and are smooth. Never under the press: the pressed interior
// is hidden, and its triangles are slivers.
void shadeNormals(const SolveState& state, Shading& shading) {
    const Input&                  in = state.in;
    const Params&                 params = state.params;
    const std::vector<glm::vec3>& swell = state.swell;
    const std::vector<float>&     weight = *in.weight;
    const std::vector<glm::vec3>& pos = *in.positions;
    const std::vector<uint32_t>&  tris = *in.triangles;
    std::vector<glm::vec3>        before, after, movedPos;
    if (params.mostTurnDeg > 0.0f) {
        movedPos.resize(pos.size());
        for (std::size_t p = 0; p < pos.size(); ++p) {
            movedPos[p] = pos[p] + params.shadeGain * swell[p];
        }
        surfaceNormals(pos, tris, before);
        surfaceNormals(movedPos, tris, after);
    }
    for (std::size_t p = 0; p < before.size(); ++p) {
        const float lb = glm::length(before[p]);
        const float la = glm::length(after[p]);
        if (lb < 1.0e-12f || la < 1.0e-12f) {
            continue;
        }
        const glm::vec3 from = before[p] / lb;
        glm::vec3       to = after[p] / la;
        const float     c = std::clamp(glm::dot(from, to), -1.0f, 1.0f);
        if (c > 0.99999f) {
            continue; // (the surface did not turn here)
        }
        // No further than mostTurn (a guard: the swell is smooth, and turns a normal by far less).
        const float angle = std::acos(c);
        const float most = glm::radians(params.mostTurnDeg);
        if (angle > most) {
            const float s = std::sin(angle);
            if (s < 1.0e-5f) {
                continue;
            }
            const float t = most / angle;
            to = (std::sin((1.0f - t) * angle) * from + std::sin(t * angle) * to) / s;
        }
        // ... and by the point's own share of the answer, as its place moved by it.
        const float     w = std::clamp(weight[p], 0.0f, 1.0f);
        const glm::vec3 n = glm::mix(shading.normal[p], turned(shading.normal[p], from, to), w);
        const float     ln = glm::length(n);
        if (ln > 1.0e-6f && std::isfinite(ln)) {
            shading.normal[p] = n / ln;
        }
    }
}

// (2) The occlusion: the two skins as PRESSED, and how much room each facing point has left
// to the other segment's — none where they touch.
void shadeOcclusion(const SolveState& state, const std::vector<glm::vec3>& displacement, Shading& shading) {
    const Input&                    in = state.in;
    const Params&                   params = state.params;
    const Fields&                   f = state.f;
    const Grid&                     g = f.grid;
    const Frame&                    fr = in.frame;
    const float                     scale = state.scale;
    const float                     minFlesh = state.minFlesh;
    const std::vector<float>&       pressUpper = state.pressUpper;
    const std::vector<float>&       pressLower = state.pressLower;
    const Slices&                   upper = state.upper;
    const Slices&                   lower = state.lower;
    const std::vector<signed char>& side = *in.side;
    const std::vector<float>&       weight = *in.weight;
    std::vector<float>         upperAfter(g.size(), 0.0f), lowerAfter(g.size(), 0.0f);
    std::vector<unsigned char> hasUpper(g.size(), 0), hasLower(g.size(), 0);
    for (std::size_t k = 0; k < g.size(); ++k) {
        if (f.upperFace.has(k)) {
            upperAfter[k] = f.upperFace.value[k] + pressUpper[k];
            hasUpper[k] = 1;
        }
        if (f.lowerFace.has(k)) {
            lowerAfter[k] = f.lowerFace.value[k] - pressLower[k];
            hasLower[k] = 1;
        }
    }
    const float reach = params.occlusionReach * scale;
    for (std::size_t p = 0; p < f.local.size(); ++p) {
        if (side[p] == 0 || weight[p] <= 0.0f) {
            continue;
        }
        const glm::vec3& q = f.local[p];
        const bool       isUpper = side[p] > 0;
        float            other = 0.0f;
        if (!sampleSurface(g, isUpper ? lowerAfter : upperAfter, isUpper ? hasLower : hasUpper, q.x, q.y, other)) {
            continue; // (the other segment does not reach under this point)
        }
        const float   fi = g.iOf(q.x);
        const Slices& s = isUpper ? upper : lower;
        const float   pressed = sliceAt(s.pressedZ, fi);
        const float   thick = std::max(std::abs(sliceAt(s.farZ, fi) - pressed), 2.0f * minFlesh);
        const float   across = std::clamp((isUpper ? q.z - pressed : pressed - q.z) / thick, 0.0f, 1.0f);
        const float   z = q.z + glm::dot(displacement[p], fr.normal);
        const float   roomLeft = isUpper ? z - other : other - z;
        const float   closed = 1.0f - smooth01(0.0f, reach, roomLeft);
        shading.occlusion[p] = params.occlusionMost * closed * (1.0f - smooth01(params.occlusionFrom, params.occlusionTo, across)) *
                               std::min(weight[p], 1.0f);
    }
}

} // namespace pose::foldcontact::detail
