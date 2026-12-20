// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_foldcontact.cpp
 * @brief The guard of FOLD CONTACT (src/viewport/scene/foldcontact.h): where a limb folds onto
 *        itself the two segments' skins press against each other and spread at the sides.
 *
 * On a limb made here — two spindles (ellipsoids of revolution: a thigh's and a calf's belly) that
 * meet at a joint, posed at a fold angle, each a closed mesh so its volume can be measured. What is
 * held: nothing moves while the two do not touch; folded deep they stood centimetres inside each
 * other and afterwards share a small part of that (under a tenth: by design they still stand in
 * each other inside the contact's rim); THE EDGE OF THE CONTACT STAYS CLOSED — no skin outside
 * the other segment is pushed away from it (the groove of the first cut); each keeps most of its
 * volume — by the swell: pressed alone it loses half as much again — its far side and the left /
 * right symmetry of its shape; two equal spindles give equally; a thicker one gives more; a
 * point's weight scales what it takes, and WHERE THE FACING SKIN IS HALF ANOTHER PART'S NOTHING
 * SWELLS (the swell trusts the limb's own skin); the answer scales with the figure; the answer's
 * two parts — the press and the swell — sum to the whole. THE LIPS: beside the contact the skin
 * swells within its cap, the two come toward each other in the wedge and never through each
 * other, smoothly from point to point, and nowhere near a far side. THE SHADING: lit as it was
 * where nothing touches; the normals turn with the swell, within their cap, and nowhere with the
 * press (or not at all, where asked); the crease's occlusion runs from none to its most and
 * pressed skin lies in it. And through the fold's range the two meet deeper and deeper, most of
 * it resolved at every angle. No Qt, no device. CTest: fold-contact-check.
 *
 *   PoseStudioFoldContactCheck           the checks
 *   PoseStudioFoldContactCheck --hash    checksums of the solver's raw output over a table of limbs
 *                                        and parameters: two builds are compared line for line
 */

#include "foldcontact.h"

#include "checktool.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace pose::foldcontact;

namespace {

using checktool::check;

const float kPi = 3.14159265358979f;
const float kGap = 0.03f; ///< Each spindle begins this far from the joint (m at scale 1).

/// The test limb as posed: the points of both spindles, their normals, sides, weights, triangles.
struct Limb {
    std::vector<glm::vec3>   positions;
    std::vector<glm::vec3>   normals;
    std::vector<signed char> side;
    std::vector<float>       weight;
    std::vector<uint32_t>    triangles;
    std::vector<uint32_t>    upperTriangles; ///< ... and each spindle's own, for its volume.
    std::vector<uint32_t>    lowerTriangles;
    Frame                    frame;
    int                      rings = 0;
    int                      segments = 0;
    float                    scale = 1.0f;
    glm::vec3                centre[2] = {glm::vec3(0.0f), glm::vec3(0.0f)}; ///< Each spindle as the ellipsoid it is (0 upper, 1 lower).
    glm::vec3                axis[2] = {glm::vec3(0.0f), glm::vec3(0.0f)};
    float                    halfLength[2] = {0.0f, 0.0f};
    float                    radius[2] = {0.0f, 0.0f};
    glm::vec3                joint{0.0f};    ///< What the frame was made from: the joint, …
    glm::vec3                upperEnd{0.0f}; ///< … the far end of the upper bone …
    glm::vec3                lowerEnd{0.0f}; ///< … and of the lower one.

    /// Where @p point stands against spindle @p spindle: under 1 inside it, 1 on its skin, over 1 outside.
    float against(int spindle, const glm::vec3& point) const {
        const glm::vec3 rel = point - centre[spindle];
        const float     along = glm::dot(rel, axis[spindle]);
        const float     across2 = glm::dot(rel, rel) - along * along;
        return (along * along) / (halfLength[spindle] * halfLength[spindle]) + across2 / (radius[spindle] * radius[spindle]);
    }

    Input input() const {
        Input in;
        in.positions = &positions;
        in.normals = &normals;
        in.side = &side;
        in.weight = &weight;
        in.triangles = &triangles;
        in.frame = frame;
        in.scale = scale;
        return in;
    }
    /// Point (ring, segment) of the upper (0) or the lower (1) spindle.
    std::size_t at(int spindle, int ring, int segment) const {
        return static_cast<std::size_t>(spindle) * static_cast<std::size_t>((rings + 1) * segments) +
               static_cast<std::size_t>(ring * segments + (segment % segments));
    }
};

/// A spindle from @p joint along @p axis: length @p length, radius @p radius at its middle.
void addSpindle(Limb& limb, const glm::vec3& joint, const glm::vec3& axis, const glm::vec3& across, float length, float radius,
                signed char side, std::vector<uint32_t>& own) {
    const glm::vec3 e2 = glm::normalize(glm::cross(axis, across));
    // (The spindle begins kGap from the joint: two blunt ends that shared the joint's own point
    // would be inside each other at every angle — a real limb's two segments are one skin there.)
    const glm::vec3 centre = joint + axis * (kGap * limb.scale + 0.5f * length);
    const auto      base = static_cast<uint32_t>(limb.positions.size());
    const int       which = side > 0 ? 0 : 1;
    limb.centre[which] = centre;
    limb.axis[which] = axis;
    limb.halfLength[which] = 0.5f * length;
    limb.radius[which] = radius;
    for (int j = 0; j <= limb.rings; ++j) {
        const float t = kPi * static_cast<float>(j) / static_cast<float>(limb.rings);
        for (int i = 0; i < limb.segments; ++i) {
            const float     ang = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(limb.segments);
            const glm::vec3 radial = across * std::cos(ang) + e2 * std::sin(ang);
            limb.positions.push_back(centre - axis * (std::cos(t) * 0.5f * length) + radial * (radius * std::sin(t)));
            limb.normals.push_back(glm::normalize(-axis * (std::cos(t) / (0.5f * length)) + radial * (std::sin(t) / radius)));
            limb.side.push_back(side);
            limb.weight.push_back(1.0f);
        }
    }
    for (int j = 0; j < limb.rings; ++j) {
        for (int i = 0; i < limb.segments; ++i) {
            const uint32_t a = base + static_cast<uint32_t>(j * limb.segments + i);
            const uint32_t b = base + static_cast<uint32_t>(j * limb.segments + (i + 1) % limb.segments);
            const uint32_t c = base + static_cast<uint32_t>((j + 1) * limb.segments + i);
            const uint32_t d = base + static_cast<uint32_t>((j + 1) * limb.segments + (i + 1) % limb.segments);
            for (const uint32_t v : {a, c, b, b, c, d}) {
                limb.triangles.push_back(v);
                own.push_back(v);
            }
        }
    }
}

/// The limb folded @p foldDeg from straight: the upper spindle straight up from the joint, the
/// lower one swung toward it about x.
Limb makeLimb(float foldDeg, float upperRadius, float lowerRadius, float length = 0.40f, float scale = 1.0f) {
    Limb limb;
    limb.rings = 64;
    limb.segments = 48;
    limb.scale = scale;
    const float     open = glm::radians(180.0f - foldDeg);
    const glm::vec3 joint(0.1f, 0.5f, -0.2f);
    const glm::vec3 aU(0.0f, 1.0f, 0.0f);
    const glm::vec3 aL(0.0f, std::cos(open), -std::sin(open));
    const glm::vec3 across(1.0f, 0.0f, 0.0f);
    addSpindle(limb, joint * scale, aU, across, length * scale, upperRadius * scale, 1, limb.upperTriangles);
    addSpindle(limb, joint * scale, aL, across, length * scale, lowerRadius * scale, -1, limb.lowerTriangles);
    limb.joint = joint * scale;
    limb.upperEnd = (joint + aU * length) * scale;
    limb.lowerEnd = (joint + aL * length) * scale;
    limb.frame = makeFrame(limb.joint, limb.upperEnd, limb.lowerEnd);
    return limb;
}

/// The limb @p limb as a whole somewhere else: every point through @p turn (a rotation, or a
/// mirror) and then moved by @p shift, its normals with it, and its fold's frame made again from
/// the joint and the bones' ends where they now are. (A mirror turns the triangles' winding.)
Limb carried(const Limb& limb, const glm::mat3& turn, const glm::vec3& shift) {
    Limb out = limb;
    for (glm::vec3& p : out.positions) {
        p = turn * p + shift;
    }
    for (glm::vec3& n : out.normals) {
        n = turn * n; // (a rotation or a reflection: its own inverse transpose)
    }
    if (glm::determinant(turn) < 0.0f) {
        for (std::vector<uint32_t>* triangles : {&out.triangles, &out.upperTriangles, &out.lowerTriangles}) {
            for (std::size_t t = 0; t + 2 < triangles->size(); t += 3) {
                std::swap((*triangles)[t + 1], (*triangles)[t + 2]);
            }
        }
    }
    for (int spindle = 0; spindle < 2; ++spindle) {
        out.centre[spindle] = turn * limb.centre[spindle] + shift;
        out.axis[spindle] = turn * limb.axis[spindle];
    }
    out.joint = turn * limb.joint + shift;
    out.upperEnd = turn * limb.upperEnd + shift;
    out.lowerEnd = turn * limb.lowerEnd + shift;
    out.frame = makeFrame(out.joint, out.upperEnd, out.lowerEnd);
    return out;
}

float volumeOf(const std::vector<glm::vec3>& p, const std::vector<uint32_t>& tris) {
    double sum = 0.0;
    for (std::size_t t = 0; t + 2 < tris.size(); t += 3) {
        sum += static_cast<double>(glm::dot(p[tris[t]], glm::cross(p[tris[t + 1]], p[tris[t + 2]])));
    }
    return static_cast<float>(std::abs(sum) / 6.0);
}

std::vector<glm::vec3> moved(const Limb& limb, const std::vector<glm::vec3>& d) {
    std::vector<glm::vec3> out = limb.positions;
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] += d[i];
    }
    return out;
}

float longest(const std::vector<glm::vec3>& d) {
    float most = 0.0f;
    for (const glm::vec3& v : d) {
        most = std::max(most, glm::length(v));
    }
    return most;
}

void checkFrame() {
    const glm::vec3 joint(0.0f);
    const Frame     straight = makeFrame(joint, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f));
    check(!straight.valid, "a straight limb has no fold frame");
    const Limb limb = makeLimb(150.0f, 0.07f, 0.06f);
    check(limb.frame.valid, "a folded limb has one");
    check(std::abs(limb.frame.foldDeg - 150.0f) < 0.01f, "... and it reads the fold's angle");
    check(glm::dot(limb.frame.normal, glm::vec3(0.0f, 1.0f, 0.0f)) > 0.0f, "... its normal toward the upper segment");
    check(std::abs(glm::dot(limb.frame.along, limb.frame.across)) < 1.0e-5f && std::abs(glm::dot(limb.frame.along, limb.frame.normal)) < 1.0e-5f &&
              std::abs(glm::dot(limb.frame.across, limb.frame.normal)) < 1.0e-5f,
          "... its three axes square");
    check(std::abs(limb.frame.tanHalf - std::tan(glm::radians(15.0f))) < 1.0e-4f, "... each bone half the opening off the bisecting plane");
}

void checkApart() {
    const Limb             limb = makeLimb(60.0f, 0.07f, 0.06f);
    std::vector<glm::vec3> d;
    Report                 report;
    const bool             ok = solve(limb.input(), Params(), d, report);
    check(ok && report.overlapDepth == 0.0f, "folded a little, the two segments do not touch");
    check(longest(d) == 0.0f && report.moved == 0, "... and nothing moves");
}

void checkPressed() {
    const Limb   limb = makeLimb(150.0f, 0.07f, 0.06f);
    const Params params;
    const Report before = measure(limb.input(), params);
    checktool::note("before: %.1f mm deep, %.0f cm3 shared over %.0f cm2", before.overlapDepth * 1000.0f, before.overlapVolume * 1.0e6f,
                before.overlapArea * 1.0e4f);
    check(before.overlapDepth > 0.02f && before.overlapVolume > 1.0e-4f, "folded deep, the two stand centimetres inside each other");
    std::vector<glm::vec3> d;
    Report                 report;
    check(solve(limb.input(), params, d, report) && report.moved > 100, "the solve moves the skin");
    bool finite = true;
    for (const glm::vec3& v : d) {
        finite = finite && std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }
    check(finite, "... by finite amounts");
    check(longest(d) < 0.07f, "... no point further than the segment is thick");
    Limb after = limb;
    after.positions = moved(limb, d);
    const Report rest = measure(after.input(), params);
    checktool::note("after:  %.2f mm deep, %.2f cm3 shared; pressed %.1f mm at most, spread %.1f mm", rest.overlapDepth * 1000.0f,
                rest.overlapVolume * 1.0e6f, report.mostPress * 1000.0f, report.mostSpread * 1000.0f);
    check(rest.overlapVolume < 0.10f * before.overlapVolume, "afterwards they share under a tenth of that volume");
    check(rest.overlapDepth < 0.2f * before.overlapDepth, "... nowhere a fifth as deep: what is left lies in the contact's rim");
    {
        // THE EDGE STAYS CLOSED: a point of the skin that FACES the other segment and stands
        // outside it was never in the contact — pushed away from the other segment it opens a
        // groove along the crease (the first cut's drape did: the user's "weird pinching").
        float open = 0.0f;
        int   outside = 0;
        for (std::size_t p = 0; p < d.size(); ++p) {
            const int   other = limb.side[p] > 0 ? 1 : 0;
            const float toward = limb.side[p] > 0 ? -1.0f : 1.0f; // (the upper segment faces down the fold's normal)
            if (glm::dot(limb.normals[p], limb.frame.normal) * toward < 0.3f || limb.against(other, limb.positions[p]) <= 1.0f) {
                continue;
            }
            ++outside;
            open = std::max(open, glm::dot(d[p], limb.frame.normal) * -toward);
        }
        checktool::note("the edge: %d facing points outside the other segment, pushed away %.2f mm at most", outside, open * 1000.0f);
        // (2.5 mm: the press field's smoothing reaches a cell or so past the edge — 1.6 here. The
        // drape pushed such skin away by centimetres.)
        check(outside > 100 && open < 0.0025f, "the contact's edge stays closed: no skin outside the other segment is pushed away from it");
    }
    const float upperBefore = volumeOf(limb.positions, limb.upperTriangles);
    const float upperAfter = volumeOf(after.positions, limb.upperTriangles);
    const float lowerBefore = volumeOf(limb.positions, limb.lowerTriangles);
    const float lowerAfter = volumeOf(after.positions, limb.lowerTriangles);
    checktool::note("volume: upper %.1f -> %.1f cm3 (%+.1f %%), lower %.1f -> %.1f cm3 (%+.1f %%)", upperBefore * 1.0e6f, upperAfter * 1.0e6f,
                100.0f * (upperAfter / upperBefore - 1.0f), lowerBefore * 1.0e6f, lowerAfter * 1.0e6f, 100.0f * (lowerAfter / lowerBefore - 1.0f));
    check(std::abs(upperAfter / upperBefore - 1.0f) < 0.04f, "the upper segment keeps its volume (within 4 %)");
    check(std::abs(lowerAfter / lowerBefore - 1.0f) < 0.04f, "the lower segment keeps its volume (within 4 %)");
    {
        // ... which is the swell's doing: pressed alone, each loses what the other took.
        Params flat = params;
        flat.spread = 0.0f;
        flat.lip = 0.0f;
        std::vector<glm::vec3> pressedOnly;
        Report                 flatReport;
        solve(limb.input(), flat, pressedOnly, flatReport);
        const std::vector<glm::vec3> flatPositions = moved(limb, pressedOnly);
        const float                  upperFlat = volumeOf(flatPositions, limb.upperTriangles);
        checktool::note("without the swell: upper %+.1f %%", 100.0f * (upperFlat / upperBefore - 1.0f));
        check(upperBefore - upperFlat > 1.5f * std::abs(upperBefore - upperAfter), "... by the swell: pressed alone it loses half as much again and more");
    }
    // The far side of each segment: the row of points that looks away from the other one.
    float farMove = 0.0f;
    for (int spindle = 0; spindle < 2; ++spindle) {
        for (int j = 0; j <= limb.rings; ++j) {
            for (int i = 0; i < limb.segments; ++i) {
                const std::size_t p = limb.at(spindle, j, i);
                const float       away = glm::dot(limb.normals[p], limb.frame.normal) * (spindle == 0 ? 1.0f : -1.0f);
                if (away > 0.9f) {
                    farMove = std::max(farMove, glm::length(d[p]));
                }
            }
        }
    }
    check(farMove < 0.0005f, "... and its far side stays where it was");
    // Left and right of the hinge: point (ring, segment) and (ring, segments / 2 - segment) mirror.
    float lopsided = 0.0f;
    for (int spindle = 0; spindle < 2; ++spindle) {
        for (int j = 0; j <= limb.rings; ++j) {
            for (int i = 1; i < limb.segments / 4; ++i) {
                const glm::vec3& a = d[limb.at(spindle, j, i)];
                const glm::vec3& b = d[limb.at(spindle, j, limb.segments / 2 - i)];
                const glm::vec3  mirrored = b - 2.0f * glm::dot(b, limb.frame.across) * limb.frame.across;
                lopsided = std::max(lopsided, glm::length(a - mirrored));
            }
        }
    }
    checktool::note("left / right: %.3f mm apart at worst", lopsided * 1000.0f);
    // (0.8 mm: the lips read each point's distance from the contact's edge off a chamfer sweep of
    // the lattice, whose ties fall by the sweep's order — half a millimetre of a 12 mm lip here.)
    check(lopsided < 0.0008f, "a symmetric limb is pressed symmetrically");
    check(report.mostSpread > 0.003f, "the flesh comes out at the sides");
}

void checkShares() {
    // Two equal spindles give equally; of a thick and a thin one the thick gives more.
    {
        const Limb             limb = makeLimb(150.0f, 0.065f, 0.065f);
        std::vector<glm::vec3> d;
        Report                 report;
        solve(limb.input(), Params(), d, report);
        float up = 0.0f, down = 0.0f;
        for (std::size_t p = 0; p < d.size(); ++p) {
            const float along = glm::dot(d[p], limb.frame.normal);
            if (limb.side[p] > 0) {
                up = std::max(up, along);
            } else {
                down = std::max(down, -along);
            }
        }
        checktool::note("equal spindles: upper %.2f mm, lower %.2f mm", up * 1000.0f, down * 1000.0f);
        check(up > 0.005f && std::abs(up - down) < 0.1f * up, "two equal segments give equally");
    }
    {
        const Limb             limb = makeLimb(150.0f, 0.085f, 0.05f);
        std::vector<glm::vec3> d;
        Report                 report;
        solve(limb.input(), Params(), d, report);
        float up = 0.0f, down = 0.0f;
        for (std::size_t p = 0; p < d.size(); ++p) {
            const float along = glm::dot(d[p], limb.frame.normal);
            if (limb.side[p] > 0) {
                up = std::max(up, along);
            } else {
                down = std::max(down, -along);
            }
        }
        checktool::note("thick over thin: upper %.2f mm, lower %.2f mm", up * 1000.0f, down * 1000.0f);
        check(up > 1.2f * down, "a thick segment gives more than a thin one");
        Limb after = limb;
        after.positions = moved(limb, d);
        check(measure(after.input(), Params()).overlapVolume < 0.10f * measure(limb.input(), Params()).overlapVolume,
              "... and the two share under a tenth of what they did all the same");
    }
}

void checkWeights() {
    Limb limb = makeLimb(150.0f, 0.07f, 0.06f);
    std::vector<glm::vec3> whole, wholeSwell;
    Report                 report;
    solve(limb.input(), Params(), whole, report, nullptr, &wholeSwell); // (the press alone, and the swell apart)
    // Half the upper spindle's points at weight 0.5 (still part of the height fields), a few at 0.
    for (std::size_t p = 0; p < limb.weight.size(); ++p) {
        if (limb.side[p] > 0 && p % 2 == 0) {
            limb.weight[p] = 0.5f;
        }
        if (p % 97 == 0) {
            limb.weight[p] = 0.0f;
        }
    }
    std::vector<glm::vec3> part, partSwell;
    solve(limb.input(), Params(), part, report, nullptr, &partSwell);
    float halfError = 0.0f, zeroMove = 0.0f;
    for (std::size_t p = 0; p < part.size(); ++p) {
        if (limb.weight[p] == 0.0f) {
            zeroMove = std::max(zeroMove, glm::length(part[p] + partSwell[p]));
        } else if (limb.weight[p] == 0.5f) {
            halfError = std::max(halfError, glm::length(part[p] - 0.5f * whole[p]));
        }
    }
    check(zeroMove == 0.0f, "a point of no weight does not move");
    check(halfError < 0.002f, "a point of half weight is pressed half as far");
    // THE SWELL TRUSTS THE LIMB'S OWN SKIN: with the whole upper spindle only half the limb's —
    // skin as it is where a thigh becomes a buttock, with the contact running out under it — the
    // press is halved and nothing swells beside the contact, lip or spread, on either segment.
    Limb shared = makeLimb(150.0f, 0.07f, 0.06f);
    for (std::size_t p = 0; p < shared.weight.size(); ++p) {
        if (shared.side[p] > 0) {
            shared.weight[p] = 0.5f;
        }
    }
    std::vector<glm::vec3> sharedPress, sharedSwell;
    solve(shared.input(), Params(), sharedPress, report, nullptr, &sharedSwell);
    checktool::note("the swell: %.2f mm with the limb's own skin, %.4f mm where the upper skin is half another part's (pressed %.1f mm)",
                longest(wholeSwell) * 1000.0f, longest(sharedSwell) * 1000.0f, longest(sharedPress) * 1000.0f);
    check(longest(wholeSwell) > 0.005f && longest(sharedSwell) < 1.0e-5f && longest(sharedPress) > 0.005f,
          "... and where the facing skin is half another part's, nothing swells beside the contact");
}

void checkScale() {
    const Limb             one = makeLimb(150.0f, 0.07f, 0.06f, 0.40f, 1.0f);
    const Limb             half = makeLimb(150.0f, 0.07f, 0.06f, 0.40f, 0.5f);
    std::vector<glm::vec3> dOne, dHalf;
    Report                 rOne, rHalf;
    solve(one.input(), Params(), dOne, rOne);
    solve(half.input(), Params(), dHalf, rHalf);
    float worst = 0.0f;
    for (std::size_t p = 0; p < dOne.size(); ++p) {
        worst = std::max(worst, glm::length(dHalf[p] - 0.5f * dOne[p]));
    }
    checktool::note("half-size figure: %.3f mm from half the full-size answer at worst", worst * 1000.0f);
    check(worst < 0.0006f, "a figure of half the size is pressed half as far");
}

void checkParts() {
    // The answer in its two parts: the press along the fold's normal, and the swell — the spread
    // along the hinge and the lips along each skin's own normal — their sum the whole move.
    const Limb             limb = makeLimb(150.0f, 0.07f, 0.06f);
    std::vector<glm::vec3> whole, press, swell;
    Report                 report;
    solve(limb.input(), Params(), whole, report);
    solve(limb.input(), Params(), press, report, nullptr, &swell);
    float apart = 0.0f, pressOff = 0.0f;
    for (std::size_t p = 0; p < whole.size(); ++p) {
        apart = std::max(apart, glm::length(press[p] + swell[p] - whole[p]));
        pressOff = std::max(pressOff, glm::length(press[p] - glm::dot(press[p], limb.frame.normal) * limb.frame.normal));
    }
    // (These two hold the CONTRACT of the two-part call — its parts are one call's, the whole
    // another's: the press handed back is the whole move less the swell, so a solver that put
    // something else than the press along the fold's normal into it fails the second.)
    check(press.size() == whole.size() && swell.size() == whole.size() && apart < 1.0e-6f, "the press and the swell sum to the whole move");
    check(pressOff < 1.0e-6f, "... the press along the fold's normal");
    Params noLips;
    noLips.lip = 0.0f;
    std::vector<glm::vec3> spread;
    solve(limb.input(), noLips, press, report, nullptr, &spread);
    float spreadOff = 0.0f, mostSpread = 0.0f;
    for (const glm::vec3& v : spread) {
        spreadOff = std::max(spreadOff, glm::length(v - glm::dot(v, limb.frame.across) * limb.frame.across));
        mostSpread = std::max(mostSpread, glm::length(v));
    }
    check(spreadOff < 1.0e-6f && mostSpread > 0.003f && report.mostLip == 0.0f, "... without the lips the swell is the spread, along the hinge");
}

void checkLips() {
    // THE LIPS: beside the line the two skins meet along, each swells toward the other — what
    // makes two bodies read as PRESSED where two that merely cross read as one inside the other.
    const Limb             limb = makeLimb(150.0f, 0.07f, 0.06f);
    const Params           params;
    std::vector<glm::vec3> whole, press, swell;
    Report                 report;
    solve(limb.input(), params, whole, report);
    solve(limb.input(), params, press, report, nullptr, &swell);
    checktool::note("the lips: %.1f mm at most (the cap %.1f)", report.mostLip * 1000.0f, params.lipMost * 1000.0f);
    check(report.mostLip > 0.004f && report.mostLip <= params.lipMost + 1.0e-6f, "beside the contact the skin swells, by no more than its cap");
    // In the wedge beside the contact: facing skin that stands outside the other segment comes
    // TOWARD it (the edge check holds that none is pushed away) ...
    float toward = 0.0f;
    for (std::size_t p = 0; p < whole.size(); ++p) {
        const int   other = limb.side[p] > 0 ? 1 : 0;
        const float down = limb.side[p] > 0 ? -1.0f : 1.0f; // (the upper segment faces down the fold's normal)
        if (glm::dot(limb.normals[p], limb.frame.normal) * down < 0.3f || limb.against(other, limb.positions[p]) <= 1.0f) {
            continue;
        }
        toward = std::max(toward, glm::dot(whole[p], limb.frame.normal) * down);
    }
    checktool::note("in the wedge: facing skin comes %.1f mm toward the other segment at most", toward * 1000.0f);
    check(toward > 0.002f, "... in the wedge the two skins come toward each other");
    // ... and the two lips do not pass through each other: the skins share no more of the
    // bisecting plane than they do without lips.
    Params noLips = params;
    noLips.lip = 0.0f;
    std::vector<glm::vec3> plain;
    Report                 plainReport;
    solve(limb.input(), noLips, plain, plainReport);
    Limb withLips = limb, without = limb;
    withLips.positions = moved(limb, whole);
    without.positions = moved(limb, plain);
    const Report a = measure(withLips.input(), params);
    const Report b = measure(without.input(), params);
    checktool::note("shared afterwards: %.1f cm2, %.2f cm3 with lips; %.1f cm2, %.2f cm3 without", a.overlapArea * 1.0e4f,
                a.overlapVolume * 1.0e6f, b.overlapArea * 1.0e4f, b.overlapVolume * 1.0e6f);
    check(a.overlapArea < 1.15f * b.overlapArea + 1.0e-4f && a.overlapVolume < 1.25f * b.overlapVolume + 1.0e-6f,
          "... and never pass through each other");
    // A lip is one rounded swell, smoothed over the skin: no vertex stands out from its
    // neighbours — along no edge of the mesh does the swell change by more than the edge is long.
    float steepest = 0.0f;
    for (std::size_t t = 0; t + 2 < limb.triangles.size(); t += 3) {
        for (int e = 0; e < 3; ++e) {
            const uint32_t i = limb.triangles[t + static_cast<std::size_t>(e)];
            const uint32_t j = limb.triangles[t + static_cast<std::size_t>((e + 1) % 3)];
            const float    length = glm::length(limb.positions[i] - limb.positions[j]);
            if (length > 0.002f) {
                steepest = std::max(steepest, glm::length(swell[i] - swell[j]) / length);
            }
        }
    }
    checktool::note("the swell changes by %.2f of an edge's length along it at most", steepest);
    check(steepest < 1.0f, "... and is smooth from point to point");
    // The far side of each segment does not swell.
    float farSwell = 0.0f;
    for (std::size_t p = 0; p < swell.size(); ++p) {
        const float away = glm::dot(limb.normals[p], limb.frame.normal) * (limb.side[p] > 0 ? 1.0f : -1.0f);
        if (away > 0.9f) {
            farSwell = std::max(farSwell, glm::length(swell[p]));
        }
    }
    check(farSwell < 0.0005f, "... and nowhere near a segment's far side");
}

void checkShading() {
    // How the moved skin is lit: the crease's shadow — and, where asked for, normals that turn
    // with their surface.
    {
        const Limb             apart = makeLimb(60.0f, 0.07f, 0.06f);
        std::vector<glm::vec3> d;
        Report                 report;
        Shading                shading;
        solve(apart.input(), Params(), d, report, &shading);
        bool same = shading.normal.size() == apart.normals.size();
        float occluded = 0.0f;
        for (std::size_t p = 0; same && p < shading.normal.size(); ++p) {
            same = shading.normal[p] == apart.normals[p];
            occluded = std::max(occluded, shading.occlusion[p]);
        }
        check(same && occluded == 0.0f, "where nothing touches, the skin is lit as it was");
    }
    const Limb             limb = makeLimb(150.0f, 0.07f, 0.06f);
    std::vector<glm::vec3> d;
    Report                 report;
    Shading                shading;
    {
        // Asked not to turn them (Params::mostTurnDeg 0), the normals are left as posed.
        Params asPosed;
        asPosed.mostTurnDeg = 0.0f;
        solve(limb.input(), asPosed, d, report, &shading);
        bool  same = shading.normal.size() == limb.normals.size();
        float most = 0.0f;
        for (std::size_t p = 0; same && p < shading.normal.size(); ++p) {
            same = shading.normal[p] == limb.normals[p];
            most = std::max(most, shading.occlusion[p]);
        }
        check(same && most > 0.25f, "asked not to turn, the normals are left as posed — the crease's shadow alone says it is one");
    }
    // By default the normals turn with the SWELL — the lips and the spread, which are what is
    // seen — and never with the press: the pressed skin is hidden, its triangles are slivers, and
    // their turned normals lit the first cut's groove with a white patch.
    const Params           params;
    std::vector<glm::vec3> press, swell;
    solve(limb.input(), params, d, report, &shading);
    solve(limb.input(), params, press, report, nullptr, &swell);
    bool   unit = true;
    float  most = 0.0f, least = 0.0f;
    float  mostTurnDeg = 0.0f, stillTurnDeg = 0.0f;
    // (A point's surface turns with its neighbours' swell as well as its own: "still" is a point
    // none of whose triangles has a corner that swelled.)
    std::vector<unsigned char> stirred(d.size(), 0);
    for (std::size_t t = 0; t + 2 < limb.triangles.size(); t += 3) {
        const uint32_t a = limb.triangles[t], b = limb.triangles[t + 1], c = limb.triangles[t + 2];
        if (glm::length(swell[a]) > 1.0e-7f || glm::length(swell[b]) > 1.0e-7f || glm::length(swell[c]) > 1.0e-7f) {
            stirred[a] = stirred[b] = stirred[c] = 1;
        }
    }
    double shadow = 0.0;
    int    pressed = 0;
    float  farShadow = 0.0f, farTurn = 0.0f;
    for (std::size_t p = 0; p < shading.normal.size(); ++p) {
        const float len = glm::length(shading.normal[p]);
        unit = unit && std::isfinite(len) && std::abs(len - 1.0f) < 1.0e-3f;
        most = std::max(most, shading.occlusion[p]);
        least = std::min(least, shading.occlusion[p]);
        const float turn = glm::degrees(std::acos(std::clamp(glm::dot(shading.normal[p], limb.normals[p]), -1.0f, 1.0f)));
        mostTurnDeg = std::max(mostTurnDeg, turn);
        if (stirred[p] == 0) {
            stillTurnDeg = std::max(stillTurnDeg, turn);
        }
        const float toward = limb.side[p] > 0 ? -1.0f : 1.0f; // (the upper segment faces down the fold's normal)
        if (glm::dot(press[p], limb.frame.normal) * -toward > 0.012f) {
            shadow += static_cast<double>(shading.occlusion[p]);
            ++pressed;
        }
        if (glm::dot(limb.normals[p], limb.frame.normal) * -toward > 0.9f) {
            farShadow = std::max(farShadow, shading.occlusion[p]);
            farTurn = std::max(farTurn, glm::length(shading.normal[p] - limb.normals[p]));
        }
    }
    if (pressed > 0) {
        shadow /= pressed;
    }
    checktool::note("the normals: turned %.1f degrees at most, %.3f where nothing swelled; %d pressed points occluded %.2f; far side occluded %.3f, turned %.4f",
                mostTurnDeg, stillTurnDeg, pressed, shadow, farShadow, farTurn);
    check(unit, "every normal is still a unit normal");
    check(mostTurnDeg > 3.0f && mostTurnDeg <= params.mostTurnDeg + 0.5f, "the lips are lit as lips: their normals turn with them, no further than the cap");
    check(stillTurnDeg < 0.1f, "... and no normal turns where nothing swelled: never with the press");
    check(least >= 0.0f && most <= params.occlusionMost + 1.0e-5f && most > 0.5f * params.occlusionMost,
          "the occlusion runs from none to its most, and reaches well into it");
    check(pressed > 50 && shadow > 0.6 * static_cast<double>(params.occlusionMost), "... and pressed skin lies in the crease's shadow");
    check(farShadow == 0.0f && farTurn < 1.0e-3f, "the far side keeps its light and its normals");
}

void checkSweep() {
    // Through the fold's range: apart, then deeper and deeper — and at every angle most of what
    // the two shared is taken away, the rest in the rim.
    float last = 0.0f;
    bool  grows = true;
    bool  resolved = true;
    for (float fold = 90.0f; fold <= 155.0f; fold += 5.0f) {
        const Limb             limb = makeLimb(fold, 0.07f, 0.06f);
        std::vector<glm::vec3> d;
        Report                 report;
        solve(limb.input(), Params(), d, report);
        Limb after = limb;
        after.positions = moved(limb, d);
        const Report rest = measure(after.input(), Params());
        checktool::note("fold %5.1f: %5.1f mm deep, %6.1f cm3 -> %.2f mm, %5.1f cm3; pressed %.1f, spread %.1f, lip %.1f", fold,
                    report.overlapDepth * 1000.0f, report.overlapVolume * 1.0e6f, rest.overlapDepth * 1000.0f, rest.overlapVolume * 1.0e6f,
                    report.mostPress * 1000.0f, report.mostSpread * 1000.0f, report.mostLip * 1000.0f);
        grows = grows && report.overlapDepth >= last - 1.0e-4f;
        resolved = resolved && rest.overlapVolume <= 0.25f * report.overlapVolume && rest.overlapDepth <= 0.25f * report.overlapDepth + 1.0e-6f;
        last = report.overlapDepth;
    }
    // (A solve that reported nothing at any angle would "grow" and be "resolved" just as well.)
    check(last > 0.02f, "the sweep ends in a deep fold: the two centimetres inside each other");
    check(grows, "the deeper the fold, the deeper the two meet");
    check(resolved, "... and at every angle they share under a quarter of it afterwards, nowhere a quarter as deep");
}

void checkWherever() {
    // WHEREVER THE LIMB STANDS. Every limb above has its hinge along +x and its upper bone along
    // +y: an axis taken for another in the frame or the lattice, right for that one orientation,
    // passes all of them. The same limb turned 37 degrees about (1, 2, 3) and carried elsewhere
    // gets the same answer, turned with it — and its mirror image (the other side's limb) the
    // mirrored one.
    const Limb             limb = makeLimb(150.0f, 0.07f, 0.06f);
    const Params           params;
    std::vector<glm::vec3> d;
    Report                 report;
    const bool             solved = solve(limb.input(), params, d, report) && longest(d) > 0.02f;
    const auto             against = [&](const Limb& other, const glm::mat3& turn, const char* what) {
        std::vector<glm::vec3> dOther;
        Report                 otherReport;
        if (!solve(other.input(), params, dOther, otherReport) || dOther.size() != d.size()) {
            return 1.0f;
        }
        float worst = 0.0f;
        for (std::size_t p = 0; p < d.size(); ++p) {
            worst = std::max(worst, glm::length(dOther[p] - turn * d[p]));
        }
        checktool::note("%s: no point's move differs by more than %.3f mm; the overlap %.2f mm deep against %.2f", what, worst * 1000.0f,
                        otherReport.overlapDepth * 1000.0f, report.overlapDepth * 1000.0f);
        return std::max(worst, std::abs(otherReport.overlapDepth - report.overlapDepth));
    };
    const glm::mat3 turn = glm::mat3(glm::rotate(glm::mat4(1.0f), glm::radians(37.0f), glm::normalize(glm::vec3(1.0f, 2.0f, 3.0f))));
    check(solved && against(carried(limb, turn, glm::vec3(0.4f, -0.3f, 1.1f)), turn, "turned and carried") < 0.0005f,
          "a limb turned and carried elsewhere gets the same answer, turned with it");
    const glm::mat3 mirror(glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    check(solved && against(carried(limb, mirror, glm::vec3(0.0f)), mirror, "mirrored") < 0.0005f,
          "... and its mirror image, the other side's limb, the mirrored answer");
}

// --- the checksums -------------------------------------------------------------------------------

/// FNV-1a over @p size bytes, continued from @p hash.
uint64_t fnv(uint64_t hash, const void* data, std::size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < size; ++i) {
        hash = (hash ^ bytes[i]) * 0x100000001B3ull;
    }
    return hash;
}

constexpr uint64_t kFnvSeed = 0xCBF29CE484222325ull;

uint64_t hashOf(const std::vector<glm::vec3>& v) {
    return v.empty() ? kFnvSeed : fnv(kFnvSeed, v.data(), v.size() * sizeof(glm::vec3));
}

uint64_t hashOf(const std::vector<float>& v) {
    return v.empty() ? kFnvSeed : fnv(kFnvSeed, v.data(), v.size() * sizeof(float));
}

uint64_t hashOf(const Report& r) {
    uint64_t h = kFnvSeed;
    for (const float f : {r.overlapDepth, r.overlapVolume, r.overlapArea, r.mostPress, r.mostSpread, r.mostLip}) {
        h = fnv(h, &f, sizeof(f));
    }
    return fnv(h, &r.moved, sizeof(r.moved));
}

/// One line of checksums for @p limb solved with @p params: the whole move; the press and the
/// swell apart with the shading (normals, occlusion); each call's report; and measure()'s.
void hashLine(const char* name, const Limb& limb, const Params& params) {
    std::vector<glm::vec3> whole, press, swell;
    Report                 wholeReport, partsReport;
    Shading                shading;
    const bool             okWhole = solve(limb.input(), params, whole, wholeReport);
    const bool             okParts = solve(limb.input(), params, press, partsReport, &shading, &swell);
    const Report           measured = measure(limb.input(), params);
    std::printf("%-28s %d%d whole %016llx/%016llx press %016llx swell %016llx normals %016llx occlusion %016llx report %016llx measure %016llx\n",
                name, okWhole ? 1 : 0, okParts ? 1 : 0, static_cast<unsigned long long>(hashOf(whole)),
                static_cast<unsigned long long>(hashOf(wholeReport)), static_cast<unsigned long long>(hashOf(press)),
                static_cast<unsigned long long>(hashOf(swell)), static_cast<unsigned long long>(hashOf(shading.normal)),
                static_cast<unsigned long long>(hashOf(shading.occlusion)), static_cast<unsigned long long>(hashOf(partsReport)),
                static_cast<unsigned long long>(hashOf(measured)));
}

/// `--hash`: checksums of the solver's raw output — every byte of every vector it returns — over
/// a table of limbs and parameters. No gate: two builds are compared by this output, line for
/// line (how a change that must not move the answer is proven not to; the same compiler and
/// options on both sides, since the last bit of a float is the compiler's).
int hashes() {
    const Params defaults;
    for (const float fold : {60.0f, 122.0f, 125.0f, 132.0f, 141.0f, 150.0f, 160.0f}) {
        char name[64];
        std::snprintf(name, sizeof(name), "fold %.0f", fold);
        hashLine(name, makeLimb(fold, 0.07f, 0.06f), defaults);
    }
    hashLine("equal spindles", makeLimb(150.0f, 0.065f, 0.065f), defaults);
    hashLine("thick over thin", makeLimb(150.0f, 0.085f, 0.05f), defaults);
    hashLine("thin over thick", makeLimb(140.0f, 0.05f, 0.085f), defaults);
    hashLine("half size", makeLimb(150.0f, 0.07f, 0.06f, 0.40f, 0.5f), defaults);
    hashLine("large", makeLimb(150.0f, 0.07f, 0.06f, 0.40f, 1.7f), defaults);
    {
        Limb limb = makeLimb(150.0f, 0.07f, 0.06f);
        for (std::size_t p = 0; p < limb.weight.size(); ++p) {
            if (limb.side[p] > 0 && p % 2 == 0) {
                limb.weight[p] = 0.5f;
            }
            if (p % 97 == 0) {
                limb.weight[p] = 0.0f;
            }
            if (p % 131 == 0) {
                limb.side[p] = 0;
            }
        }
        hashLine("mixed weights", limb, defaults);
        for (std::size_t p = 0; p < limb.weight.size(); ++p) {
            if (limb.side[p] > 0) {
                limb.weight[p] = 0.6f + 0.4f * static_cast<float>(p % 7) / 6.0f; // (the upper skin partly another part's)
            }
        }
        hashLine("shared skin", limb, defaults);
    }
    const Limb limb = makeLimb(150.0f, 0.07f, 0.06f);
    {
        Params p;
        p.lip = 0.0f;
        hashLine("no lips", limb, p);
    }
    {
        Params p;
        p.spread = 0.0f;
        hashLine("no spread", limb, p);
    }
    {
        Params p;
        p.mostTurnDeg = 0.0f;
        hashLine("no turn", limb, p);
    }
    {
        Params p;
        p.mostTurnDeg = 8.0f;
        p.shadeGain = 1.6f;
        hashLine("turn capped, gain 1.6", limb, p);
    }
    {
        Params p;
        p.spreadAway = 0.02f;
        hashLine("spread away 20 mm", limb, p);
    }
    {
        Params p;
        p.rim = 0.02f;
        p.rimShare = 0.3f;
        p.smoothPasses = 2;
        hashLine("rim 20 mm, 2 passes", limb, p);
    }
    {
        Params p;
        p.lipSmooth = 0;
        p.lipWide = 0.03f;
        p.lipReach = 0.05f;
        p.lipWedge = 0.2f;
        hashLine("lips unsmoothed", limb, p);
    }
    {
        Params p;
        p.cell = 0.006f;
        p.gap = 0.002f;
        p.occlusionReach = 0.03f;
        hashLine("cell 6 mm", limb, p);
    }
    {
        Params p;
        p.cell = 0.0005f; // (more cells than the lattice is allowed: the cell grows)
        hashLine("cell capped", limb, p);
    }
    return 0;
}

/// What the tool says of itself: for --help, and for an argument it does not know.
const char* const kUsage =
    "usage: PoseStudioFoldContactCheck           the checks of fold contact (CTest fold-contact-check)\n"
    "       PoseStudioFoldContactCheck --hash    checksums of the solver's raw output over a table of limbs\n"
    "                                            and parameters: two builds are compared line for line\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {{"--hash", 0}}, kUsage); code >= 0) {
        return code;
    }
    if (argc > 1 && std::strcmp(argv[1], "--hash") == 0) {
        return hashes();
    }
    checkFrame();
    checkApart();
    checkPressed();
    checkShares();
    checkWeights();
    checkScale();
    checkParts();
    checkLips();
    checkShading();
    checkSweep();
    checkWherever();
    return checktool::finish();
}
