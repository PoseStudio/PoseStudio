// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_braids.cpp
 * @brief PoseStudioHairCheck: BRAIDS. A braid is hair bound into one body, and must hang as a rope
 *        does and stay whole; what sits on it — a bead, a tie, the tuft at its end — must go with
 *        it. Two hairstyles are made here and read by the real builder:
 *
 *   THE TUBES (hair/hairbraids.cpp) — a hairstyle with no bones of its own, its braids modelled as
 *   round tubes: one braid of three strands wound round each other; one in two pieces with a bead
 *   between them and a tuft of short cards at its tip; two braids that start at a parting on top
 *   of the head and run down either side; a scarf wound round the head over them; and a braid
 *   tucked into the scarf — wound once round it — that hangs from it.
 *
 *   THE BONES (hair/hairropes.h) — a hairstyle whose braids hang from chains of its own bones: a
 *   thin one, a thick one named for a braid, a bundle of loose cards as thick that is NOT named (a
 *   pigtail: no rope), a stub of two bones and a fork.
 *
 * Seen to fail: POSESTUDIO_HAIR_NO_TUBE_ROPES=1, POSESTUDIO_HAIR_NO_RIDERS=1,
 * POSESTUDIO_HAIR_BRAID_ANY_RADII=1, POSESTUDIO_HAIR_BRAID_JOIN_ON_SCALP=1,
 * POSESTUDIO_HAIR_BRAID_ON_HEAD_HANGS=1, POSESTUDIO_HAIR_ROPE_LEAST_LENGTH=9 and
 * POSESTUDIO_HAIR_ROPE_THIN_NAMED=0.015 each fail the checks of the rule they switch off.
 */

#include "check_braids.h"

#include "checktool.h"
#include "hair.h"
#include "hairropes.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace {

using namespace pose;
using checktool::check;
using checktool::section;

constexpr float kPi = 3.14159265f;
constexpr float kHeadRadius = 0.09f;
const glm::vec3 kHeadBind(0.0f, 1.6f, 0.0f);
const glm::vec3 kDown(0.0f, -1.0f, 0.0f);
constexpr float kTick = 1.0f / 60.0f;

/// @p count points spread evenly over a ball (the head's skin as the builder reads it).
std::vector<glm::vec3> ballPoints(const glm::vec3& centre, float radius, int count) {
    std::vector<glm::vec3> points;
    const float            golden = kPi * (3.0f - std::sqrt(5.0f));
    for (int i = 0; i < count; ++i) {
        const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
        const float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
        const float a = golden * static_cast<float>(i);
        points.push_back(centre + radius * glm::vec3(r * std::cos(a), y, r * std::sin(a)));
    }
    return points;
}

/// One zone of a hairstyle made here.
struct Zone {
    std::vector<glm::vec3>     positions;
    std::vector<glm::vec2>     uvs;
    std::vector<std::uint32_t> indices;
    std::vector<glm::uvec4>    bones;   ///< (the bone hairstyle alone)
    std::vector<glm::vec4>     weights;
};

/// The vertices [first, first + count) of a zone: one piece made here.
struct Piece {
    int         zone = 0;
    std::size_t first = 0, count = 0;
};

/// Adds a TUBE of @p radius round the line @p at(s), s from 0 to @p length (m): a ring of eight
/// vertices every half centimetre. With @p boneAt, each ring is carried wholly by that bone.
Piece addTube(Zone& zone, int zoneIndex, const std::function<glm::vec3(float)>& at, float length, float radius,
              const std::function<int(float)>& boneAt = {}) {
    const int   sides = 8;
    const int   rings = static_cast<int>(std::lround(length / 0.005f)) + 1;
    const Piece piece{zoneIndex, zone.positions.size(), static_cast<std::size_t>(rings * sides)};
    for (int r = 0; r < rings; ++r) {
        const float     s = length * static_cast<float>(r) / static_cast<float>(rings - 1);
        const glm::vec3 c = at(s);
        const glm::vec3 t = glm::normalize(at(s + 0.001f) - at(s - 0.001f));
        const glm::vec3 u = glm::normalize(glm::cross(t, std::abs(t.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f)));
        const glm::vec3 w = glm::cross(t, u);
        for (int k = 0; k < sides; ++k) {
            const float a = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(sides);
            zone.positions.push_back(c + radius * (std::cos(a) * u + std::sin(a) * w));
            zone.uvs.emplace_back(static_cast<float>(k) / static_cast<float>(sides), s / length);
            if (boneAt) {
                zone.bones.emplace_back(static_cast<unsigned>(boneAt(s)), 0u, 0u, 0u);
                zone.weights.emplace_back(1.0f, 0.0f, 0.0f, 0.0f);
            }
        }
    }
    for (int r = 0; r + 1 < rings; ++r) {
        for (int k = 0; k < sides; ++k) {
            const std::uint32_t a = static_cast<std::uint32_t>(piece.first) + static_cast<std::uint32_t>(r * sides + k);
            const std::uint32_t b = static_cast<std::uint32_t>(piece.first) + static_cast<std::uint32_t>(r * sides + (k + 1) % sides);
            zone.indices.insert(zone.indices.end(), {a, b, a + static_cast<std::uint32_t>(sides), b, b + static_cast<std::uint32_t>(sides),
                                                     a + static_cast<std::uint32_t>(sides)});
        }
    }
    return piece;
}

/// Adds a BEAD: a small ball, one solid piece.
Piece addBead(Zone& zone, int zoneIndex, const glm::vec3& centre, float radius) {
    const int   stacks = 6, slices = 8;
    const Piece piece{zoneIndex, zone.positions.size(), static_cast<std::size_t>((stacks - 1) * slices + 2)};
    const auto  first = static_cast<std::uint32_t>(piece.first);
    zone.positions.push_back(centre + glm::vec3(0.0f, radius, 0.0f));
    zone.uvs.emplace_back(0.5f, 0.0f);
    for (int i = 1; i < stacks; ++i) {
        const float polar = kPi * static_cast<float>(i) / static_cast<float>(stacks);
        for (int k = 0; k < slices; ++k) {
            const float a = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(slices);
            zone.positions.push_back(centre + radius * glm::vec3(std::sin(polar) * std::cos(a), std::cos(polar), std::sin(polar) * std::sin(a)));
            zone.uvs.emplace_back(static_cast<float>(k) / static_cast<float>(slices), static_cast<float>(i) / static_cast<float>(stacks));
        }
    }
    zone.positions.push_back(centre - glm::vec3(0.0f, radius, 0.0f));
    zone.uvs.emplace_back(0.5f, 1.0f);
    const std::uint32_t last = first + static_cast<std::uint32_t>(piece.count) - 1u;
    for (int k = 0; k < slices; ++k) {
        const auto a = static_cast<std::uint32_t>(k), b = static_cast<std::uint32_t>((k + 1) % slices);
        zone.indices.insert(zone.indices.end(), {first, first + 1u + a, first + 1u + b});
        for (int i = 0; i + 2 < stacks; ++i) {
            const std::uint32_t ring = first + 1u + static_cast<std::uint32_t>(i * slices), next = ring + static_cast<std::uint32_t>(slices);
            zone.indices.insert(zone.indices.end(), {ring + a, next + a, ring + b, ring + b, next + a, next + b});
        }
        const std::uint32_t ring = first + 1u + static_cast<std::uint32_t>((stacks - 2) * slices);
        zone.indices.insert(zone.indices.end(), {ring + a, last, ring + b});
    }
    return piece;
}

/// Adds a CARD: a strip two vertices wide hanging straight down from @p root, a row every
/// centimetre, the texture's v from its top (0) to its tip (1).
Piece addCard(Zone& zone, int zoneIndex, const glm::vec3& root, const glm::vec3& across, float halfWidth, float drop,
              const std::function<int(float)>& boneAt = {}) {
    const int   rows = static_cast<int>(std::lround(drop / 0.01f)) + 1;
    const Piece piece{zoneIndex, zone.positions.size(), static_cast<std::size_t>(rows * 2)};
    for (int r = 0; r < rows; ++r) {
        const float t = static_cast<float>(r) / static_cast<float>(rows - 1);
        for (int side = 0; side < 2; ++side) {
            zone.positions.push_back(root + kDown * (t * drop) + across * (side == 0 ? -halfWidth : halfWidth));
            zone.uvs.emplace_back(static_cast<float>(side), t);
            if (boneAt) {
                zone.bones.emplace_back(static_cast<unsigned>(boneAt(t * drop)), 0u, 0u, 0u);
                zone.weights.emplace_back(1.0f, 0.0f, 0.0f, 0.0f);
            }
        }
    }
    for (int r = 0; r + 1 < rows; ++r) {
        const std::uint32_t a = static_cast<std::uint32_t>(piece.first) + 2u * static_cast<std::uint32_t>(r);
        zone.indices.insert(zone.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
    }
    return piece;
}

/// The guide of @p build that hair joint @p joint is a segment of, or -1.
int guideOfJoint(const hair::Build& build, int joint) {
    for (std::size_t g = 0; g < build.guides.size(); ++g) {
        const hair::Guide& guide = build.guides[g];
        if (guide.free() && joint >= guide.firstJoint && joint < guide.firstJoint + static_cast<int>(guide.rest.size()) - 1) {
            return static_cast<int>(g);
        }
    }
    return -1;
}

/// What a piece's vertices hang from: per guide how many (a vertex's guide is its heaviest hair
/// joint's), how many ride the head alone, and how many nothing has bound (they keep their skin).
struct Hung {
    std::map<int, int> perGuide;
    int                head = 0, unbound = 0, vertices = 0;
    /// The guide most of it hangs from, or -1.
    int guide() const {
        int best = -1, most = 0;
        for (const auto& [g, n] : perGuide) {
            if (n > most) {
                most = n;
                best = g;
            }
        }
        return best;
    }
    /// How many guides hold any of it.
    int guides() const { return static_cast<int>(perGuide.size()); }
};

Hung hungOf(const hair::Build& build, const Piece& piece) {
    Hung hung;
    if (static_cast<std::size_t>(piece.zone) >= build.bindings.size()) {
        return hung;
    }
    const std::vector<hair::Binding>& bindings = build.bindings[static_cast<std::size_t>(piece.zone)];
    for (std::size_t v = piece.first; v < piece.first + piece.count && v < bindings.size(); ++v) {
        ++hung.vertices;
        int   joint = -1;
        float most = 0.0f;
        bool  head = false;
        for (int k = 0; k < hair::kBindSlots; ++k) {
            head = head || (bindings[v].joint[k] == hair::kBindToHead && bindings[v].weight[k] > 0.0f);
            if (bindings[v].joint[k] >= 0 && bindings[v].weight[k] > most) {
                most = bindings[v].weight[k];
                joint = bindings[v].joint[k];
            }
        }
        if (joint >= 0) {
            ++hung.perGuide[guideOfJoint(build, joint)];
        } else if (head) {
            ++hung.head;
        } else {
            ++hung.unbound;
        }
    }
    return hung;
}

hair::MeshIn meshOf(const Zone& zone, bool withBones = false) {
    hair::MeshIn mesh;
    mesh.positions = &zone.positions;
    mesh.uvs = &zone.uvs;
    mesh.indices = &zone.indices;
    if (withBones) {
        mesh.bones = &zone.bones;
        mesh.weights = &zone.weights;
    }
    return mesh;
}

// --- THE TUBES -----------------------------------------------------------------------------------

struct TubeHair {
    Zone               tubes, cards, solids; // (zones 0, 1, 2)
    std::vector<Piece> braidA;               ///< Three strands wound round each other.
    Piece              braidBTop, braidBEnd, bead;
    std::vector<Piece> tuftA, tuftB;         ///< Four short cards at each of the two braids' tips.
    Piece              left, right;          ///< The two braids of the parting.
    Piece              scarf;
    Piece              tucked;               ///< A braid wound once round the scarf, then hanging.
    glm::vec3          top{0.0f};            ///< Where the parting is.
    float              tuftLow = 0.0f;       ///< The height of braid B's tuft's lower end.
};

/// The scarf's middle line: one and a half times round the head, 3 cm off its skin, rising 3 cm.
glm::vec3 scarfAt(float s) {
    const float r = kHeadRadius + 0.03f;
    const float a = 0.25f * kPi + s / r;
    return kHeadBind + glm::vec3(r * std::cos(a), 0.03f + 0.03f * s / (3.0f * kPi * r), r * std::sin(a));
}

TubeHair makeTubeHair() {
    TubeHair h;
    // Braid A: three strands, each 4 mm thick, wound round each other 5 mm from the braid's middle
    // once every 6 cm, from the nape 35 cm down.
    const glm::vec3 rootA(-0.03f, 1.56f, -0.085f);
    for (int k = 0; k < 3; ++k) {
        const float phase = 2.0f * kPi * static_cast<float>(k) / 3.0f;
        h.braidA.push_back(addTube(
            h.tubes, 0,
            [=](float s) {
                const float a = phase + 2.0f * kPi * s / 0.06f;
                return rootA + kDown * s + 0.005f * glm::vec3(std::cos(a), 0.0f, std::sin(a));
            },
            0.35f, 0.004f));
    }
    // Braid B: 6 mm thick, 20 cm, a bead, and 15 cm more.
    const glm::vec3 rootB(0.03f, 1.56f, -0.085f);
    h.braidBTop = addTube(h.tubes, 0, [=](float s) { return rootB + kDown * s; }, 0.20f, 0.006f);
    h.bead = addBead(h.solids, 2, rootB + kDown * 0.21f, 0.009f);
    h.braidBEnd = addTube(h.tubes, 0, [=](float s) { return rootB + kDown * (0.22f + s); }, 0.15f, 0.006f);
    // The tufts: four cards 5 cm long from each braid's tip.
    for (int k = 0; k < 4; ++k) {
        const float     a = 0.5f * kPi * static_cast<float>(k);
        const glm::vec3 off = 0.004f * glm::vec3(std::cos(a), 0.0f, std::sin(a)), across(-std::sin(a), 0.0f, std::cos(a));
        h.tuftA.push_back(addCard(h.cards, 1, rootA + kDown * 0.35f + off, across, 0.004f, 0.05f));
        h.tuftB.push_back(addCard(h.cards, 1, rootB + kDown * 0.37f + off, across, 0.004f, 0.05f));
    }
    h.tuftLow = rootB.y - 0.42f;
    // The parting: two braids 5 mm thick that start a centimetre apart on top of the head, run down
    // either side of it half a centimetre off the skin, and hang 20 cm from where the head ends.
    h.top = kHeadBind + glm::vec3(0.0f, kHeadRadius + 0.005f, 0.0f);
    const auto side = [](float sign) {
        return [=](float s) {
            const float r = kHeadRadius + 0.005f;
            const float start = 0.005f / r; // (half a centimetre to its side of the very top)
            const float end = std::acos(-0.04f / r);
            const float arc = r * (end - start);
            if (s <= arc) {
                const float a = start + s / r;
                return kHeadBind + r * glm::vec3(sign * std::sin(a), std::cos(a), 0.0f);
            }
            return kHeadBind + r * glm::vec3(sign * std::sin(end), std::cos(end), 0.0f) + kDown * (s - arc);
        };
    };
    const float arc = (kHeadRadius + 0.005f) * (std::acos(-0.04f / (kHeadRadius + 0.005f)) - 0.005f / (kHeadRadius + 0.005f));
    h.left = addTube(h.tubes, 0, side(-1.0f), arc + 0.20f, 0.005f);
    h.right = addTube(h.tubes, 0, side(1.0f), arc + 0.20f, 0.005f);
    // The scarf: a tube 16 mm thick wound one and a half times round the head, 3 cm off its skin.
    h.scarf = addTube(h.solids, 2, scarfAt, 3.0f * kPi * (kHeadRadius + 0.03f), 0.016f);
    // A braid 4 mm thick tucked into the scarf: wound once round it over 40 cm of its length, 22 mm
    // from its middle, and from there hanging 25 cm.
    h.tucked = addTube(
        h.tubes, 0,
        [](float u) {
            const float     along = std::min(u, 0.40f);
            const float     s = 0.55f + along;
            const glm::vec3 c = scarfAt(s);
            const float     a = 0.25f * kPi + s / (kHeadRadius + 0.03f);
            const float     turn = 2.0f * kPi * along / 0.40f;
            const glm::vec3 round = 0.022f * (std::cos(turn) * glm::vec3(std::cos(a), 0.0f, std::sin(a)) + std::sin(turn) * glm::vec3(0.0f, 1.0f, 0.0f));
            return c + round + kDown * std::max(0.0f, u - 0.40f);
        },
        0.65f, 0.004f);
    return h;
}

hair::Build buildTubeHair(const TubeHair& h) {
    hair::BuildInput in;
    in.meshes = {meshOf(h.tubes), meshOf(h.cards), meshOf(h.solids)};
    in.headSkin = ballPoints(kHeadBind, kHeadRadius, 3000);
    in.headJoint = kHeadBind - glm::vec3(0.0f, 0.07f, 0.0f);
    return hair::buildGuides(in);
}

void checkTubes() {
    section("braids modelled as tubes: each is read from its own shape and hangs as one rope");
    const TubeHair    h = makeTubeHair();
    const hair::Build build = buildTubeHair(h);
    int               ropes = 0, ropesHung = 0;
    for (const hair::Guide& g : build.guides) {
        ropes += g.rope ? 1 : 0;
        ropesHung += g.rope && g.free() ? 1 : 0;
    }
    char detail[400];
    std::snprintf(detail, sizeof detail, "%d braid(s) read as tubes; %zu guides, %d of them ropes (%d hang); %d card(s) and %d solid piece(s) ride; %d stray vertices",
                  build.tubeRopes, build.guides.size(), ropes, ropesHung, build.riders, build.solidRiders, build.strayVertices);
    check(build.tubeRopes == 6 && ropes == 6, "six ropes: two braids at the back, two from the parting, the scarf, and the braid tucked into it", detail);
    check(ropesHung == 5, "five of them hang", detail);

    // Braid A: three strands, one rope.
    const Hung a0 = hungOf(build, h.braidA[0]), a1 = hungOf(build, h.braidA[1]), a2 = hungOf(build, h.braidA[2]);
    const int  gA = a0.guide();
    std::snprintf(detail, sizeof detail, "the strands hang from guides %d, %d and %d (%d, %d and %d of %d vertices each; %d + %d + %d ride the head)", a0.guide(),
                  a1.guide(), a2.guide(), gA >= 0 ? a0.perGuide.at(gA) : 0, a1.guide() >= 0 ? a1.perGuide.at(a1.guide()) : 0,
                  a2.guide() >= 0 ? a2.perGuide.at(a2.guide()) : 0, a0.vertices, a0.head, a1.head, a2.head);
    check(gA >= 0 && a1.guide() == gA && a2.guide() == gA && a0.guides() == 1 && a1.guides() == 1 && a2.guides() == 1 &&
              build.guides[static_cast<std::size_t>(gA)].rope,
          "three strands wound round each other are ONE rope", detail);
    check(gA >= 0 && a0.unbound + a1.unbound + a2.unbound == 0 && 10 * (a0.head + a1.head + a2.head) < a0.vertices * 3,
          "and all of each strand hangs from it", detail);

    // Braid B: two pieces end to end, the bead between them and the tuft at the tip.
    const Hung bTop = hungOf(build, h.braidBTop), bEnd = hungOf(build, h.braidBEnd), bead = hungOf(build, h.bead);
    const int  gB = bTop.guide();
    std::snprintf(detail, sizeof detail, "its upper piece hangs from guide %d, its lower from %d, the bead from %d (%d of its %d vertices unbound, %d on the head)",
                  bTop.guide(), bEnd.guide(), bead.guide(), bead.unbound, bead.vertices, bead.head);
    check(gB >= 0 && gB != gA && bEnd.guide() == gB && bEnd.guides() == 1 && bEnd.head == 0 && bEnd.unbound == 0,
          "a braid in two pieces, end to end, is ONE rope", detail);
    check(gB >= 0 && bead.guide() == gB && bead.unbound == 0 && bead.head == 0 && build.solidRiders >= 1, "the bead between them rides it", detail);
    int tuftsOnA = 0, tuftsOnB = 0, tuftVertices = 0, tuftHung = 0;
    for (const Piece& card : h.tuftA) {
        const Hung t = hungOf(build, card);
        tuftsOnA += t.guide() == gA && gA >= 0 ? 1 : 0;
        tuftVertices += t.vertices;
        tuftHung += t.vertices - t.head - t.unbound;
    }
    for (const Piece& card : h.tuftB) {
        const Hung t = hungOf(build, card);
        tuftsOnB += t.guide() == gB && gB >= 0 ? 1 : 0;
        tuftVertices += t.vertices;
        tuftHung += t.vertices - t.head - t.unbound;
    }
    const float tipB = gB >= 0 ? build.guides[static_cast<std::size_t>(gB)].rest.back().y : 0.0f;
    std::snprintf(detail, sizeof detail, "%d of 4 tuft cards ride the first braid, %d of 4 the second (%d of %d vertices hang; %d riders); the second rope ends at %.3f m, its tuft at %.3f",
                  tuftsOnA, tuftsOnB, tuftHung, tuftVertices, build.riders, static_cast<double>(tipB), static_cast<double>(h.tuftLow));
    check(tuftsOnA == 4 && tuftsOnB == 4 && tuftHung == tuftVertices && build.riders == 8, "the tuft of cards at each braid's tip rides its braid", detail);
    check(gB >= 0 && tipB < h.tuftLow + 0.025f, "and the rope is carried on through its tuft", detail);

    // The parting: two braids, not one over the top of the head.
    const Hung left = hungOf(build, h.left), right = hungOf(build, h.right);
    const int  gL = left.guide(), gR = right.guide();
    float      rootL = 9.0f, rootR = 9.0f, tipL = 9.0f, tipR = 9.0f;
    if (gL >= 0 && gR >= 0) {
        rootL = glm::length(build.guides[static_cast<std::size_t>(gL)].rest.front() - h.top);
        rootR = glm::length(build.guides[static_cast<std::size_t>(gR)].rest.front() - h.top);
        tipL = build.guides[static_cast<std::size_t>(gL)].rest.back().y;
        tipR = build.guides[static_cast<std::size_t>(gR)].rest.back().y;
    }
    std::snprintf(detail, sizeof detail, "the left braid hangs from guide %d, the right from %d; their roots lie %.0f and %.0f mm from the parting, their tips at %.3f and %.3f m",
                  gL, gR, static_cast<double>(rootL * 1000.0f), static_cast<double>(rootR * 1000.0f), static_cast<double>(tipL), static_cast<double>(tipR));
    check(gL >= 0 && gR >= 0 && gL != gR && left.guides() == 1 && right.guides() == 1, "two braids that meet at a parting are TWO ropes", detail);
    check(rootL < 0.03f && rootR < 0.03f && tipL < 1.40f && tipR < 1.40f, "each rooted at the parting, its tip where it hangs", detail);

    // The scarf: the head's own.
    const Hung scarf = hungOf(build, h.scarf);
    std::snprintf(detail, sizeof detail, "of the scarf's %d vertices %d ride the head, %d hang from a guide, %d are unbound", scarf.vertices, scarf.head,
                  scarf.vertices - scarf.head - scarf.unbound, scarf.unbound);
    check(scarf.head + scarf.unbound == scarf.vertices && scarf.guides() == 0, "a scarf wound round the head is the head's own: it hangs from nothing", detail);
    // The braid tucked into the scarf: a rope of its own, not a strand of the scarf.
    const Hung tucked = hungOf(build, h.tucked);
    std::snprintf(detail, sizeof detail, "of the tucked braid's %d vertices %d hang from guide %d, %d ride the head, %d are unbound", tucked.vertices,
                  tucked.guide() >= 0 ? tucked.perGuide.at(tucked.guide()) : 0, tucked.guide(), tucked.head, tucked.unbound);
    check(tucked.guide() >= 0 && tucked.guides() == 1 && tucked.unbound == 0 && tucked.guide() != gL && tucked.guide() != gR,
          "a braid wound round the scarf is no strand of it: it hangs as a rope of its own", detail);
    std::snprintf(detail, sizeof detail, "%d vertices far from the head hang from nothing", build.strayVertices);
    check(build.strayVertices == 0, "nothing far from the head is left hanging from nothing", detail);

    // Posed: the head bowed 70 degrees about the neck, and held.
    section("braids modelled as tubes: bowed, each rope hangs whole");
    std::vector<std::vector<float>> marginHead, marginBody;
    for (const hair::Guide& g : build.guides) {
        marginHead.emplace_back(g.rest.size(), 0.0f);
        marginBody.emplace_back(g.rest.size(), 0.0f);
    }
    const hair::Collide collide = [](glm::vec3& p, float, float, float reach, float, float, glm::vec3& carried) -> int {
        carried = glm::vec3(0.0f);
        const float keep = 0.005f + std::max(0.0f, reach);
        if (p.y < keep) {
            p.y = keep;
            return hair::kPushedByFloor;
        }
        return 0;
    };
    hair::Sim sim;
    sim.setup(build.guides, build.jointCount, marginHead, marginBody);
    sim.rigid(glm::mat4(1.0f));
    const glm::vec3      neck(0.0f, 1.5f, 0.0f);
    const hair::Settings settings;
    glm::mat4            head(1.0f);
    sim.wake();
    int tick = 0;
    for (; tick < 1500 && !(tick > 120 && sim.allAsleep()); ++tick) {
        const float t = std::min(1.0f, static_cast<float>(tick + 1) / 40.0f);
        head = glm::translate(glm::mat4(1.0f), neck) * glm::rotate(glm::mat4(1.0f), 70.0f * kPi / 180.0f * t, glm::vec3(1.0f, 0.0f, 0.0f)) *
               glm::translate(glm::mat4(1.0f), -neck);
        sim.step(head, kDown, kTick, collide, settings, hair::Skin());
    }
    float worstStretch = 0.0f, leastDrop = 1.0f;
    for (std::size_t g = 0; g < build.guides.size(); ++g) {
        const hair::Guide& guide = build.guides[g];
        if (!guide.rope || !guide.free()) {
            continue;
        }
        const bool                    straight = static_cast<int>(g) != tucked.guide(); // (the tucked braid is modelled wound: it hangs in its coil)
        const std::vector<glm::vec3>& x = sim.nodes()[g];
        float                         freeLength = 0.0f;
        std::size_t                   firstFree = x.size();
        for (std::size_t n = 1; n < x.size(); ++n) {
            const float modelled = glm::length(guide.rest[n] - guide.rest[n - 1]);
            if (modelled > 1.0e-6f) {
                worstStretch = std::max(worstStretch, std::abs(glm::length(x[n] - x[n - 1]) - modelled) / modelled);
            }
            if (guide.held[n] < 0.5f) {
                firstFree = std::min(firstFree, n - 1);
                freeLength += modelled;
            }
        }
        if (straight && firstFree < x.size() && freeLength > 0.05f) {
            leastDrop = std::min(leastDrop, (x[firstFree].y - x.back().y) / freeLength);
        }
    }
    std::snprintf(detail, sizeof detail, "asleep after %d ticks; a rope's segments are within %.1f %% of their modelled length; each rope modelled straight hangs with its tip %.2f of its free length or more below where it leaves the head",
                  tick, static_cast<double>(worstStretch * 100.0f), static_cast<double>(leastDrop));
    check(sim.allAsleep(), "the ropes come to rest", detail);
    check(worstStretch < 0.03f, "no rope is stretched or squeezed along its length", detail);
    check(leastDrop > 0.85f, "every rope modelled straight hangs straight down from where it leaves the head", detail);
}

// --- THE BONES -----------------------------------------------------------------------------------

void checkBoneRopes() {
    section("braids on chains of the hairstyle's own bones: which chains carry a rope");
    hair::RopeInput in;
    // The figure's bones, then the hair's own.
    const auto bone = [&in](const std::string& name, int parent, const glm::vec3& joint) {
        in.name.push_back(name);
        in.parent.push_back(parent);
        in.joint.push_back(joint);
        return static_cast<int>(in.name.size()) - 1;
    };
    bone("hip", -1, glm::vec3(0.0f, 1.0f, 0.0f));
    bone("neck", 0, glm::vec3(0.0f, 1.5f, 0.0f));
    const int head = bone("head", 1, glm::vec3(0.0f, 1.53f, 0.0f));
    in.firstOwn = in.name.size();
    Zone zone;
    // A chain of @p count bones 5 cm apart hanging from @p root, carrying a tube of @p radius — or,
    // @p loose, eight flat cards 2 cm wide standing that far round its line (loose hair).
    const auto chain = [&](const std::string& name, const glm::vec3& root, int count, float radius, bool loose = false) {
        std::vector<int> bones;
        for (int k = 0; k < count; ++k) {
            bones.push_back(bone(name + "_0" + std::to_string(k + 1), k == 0 ? head : bones.back(), root + kDown * (0.05f * static_cast<float>(k))));
        }
        const float length = 0.05f * static_cast<float>(count);
        const int   first = bones.front();
        const auto  boneAt = [=](float s) { return first + std::min(count - 1, static_cast<int>(s / 0.05f)); };
        Piece       piece{0, zone.positions.size(), 0};
        if (loose) {
            for (int k = 0; k < 8; ++k) {
                const float     a = 0.25f * kPi * static_cast<float>(k);
                const glm::vec3 out(std::cos(a), 0.0f, std::sin(a));
                addCard(zone, 0, root + radius * out, glm::vec3(-out.z, 0.0f, out.x), 0.01f, length, boneAt);
            }
            piece.count = zone.positions.size() - piece.first;
        } else {
            piece = addTube(zone, 0, [=](float s) { return root + kDown * s; }, length, radius, boneAt);
        }
        return std::make_pair(bones, piece);
    };
    const auto thin = chain("tail", glm::vec3(0.0f, 1.56f, -0.10f), 8, 0.006f);
    const auto named = chain("Braid", glm::vec3(0.06f, 1.56f, -0.09f), 6, 0.025f);
    const auto loose = chain("pigtail", glm::vec3(-0.06f, 1.56f, -0.09f), 6, 0.025f, true);
    const auto stub = chain("stub", glm::vec3(0.10f, 1.60f, 0.0f), 2, 0.006f);
    // A fork: one bone with two children, each carrying a little.
    const int fork = bone("fork", head, glm::vec3(-0.10f, 1.60f, 0.0f));
    for (int k = 0; k < 2; ++k) {
        const int       tine = bone(k == 0 ? "tine_a" : "tine_b", fork, glm::vec3(-0.10f, 1.55f, k == 0 ? -0.02f : 0.02f));
        const glm::vec3 from = in.joint[static_cast<std::size_t>(tine)];
        addTube(zone, 0, [=](float s) { return from + kDown * s; }, 0.10f, 0.006f, [=](float) { return tine; });
    }
    in.meshes.push_back(meshOf(zone, true));
    in.meshNames.push_back("Hair");
    const std::vector<hair::RopeChain> ropes = hair::findRopeChains(in);
    const auto                         found = [&ropes](const std::vector<int>& bones) -> const hair::RopeChain* {
        for (const hair::RopeChain& rope : ropes) {
            if (rope.bones == bones) {
                return &rope;
            }
        }
        return nullptr;
    };
    const hair::RopeChain* thinRope = found(thin.first);
    const hair::RopeChain* namedRope = found(named.first);
    char                   detail[320];
    std::snprintf(detail, sizeof detail, "%zu chain(s) carry a rope; the thin one %s (%.0f mm long, radius %.1f mm), the thick one named for a braid %s (radius %.1f mm)",
                  ropes.size(), thinRope != nullptr ? "found" : "NOT found", thinRope != nullptr ? static_cast<double>(thinRope->length * 1000.0f) : 0.0,
                  thinRope != nullptr ? static_cast<double>(thinRope->radius * 1000.0f) : 0.0, namedRope != nullptr ? "found" : "NOT found",
                  namedRope != nullptr ? static_cast<double>(namedRope->radius * 1000.0f) : 0.0);
    check(thinRope != nullptr && !thinRope->named && thinRope->length > 0.34f && thinRope->radius < 0.01f, "a thin tube on a chain of eight bones is a rope", detail);
    check(namedRope != nullptr && namedRope->named, "a thick one whose bones are named for a braid is a rope", detail);
    check(found(loose.first) == nullptr, "a bundle of loose cards as thick, not named for one (a pigtail), is none", detail);
    check(found(stub.first) == nullptr && ropes.size() == 2, "nor is a stub of two bones, nor a fork", detail);

    // Handed to the builder as the Model hands them: each rope a chain the hair hangs from.
    section("braids on chains of the hairstyle's own bones: each hangs as a rope, whole");
    hair::BuildInput build;
    build.meshes.push_back(meshOf(zone, true));
    build.headSkin = ballPoints(kHeadBind, kHeadRadius, 3000);
    build.headJoint = kHeadBind - glm::vec3(0.0f, 0.07f, 0.0f);
    for (const hair::RopeChain& rope : ropes) {
        hair::ChainIn c;
        c.bones = rope.bones;
        for (const int b : rope.bones) {
            c.joints.push_back(in.joint[static_cast<std::size_t>(b)]);
        }
        c.above = in.joint[static_cast<std::size_t>(head)];
        c.rope = true;
        build.chains.push_back(std::move(c));
    }
    const hair::Build built = hair::buildGuides(build);
    int               ropeGuides = 0;
    for (const hair::Guide& g : built.guides) {
        ropeGuides += g.rope && g.free() ? 1 : 0;
    }
    const Hung onThin = hungOf(built, thin.second), onNamed = hungOf(built, named.second), onLoose = hungOf(built, loose.second);
    std::snprintf(detail, sizeof detail, "%d rope guide(s) hang; the thin braid's %d vertices: %d on guide %d, %d on the head, %d unbound; the named braid's %d: %d on guide %d; the pigtail's %d: %d unbound",
                  ropeGuides, onThin.vertices, onThin.guide() >= 0 ? onThin.perGuide.at(onThin.guide()) : 0, onThin.guide(), onThin.head, onThin.unbound,
                  onNamed.vertices, onNamed.guide() >= 0 ? onNamed.perGuide.at(onNamed.guide()) : 0, onNamed.guide(), onLoose.vertices, onLoose.unbound);
    check(ropeGuides == 2, "two rope guides that hang", detail);
    check(onThin.guide() >= 0 && onThin.guides() == 1 && onThin.unbound == 0 && onNamed.guide() >= 0 && onNamed.guide() != onThin.guide() && onNamed.guides() == 1 &&
              onNamed.unbound == 0,
          "every vertex a rope's bones carry hangs from that rope", detail);
    check(onLoose.unbound == onLoose.vertices, "what is no rope keeps the skin its file gave it", detail);
}

} // namespace

void checkBraids() {
    checkTubes();
    checkBoneRopes();
}
