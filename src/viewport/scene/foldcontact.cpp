// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file foldcontact.cpp
 * @brief The geometry of one fold in one pose (foldcontact.h has it in words): the fold's frame,
 *        the overlap measure, and solve — the contact surface at equal strain, the press confined
 *        to the contact, the swell beside it (the spread at the sides and the lips along the
 *        contact's edge, both only where the contact is the limb's own skin's), and, where asked
 *        for, the shading.
 *
 * solve is an ORCHESTRATOR over one SolveState (foldcontact_detail.h), its steps the functions
 * below in the order they run: findContact, pressField, swellTrust, lipFields, buildSlices,
 * warpPoints, finishLips — then foldcontactshading.cpp's two. The height fields and every 2D
 * field operation are foldcontactlattice.cpp's.
 */

#include "foldcontact.h"

#include "foldcontact_detail.h"

#include <algorithm>
#include <cmath>

namespace pose::foldcontact {

using namespace detail;

namespace {

/// Fills the slices no skin covers from the nearest that one does, then smooths each profile along
/// u (a box of @p radius cells, twice): a slice is a few millimetres thick and the profiles are
/// read at every vertex.
void finishSlices(Slices& s, int radius) {
    const int n = static_cast<int>(s.valid.size());
    int       first = -1;
    int       last = -1;
    for (int i = 0; i < n; ++i) {
        if (s.valid[static_cast<std::size_t>(i)] != 0) {
            if (first < 0) {
                first = i;
            }
            last = i;
        }
    }
    if (first < 0) {
        return;
    }
    auto fill = [&](std::vector<float>& a) {
        int prev = first;
        for (int i = 0; i < n; ++i) {
            if (s.valid[static_cast<std::size_t>(i)] != 0) {
                prev = i;
                continue;
            }
            int next = -1;
            for (int k = i + 1; k <= last; ++k) {
                if (s.valid[static_cast<std::size_t>(k)] != 0) {
                    next = k;
                    break;
                }
            }
            const int from = (next >= 0 && i > first && (next - i) < (i - prev)) ? next : (i < first ? first : prev);
            a[static_cast<std::size_t>(i)] = a[static_cast<std::size_t>(from)];
        }
    };
    auto smoothen = [&](std::vector<float>& a) {
        std::vector<float> tmp(a.size());
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i < n; ++i) {
                float sum = 0.0f;
                int   count = 0;
                for (int k = std::max(0, i - radius); k <= std::min(n - 1, i + radius); ++k) {
                    sum += a[static_cast<std::size_t>(k)];
                    ++count;
                }
                tmp[static_cast<std::size_t>(i)] = sum / static_cast<float>(count);
            }
            a.swap(tmp);
        }
    };
    for (std::vector<float>* a : {&s.pressedZ, &s.farZ, &s.vLow, &s.vHigh}) {
        fill(*a);
        smoothen(*a);
    }
    smoothen(s.spread);
}

/// Smooths a per-point vector field over the skin: each point goes half way to the mean of the
/// points it shares a triangle with, @p passes times.
void smoothOverSkin(const std::vector<uint32_t>& tris, std::vector<glm::vec3>& field, int passes) {
    const std::size_t      count = field.size();
    std::vector<glm::vec3> sum(count);
    std::vector<float>     shares(count);
    for (int pass = 0; pass < passes; ++pass) {
        std::fill(sum.begin(), sum.end(), glm::vec3(0.0f));
        std::fill(shares.begin(), shares.end(), 0.0f);
        for (std::size_t t = 0; t + 2 < tris.size(); t += 3) {
            const uint32_t a = tris[t], b = tris[t + 1], c = tris[t + 2];
            if (a >= count || b >= count || c >= count) {
                continue;
            }
            sum[a] += field[b] + field[c];
            sum[b] += field[a] + field[c];
            sum[c] += field[a] + field[b];
            shares[a] += 2.0f;
            shares[b] += 2.0f;
            shares[c] += 2.0f;
        }
        for (std::size_t p = 0; p < count; ++p) {
            if (shares[p] > 0.0f) {
                field[p] = 0.5f * field[p] + (0.5f / shares[p]) * sum[p];
            }
        }
    }
}

// STEP 1 — THE CONTACT: where the lower segment's facing skin stands over the upper one's (or within
// the gap of it), each side gives in proportion to the flesh it has between its skin and its
// bone — the bones stand u * tanHalf either side of the bisecting plane. Also the report's
// overlap. False where the two segments do not meet in this pose.
bool findContact(SolveState& state, Report& report) {
    const Params&               params = state.params;
    const Fields&               f = state.f;
    const Grid&                 g = f.grid;
    const Frame&                fr = state.in.frame;
    const float                 gap = state.gap;
    const float                 minFlesh = state.minFlesh;
    const float                 cellArea = g.cell * g.cell;
    std::vector<float>&         pressUpper = state.pressUpper;
    std::vector<float>&         pressLower = state.pressLower;
    std::vector<float>&         surface = state.surface;
    std::vector<float>&         room = state.room;
    std::vector<unsigned char>& inContact = state.inContact;
    pressUpper.assign(g.size(), 0.0f);
    pressLower.assign(g.size(), 0.0f);
    surface.assign(g.size(), 0.0f);
    room.assign(g.size(), kNone);
    inContact.assign(g.size(), 0);
    bool touching = false;
    for (int j = 0; j < g.nv; ++j) {
        for (int i = 0; i < g.nu; ++i) {
            const std::size_t k = g.at(i, j);
            if (!f.upperFace.has(k) || !f.lowerFace.has(k)) {
                continue;
            }
            const float zU = f.upperFace.value[k];
            const float zL = f.lowerFace.value[k];
            const float depth = zL - zU;
            room[k] = -depth;
            addOverlap(report, depth, cellArea);
            const float need = depth + gap;
            if (need <= 0.0f) {
                continue;
            }
            const float bone = std::max(0.0f, g.uOf(i)) * fr.tanHalf;
            const float fleshU = std::max(minFlesh, bone - zU);
            const float fleshL = std::max(minFlesh, zL + bone);
            const float total = std::min(need, params.maxStrain * (fleshU + fleshL));
            pressUpper[k] = total * fleshU / (fleshU + fleshL);
            pressLower[k] = total - pressUpper[k];
            surface[k] = zU + pressUpper[k];
            inContact[k] = 1;
            touching = touching || depth > 0.0f;
        }
    }
    return touching;
}

// STEP 2 — THE RIM: the press is the contact's alone, and comes in from its edge — nothing AT the
// edge, whole a rim's width inside it (over no more than a share of the contact's own
// inradius: a narrow contact keeps a pressed middle). So the line the two skins meet along
// stays closed, wherever the contact ends and for whatever reason: where the skins part, at
// the narrower segment's side, and toward the joint, where the region's own skin runs out.
// Then the field's kinks are rounded.
void pressField(SolveState& state) {
    const Params&               params = state.params;
    const Fields&               f = state.f;
    const Grid&                 g = f.grid;
    const float                 scale = state.scale;
    std::vector<float>&         pressUpper = state.pressUpper;
    std::vector<float>&         pressLower = state.pressLower;
    std::vector<float>&         surface = state.surface;
    std::vector<unsigned char>& inContact = state.inContact;
    std::vector<float>&         sure = state.sure;
    std::vector<float>&         needUpper = state.needUpper;
    std::vector<float>&         needLower = state.needLower;
    std::vector<float>&         inner = state.inner;
    float&                      inradius = state.inradius;
    sure.assign(g.size(), 1.0f);
    for (std::size_t k = 0; k < g.size(); ++k) {
        if (inContact[k] != 0 && f.upperSure.has(k) && f.lowerSure.has(k)) {
            sure[k] = std::min(f.upperSure.value[k], f.lowerSure.value[k]);
        }
    }
    closeHoles(g, inContact, {&pressUpper, &pressLower, &surface, &sure}, params.holeReach);
    needUpper = pressUpper; // (what each side gives where the two meet, before the rim)
    needLower = pressLower;
    inner.assign(g.size(), 0.0f);
    inradius = 0.0f;
    {
        std::vector<float> inside;
        inradius = insideDistance(g, inContact, inside) * g.cell;
        const float rim = std::max(g.cell, std::min(params.rim * scale, params.rimShare * inradius));
        for (std::size_t k = 0; k < g.size(); ++k) {
            if (inContact[k] == 0) {
                continue;
            }
            // (A cell beside the edge reads 1: its centre stands half a cell inside.)
            const float t = smooth01(0.0f, rim, (inside[k] - 0.5f) * g.cell);
            inner[k] = t;
            pressUpper[k] *= t;
            pressLower[k] *= t;
        }
        blur(g, pressUpper, params.smoothPasses);
        blur(g, pressLower, params.smoothPasses);
    }
}

// STEP 3 — WHAT THE SWELL TRUSTS: a contact cell only where both facing skins are the limb's own. Toward
// the hip a thigh's skin becomes the buttock's (and toward the ankle a calf's the foot's): its
// weight falls under what the height fields take, and the contact "ends" there with the two
// still deep in each other — the region's edge, not a line the skins part along, and what lies
// beyond it is a contact of another joint that nothing here presses. Flesh swelled beside it
// — a lip, or a slice's spread — stood out as a ridge where the calf runs into the buttock.
void swellTrust(SolveState& state) {
    const Params&                     params = state.params;
    const Grid&                       g = state.f.grid;
    const std::vector<unsigned char>& inContact = state.inContact;
    const std::vector<float>&         sure = state.sure;
    std::vector<float>&               trust = state.trust;
    trust.assign(g.size(), 1.0f);
    for (std::size_t k = 0; k < g.size(); ++k) {
        if (inContact[k] != 0) {
            trust[k] = smooth01(params.lipTrustFrom, params.lipTrustTo, sure[k]);
        }
    }
}

// STEP 4 — THE LIP's fields: how far a cell lies outside the contact, the height the two skins meet at
// on the nearest part of its edge, and how much each side swells there — the press smoothed
// wide, read at the nearest contact cell and carried outward (the flesh displaced inside the
// edge is what comes out beside it).
void lipFields(SolveState& state) {
    const Params&                     params = state.params;
    const Grid&                       g = state.f.grid;
    const float                       scale = state.scale;
    const std::vector<unsigned char>& inContact = state.inContact;
    const std::vector<float>&         surface = state.surface;
    const std::vector<float>&         needUpper = state.needUpper;
    const std::vector<float>&         needLower = state.needLower;
    const float                       inradius = state.inradius;
    std::vector<float>&               trust = state.trust;
    std::vector<float>&               outside = state.outside;
    std::vector<std::size_t>&         nearest = state.nearest;
    std::vector<float>&               rimHeight = state.rimHeight;
    std::vector<float>&               swellUpper = state.swellUpper;
    std::vector<float>&               swellLower = state.swellLower;
    float&                            lipReach = state.lipReach;
    lipReach = 0.0f;
    outsideDistance(g, inContact, outside, nearest);
    rimHeight.resize(g.size());
    for (std::size_t k = 0; k < g.size(); ++k) {
        rimHeight[k] = surface[nearest[k]];
        trust[k] = trust[nearest[k]]; // (a cell beside the contact trusts as the contact's nearest cell does: the press field's smoothing reaches a cell past the edge)
    }
    blur(g, rimHeight, params.rimHeightBlur);
    if (params.lip > 0.0f) {
        std::vector<float> wideUpper = needUpper;
        std::vector<float> wideLower = needLower;
        // (A 3 x 3 binomial blur N times is a Gaussian of sqrt(N / 2) cells.)
        const float cells = params.lipWide * scale / g.cell;
        const int   passes = std::clamp(static_cast<int>(std::lround(2.0f * cells * cells)), 1, 64);
        blur(g, wideUpper, passes);
        blur(g, wideLower, passes);
        swellUpper.resize(g.size());
        swellLower.resize(g.size());
        for (std::size_t k = 0; k < g.size(); ++k) {
            swellUpper[k] = wideUpper[nearest[k]] * trust[k];
            swellLower[k] = wideLower[nearest[k]] * trust[k];
        }
        blur(g, swellUpper, 2);
        blur(g, swellLower, 2);
        lipReach = std::max(2.0f * g.cell, std::min(params.lipReach * scale, 1.5f * inradius));
    }
}

// STEP 5 — THE SLICES: each segment's cross-section along the fold, and what each slice loses under
// the press — which comes out at its two sides.
void buildSlices(SolveState& state) {
    const Params&             params = state.params;
    const Fields&             f = state.f;
    const Grid&               g = f.grid;
    const float               scale = state.scale;
    const float               minFlesh = state.minFlesh;
    const std::vector<float>& pressUpper = state.pressUpper;
    const std::vector<float>& pressLower = state.pressLower;
    const std::vector<float>& trust = state.trust;
    Slices&                   upper = state.upper;
    Slices&                   lower = state.lower;
    upper.reset(g.nu);
    lower.reset(g.nu);
    for (int i = 0; i < g.nu; ++i) {
        const auto  si = static_cast<std::size_t>(i);
        float       upLost = 0.0f, loLost = 0.0f;
        float       upLow = kNone, upHigh = -kNone, loLow = kNone, loHigh = -kNone;
        float       upV0 = kNone, upV1 = -kNone, loV0 = kNone, loV1 = -kNone;
        for (int j = 0; j < g.nv; ++j) {
            const std::size_t k = g.at(i, j);
            const float       v = g.vOf(j);
            if (f.upperLow.has(k)) {
                upLow = std::min(upLow, f.upperLow.value[k]);
                upHigh = std::max(upHigh, f.upperHigh.value[k]);
                upV0 = std::min(upV0, v);
                upV1 = std::max(upV1, v);
                upLost += pressUpper[k] * trust[k] * g.cell;
            }
            if (f.lowerLow.has(k)) {
                loLow = std::min(loLow, f.lowerLow.value[k]);
                loHigh = std::max(loHigh, f.lowerHigh.value[k]);
                loV0 = std::min(loV0, v);
                loV1 = std::max(loV1, v);
                loLost += pressLower[k] * trust[k] * g.cell;
            }
        }
        if (upLow < upHigh) {
            upper.valid[si] = 1;
            upper.pressedZ[si] = upLow;
            upper.farZ[si] = upHigh;
            upper.vLow[si] = upV0;
            upper.vHigh[si] = upV1;
            const float thick = std::max(upHigh - upLow, 2.0f * minFlesh);
            upper.spread[si] = std::min(params.spread * upLost / (2.0f * params.spreadHeight * thick),
                                        params.spreadMost * 0.5f * (upV1 - upV0));
        }
        if (loLow < loHigh) {
            lower.valid[si] = 1;
            lower.pressedZ[si] = loHigh;
            lower.farZ[si] = loLow;
            lower.vLow[si] = loV0;
            lower.vHigh[si] = loV1;
            const float thick = std::max(loHigh - loLow, 2.0f * minFlesh);
            lower.spread[si] = std::min(params.spread * loLost / (2.0f * params.spreadHeight * thick),
                                        params.spreadMost * 0.5f * (loV1 - loV0));
        }
    }
    const int smoothCells = std::max(1, static_cast<int>(std::lround(params.sliceSmooth * scale / g.cell)));
    finishSlices(upper, smoothCells);
    finishSlices(lower, smoothCells);
}

// STEP 6 — THE WARP, point by point: the press, the spread, and the lip before it is smoothed.
void warpPoints(SolveState& state, Report& report) {
    const Input&              in = state.in;
    const Params&             params = state.params;
    const Fields&             f = state.f;
    const Grid&               g = f.grid;
    const Frame&              fr = in.frame;
    const float               scale = state.scale;
    const float               minFlesh = state.minFlesh;
    const std::vector<float>& pressUpper = state.pressUpper;
    const std::vector<float>& pressLower = state.pressLower;
    const std::vector<float>& inner = state.inner;
    const std::vector<float>& outside = state.outside;
    const std::vector<float>& rimHeight = state.rimHeight;
    const std::vector<float>& swellUpper = state.swellUpper;
    const std::vector<float>& swellLower = state.swellLower;
    const float               lipReach = state.lipReach;
    const Slices&             upper = state.upper;
    const Slices&             lower = state.lower;
    std::vector<glm::vec3>&   swell = state.swell;
    std::vector<glm::vec3>&   pressed3 = state.pressed3;
    std::vector<glm::vec3>&   lipRaw = state.lipRaw;
    std::vector<float>&       lipSeen = state.lipSeen;
    const std::vector<signed char>& side = *in.side;
    const std::vector<float>&       weight = *in.weight;
    const std::vector<glm::vec3>&   normals = *in.normals;
    const float                     mostPush = params.mostPush * scale;
    const float                     lipMost = params.lipMost * scale;
    swell.assign(f.local.size(), glm::vec3(0.0f));
    pressed3.assign(f.local.size(), glm::vec3(0.0f));
    lipRaw.assign(f.local.size(), glm::vec3(0.0f));
    lipSeen.assign(f.local.size(), 0.0f);
    for (std::size_t p = 0; p < f.local.size(); ++p) {
        if (side[p] == 0 || weight[p] <= 0.0f) {
            continue;
        }
        const glm::vec3& q = f.local[p];
        const float      fi = g.iOf(q.x);
        if (fi < -1.0f || fi > static_cast<float>(g.nu) || g.jOf(q.y) < -1.0f || g.jOf(q.y) > static_cast<float>(g.nv)) {
            continue;
        }
        const bool    isUpper = side[p] > 0;
        const Slices& s = isUpper ? upper : lower;
        const float   pressed = sliceAt(s.pressedZ, fi);
        const float   farSide = sliceAt(s.farZ, fi);
        const float   thick = std::max(std::abs(farSide - pressed), 2.0f * minFlesh);
        // 0 at the segment's pressed side, 1 at its far side.
        const float across = std::clamp((isUpper ? q.z - pressed : pressed - q.z) / thick, 0.0f, 1.0f);
        // (The field's own value, for every layer of the segment alike: skin under clothing
        // moves as the clothing over it does.)
        const float press = std::clamp(sample(g, isUpper ? pressUpper : pressLower, q.x, q.y) *
                                           (1.0f - smooth01(params.pressFrom, params.pressTo, across)),
                                       0.0f, mostPush);
        const float vLow = sliceAt(s.vLow, fi);
        const float vHigh = sliceAt(s.vHigh, fi);
        const float half = std::max(0.5f * (vHigh - vLow), minFlesh);
        const float off = q.y - 0.5f * (vHigh + vLow);
        // How far the point stands from the line the two skins meet along: across the lattice
        // from the contact's edge, and off the height they meet at there (a side wall's points
        // stand over the edge, not beside it).
        const float beside = sample(g, outside, q.x, q.y) * g.cell;
        const float off2 = q.z - sample(g, rimHeight, q.x, q.y);
        const float away = std::sqrt(beside * beside + off2 * off2);
        // (Nothing swells by the joint itself: the swell comes in along the fold.)
        const float fleshy = smooth01(params.swellFrom * scale, params.swellTo * scale, q.x);
        const float spread = sliceAt(s.spread, fi) * smooth01(params.sideFrom, params.sideTo, std::abs(off) / half) *
                             (1.0f - smooth01(params.spreadFrom, params.spreadTo, across)) * smooth01(0.0f, params.spreadAway * scale, away) * fleshy;
        // THE LIP: beside the contact's edge the skin swells along its own normal — by how far
        // the point stands from that line, nothing at the line itself and nothing inside the
        // contact.
        float     lip = 0.0f;
        float     seen = 1.0f;
        glm::vec3 outward(0.0f);
        if (lipReach > 0.0f) {
            const float x = away / lipReach;
            const float length = glm::length(normals[p]);
            if (x < 1.0f && length > 1.0e-6f) {
                outward = normals[p] / length;
                lip = std::min(lipMost, params.lip * sample(g, isUpper ? swellUpper : swellLower, q.x, q.y)) *
                      smooth01(0.0f, params.lipPeak, x) * (1.0f - smooth01(params.lipPeak, 1.0f, x)) * (1.0f - sample(g, inner, q.x, q.y)) * fleshy;
                // Only skin that is SEEN swells: a point over the contact's own cells that stands
                // on the far side of where the two skins meet is inside the other segment — a side
                // wall running on under the other's — and swelled, it came out through the other's
                // skin as a fleck beside the crease.
                const float own = isUpper ? off2 : -off2; // (how far the point stands on its own side of the meeting height)
                seen = std::max(smooth01(0.0f, params.seenBeside * g.cell, beside), smooth01(-params.seenUnder * scale, params.seenOver * scale, own));
                // Where the point faces the other segment across the wedge beside the contact, no
                // further than its share of the room there: the lips close part of the wedge, and
                // never pass through each other.
                const float toward = glm::dot(outward, fr.normal) * (isUpper ? -1.0f : 1.0f);
                if (toward > params.wedgeFacingFrom) {
                    float       share = 0.0f;
                    const float between = state.roomAt(q.x, q.y, share);
                    if (share > 0.0f) {
                        const float bounded = std::min(lip, std::max(0.0f, params.lipWedge * between) / toward);
                        lip = glm::mix(lip, bounded, smooth01(0.0f, params.wedgeShare, share) * smooth01(params.wedgeFacingFrom, params.wedgeFacingTo, toward));
                    }
                }
            }
        }
        const float w = std::min(weight[p], 1.0f);
        lipSeen[p] = seen * w;
        lipRaw[p] = (lip * seen) * outward;
        if (press <= 0.0f && spread <= 0.0f) {
            continue;
        }
        swell[p] = ((off < 0.0f ? -spread : spread) * w) * fr.across;
        pressed3[p] = ((isUpper ? press : -press) * w) * fr.normal;
        report.mostPress = std::max(report.mostPress, press * w);
        report.mostSpread = std::max(report.mostSpread, spread * w);
    }
}

// STEP 7 — THE LIPS FINISHED. They are a few vertices wide, and every factor above is read per vertex: smoothed over
// the skin they are one rounded swell (unsmoothed, the outline of a calf seen from behind was
// notched vertex by vertex). A point takes its own share of the smoothed lip — none where it
// is not seen, its weight where it is. Then the whole move, and its two parts.
void finishLips(SolveState& state, std::vector<glm::vec3>& displacement, std::vector<glm::vec3>* sideways, Report& report) {
    const Input&                  in = state.in;
    const Params&                 params = state.params;
    const Fields&                 f = state.f;
    const float                   lipReach = state.lipReach;
    const std::vector<glm::vec3>& pressed3 = state.pressed3;
    const std::vector<float>&     lipSeen = state.lipSeen;
    std::vector<glm::vec3>&       swell = state.swell;
    std::vector<glm::vec3>&       lipRaw = state.lipRaw;
    if (lipReach > 0.0f) {
        smoothOverSkin(*in.triangles, lipRaw, params.lipSmooth);
    }
    for (std::size_t p = 0; p < f.local.size(); ++p) {
        const glm::vec3 lip3 = lipSeen[p] * lipRaw[p];
        swell[p] += lip3;
        displacement[p] = pressed3[p] + swell[p]; // (the whole move)
        if (sideways != nullptr) {
            (*sideways)[p] = swell[p];
        }
        report.mostLip = std::max(report.mostLip, glm::length(lip3));
        if (glm::dot(displacement[p], displacement[p]) > 1.0e-10f) {
            ++report.moved;
        }
    }
}

} // namespace

float SolveState::roomAt(float u, float v, float& share) const {
    const Grid& g = f.grid;
    const float ci = std::clamp(g.iOf(u), 0.0f, static_cast<float>(g.nu - 1));
    const float cj = std::clamp(g.jOf(v), 0.0f, static_cast<float>(g.nv - 1));
    const int   i0 = std::min(g.nu - 1, static_cast<int>(ci));
    const int   j0 = std::min(g.nv - 1, static_cast<int>(cj));
    const int   i1 = std::min(g.nu - 1, i0 + 1);
    const int   j1 = std::min(g.nv - 1, j0 + 1);
    const float ti = ci - static_cast<float>(i0);
    const float tj = cj - static_cast<float>(j0);
    const std::size_t k[4] = {g.at(i0, j0), g.at(i1, j0), g.at(i0, j1), g.at(i1, j1)};
    const float       w[4] = {(1.0f - ti) * (1.0f - tj), ti * (1.0f - tj), (1.0f - ti) * tj, ti * tj};
    float             sum = 0.0f;
    share = 0.0f;
    for (int c = 0; c < 4; ++c) {
        if (room[k[c]] < 0.5f * kNone) {
            sum += w[c] * room[k[c]];
            share += w[c];
        }
}
return share > 1.0e-4f ? sum / share : 0.0f;
}

Frame makeFrame(const glm::vec3& joint, const glm::vec3& upperJoint, const glm::vec3& lowerEnd) {
    Frame           fr;
    const glm::vec3 toUpper = upperJoint - joint;
    const glm::vec3 toLower = lowerEnd - joint;
    const float     lu = glm::length(toUpper);
    const float     ll = glm::length(toLower);
    if (lu < 1.0e-5f || ll < 1.0e-5f) {
        return fr;
    }
    const glm::vec3 aU = toUpper / lu;
    const glm::vec3 aL = toLower / ll;
    const float     cosOpen = std::clamp(glm::dot(aU, aL), -1.0f, 1.0f);
    const glm::vec3 hinge = glm::cross(aU, aL);
    const glm::vec3 bis = aU + aL;
    if (glm::length(hinge) < 0.02f || glm::length(bis) < 0.02f) {
        return fr; // (straight: no fold. Folded flat onto itself the hinge is lost too — no joint does that)
    }
    fr.origin = joint;
    fr.across = glm::normalize(hinge);
    fr.along = glm::normalize(bis);
    fr.normal = glm::cross(fr.across, fr.along);
    if (glm::dot(fr.normal, aU) < 0.0f) {
        fr.normal = -fr.normal;
    }
    const float half = 0.5f * std::acos(cosOpen);
    fr.tanHalf = std::tan(half);
    fr.foldDeg = 180.0f - glm::degrees(2.0f * half);
    fr.valid = true;
    return fr;
}

Report measure(const Input& in, const Params& params) {
    Report report;
    Fields f;
    if (!buildFields(in, params, f)) {
        return report;
    }
    const Grid& g = f.grid;
    const float cellArea = g.cell * g.cell;
    for (std::size_t k = 0; k < g.size(); ++k) {
        if (!f.upperFace.has(k) || !f.lowerFace.has(k)) {
            continue;
        }
        addOverlap(report, f.lowerFace.value[k] - f.upperFace.value[k], cellArea);
    }
    return report;
}

bool solve(const Input& in, const Params& params, std::vector<glm::vec3>& displacement, Report& report, Shading* shading,
           std::vector<glm::vec3>* sideways) {
    report = Report();
    displacement.assign(in.positions != nullptr ? in.positions->size() : 0, glm::vec3(0.0f));
    if (sideways != nullptr) {
        sideways->assign(displacement.size(), glm::vec3(0.0f));
    }
    if (shading != nullptr) {
        // (Where nothing moves: the input's normals, and no occlusion.)
        if (in.normals != nullptr) {
            shading->normal = *in.normals;
        } else {
            shading->normal.clear();
        }
        shading->occlusion.assign(displacement.size(), 0.0f);
    }
    SolveState s(in, params);
    if (!buildFields(in, params, s.f)) {
        return false;
    }
    s.scale = in.scale > 0.0f ? in.scale : 1.0f;
    s.gap = params.gap * s.scale;
    s.minFlesh = params.minFlesh * s.scale;

    if (!findContact(s, report)) {
        return true; // (the two segments do not meet in this pose: nothing moves)
    }
    pressField(s);
    swellTrust(s);
    lipFields(s);
    buildSlices(s);
    warpPoints(s, report);
    finishLips(s, displacement, sideways, report);
    // (The caller that asked for the two parts gets the press alone — once the shading is done.)
    const auto inParts = [&]() {
        if (sideways != nullptr) {
            for (std::size_t p = 0; p < displacement.size(); ++p) {
                displacement[p] -= (*sideways)[p];
            }
        }
        return true;
    };
    if (shading == nullptr) {
        return inParts();
    }
    shadeNormals(s, *shading);
    shadeOcclusion(s, displacement, *shading);
    return inParts();
}

} // namespace pose::foldcontact
