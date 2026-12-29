// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_hair.cpp
 * @brief The guard of the hair (src/viewport/scene/hair/, hair.h its map): how its cards are read — a card rides
 *        the part of its lock it LIES beside, and its lock reaches as far as its cards — and how
 *        its guides move: long hair that hangs, swings and lies on what it meets COMES TO REST,
 *        and stays out of the head, the body and the floor.
 *
 * THE BUILDER (buildGuides): a hair made here of six locks of cards hanging round the head, half
 * of them wavy (a wavy card's length runs ahead of its lock's) and grown at heights a few
 * centimetres apart (a card that grows lower starts behind its lock). Each vertex must be bound
 * within 5 mm of where along its lock its card lies (hair.h's step 4, THE BINDING: at the card's own arc
 * length, as first built, half of them were not), and a lock hanging straight down must keep its
 * every card off a floor that holds its tip up by the tip's spread (what runs on past the guide's
 * tip is part of it). And the same hair with every fourth card painted the other way round in the
 * texture (its root at the high v, the others' at the low): each card's root is the end of its own
 * by the head, so every lock still hangs from the scalp (voted over the zone, as first built, a
 * quarter of the locks hung upside down from their tips). And CURLY locks — cards that curl across
 * their lock every few centimetres, each at a pitch and phase of its own, as frizz is modelled: a
 * lock's guide must FLOW (hairbuild.cpp's flowGuide: one segment length, no turn of more than 20
 * degrees from one segment to the next) — averaged at equal arc length, as first built, the curls
 * of a lock's cards cancelled and reinforced one another node by node, and the guide zig-zagged in
 * segments of 3 to 14 mm turning by up to 30 degrees here (143 on a test figure's frizz), which
 * the Sim then folded.
 *
 * THE CHAINS (hairchains.cpp): an avatar's hair as a file with chains of bones gives it — TWIN
 * TAILS of six bones from the back of the scalp (one with the end of its last bone marked by the
 * file, one without: its tip is read off its vertices), a 4 cm BANG, and two vertices between the
 * tails weighted to both — each strand a tube weighted to its bones as a skin blends them, its root
 * to the head as well. Each tail must make a free guide the length of its strand, held at its
 * root; every vertex of it must hang from it where its ring lies, its weights whole and the head
 * keeping the share the file gave it; a vertex between two tails hangs from both; the bang is
 * held whole and rides the head; built beside card hair the chains' guides are numbered on after
 * the cards' and nothing else of them changes; and the tails as the Sim moves them hang, swing
 * and lie on the floor and come to rest out of it, the head and the body.
 *
 * The Sim moves a figure's free hair as guide chains (inextensible, follow the leader, a style
 * spring and a bend toward the modelled shape, the caller's collision). What can go wrong with
 * such a solver is that it never stops: two of its rules undo each other at every substep and the
 * difference turns into speed, and a lock lying on the floor goes round at a third of a metre a
 * second for as long as the application ticks it. Nothing draws that in a test picture — a shot
 * is one frame — so this tool measures it.
 *
 * On a figure made here — a ball of the head's size on a neck, a torso and two shoulders, its
 * hair a fan of guides that run down the skull and drape over the shoulders and the back as a
 * modelled style does, and the floor — the figure standing as imported (the hair stands exactly
 * as modelled), lying on her back and on her side at every style hold, laid down from standing,
 * and the head turned and stopped: each must come to rest within a few seconds of ticks, with no
 * node in the floor or the head's skin, nor the body's where the floor does not hold it. The
 * collision is the application's in miniature (the floor first, then the skin, whose push never
 * takes a node under the floor's line), and so are the margins (how far each node stood off the
 * head's skin and the body's as modelled, at most 2.5 cm and 1 cm). An UPSWEPT lock (a crest, a fringe
 * swept up: it rises from its root) must stand as modelled too (gravity along a rising segment is
 * lifted with it: as first built it sagged). And the Soft Body tab's two hair dials: a WEIGHT of 2
 * droops the hair standing (and 0 keeps its style lying on her side, where 1 lets it fall), and
 * the SWAY orders how long the hair swings after the head turns and stops (0 least, 2 most). And
 * the hair is LIGHT: after a quick turn of the head no tip swings back past where it comes to rest
 * by more than 5 mm, nor more than once, nor goes faster than half a metre a second once the head
 * has stopped (damped in free air as a held node is, as first built, it swung back five times, by
 * up to 54 mm, its tips at 1.1 m/s).
 *
 * And two skins of the application's kind, each on a lock of its own: a SLOT narrower than the
 * margins the lock keeps from its walls (a crease of the skin behind an ear: THE PINCH,
 * hairsim_detail.h — kept, the margins pushed the nodes from wall to wall at every substep), and a
 * skin whose push FLICKERS by a few tenths of a millimetre from one reading to the next (a skin
 * field's rim: the STILL BALL — the guide sleeps once it has stayed within 2 mm, however it
 * shakes inside that). Each must come to rest with nothing in the skin.
 *
 * It runs the application's own objects of scene/hair/ (std + GLM), linked from posestudio_ik.
 * CTest: hair-check. Exit code = number of failed checks (never 0 when none ran).
 * `--trace <scenario>` prints one of the figure's scenarios tick by tick; `--digest` prints a hash
 * of everything the builder makes and every scenario's nodes, tick by tick — the same digest
 * before and after a change of the hair's code says the change moved nothing.
 */

#include "hair.h"

#include "check_braids.h"
#include "checktool.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace pose;
using checktool::check;
using checktool::section;

constexpr float kPi = 3.14159265f;
constexpr float kHeadRadius = 0.09f;
const glm::vec3 kHeadBind(0.0f, 1.6f, 0.0f);
constexpr float kFloorMargin = 0.005f; // (armaturehair.cpp's kHairFloorMargin)
constexpr float kHeadMarginMost = 0.025f; // (... kHairHeadMarginMost)
constexpr float kBodyMarginMost = 0.01f; // (... kHairBodyMarginMost)
constexpr float kTick = 1.0f / 60.0f;
const glm::vec3 kDown(0.0f, -1.0f, 0.0f);

float radians(float degrees) { return degrees * kPi / 180.0f; }

/// FNV-1a over raw bytes: what `--digest` prints, so that a reorganisation of the hair's code is
/// proved to change nothing — the same guides, bindings and motion to the last bit.
struct Digest {
    std::uint64_t h = 1469598103934665603ull;
    void          bytes(const void* p, std::size_t n) {
        const unsigned char* b = static_cast<const unsigned char*>(p);
        for (std::size_t i = 0; i < n; ++i) {
            h ^= b[i];
            h *= 1099511628211ull;
        }
    }
    template <typename T> void add(const T& v) { bytes(&v, sizeof v); }
    template <typename T> void all(const std::vector<T>& v) {
        add(static_cast<std::uint64_t>(v.size()));
        if (!v.empty()) {
            bytes(v.data(), v.size() * sizeof(T));
        }
    }
};

/// The Sim as it stands: every node, its velocity, every hair joint's transform, what sleeps.
void digestSim(Digest& d, const hair::Sim& sim) {
    for (const std::vector<glm::vec3>& x : sim.nodes()) {
        d.all(x);
    }
    for (const std::vector<glm::vec3>& v : sim.velocities()) {
        d.all(v);
    }
    d.all(sim.headRelative());
    d.add(sim.asleep());
}

/// A part of the figure: a capsule from @p a to @p b (a ball where they meet), bind space.
struct Shape {
    glm::vec3 a, b;
    float     radius;
    bool      head;
};

/// The figure: the head, the neck, the torso and the shoulders.
const std::vector<Shape>& figure() {
    static const std::vector<Shape> shapes{
        {kHeadBind, kHeadBind, kHeadRadius, true},
        {{0.0f, 1.56f, 0.01f}, {0.0f, 1.44f, 0.0f}, 0.05f, false},
        {{0.0f, 1.40f, 0.0f}, {0.0f, 0.95f, 0.0f}, 0.10f, false},
        {{0.17f, 1.42f, 0.0f}, {0.17f, 1.42f, 0.0f}, 0.065f, false},
        {{-0.17f, 1.42f, 0.0f}, {-0.17f, 1.42f, 0.0f}, 0.065f, false},
    };
    return shapes;
}

/// The distance from @p p to @p s's skin (negative inside) and the way out of it, @p s placed by @p m.
float distanceTo(const Shape& s, const glm::mat4& m, const glm::vec3& p, glm::vec3& out) {
    const glm::vec3 a = glm::vec3(m * glm::vec4(s.a, 1.0f)), b = glm::vec3(m * glm::vec4(s.b, 1.0f));
    const glm::vec3 ab = b - a;
    const float     l2 = glm::dot(ab, ab);
    const float     t = l2 > 1.0e-12f ? std::clamp(glm::dot(p - a, ab) / l2, 0.0f, 1.0f) : 0.0f;
    const glm::vec3 d = p - (a + t * ab);
    const float     l = glm::length(d);
    out = l > 1.0e-9f ? d / l : glm::vec3(0.0f, 1.0f, 0.0f);
    return l - s.radius;
}

/// How a guide's cards stand: flat across the lock (as most styles lay them), on their edge (the
/// lock's width in the plane it hangs in), or twisting a quarter turn from the one to the other
/// along it.
enum class Cards { Flat, OnEdge, Twisting };

/// One guide down the skull at @p azimuth (degrees about the up axis, 0 = straight back): along
/// the skull 1 cm off it from 25 degrees above the head's middle to 20 below, then down, draped
/// 8 mm off the neck, the shoulders and the back, @p length metres in all, a node every 2 cm. Its
/// cards are 4 cm wide and 6 mm thick, standing as @p cards says.
hair::Guide makeGuide(float azimuth, float length, Cards cards) {
    hair::Guide g;
    g.spacing = 0.02f;
    const float     az = radians(azimuth);
    const glm::vec3 back(std::sin(az), 0.0f, -std::cos(az));
    const glm::vec3 across(std::cos(az), 0.0f, std::sin(az));
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const float     arcRadius = kHeadRadius + 0.01f;
    const float     e0 = radians(25.0f), e1 = radians(-20.0f);
    const float     arcLength = arcRadius * (e0 - e1);
    const glm::mat4 bind(1.0f);
    glm::vec3       p(0.0f);
    for (float s = 0.0f; s <= length + 1.0e-4f; s += g.spacing) {
        if (s <= arcLength) {
            const float e = e0 - s / arcRadius;
            p = kHeadBind + arcRadius * (std::cos(e) * back + std::sin(e) * up);
        } else {
            // Down, then out of what it meets, then back at its length: draped.
            const glm::vec3 from = p;
            p = from - g.spacing * up;
            for (int round = 0; round < 4; ++round) {
                for (const Shape& shape : figure()) {
                    glm::vec3   out;
                    const float d = distanceTo(shape, bind, p, out);
                    if (d < 0.008f) {
                        p += out * (0.008f - d);
                    }
                }
                p = from + glm::normalize(p - from) * g.spacing;
            }
        }
        g.rest.push_back(p);
        g.held.push_back(s < 0.025f ? 1.0f : 0.0f);
        const glm::vec3 out = s <= arcLength ? glm::normalize(p - kHeadBind) : back;
        // (On the skull the cards lie along it, as styles lay them; how they stand is the hanging part's.)
        const float turn = cards == Cards::Flat || s <= arcLength ? 0.0f
                           : cards == Cards::OnEdge                ? radians(90.0f)
                                                                   : radians(90.0f) * (s - arcLength) / (length - arcLength);
        const glm::vec3 wide = std::cos(turn) * across + std::sin(turn) * out;
        const glm::vec3 thin = -std::sin(turn) * across + std::cos(turn) * out;
        g.spread.push_back({0.02f * wide, -0.02f * wide, 0.003f * thin, -0.003f * thin});
    }
    g.firstJoint = 0;
    return g;
}

/// A transform for a figure standing as imported (the identity) turned by @p turn about the
/// head's middle and moved so that the middle stands at @p middle.
glm::mat4 placed(const glm::mat4& turn, const glm::vec3& middle) {
    return glm::translate(glm::mat4(1.0f), middle) * turn * glm::translate(glm::mat4(1.0f), -kHeadBind);
}

/// @p t of the way from @p a to @p b (rotations slerped, places mixed: the Sim's own rule).
glm::mat4 between(const glm::mat4& a, const glm::mat4& b, float t) {
    const glm::quat qa = glm::normalize(glm::quat_cast(glm::mat3(a)));
    const glm::quat qb = glm::normalize(glm::quat_cast(glm::mat3(b)));
    glm::mat4       m = glm::mat4_cast(glm::slerp(qa, qb, t));
    m[3] = glm::vec4(glm::mix(glm::vec3(a[3]), glm::vec3(b[3]), t), 1.0f);
    return m;
}

/// One run of the Sim.
struct Scenario {
    std::string                        name;
    float                              hold = 1.0f;
    int                                ticks = 600;
    std::function<glm::mat4(int tick)> head;   ///< The head at each tick.
    std::function<glm::mat4(int tick)> body;   ///< The rest of the figure (unset: as the head).
    std::vector<float>                 azimuths{-135.0f, -105.0f, -75.0f, -45.0f, -15.0f, 15.0f, 45.0f, 75.0f, 105.0f, 135.0f};
    std::vector<float>                 lengths{0.30f, 0.45f, 0.60f};
    Cards                              cards = Cards::Flat;
    std::vector<hair::Guide>           guides; ///< Guides of its own (unset: makeGuide's fan round the head).
    float                              weight = 1.0f; ///< The Soft Body tab's Weight (Settings::weight).
    float                              sway = 1.0f;   ///< ... and Sway (Settings::sway).
    bool                               settled = false; ///< SETTLED first (Sim::settle, what a pose load or an undo does), then ticked.
    int                                stopTick = 0;    ///< The tick the head stops moving: from it THE BOUNCE is measured (0: not measured).
};

struct Result {
    int   lastMoving = -1;   ///< The last tick the hair still moved (-1: never moved).
    float travelEnd = 0.0f;  ///< The fastest node over the last tick (m/s).
    float floorWorst = 0.0f; ///< The deepest any free node stood under the floor at the end (m).
    float headWorst = 0.0f;  ///< ... inside the head's skin (m).
    float bodyWorst = 0.0f;  ///< ... inside the body's skin, where the floor does not hold it (m).
    float fromRest = 0.0f;   ///< The furthest any node stood from its modelled place, as the head carries it (m).
    float cardsWorst = 0.0f; ///< The deepest any card's edge stood under the floor as the hair is drawn at the end (m).
    int   cardsGuide = -1, cardsNode = -1; ///< ... at which guide's node.
    float travelSum = 0.0f;  ///< The fastest node's speed summed over every tick (m/s): how much the hair moved.
    float fromSettle = 0.0f; ///< SETTLED: the furthest any node went from where the settle left it, over the ticks (m).
    int   settleTicks = 0;   ///< ... how many ticks the settle took.
    std::vector<std::vector<glm::vec3>> settledAt; ///< ... where it left the nodes.
    std::vector<std::vector<glm::vec3>> end;       ///< Where the nodes are at the end.
    // THE BOUNCE (Scenario::stopTick): each guide's TIP once the head has stopped — its offset from
    // where it ends, read along its offset at the stop.
    float bounceOver = 0.0f;  ///< The furthest any tip swung back past where it ends (m).
    int   bounceSwings = 0;   ///< The most times any tip turned back (past 0.5 mm each way).
    float bounceSpeed = 0.0f; ///< The fastest any tip went (m/s).
    float bouncePath = 0.0f;  ///< The furthest any tip travelled (m).
    float bounceLag = 0.0f;   ///< The furthest any tip stood from where it ends as the head stopped (m).
    // THE DROP: how far the free nodes stood from their styled places as the head carries them.
    float swingDuring = 0.0f; ///< The furthest any stood off it while the head moved (the ticks before Scenario::stopTick) (m) ...
    float swingMost = 0.0f;   ///< ... and at any tick (m).
    // THE FLOAT (Sim::floating): how far the hair past the head's hold stands from HANGING — each
    // segment's angle from the direction it was modelled in, turned with the head's heading alone.
    float floatMean = 0.0f;   ///< The mean over the segments the body and the floor do not hold (degrees) ...
    float floatMost = 0.0f;   ///< ... the most ...
    int   floatCount = 0;     ///< ... and how many segments that is.
};

/// THE BOUNCE of each guide's tip over @p tips (the tips at the stop and every tick after it, one
/// row a tick): into @p r.
void measureBounce(const std::vector<std::vector<glm::vec3>>& tips, Result& r) {
    if (tips.size() < 2) {
        return;
    }
    constexpr float kTurnBack = 0.0005f; // (m: a turn back counts past this, each way)
    const std::vector<glm::vec3>& end = tips.back();
    for (std::size_t g = 0; g < end.size(); ++g) {
        const glm::vec3 atStop = tips.front()[g] - end[g];
        const float     lag = glm::length(atStop);
        r.bounceLag = std::max(r.bounceLag, lag);
        float path = 0.0f;
        for (std::size_t t = 1; t < tips.size(); ++t) {
            const float step = glm::length(tips[t][g] - tips[t - 1][g]);
            path += step;
            r.bounceSpeed = std::max(r.bounceSpeed, step / kTick);
        }
        r.bouncePath = std::max(r.bouncePath, path);
        if (lag < 1.0e-6f) {
            continue;
        }
        // Along the offset at the stop: from where it lagged toward where it ends, and past it.
        const glm::vec3 u = atStop / lag;
        float           least = lag, extreme = lag;
        int             direction = 0, swings = 0;
        for (std::size_t t = 1; t < tips.size(); ++t) {
            const float s = glm::dot(tips[t][g] - end[g], u);
            least = std::min(least, s);
            if (direction == 0) {
                direction = s < lag - kTurnBack ? -1 : s > lag + kTurnBack ? 1 : 0;
                extreme = s;
            } else if (direction < 0) {
                if (s < extreme) {
                    extreme = s;
                } else if (s > extreme + kTurnBack) {
                    ++swings;
                    direction = 1;
                    extreme = s;
                }
            } else {
                if (s > extreme) {
                    extreme = s;
                } else if (s < extreme - kTurnBack) {
                    ++swings;
                    direction = -1;
                    extreme = s;
                }
            }
        }
        r.bounceOver = std::max(r.bounceOver, std::max(0.0f, -least));
        r.bounceSwings = std::max(r.bounceSwings, swings);
    }
}

Result run(const Scenario& scenario, bool trace, Digest* digest = nullptr) {
    std::vector<hair::Guide>        guides;
    std::vector<std::vector<float>> marginHead, marginBody;
    int                             joints = 0;
    std::vector<hair::Guide> made = scenario.guides;
    if (made.empty()) {
        for (std::size_t i = 0; i < scenario.azimuths.size(); ++i) {
            made.push_back(makeGuide(scenario.azimuths[i], scenario.lengths[i % scenario.lengths.size()], scenario.cards));
        }
    }
    for (hair::Guide& g : made) {
        g.firstJoint = joints;
        joints += static_cast<int>(g.rest.size()) - 1;
        std::vector<float> mh, mb;
        for (const glm::vec3& p : g.rest) {
            float head = 1.0f, body = 1.0f;
            for (const Shape& shape : figure()) {
                glm::vec3   out;
                const float d = distanceTo(shape, glm::mat4(1.0f), p, out);
                (shape.head ? head : body) = std::min(shape.head ? head : body, d);
            }
            mh.push_back(std::clamp(head, 0.0f, kHeadMarginMost));
            mb.push_back(std::clamp(body, 0.0f, kBodyMarginMost));
        }
        marginHead.push_back(mh);
        marginBody.push_back(mb);
        guides.push_back(std::move(g));
    }
    const auto bodyAt = [&](int tick) { return scenario.body ? scenario.body(tick) : scenario.head(tick); };
    hair::Sim  sim;
    sim.setup(guides, joints, marginHead, marginBody);
    glm::mat4 head = scenario.head(0), headBefore = head;
    glm::mat4 body = bodyAt(0), bodyBefore = body;
    sim.rigid(head);
    hair::Settings settings;
    settings.hold = scenario.hold;
    settings.weight = scenario.weight;
    settings.sway = scenario.sway;
    const auto collide = [&](glm::vec3& p, float mh, float mb, float reach, float phasePrev, float phase, glm::vec3& carried) -> int {
        int by = 0;
        carried = glm::vec3(0.0f);
        float       weight = 0.0f;
        const float keep = kFloorMargin + std::max(0.0f, reach);
        if (p.y < keep) {
            weight += keep - p.y;
            p.y = keep;
            by |= hair::kPushedByFloor;
        }
        for (const Shape& shape : figure()) {
            const glm::mat4 now = between(shape.head ? headBefore : bodyBefore, shape.head ? head : body, phase);
            glm::vec3       out;
            const float     d = distanceTo(shape, now, p, out);
            const float     margin = shape.head ? mh : mb;
            if (d >= margin) {
                continue;
            }
            glm::vec3 push = out * (margin - d);
            if (push.y < 0.0f) {
                const float room = std::max(0.0f, p.y - keep);
                push *= std::min(1.0f, room / -push.y);
            }
            p += push;
            by |= hair::kPushedBySkin;
            const glm::mat4 then = between(shape.head ? headBefore : bodyBefore, shape.head ? head : body, phasePrev);
            const glm::vec3 was = glm::vec3(then * glm::inverse(now) * glm::vec4(p, 1.0f));
            const float     w = glm::length(push);
            carried += w * (p - was);
            weight += w;
        }
        if (weight > 1.0e-9f) {
            carried /= weight;
        }
        return by;
    };
    Result result;
    std::vector<std::vector<glm::vec3>>  tips; // (THE BOUNCE: the guides' tips from the stop on)
    const auto                           recordTips = [&](int tick) {
        if (scenario.stopTick > 0 && tick >= scenario.stopTick) {
            std::vector<glm::vec3> row;
            for (const std::vector<glm::vec3>& nodes : sim.nodes()) {
                row.push_back(nodes.back());
            }
            tips.push_back(std::move(row));
        }
    };
    std::vector<std::vector<glm::vec3>>& settledAt = result.settledAt;
    if (scenario.settled) {
        result.settleTicks = sim.settle(head, kDown, collide, settings);
        settledAt = sim.nodes();
    }
    for (int tick = 1; tick <= scenario.ticks; ++tick) {
        headBefore = head;
        bodyBefore = body;
        head = scenario.head(tick);
        body = bodyAt(tick);
        const bool  moving = sim.step(head, kDown, kTick, collide, settings);
        int         g = -1, n = -1;
        const float travel = sim.tickTravel(g, n);
        if (moving) {
            result.lastMoving = tick;
        }
        for (std::size_t gi = 0; gi < settledAt.size(); ++gi) {
            for (std::size_t ni = 0; ni < settledAt[gi].size(); ++ni) {
                result.fromSettle = std::max(result.fromSettle, glm::length(sim.nodes()[gi][ni] - settledAt[gi][ni]));
            }
        }
        result.travelEnd = travel;
        result.travelSum += travel;
        recordTips(tick);
        {
            float most = 0.0f;
            for (std::size_t gi = 0; gi < guides.size(); ++gi) {
                for (std::size_t ni = 0; ni < guides[gi].rest.size(); ++ni) {
                    if (guides[gi].held[ni] < 0.999f) {
                        const glm::vec3 styled = glm::vec3(head * glm::vec4(guides[gi].rest[ni], 1.0f));
                        most = std::max(most, glm::length(sim.nodes()[gi][ni] - styled));
                    }
                }
            }
            result.swingMost = std::max(result.swingMost, most);
            if (scenario.stopTick > 0 && tick < scenario.stopTick) {
                result.swingDuring = std::max(result.swingDuring, most);
            }
        }
        if (digest != nullptr) {
            digest->add(moving);
            digest->add(travel);
        }
        if (trace) {
            // How far the free nodes stand from their styled places as the head carries them (the
            // swing: mean and most, mm), and their mean offset ACROSS the head's turn about the up
            // axis (+ trailing the turn, - running ahead: a sign that changes is a swing past rest).
            float     swingSum = 0.0f, swingMost = 0.0f, across = 0.0f;
            int       swung = 0;
            const glm::vec3 middle = glm::vec3(head * glm::vec4(kHeadBind, 1.0f));
            for (std::size_t gi = 0; gi < guides.size(); ++gi) {
                for (std::size_t ni = 0; ni < guides[gi].rest.size(); ++ni) {
                    if (guides[gi].held[ni] >= 0.999f) {
                        continue;
                    }
                    const glm::vec3 x = sim.nodes()[gi][ni];
                    const glm::vec3 styled = glm::vec3(head * glm::vec4(guides[gi].rest[ni], 1.0f));
                    const float     d = glm::length(x - styled);
                    swingSum += d;
                    swingMost = std::max(swingMost, d);
                    glm::vec3 out = styled - middle;
                    out.y = 0.0f;
                    if (glm::length(out) > 1.0e-6f) {
                        across += glm::dot(x - styled, glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), out)));
                    }
                    ++swung;
                }
            }
            std::printf("  tick %3d: travel %.4f m/s (guide %d node %d), swing %.1f / %.1f mm, across %+.2f mm\n", tick,
                        static_cast<double>(travel), g, n, static_cast<double>(swung > 0 ? 1000.0f * swingSum / static_cast<float>(swung) : 0.0f),
                        static_cast<double>(1000.0f * swingMost), static_cast<double>(swung > 0 ? 1000.0f * across / static_cast<float>(swung) : 0.0f));
        }
    }
    headBefore = head;
    bodyBefore = body;
    if (digest != nullptr) {
        digestSim(*digest, sim);
    }
    measureBounce(tips, result);
    result.end = sim.nodes();
    sim.floating(head, kDown, result.floatMean, result.floatMost, result.floatCount);
    const auto& nodes = sim.nodes();
    for (std::size_t g = 0; g < nodes.size(); ++g) {
        for (std::size_t n = 0; n < nodes[g].size(); ++n) {
            const glm::vec3& p = nodes[g][n];
            if (guides[g].held[n] < 0.999f) {
                result.floorWorst = std::max(result.floorWorst, kFloorMargin - 0.001f - p.y);
                for (const Shape& shape : figure()) {
                    glm::vec3   out;
                    const float d = distanceTo(shape, shape.head ? head : body, p, out);
                    if (shape.head) {
                        result.headWorst = std::max(result.headWorst, -d);
                    } else if (p.y > 0.03f) {
                        result.bodyWorst = std::max(result.bodyWorst, -d);
                    }
                }
            }
            const glm::vec3 styled = glm::vec3(head * glm::vec4(guides[g].rest[n], 1.0f));
            result.fromRest = std::max(result.fromRest, glm::length(p - styled));
        }
    }
    // The cards as drawn: each node's spread in the joints of the segments either side of it (the
    // free part's: what lies on the skull is the head's, and rests where the head rests).
    const std::vector<glm::mat4>& drawn = sim.headRelative();
    for (std::size_t g = 0; g < guides.size(); ++g) {
        const hair::Guide& guide = guides[g];
        for (std::size_t seg = 0; seg + 1 < guide.rest.size(); ++seg) {
            const std::size_t j = static_cast<std::size_t>(guide.firstJoint) + seg;
            if (j >= drawn.size() || guide.held[seg + 1] >= 0.999f) {
                continue;
            }
            const glm::mat4 skin = head * drawn[j];
            for (std::size_t n = seg; n <= seg + 1; ++n) {
                for (const glm::vec3& e : guide.spread[n]) {
                    const glm::vec3 at = glm::vec3(skin * glm::vec4(guide.rest[n] + e, 1.0f));
                    if (-at.y > result.cardsWorst) {
                        result.cardsWorst = -at.y;
                        result.cardsGuide = static_cast<int>(g);
                        result.cardsNode = static_cast<int>(n);
                    }
                }
            }
        }
    }
    return result;
}

std::vector<Scenario> scenarios() {
    std::vector<Scenario> all;
    // Lying on her back: the back of the head down (bind -z to model -y), the head resting on a
    // centimetre and a half of its hair, the back on the floor.
    const glm::mat4 onBack = glm::rotate(glm::mat4(1.0f), radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::vec3 onBackMiddle(0.0f, kHeadRadius + 0.015f, 0.0f);
    // On her side (bind +x up): the head held up by the lower shoulder.
    const glm::mat4 onSide = glm::rotate(glm::mat4(1.0f), radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::vec3 onSideMiddle(0.0f, 0.24f, 0.0f);
    {
        Scenario s;
        s.name = "standing";
        s.ticks = 120;
        s.head = [](int) { return glm::mat4(1.0f); };
        all.push_back(s);
    }
    for (const float hold : {1.0f, 0.0f, 0.5f, 2.0f}) {
        Scenario s;
        s.name = "on her back, hold " + std::to_string(hold).substr(0, 3);
        s.hold = hold;
        s.head = [=](int) { return placed(onBack, onBackMiddle); };
        all.push_back(s);
    }
    for (const float hold : {1.0f, 0.0f}) {
        Scenario s;
        s.name = "on her side, hold " + std::to_string(hold).substr(0, 3);
        s.hold = hold;
        s.head = [=](int) { return placed(onSide, onSideMiddle); };
        all.push_back(s);
    }
    {
        // The head alone turned 60 degrees over half a second, then still.
        Scenario s;
        s.name = "head turned";
        s.head = [](int tick) {
            const float t = std::min(1.0f, static_cast<float>(tick) / 30.0f);
            const float a = radians(60.0f) * t * t * (3.0f - 2.0f * t);
            return placed(glm::rotate(glm::mat4(1.0f), a, glm::vec3(0.0f, 1.0f, 0.0f)), kHeadBind);
        };
        s.body = [](int) { return glm::mat4(1.0f); };
        all.push_back(s);
    }
    for (const float hold : {1.0f, 0.0f, 0.5f}) {
        // Tipped onto her back where she stands, then dropped: she falls 30 cm and lands (the
        // application's Tip and Ground buttons).
        Scenario s;
        s.name = "dropped, hold " + std::to_string(hold).substr(0, 3);
        s.hold = hold;
        s.head = [=](int tick) {
            const float t = static_cast<float>(tick) * kTick;
            const float fall = std::min(0.30f, 0.5f * 9.81f * t * t);
            return placed(onBack, onBackMiddle + glm::vec3(0.0f, 0.30f - fall, 0.0f));
        };
        all.push_back(s);
    }
    for (const Cards cards : {Cards::OnEdge, Cards::Twisting}) {
        // Cards that stand on their edge as she lies down, or twist along the lock: they lie flat
        // on the floor (LYING FLAT: hairframes.cpp; kFlatBand's note in hairsim_detail.h).
        const std::string kind = cards == Cards::OnEdge ? ", cards on edge" : ", cards twisting";
        for (const float hold : {0.0f, 1.0f}) {
            Scenario s;
            s.name = "on her back, hold " + std::to_string(hold).substr(0, 3) + kind;
            s.hold = hold;
            s.cards = cards;
            s.head = [=](int) { return placed(onBack, onBackMiddle); };
            all.push_back(s);
        }
        Scenario side;
        side.name = "on her side, hold 0.0" + kind;
        side.hold = 0.0f;
        side.cards = cards;
        side.head = [=](int) { return placed(onSide, onSideMiddle); };
        all.push_back(side);
        Scenario laid;
        laid.name = "laid down, hold 0.0" + kind;
        laid.hold = 0.0f;
        laid.cards = cards;
        laid.head = [=](int tick) {
            const float t = std::min(1.0f, static_cast<float>(tick) / 60.0f);
            const float k = t * t * (3.0f - 2.0f * t);
            const glm::mat4 turn = glm::rotate(glm::mat4(1.0f), radians(-90.0f) * k, glm::vec3(1.0f, 0.0f, 0.0f));
            return placed(turn, glm::mix(kHeadBind, onBackMiddle, k));
        };
        all.push_back(laid);
    }
    for (const float hold : {1.0f, 0.0f}) {
        // Laid down on her back over a second, from standing.
        Scenario s;
        s.name = "laid down, hold " + std::to_string(hold).substr(0, 3);
        s.hold = hold;
        s.head = [=](int tick) {
            const float t = std::min(1.0f, static_cast<float>(tick) / 60.0f);
            const float k = t * t * (3.0f - 2.0f * t);
            const glm::mat4 turn = glm::rotate(glm::mat4(1.0f), radians(-90.0f) * k, glm::vec3(1.0f, 0.0f, 0.0f));
            return placed(turn, glm::mix(kHeadBind, onBackMiddle, k));
        };
        all.push_back(s);
    }
    return all;
}

/// An UPSWEPT lock — a crest, a quiff: from 1 cm over the crown it rises straight up and curls
/// back over a circle of 8 cm radius, @p nodes nodes 2 cm apart along it (16 cm for nine: past a
/// quarter turn, so its last segments come down again), the first two held; its cards 2 cm wide
/// across it.
hair::Guide upsweptGuide(int nodes) {
    hair::Guide     g;
    g.spacing = 0.02f;
    const glm::vec3 root = kHeadBind + glm::vec3(0.0f, kHeadRadius + 0.01f, 0.0f);
    constexpr float kCurl = 0.08f;
    for (int n = 0; n < nodes; ++n) {
        const float a = g.spacing * static_cast<float>(n) / kCurl;
        g.rest.push_back(root + kCurl * glm::vec3(0.0f, std::sin(a), -(1.0f - std::cos(a))));
        g.held.push_back(n < 2 ? 1.0f : 0.0f);
        const glm::vec3 thin(0.0f, std::sin(a), std::cos(a)); // (square to the lock, in its plane)
        g.spread.push_back({{0.01f, 0.0f, 0.0f}, {-0.01f, 0.0f, 0.0f}, 0.002f * thin, -0.002f * thin});
    }
    g.firstJoint = 0;
    return g;
}

/// A lock FLIPPED UP at its end — a bob's flick, a curl: from behind the head it hangs straight
/// down 12 cm, then curls back and up over half a circle of 4 cm radius, so that its last
/// segments rise — where the lock is at its softest, far from its root. The first two nodes held;
/// cards 2 cm wide across it.
hair::Guide flippedGuide() {
    hair::Guide     g;
    g.spacing = 0.02f;
    const glm::vec3 root = kHeadBind + glm::vec3(0.0f, -0.02f, -(kHeadRadius + 0.012f));
    constexpr float kDrop = 0.12f, kCurl = 0.04f;
    const float     length = kDrop + kPi * kCurl;
    for (float s = 0.0f; s <= length + 1.0e-4f; s += g.spacing) {
        glm::vec3 p;
        if (s <= kDrop) {
            p = root - glm::vec3(0.0f, s, 0.0f);
        } else {
            const float     a = (s - kDrop) / kCurl;
            const glm::vec3 centre = root - glm::vec3(0.0f, kDrop, kCurl);
            p = centre + kCurl * glm::vec3(0.0f, -std::sin(a), std::cos(a));
        }
        g.rest.push_back(p);
        g.held.push_back(s < 0.025f ? 1.0f : 0.0f);
        g.spread.push_back({{0.01f, 0.0f, 0.0f}, {-0.01f, 0.0f, 0.0f}});
    }
    g.firstJoint = 0;
    return g;
}

/// The scenarios of the hair's newer rules, run by their own checks and not in the digest (so the
/// digest of the scenarios above stays comparable from one build to the next): an upswept lock
/// standing, the hair at weight 2 standing, on her side at weight 0 and 1, and the head turned
/// quickly at sway 0, 1 and 2.
std::vector<Scenario> moreScenarios() {
    std::vector<Scenario> all;
    {
        Scenario s;
        s.name = "standing, an upswept lock";
        s.ticks = 240;
        s.head = [](int) { return glm::mat4(1.0f); };
        s.guides = {upsweptGuide(9), flippedGuide()};
        all.push_back(s);
    }
    for (const float weight : {0.0f, 1.0f, 2.0f}) {
        Scenario s;
        s.name = "standing, an upswept lock, weight " + std::to_string(weight).substr(0, 3);
        s.ticks = 300;
        s.head = [](int) { return glm::mat4(1.0f); };
        s.guides = {upsweptGuide(9)};
        s.weight = weight;
        all.push_back(s);
    }
    const glm::mat4 onSide = glm::rotate(glm::mat4(1.0f), radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::vec3 onSideMiddle(0.0f, 0.24f, 0.0f);
    for (const float weight : {0.0f, 1.0f}) {
        Scenario s;
        s.name = "on her side, weight " + std::to_string(weight).substr(0, 3);
        s.head = [=](int) { return placed(onSide, onSideMiddle); };
        s.weight = weight;
        all.push_back(s);
    }
    for (const float sway : {0.0f, 1.0f, 2.0f}) {
        // The head turned 60 degrees in a quarter of a second, then still.
        Scenario s;
        s.name = "head turned quickly, sway " + std::to_string(sway).substr(0, 3);
        s.sway = sway;
        s.stopTick = 15;
        s.head = [](int tick) {
            const float t = std::min(1.0f, static_cast<float>(tick) / 15.0f);
            const float a = radians(60.0f) * t * t * (3.0f - 2.0f * t);
            return placed(glm::rotate(glm::mat4(1.0f), a, glm::vec3(0.0f, 1.0f, 0.0f)), kHeadBind);
        };
        s.body = [](int) { return glm::mat4(1.0f); };
        all.push_back(s);
    }
    for (const float weight : {0.0f, 1.0f}) {
        // THE DROP: the figure let fall 45 cm onto the floor (as the Ground button drops her), then
        // still.
        Scenario s;
        s.name = "dropped, weight " + std::to_string(weight).substr(0, 3);
        s.weight = weight;
        const float fall = std::sqrt(2.0f * 0.45f / 9.81f);
        s.stopTick = static_cast<int>(std::ceil(fall / kTick));
        s.head = [fall](int tick) {
            const float t = static_cast<float>(tick) * kTick;
            const float y = t < fall ? 0.45f - 0.5f * 9.81f * t * t : 0.0f;
            return glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, y, 0.0f));
        };
        all.push_back(s);
    }
    {
        // THE HANG: long hair (45 and 60 cm) on a head bent far back, far forward and to the side
        // over half a second, about the base of the neck, the body standing; then still. (Fifteen
        // seconds: bent forward, a lock left lying over the side of the head creeps down it at a
        // centimetre a second and slips off after ten.)
        struct Bend {
            const char* name;
            glm::vec3   axis;
            float       degrees;
        };
        const Bend bends[] = {{"head bent back", glm::vec3(1.0f, 0.0f, 0.0f), -60.0f},
                              {"head bent forward", glm::vec3(1.0f, 0.0f, 0.0f), 60.0f},
                              {"head bent to the side", glm::vec3(0.0f, 0.0f, 1.0f), 50.0f}};
        const glm::vec3 neck(0.0f, 1.47f, 0.0f);
        for (const Bend& bend : bends) {
            for (const float weight : {1.0f, 0.0f}) {
                Scenario s;
                s.name = std::string(bend.name) + ", weight " + std::to_string(weight).substr(0, 3);
                s.weight = weight;
                s.lengths = {0.45f, 0.60f};
                s.stopTick = 30;
                s.ticks = 900;
                s.head = [bend, neck](int tick) {
                    const float t = std::min(1.0f, static_cast<float>(tick) / 30.0f);
                    const float a = radians(bend.degrees) * t * t * (3.0f - 2.0f * t);
                    return glm::translate(glm::mat4(1.0f), neck) * glm::rotate(glm::mat4(1.0f), a, bend.axis) *
                           glm::translate(glm::mat4(1.0f), -neck);
                };
                s.body = [](int) { return glm::mat4(1.0f); };
                all.push_back(s);
            }
        }
    }
    return all;
}

/// SETTLED (Sim::settle: what a pose loaded, an undo or a reset does to the hair): standing, on her
/// back and on her side, at every style hold and weight, and at sway 0 and 2 — each settled where
/// the figure lies, then ticked with the head still. The hair must STAY where the settle left it:
/// a settle that stops before the hair rests (or rests it where the ticks after do not) lets the
/// hair drift away after every undo.
std::vector<Scenario> settleScenarios() {
    std::vector<Scenario> all;
    const glm::mat4 onBack = glm::rotate(glm::mat4(1.0f), radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::vec3 onBackMiddle(0.0f, kHeadRadius + 0.015f, 0.0f);
    const glm::mat4 onSide = glm::rotate(glm::mat4(1.0f), radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::vec3 onSideMiddle(0.0f, 0.24f, 0.0f);
    struct Pose {
        const char* name;
        glm::mat4   head;
    };
    const Pose poses[] = {{"standing", glm::mat4(1.0f)}, {"on her back", placed(onBack, onBackMiddle)}, {"on her side", placed(onSide, onSideMiddle)}};
    for (const Pose& pose : poses) {
        for (const float hold : {0.0f, 1.0f, 2.0f}) {
            for (const float weight : {0.0f, 1.0f, 2.0f}) {
                Scenario s;
                s.name = std::string("settled ") + pose.name + ", hold " + std::to_string(hold).substr(0, 3) + ", weight " +
                         std::to_string(weight).substr(0, 3);
                s.ticks = 240;
                s.hold = hold;
                s.weight = weight;
                s.settled = true;
                const glm::mat4 head = pose.head;
                s.head = [=](int) { return head; };
                all.push_back(s);
            }
        }
        for (const float sway : {0.0f, 2.0f}) {
            Scenario s;
            s.name = std::string("settled ") + pose.name + ", sway " + std::to_string(sway).substr(0, 3);
            s.ticks = 240;
            s.sway = sway;
            s.settled = true;
            const glm::mat4 head = pose.head;
            s.head = [=](int) { return head; };
            all.push_back(s);
        }
    }
    return all;
}

/// The scenario of moreScenarios() named @p name.
Scenario moreScenario(const std::string& name) {
    for (Scenario& s : moreScenarios()) {
        if (s.name == name) {
            return s;
        }
    }
    std::fprintf(stderr, "check_hair: no scenario named %s\n", name.c_str());
    std::abort();
}

// --- The builder (scene/hair/hairbuild.cpp) ------------------------------------------------------

/// A hair zone made here: cards as strips two vertices wide, a row every centimetre of drop, the
/// texture's v from the root (0) to the tip (1).
struct Zone {
    std::vector<glm::vec3>     positions;
    std::vector<glm::vec2>     uvs;
    std::vector<std::uint32_t> indices;
    std::vector<glm::vec3>     rowCentre; ///< Per vertex: the middle of its row — where its card lies.
    std::vector<int>           cardOf;    ///< Per vertex: its card.
    std::vector<float>         cardLength; ///< Per card: its length along its middle (m).
};

/// Adds a card whose middle runs along @p centreAt(drop) for drops from 0 to @p drop (m), its width
/// along @p across — painted the other way round in the texture if @p turned (v from the tip).
void addCard(Zone& zone, const std::function<glm::vec3(float)>& centreAt, const glm::vec3& across, float halfWidth, float drop,
             bool turned = false, float rowStep = 0.01f) {
    const int           rows = static_cast<int>(std::lround(drop / rowStep)) + 1;
    const std::uint32_t first = static_cast<std::uint32_t>(zone.positions.size());
    const int           card = static_cast<int>(zone.cardLength.size());
    float               length = 0.0f;
    for (int r = 0; r < rows; ++r) {
        const float     t = static_cast<float>(r) / static_cast<float>(rows - 1);
        const glm::vec3 c = centreAt(t * drop);
        if (r > 0) {
            length += glm::length(c - zone.rowCentre.back());
        }
        for (int side = 0; side < 2; ++side) {
            zone.positions.push_back(c + across * (side == 0 ? -halfWidth : halfWidth));
            zone.uvs.emplace_back(static_cast<float>(side), turned ? 1.0f - t : t);
            zone.rowCentre.push_back(c);
            zone.cardOf.push_back(card);
        }
    }
    zone.cardLength.push_back(length);
    for (int r = 0; r + 1 < rows; ++r) {
        const std::uint32_t a = first + 2u * static_cast<std::uint32_t>(r);
        zone.indices.insert(zone.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
    }
}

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

/// Six locks hanging straight down round the back and the sides of the head, a centimetre off its
/// skin, eight cards a lock 2 cm wide, grown at heights up to 3.6 cm apart (a card that grows lower
/// starts behind the lock). In every other lock half the cards are WAVY (8 mm each way across the
/// lock every 8 cm: their length runs a tenth ahead of the lock's) and they are 30 to 36 cm long;
/// in the others all are straight and 30 cm long (so that the lower-grown ones run on past the
/// tip of their lock, the mean of its cards). With @p someTurned every fourth card is painted the
/// other way round in the texture (its root at the high v).
Zone makeHairZone(bool someTurned = false) {
    Zone            zone;
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const float     azimuths[] = {-125.0f, -75.0f, -25.0f, 25.0f, 75.0f, 125.0f};
    for (int lock = 0; lock < 6; ++lock) {
        const float     az = radians(azimuths[lock]);
        const glm::vec3 back(std::sin(az), 0.0f, -std::cos(az));
        const glm::vec3 across(std::cos(az), 0.0f, std::sin(az));
        const bool      wavy = lock % 2 == 0;
        for (int k = 0; k < 8; ++k) {
            const glm::vec3 root = kHeadBind + 0.10f * back + across * (0.004f * (static_cast<float>(k) - 3.5f)) -
                                   up * (0.012f * static_cast<float>(k % 4));
            const float wave = wavy && (k % 2) != 0 ? 0.008f : 0.0f;
            const float phase = 0.25f * kPi * static_cast<float>(k);
            const auto  centreAt = [=](float drop) {
                return root - up * drop + across * (wave * std::sin(2.0f * kPi * drop / 0.08f + phase) - wave * std::sin(phase));
            };
            addCard(zone, centreAt, across, 0.01f, wavy ? 0.30f + 0.03f * static_cast<float>(k % 3) : 0.30f, someTurned && k % 4 == 1);
        }
    }
    return zone;
}

/// A solid hair SHELL over the head — one piece, a ball 1 cm off its skin, mapped by latitude and
/// longitude: no cards (it keeps its own skin).
Zone makeShellZone() {
    Zone          zone;
    constexpr int kRows = 16, kColumns = 32;
    for (int i = 0; i <= kRows; ++i) {
        const float theta = kPi * static_cast<float>(i) / static_cast<float>(kRows);
        for (int j = 0; j <= kColumns; ++j) {
            const float phi = 2.0f * kPi * static_cast<float>(j) / static_cast<float>(kColumns);
            zone.positions.push_back(kHeadBind + (kHeadRadius + 0.01f) * glm::vec3(std::sin(theta) * std::cos(phi), std::cos(theta),
                                                                                    std::sin(theta) * std::sin(phi)));
            zone.uvs.emplace_back(static_cast<float>(j) / static_cast<float>(kColumns), static_cast<float>(i) / static_cast<float>(kRows));
            zone.rowCentre.push_back(zone.positions.back());
            zone.cardOf.push_back(0);
        }
    }
    for (int i = 0; i < kRows; ++i) {
        for (int j = 0; j < kColumns; ++j) {
            const std::uint32_t a = static_cast<std::uint32_t>(i * (kColumns + 1) + j), b = a + 1;
            const std::uint32_t c = a + static_cast<std::uint32_t>(kColumns + 1), d = c + 1;
            zone.indices.insert(zone.indices.end(), {a, c, b, b, c, d});
        }
    }
    return zone;
}

/// Adds a straight card hanging @p drop (m) from @p root whose texture runs AT A SLANT across it:
/// in every other row the right edge's v is half a row on from the left's, so that the rows of
/// equal v hold the two edges together, then the left edge alone, then the right edge alone — a
/// line read through their means goes from edge to edge and back, as a braided bun's pieces did on
/// a test figure (read so, 1.2 to 2.8 m of "card" in a 14 cm box). Four thirds of a vertex a row:
/// not few enough for the card to be read by geodesic distance on that count alone.
void addSlantedCard(Zone& zone, const glm::vec3& root, const glm::vec3& across, float halfWidth, float drop) {
    const int           rows = static_cast<int>(std::lround(drop / 0.01f)) + 1;
    const std::uint32_t first = static_cast<std::uint32_t>(zone.positions.size());
    const int           card = static_cast<int>(zone.cardLength.size());
    const float         step = 1.0f / static_cast<float>(rows - 1);
    for (int r = 0; r < rows; ++r) {
        const float     t = static_cast<float>(r) * step;
        const glm::vec3 c = root - glm::vec3(0.0f, t * drop, 0.0f);
        for (int side = 0; side < 2; ++side) {
            zone.positions.push_back(c + across * (side == 0 ? -halfWidth : halfWidth));
            zone.uvs.emplace_back(static_cast<float>(side), t + (side == 1 && r % 2 == 1 ? 0.5f * step : 0.0f));
            zone.rowCentre.push_back(c);
            zone.cardOf.push_back(card);
        }
    }
    zone.cardLength.push_back(drop);
    for (int r = 0; r + 1 < rows; ++r) {
        const std::uint32_t a = first + 2u * static_cast<std::uint32_t>(r);
        zone.indices.insert(zone.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
    }
}

/// Six locks of four straight cards each, 20 cm long, round the back and the sides of the head as
/// makeHairZone's, every card's texture at a slant (addSlantedCard).
Zone makeSlantedZone() {
    Zone        zone;
    const float azimuths[] = {-125.0f, -75.0f, -25.0f, 25.0f, 75.0f, 125.0f};
    for (const float azimuth : azimuths) {
        const float     az = radians(azimuth);
        const glm::vec3 back(std::sin(az), 0.0f, -std::cos(az));
        const glm::vec3 across(std::cos(az), 0.0f, std::sin(az));
        for (int k = 0; k < 4; ++k) {
            addSlantedCard(zone, kHeadBind + 0.10f * back + across * (0.004f * (static_cast<float>(k) - 1.5f)), across, 0.01f, 0.20f);
        }
    }
    return zone;
}

/// Six CURLY locks round the back and the sides of the head, as makeHairZone's, each of eight cards
/// 30 cm long that zig-zag across their lock 15 mm each way, every card at a pitch of its own (3 to
/// 5 cm: the cards of frizz do not curl in step) and a phase of its own.
Zone makeCurlyZone() {
    Zone            zone;
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const float     azimuths[] = {-125.0f, -75.0f, -25.0f, 25.0f, 75.0f, 125.0f};
    for (const float azimuth : azimuths) {
        const float     az = radians(azimuth);
        const glm::vec3 back(std::sin(az), 0.0f, -std::cos(az));
        const glm::vec3 across(std::cos(az), 0.0f, std::sin(az));
        for (int k = 0; k < 8; ++k) {
            const glm::vec3 root = kHeadBind + 0.10f * back + across * (0.004f * (static_cast<float>(k) - 3.5f));
            const float     pitch = 0.03f + 0.02f * static_cast<float>(k % 4) / 3.0f;
            const float     phase = 0.7f * kPi * static_cast<float>(k);
            const auto      centreAt = [=](float drop) {
                return root - up * drop + across * (0.015f * (std::sin(2.0f * kPi * drop / pitch + phase) - std::sin(phase)));
            };
            addCard(zone, centreAt, across, 0.01f, 0.30f, false);
        }
    }
    return zone;
}

/// Three locks LYING ROUND THE SKULL and hanging below it, at the back and the back of each side:
/// eight cards each, their middles a centimetre off the head's skin from 20 degrees off the crown
/// over the back of the head to its middle (an arc of 12 cm), then straight down 15 cm — a lock
/// combed back over the head, as a figure's hair lies on it.
Zone makeWrappedZone() {
    Zone            zone;
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const float     radius = kHeadRadius + 0.01f;
    const float     from = radians(20.0f), to = radians(90.0f);
    const float     arc = radius * (to - from);
    const float     azimuths[] = {-60.0f, 0.0f, 60.0f};
    for (const float azimuth : azimuths) {
        const float     az = radians(azimuth);
        const glm::vec3 back(std::sin(az), 0.0f, -std::cos(az));
        const glm::vec3 across(std::cos(az), 0.0f, std::sin(az));
        for (int k = 0; k < 8; ++k) {
            const glm::vec3 aside = across * (0.004f * (static_cast<float>(k) - 3.5f));
            const auto      centreAt = [=](float drop) {
                if (drop <= arc) {
                    const float polar = from + drop / radius;
                    return kHeadBind + radius * (std::sin(polar) * back + std::cos(polar) * up) + aside;
                }
                return kHeadBind + radius * back + aside - up * (drop - arc);
            };
            addCard(zone, centreAt, across, 0.01f, arc + 0.15f, false);
        }
    }
    return zone;
}

/// What the builder makes of @p zone on the test head.
hair::Build buildZone(const Zone& zone) {
    hair::BuildInput in;
    hair::MeshIn     mesh;
    mesh.positions = &zone.positions;
    mesh.uvs = &zone.uvs;
    mesh.indices = &zone.indices;
    in.meshes.push_back(mesh);
    in.headSkin = ballPoints(kHeadBind, kHeadRadius, 3000);
    in.headJoint = kHeadBind - glm::vec3(0.0f, 0.07f, 0.0f);
    return hair::buildGuides(in);
}

/// Where along guide @p g's centreline as modelled the point @p p lies nearest (in nodes: 2.5 is
/// half way from node 2 to node 3), carried on past the tip along the last segment.
float placeOnGuide(const hair::Guide& g, const glm::vec3& p) {
    const int segments = static_cast<int>(g.rest.size()) - 1;
    float     best = std::numeric_limits<float>::max(), place = 0.0f;
    for (int s = 0; s < segments; ++s) {
        const glm::vec3 a = g.rest[static_cast<std::size_t>(s)];
        const glm::vec3 d = g.rest[static_cast<std::size_t>(s) + 1] - a;
        const float     len2 = glm::dot(d, d);
        const float     f = std::clamp(len2 > 1.0e-18f ? glm::dot(p - a, d) / len2 : 0.0f, 0.0f,
                                       s == segments - 1 ? std::numeric_limits<float>::max() : 1.0f);
        const glm::vec3 off = p - (a + f * d);
        if (glm::dot(off, off) < best) {
            best = glm::dot(off, off);
            place = static_cast<float>(s) + f;
        }
    }
    return place;
}

/// The places along its guide (in nodes) a binding names: the mean of its joints' segments' middles
/// by their weights — the head, where a card's binding names it, the segment before the first —
/// which is the place itself for hair/hairbuild.cpp's blends (bindingAt's three joints exactly;
/// bindingOfTwo's within a tenth of a node); and as a range where one joint carries an end of the
/// chain alone: the half segment past the last joint, and the one before the first where no head
/// is named (a joint that carries an end with no joint beyond it to weigh against).
std::pair<float, float> boundPlaces(const hair::Binding& b, int firstJoint, int segments) {
    float sum = 0.0f, total = 0.0f;
    bool  first = false, last = false, head = false;
    int   on = 0; // (its joints on this guide)
    for (int k = 0; k < hair::kBindSlots; ++k) {
        if (b.joint[k] == hair::kBindToHead && b.weight[k] > 0.0f) {
            sum -= 0.5f * b.weight[k];
            total += b.weight[k];
            head = true;
        } else if (b.joint[k] >= firstJoint && b.joint[k] < firstJoint + segments) {
            const int seg = b.joint[k] - firstJoint;
            sum += (static_cast<float>(seg) + 0.5f) * b.weight[k];
            total += b.weight[k];
            first = first || seg == 0;
            last = last || seg == segments - 1;
            ++on;
        }
    }
    if (total <= 0.0f) {
        return {-1.0f, -1.0f};
    }
    const float mean = sum / total;
    // (The first joint ALONE, no head named: anywhere in its first half segment. The last joint with
    // one other at most: up to half a segment further on — what lies past the last segment's middle
    // has no joint beyond to say so.)
    return {first && on == 1 && !head ? std::max(0.0f, mean - 0.5f) : mean,
            last && on <= 2 ? std::min(static_cast<float>(segments), mean + 0.5f) : mean};
}

/// What the builder made of makeHairZone().
struct BuildResult {
    hair::Build build;
    int         vertices = 0;   ///< The zone's vertices.
    bool        cardZone = false; ///< Whether the zone reads as cards (isCardZone).
    int         bound = 0;      ///< Vertices bound to a free guide.
    int         offAlong = 0;   ///< ... more than 5 mm along their lock from where their card lies.
    float       worstAlong = 0; ///< ... the most (m).
    float       worstUnder = 0; ///< The most any card stands under what its lock's tip reaches, hanging down (m).
    int         worstGuide = -1;
    float       worstPast = 0;  ///< The most any card's centreline runs on past its guide's tip (m).
};

BuildResult buildHair(bool someTurned = false) {
    const Zone      zone = makeHairZone(someTurned);
    hair::BuildInput in;
    hair::MeshIn    mesh;
    mesh.positions = &zone.positions;
    mesh.uvs = &zone.uvs;
    mesh.indices = &zone.indices;
    in.meshes.push_back(mesh);
    in.headSkin = ballPoints(kHeadBind, kHeadRadius, 3000);
    in.headJoint = kHeadBind - glm::vec3(0.0f, 0.07f, 0.0f);
    BuildResult r;
    r.build = hair::buildGuides(in);
    r.vertices = static_cast<int>(zone.positions.size());
    r.cardZone = hair::isCardZone(mesh);
    static const std::vector<hair::Binding> none;
    const std::vector<hair::Binding>&       bindings = r.build.bindings.empty() ? none : r.build.bindings.front();
    std::vector<float> lowest(r.build.guides.size(), std::numeric_limits<float>::max());
    for (std::size_t v = 0; v < bindings.size() && v < zone.positions.size(); ++v) {
        const hair::Binding& b = bindings[v];
        for (std::size_t gi = 0; gi < r.build.guides.size(); ++gi) {
            const hair::Guide& g = r.build.guides[gi];
            const int          segments = static_cast<int>(g.rest.size()) - 1;
            if (!g.free() || b.joint[0] < g.firstJoint || b.joint[0] >= g.firstJoint + segments) {
                continue;
            }
            ++r.bound;
            const auto  [lo, hi] = boundPlaces(b, g.firstJoint, segments);
            const float place = placeOnGuide(g, zone.rowCentre[v]);
            const float lies = std::clamp(place, 0.0f, static_cast<float>(segments));
            if (place > static_cast<float>(segments)) {
                const float last = glm::length(g.rest.back() - g.rest[g.rest.size() - 2]);
                r.worstPast = std::max(r.worstPast, (place - static_cast<float>(segments)) * last);
            }
            const float off = (lies < lo ? lo - lies : lies > hi ? lies - hi : 0.0f) * g.spacing;
            r.offAlong += off > 0.005f ? 1 : 0;
            r.worstAlong = std::max(r.worstAlong, off);
            lowest[gi] = std::min(lowest[gi], zone.positions[v].y);
        }
    }
    // Hanging straight down, a lock's tip is held off the floor by its spread along the world's
    // down (Sim::cardReach, the last segment as modelled): its every card must stand above that.
    for (std::size_t gi = 0; gi < r.build.guides.size(); ++gi) {
        const hair::Guide& g = r.build.guides[gi];
        if (!g.free() || lowest[gi] == std::numeric_limits<float>::max() || g.spread.empty()) {
            continue;
        }
        float reach = 0.0f;
        for (const glm::vec3& e : g.spread.back()) {
            reach = std::max(reach, -e.y);
        }
        const float under = (g.rest.back().y - reach) - lowest[gi];
        if (under > r.worstUnder) {
            r.worstUnder = under;
            r.worstGuide = static_cast<int>(gi);
        }
    }
    return r;
}

// --- The chains (scene/hair/hairchains.cpp): hair a file hangs from bones of its own ----------------

/// The bones of the avatar made here for the chains: the head, the two tails' six bones each, the
/// bang's two (any numbers: the builder reads them as names).
constexpr int kChainHeadBone = 10;
constexpr int kLeftTailBone = 20, kRightTailBone = 40, kBangBone = 60;
constexpr int kTailBones = 6;
constexpr float kTailBone = 0.05f;   ///< A tail bone's length (m).
constexpr float kTailRadius = 0.012f; ///< A tail's strand: a tube this thick about its bones.

/// An avatar's hair as a file with chains gives it: TWIN TAILS, each six bones from 1 cm off the
/// back of the scalp (a bone out and down past the head, five straight down), the left with the end
/// of its last bone marked by the file, the right with none (its tip is read off its vertices); a
/// BANG of two bones over the forehead, 4 cm (short hair: held whole); and two vertices between the
/// tails weighted to both (one of them to the head as well). Every strand is a tube of eight
/// vertices a ring, a ring every centimetre, weighted to the bone it lies along and its neighbour
/// as a skin blends them, and the first 3 cm of it to the head as well (four fifths at the root).
struct ChainAvatar {
    std::vector<glm::vec3>  positions;
    std::vector<glm::uvec4> bones;
    std::vector<glm::vec4>  weights;
    std::vector<hair::ChainIn> chains; ///< Left tail, right tail, bang.
    std::vector<int>        strand;    ///< Per vertex: 0 the left tail, 1 the right, 2 the bang, -1 between the tails.
    std::vector<float>      along;     ///< Per vertex: where its ring lies along its strand (m).
    std::vector<float>      headShare; ///< Per vertex: what the file gave the head of it.
};

/// The points of a strand's line, root first (its joints, then the end of its last bone).
std::vector<glm::vec3> tailLine(float side) {
    const float     az = radians(side * 50.0f), elev = radians(30.0f);
    const glm::vec3 back(std::sin(az), 0.0f, -std::cos(az));
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    std::vector<glm::vec3> line{kHeadBind + 0.10f * (std::cos(elev) * back + std::sin(elev) * up)};
    line.push_back(line.back() + kTailBone * glm::normalize(0.6f * back - 0.8f * up));
    while (static_cast<int>(line.size()) <= kTailBones) {
        line.push_back(line.back() - kTailBone * up);
    }
    return line;
}

std::vector<glm::vec3> bangLine() {
    const float     elev = radians(40.0f);
    const glm::vec3 front(0.0f, 0.0f, 1.0f), up(0.0f, 1.0f, 0.0f);
    std::vector<glm::vec3> line{kHeadBind + 0.10f * (std::cos(elev) * front + std::sin(elev) * up)};
    line.push_back(line.back() + 0.02f * glm::normalize(0.5f * front - up));
    line.push_back(line.back() - 0.02f * up);
    return line;
}

/// The place @p s metres along polyline @p line, and its way there.
glm::vec3 alongLine(const std::vector<glm::vec3>& line, float s, glm::vec3* way = nullptr) {
    for (std::size_t k = 0; k + 1 < line.size(); ++k) {
        const float l = glm::length(line[k + 1] - line[k]);
        if (s <= l || k + 2 == line.size()) {
            if (way != nullptr) {
                *way = glm::normalize(line[k + 1] - line[k]);
            }
            return line[k] + (line[k + 1] - line[k]) * (std::min(s, l) / l);
        }
        s -= l;
    }
    return line.back();
}

/// Adds strand @p which along @p line (its bones from @p firstBone, a bone a segment) as a tube of
/// @p radius, rings every centimetre.
void addStrand(ChainAvatar& a, int which, const std::vector<glm::vec3>& line, int firstBone, float radius) {
    const int bones = static_cast<int>(line.size()) - 1;
    float     length = 0.0f;
    std::vector<float> starts{0.0f};
    for (int k = 0; k < bones; ++k) {
        length += glm::length(line[static_cast<std::size_t>(k) + 1] - line[static_cast<std::size_t>(k)]);
        starts.push_back(length);
    }
    const int rings = static_cast<int>(std::lround(length / 0.01f)) + 1;
    for (int r = 0; r < rings; ++r) {
        const float s = length * static_cast<float>(r) / static_cast<float>(rings - 1);
        glm::vec3   t;
        const glm::vec3 c = alongLine(line, s, &t);
        const glm::vec3 u = glm::normalize(glm::cross(t, std::abs(t.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f)));
        const glm::vec3 v = glm::cross(t, u);
        // The bone it lies along and the blend across a joint (as hairbuild.cpp's bindingAt blends).
        int k = 0;
        while (k + 1 < bones && s >= starts[static_cast<std::size_t>(k) + 1]) {
            ++k;
        }
        const float f = (s - starts[static_cast<std::size_t>(k)]) / (starts[static_cast<std::size_t>(k) + 1] - starts[static_cast<std::size_t>(k)]);
        glm::uvec4  bonesOf(0u);
        glm::vec4   w(0.0f);
        bonesOf[0] = static_cast<unsigned>(firstBone + k);
        w[0] = 1.0f;
        if (f < 0.5f && k > 0) {
            w[0] = 0.5f + f;
            bonesOf[1] = static_cast<unsigned>(firstBone + k - 1);
            w[1] = 0.5f - f;
        } else if (f >= 0.5f && k < bones - 1) {
            w[0] = 1.5f - f;
            bonesOf[1] = static_cast<unsigned>(firstBone + k + 1);
            w[1] = f - 0.5f;
        }
        const float head = 0.8f * std::max(0.0f, 1.0f - s / 0.03f);
        w *= 1.0f - head;
        bonesOf[2] = static_cast<unsigned>(kChainHeadBone);
        w[2] = head;
        for (int i = 0; i < 8; ++i) {
            const float th = 2.0f * kPi * static_cast<float>(i) / 8.0f;
            a.positions.push_back(c + radius * (std::cos(th) * u + std::sin(th) * v));
            a.bones.push_back(bonesOf);
            a.weights.push_back(w);
            a.strand.push_back(which);
            a.along.push_back(s);
            a.headShare.push_back(head);
        }
    }
}

ChainAvatar makeChainAvatar() {
    ChainAvatar a;
    const std::vector<glm::vec3> left = tailLine(-1.0f), right = tailLine(1.0f), bang = bangLine();
    addStrand(a, 0, left, kLeftTailBone, kTailRadius);
    addStrand(a, 1, right, kRightTailBone, kTailRadius);
    addStrand(a, 2, bang, kBangBone, 0.006f);
    // Between the tails, half way down bone 3: weighted 0.6 / 0.4 to the two tails' bone 3, and
    // 0.5 / 0.3 to them with 0.2 to the head.
    const float     at = 3.5f * kTailBone;
    const glm::vec3 mid = 0.5f * (alongLine(left, at) + alongLine(right, at));
    const glm::vec4 shares[] = {{0.6f, 0.4f, 0.0f, 0.0f}, {0.5f, 0.3f, 0.2f, 0.0f}};
    for (const glm::vec4& w : shares) {
        a.positions.push_back(mid);
        a.bones.emplace_back(static_cast<unsigned>(kLeftTailBone + 3), static_cast<unsigned>(kRightTailBone + 3),
                             static_cast<unsigned>(kChainHeadBone), 0u);
        a.weights.push_back(w);
        a.strand.push_back(-1);
        a.along.push_back(at);
        a.headShare.push_back(w[2]);
    }
    // The chains as the file gives them: each bone's joint (the left tail and the bang with the end
    // of their last bone, as a file marks it; the right tail without).
    const auto chainOf = [](int firstBone, const std::vector<glm::vec3>& line, bool withTip) {
        hair::ChainIn c;
        for (int k = 0; k + 1 < static_cast<int>(line.size()); ++k) {
            c.bones.push_back(firstBone + k);
            c.joints.push_back(line[static_cast<std::size_t>(k)]);
        }
        if (withTip) {
            c.joints.push_back(line.back());
        }
        c.above = kHeadBind - glm::vec3(0.0f, 0.07f, 0.0f);
        return c;
    };
    a.chains = {chainOf(kLeftTailBone, left, true), chainOf(kRightTailBone, right, false), chainOf(kBangBone, bang, true)};
    return a;
}

/// The avatar's hair built, as the Model builds a chain zone (@p withCards: the card hair of
/// makeHairZone() as a zone before it, whose guides the chains' are numbered on after).
hair::Build buildChainAvatar(const ChainAvatar& a, bool withCards = false) {
    static const Zone cardZone = makeHairZone();
    hair::BuildInput in;
    if (withCards) {
        hair::MeshIn cards;
        cards.positions = &cardZone.positions;
        cards.uvs = &cardZone.uvs;
        cards.indices = &cardZone.indices;
        in.meshes.push_back(cards);
    }
    hair::MeshIn mesh;
    mesh.positions = &a.positions;
    mesh.bones = &a.bones;
    mesh.weights = &a.weights;
    in.meshes.push_back(mesh);
    in.chains = a.chains;
    in.headSkin = ballPoints(kHeadBind, kHeadRadius, 3000);
    in.headJoint = kHeadBind - glm::vec3(0.0f, 0.07f, 0.0f);
    return hair::buildGuides(in);
}

/// Where along free guide @p g, in nodes, a chain binding @p b places its vertex: its slots on @p g's
/// joints, their weights taken as the whole (bindingOfTwo's blend across a node, read back) — the
/// half node either end of the chain that one joint carries alone as a range. {-1, -1}: none on @p g.
std::pair<float, float> chainPlace(const hair::Binding& b, const hair::Guide& g) {
    const int segments = static_cast<int>(g.rest.size()) - 1;
    int       j[2] = {-1, -1};
    float     w[2] = {0.0f, 0.0f};
    int       count = 0;
    for (int k = 0; k < hair::kBindSlots && count < 2; ++k) {
        if (b.joint[k] >= g.firstJoint && b.joint[k] < g.firstJoint + segments) {
            j[count] = b.joint[k];
            w[count++] = b.weight[k];
        }
    }
    if (count == 0) {
        return {-1.0f, -1.0f};
    }
    if (count < 2) {
        hair::Binding alone;
        alone.joint[0] = j[0];
        alone.weight[0] = 1.0f;
        return boundPlaces(alone, g.firstJoint, segments);
    }
    // (bindingOfTwo's raised cosine, read back: the heavier joint is the segment the vertex is in,
    // and the other's share says how far from the segment's middle, toward it.)
    const int   in = w[0] >= w[1] ? 0 : 1;
    const float other = w[1 - in] / (w[0] + w[1]);
    const float from = (2.0f / kPi) * std::asin(std::sqrt(std::clamp(other, 0.0f, 1.0f)));
    const float place = static_cast<float>(j[in] - g.firstJoint) + 0.5f + (j[1 - in] > j[in] ? from : -from);
    return {place, place};
}

// --- Two skins: a slot narrower than the margins, and a push that flickers (THE PINCH, SLEEP) ----

/// A lock hanging straight down from @p root, @p nodes nodes 2 cm apart, the first two held; its
/// cards 2 cm wide along z and 4 mm thick.
hair::Guide hangingGuide(const glm::vec3& root, int nodes) {
    hair::Guide g;
    g.spacing = 0.02f;
    for (int n = 0; n < nodes; ++n) {
        g.rest.push_back(root - glm::vec3(0.0f, g.spacing * static_cast<float>(n), 0.0f));
        g.held.push_back(n < 2 ? 1.0f : 0.0f);
        g.spread.push_back({{0.0f, 0.0f, 0.01f}, {0.0f, 0.0f, -0.01f}, {0.002f, 0.0f, 0.0f}, {-0.002f, 0.0f, 0.0f}});
    }
    g.firstJoint = 0;
    return g;
}

/// A lock draped over the top of a ball of 10 cm at @p centre, 15 mm off its skin, from straight
/// above it over to 40 degrees under its middle on its -z side.
hair::Guide drapedGuide(const glm::vec3& centre) {
    hair::Guide g;
    g.spacing = 0.02f;
    const float arcRadius = 0.115f;
    const float e0 = radians(90.0f), e1 = radians(-40.0f);
    for (float s = 0.0f; s <= arcRadius * (e0 - e1) + 1.0e-4f; s += g.spacing) {
        const float e = e0 - s / arcRadius;
        g.rest.push_back(centre + arcRadius * glm::vec3(0.0f, std::sin(e), -std::cos(e)));
        g.held.push_back(s < 0.025f ? 1.0f : 0.0f);
        g.spread.push_back({{0.01f, 0.0f, 0.0f}, {-0.01f, 0.0f, 0.0f}});
    }
    g.firstJoint = 0;
    return g;
}

/// How a lock of the two skins ended.
struct SkinRun {
    int   lastMoving = -1; ///< The last tick it still moved.
    float deepest = 0.0f;  ///< The deepest any free node stands in the skin at the end (m).
    int   asleep = 0;      ///< Guides asleep at the end.
};

/// A number in [-1, 1] for each @p i, the same in every run.
float noiseOf(std::uint32_t i) {
    i ^= i >> 16;
    i *= 0x7feb352du;
    i ^= i >> 15;
    i *= 0x846ca68bu;
    i ^= i >> 16;
    return static_cast<float>(i & 0xffffu) / 32767.5f - 1.0f;
}

/// THE SLOT: a lock hanging in the middle of a slot of the head's skin 3 cm wide — its nodes 15 mm
/// off either wall as modelled, and keeping that from the skin — whose walls close in to 8 mm over
/// the first second (a crease behind the ear the lock is pressed into), the style hold @p hold.
SkinRun runSlot(float hold, int ticks, Digest* digest = nullptr) {
    const int                       nodes = 12;
    std::vector<hair::Guide>        guides{hangingGuide(kHeadBind, nodes)};
    hair::Sim                       sim;
    sim.setup(guides, nodes - 1, {std::vector<float>(nodes, 0.015f)}, {std::vector<float>(nodes, 0.0f)});
    sim.rigid(glm::mat4(1.0f));
    hair::Settings settings;
    settings.hold = hold;
    float      halfWidth = 0.015f, halfWidthBefore = halfWidth;
    const auto wallAt = [&](float phase) { return halfWidthBefore + (halfWidth - halfWidthBefore) * phase; };
    const auto collide = [&](glm::vec3& p, float marginHead, float, float, float phasePrev, float phase, glm::vec3& carried) -> int {
        carried = glm::vec3(0.0f);
        const float     w = wallAt(phase);
        const float     d = w - std::abs(p.x); // (from the nearer wall; under 0 inside it)
        const glm::vec3 out(p.x >= 0.0f ? -1.0f : 1.0f, 0.0f, 0.0f);
        if (d >= marginHead) {
            return 0;
        }
        p += out * (marginHead - d);
        carried = out * (wallAt(phasePrev) - w);
        return hair::kPushedBySkin;
    };
    SkinRun r;
    for (int tick = 1; tick <= ticks; ++tick) {
        halfWidthBefore = halfWidth;
        halfWidth = std::max(0.004f, 0.015f - 0.011f * static_cast<float>(tick) / 60.0f);
        if (halfWidth != halfWidthBefore) {
            sim.wake(); // (what the lock lies on moved)
        }
        if (sim.step(glm::mat4(1.0f), kDown, kTick, collide, settings)) {
            r.lastMoving = tick;
        }
    }
    const std::vector<glm::vec3>& x = sim.nodes().front();
    for (std::size_t n = 0; n < x.size(); ++n) {
        if (guides.front().held[n] < 0.999f) {
            r.deepest = std::max(r.deepest, std::abs(x[n].x) - halfWidth);
        }
    }
    r.asleep = sim.asleep();
    if (digest != nullptr) {
        digestSim(*digest, sim);
        digest->add(r.lastMoving);
    }
    return r;
}

/// THE FLICKER: a lock draped over a ball, keeping the 15 mm it stood off its skin as modelled — by
/// a push that comes out up to @p flicker of that more or less from one reading to the next (a skin
/// field's rim, where the field reads its skin in part), the style hold @p hold.
SkinRun runFlicker(float hold, float flicker, int ticks, Digest* digest = nullptr) {
    const glm::vec3          centre(0.0f, 1.0f, 0.0f);
    const float              radius = 0.10f;
    std::vector<hair::Guide> guides{drapedGuide(centre)};
    const std::size_t        nodes = guides.front().rest.size();
    hair::Sim                sim;
    sim.setup(guides, static_cast<int>(nodes) - 1, {std::vector<float>(nodes, 0.015f)}, {std::vector<float>(nodes, 0.0f)});
    sim.rigid(glm::mat4(1.0f));
    hair::Settings settings;
    settings.hold = hold;
    std::uint32_t reading = 0;
    const auto    collide = [&](glm::vec3& p, float marginHead, float, float, float, float, glm::vec3& carried) -> int {
        carried = glm::vec3(0.0f);
        const glm::vec3 off = p - centre;
        const float     l = glm::length(off);
        const float     d = l - radius;
        const float     margin = marginHead * (1.0f + flicker * noiseOf(reading++));
        if (d >= margin || l < 1.0e-9f) {
            return 0;
        }
        p += off / l * (margin - d);
        return hair::kPushedBySkin;
    };
    SkinRun r;
    for (int tick = 1; tick <= ticks; ++tick) {
        if (sim.step(glm::mat4(1.0f), kDown, kTick, collide, settings)) {
            r.lastMoving = tick;
        }
    }
    const std::vector<glm::vec3>& x = sim.nodes().front();
    for (std::size_t n = 0; n < x.size(); ++n) {
        if (guides.front().held[n] < 0.999f) {
            r.deepest = std::max(r.deepest, radius - glm::length(x[n] - centre));
        }
    }
    r.asleep = sim.asleep();
    if (digest != nullptr) {
        digestSim(*digest, sim);
        digest->add(r.lastMoving);
    }
    return r;
}

constexpr const char* kUsage = "PoseStudioHairCheck [--trace <scenario> | --digest | --bench]\n"
                               "  (no argument)       the checks\n"
                               "  --trace <scenario>  one scenario tick by tick (a part of its name will do)\n"
                               "  --digest            a hash of what the builder and every run made (a reorganisation of the\n"
                               "                      hair's code must leave it as it was, to the bit)\n"
                               "  --bench             what a tick of the motion costs (120 locks under a head that never\n"
                               "                      stops moving; the collision a floor and one ball, so the time is the Sim's)\n";

/// A HEAD THAT CREEPS (hairsim_detail.h, kWakeMove's note): twelve locks hang at rest, asleep, from
/// a head that then moves five microns a tick — under the mark a tick's travel is woken at — for
/// ten seconds: three millimetres. The hair goes with it.
void checkCreepingHead() {
    section("a head that creeps: sleeping hair is not left behind by the head it hangs from");
    std::vector<hair::Guide>        guides;
    std::vector<std::vector<float>> marginHead, marginBody;
    int                             joints = 0;
    for (int i = 0; i < 12; ++i) {
        hair::Guide g = makeGuide(-150.0f + 300.0f * static_cast<float>(i) / 11.0f, 0.30f, Cards::Flat);
        g.firstJoint = joints;
        joints += static_cast<int>(g.rest.size()) - 1;
        marginHead.emplace_back(g.rest.size(), 0.01f);
        marginBody.emplace_back(g.rest.size(), 0.0f);
        guides.push_back(std::move(g));
    }
    hair::Sim sim;
    sim.setup(guides, joints, marginHead, marginBody);
    glm::mat4 head(1.0f);
    sim.rigid(head);
    const hair::Settings settings;
    const hair::Collide  collide = [&](glm::vec3& p, float, float, float reach, float, float, glm::vec3& carried) -> int {
        carried = glm::vec3(0.0f);
        const float keep = kFloorMargin + std::max(0.0f, reach);
        if (p.y < keep) {
            p.y = keep;
            return hair::kPushedByFloor;
        }
        return 0;
    };
    for (int tick = 0; tick < 900 && !(tick > 60 && sim.allAsleep()); ++tick) {
        sim.step(head, kDown, kTick, collide, settings);
    }
    const bool  slept = sim.allAsleep();
    const float step = 5.0e-6f;
    for (int tick = 1; tick <= 600; ++tick) {
        head = glm::translate(glm::mat4(1.0f), glm::vec3(step * static_cast<float>(tick), 0.0f, 0.0f));
        sim.step(head, kDown, kTick, collide, settings);
    }
    float rootOff = 0.0f;
    for (std::size_t g = 0; g < guides.size(); ++g) {
        const glm::vec3 styled = glm::vec3(head * glm::vec4(guides[g].rest[0], 1.0f));
        rootOff = std::max(rootOff, glm::length(sim.nodes()[g][0] - styled));
    }
    char detail[220];
    std::snprintf(detail, sizeof detail, "the head went %.1f mm in 600 ticks of %.0f microns; a lock's root stands %.2f mm at most from where the head has it%s",
                  static_cast<double>(step * 600.0f * 1000.0f), static_cast<double>(step * 1.0e6f), static_cast<double>(rootOff * 1000.0f),
                  slept ? "" : " (the hair never slept before the creep)");
    check(slept && rootOff < 0.0002f, "under a head creeping slower than a tick's wake mark, every lock's root stays on the head (within 0.2 mm)", detail);
}

/// HAIR FALLS STRAIGHT DOWN (hairsim_detail.h, kLeanKeptWithin's note): locks modelled LEANING —
/// draped forward over a bust, 25 degrees from plumb — keep that lean while what they leaned on is
/// where it was, hang plumb once it has gone from under them (a bow: the body no longer under the
/// hair), and lean again when it is back; a lock modelled RISING (a flick) is never turned down;
/// and at a Weight of 0 the lean is kept whatever the body does. The "body" here is one ball, read
/// by the same function as modelled and as posed, as the application reads her skin.
void checkLeanKept() {
    section("hair falls straight down: a lock leans only while what it leaned on is still there");
    const float     lean = radians(25.0f);
    const glm::vec3 bustBind(0.0f, 1.30f, 0.02f);
    const float     bustRadius = 0.15f;
    auto            leaning = [&](float x) {
        hair::Guide g;
        g.spacing = 0.02f;
        glm::vec3 p(x, 1.62f, 0.09f);
        for (int n = 0; n <= 24; ++n) {
            g.rest.push_back(p);
            g.held.push_back(n < 2 ? 1.0f : 0.0f);
            g.spread.push_back({glm::vec3(0.02f, 0.0f, 0.0f), glm::vec3(-0.02f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.003f), glm::vec3(0.0f, 0.0f, -0.003f)});
            p += g.spacing * (n < 2 ? glm::vec3(0.0f, -1.0f, 0.0f) : glm::vec3(0.0f, -std::cos(lean), std::sin(lean)));
        }
        return g;
    };
    auto rising = [&](float x) {
        hair::Guide g;
        g.spacing = 0.02f;
        glm::vec3 p(x, 1.70f, -0.09f);
        for (int n = 0; n <= 9; ++n) {
            g.rest.push_back(p);
            g.held.push_back(n < 2 ? 1.0f : 0.0f);
            g.spread.push_back({glm::vec3(0.02f, 0.0f, 0.0f), glm::vec3(-0.02f, 0.0f, 0.0f), glm::vec3(0.0f, 0.003f, 0.0f), glm::vec3(0.0f, -0.003f, 0.0f)});
            p += g.spacing * glm::vec3(0.0f, std::sin(radians(35.0f)), -std::cos(radians(35.0f)));
        }
        return g;
    };
    std::vector<hair::Guide>        guides;
    std::vector<std::vector<float>> marginHead, marginBody;
    int                             joints = 0;
    for (int i = 0; i < 7; ++i) {
        hair::Guide g = i < 5 ? leaning(-0.08f + 0.04f * static_cast<float>(i)) : rising(i == 5 ? -0.03f : 0.03f);
        g.firstJoint = joints;
        joints += static_cast<int>(g.rest.size()) - 1;
        marginHead.emplace_back(g.rest.size(), 0.0f);
        marginBody.emplace_back(g.rest.size(), 0.0f);
        guides.push_back(std::move(g));
    }
    glm::vec3  bust = bustBind;
    hair::Skin nearest;
    nearest.now = [&](const glm::vec3& p, float cap) { return std::min(glm::length(p - bust) - bustRadius, cap); };
    nearest.modelled = [&](const glm::vec3& p, float cap) { return std::min(glm::length(p - bustBind) - bustRadius, cap); };
    const hair::Collide collide = [&](glm::vec3& p, float, float, float reach, float, float, glm::vec3& carried) -> int {
        carried = glm::vec3(0.0f);
        const float keep = kFloorMargin + std::max(0.0f, reach);
        if (p.y < keep) {
            p.y = keep;
            return hair::kPushedByFloor;
        }
        return 0;
    };
    glm::mat4 head(1.0f);
    struct Reading {
        float lean = 0.0f, leanMost = 0.0f, keptLeast = 1.0f, keptMost = 0.0f, keptRising = 1.0f;
        bool  asleep = false;
    };
    auto run = [&](hair::Sim& sim, const hair::Settings& settings, const hair::Skin& with) {
        sim.wake();
        for (int tick = 0; tick < 900 && !(tick > 60 && sim.allAsleep()); ++tick) {
            sim.step(head, kDown, kTick, collide, settings, with);
        }
        Reading r;
        int     count = 0;
        sim.leaning(kDown, r.lean, r.leanMost, count);
        for (std::size_t g = 0; g < guides.size(); ++g) {
            for (std::size_t n = 8; n < guides[g].rest.size(); ++n) {
                const float kept = sim.leanKept()[g][n];
                if (g < 5) {
                    r.keptLeast = std::min(r.keptLeast, kept);
                    r.keptMost = std::max(r.keptMost, kept);
                } else {
                    r.keptRising = std::min(r.keptRising, kept);
                }
            }
        }
        r.asleep = sim.allAsleep();
        return r;
    };
    auto sameNodes = [&](const hair::Sim& a, const hair::Sim& b, std::size_t from, std::size_t to) {
        for (std::size_t g = from; g < to; ++g) {
            for (std::size_t n = 0; n < a.nodes()[g].size(); ++n) {
                if (a.nodes()[g][n] != b.nodes()[g][n]) {
                    return false;
                }
            }
        }
        return true;
    };
    hair::Settings settings;
    // As modelled, with no reading of the body at all (the hair as it was before the rule) ...
    hair::Sim plain;
    plain.setup(guides, joints, marginHead, marginBody);
    plain.rigid(head);
    const Reading asWas = run(plain, settings, hair::Skin());
    // ... and with the body where it was modelled, then gone from under the hair, then back.
    hair::Sim sim;
    sim.setup(guides, joints, marginHead, marginBody);
    sim.rigid(head);
    const Reading there = run(sim, settings, nearest);
    const bool    sameAsWas = sameNodes(sim, plain, 0, guides.size());
    bust = bustBind + glm::vec3(0.0f, -0.1f, -0.6f);
    const Reading gone = run(sim, settings, nearest);
    const bool    risingSame = sameNodes(sim, plain, 5, guides.size());
    bust = bustBind;
    const Reading back = run(sim, settings, nearest);
    // At a Weight of 0 the style rides the head whatever the body does.
    hair::Sim weightless;
    weightless.setup(guides, joints, marginHead, marginBody);
    weightless.rigid(head);
    hair::Settings none = settings;
    none.weight = 0.0f;
    bust = bustBind + glm::vec3(0.0f, -0.1f, -0.6f);
    const Reading light = run(weightless, none, nearest);
    bust = bustBind;
    // A TILTED HEAD HANGS ITS HAIR ANEW (kLeanTiltFrom's note): the head bowed 45 degrees about the
    // locks' own roots, the body where it was — her skin stands about as near the locks as it
    // did, and the tilt alone says the lean is no longer the style's.
    const glm::vec3 roots(0.0f, 1.62f, 0.09f);
    head = glm::translate(glm::mat4(1.0f), roots) * glm::rotate(glm::mat4(1.0f), radians(45.0f), glm::vec3(1.0f, 0.0f, 0.0f)) *
           glm::translate(glm::mat4(1.0f), -roots);
    const Reading bowed = run(sim, settings, nearest);
    head = glm::mat4(1.0f);
    char detail[480];
    std::snprintf(detail, sizeof detail,
                  "the locks' lean from plumb: as it was %.1f degrees; the body there %.1f (kept %.2f..%.2f), gone %.1f at most %.1f (kept "
                  "%.2f..%.2f), back %.1f; at Weight 0 with the body gone %.1f; a rising lock keeps %.2f; the head bowed 45 degrees over "
                  "the body where it was %.1f at most %.1f",
                  static_cast<double>(asWas.lean), static_cast<double>(there.lean), static_cast<double>(there.keptLeast),
                  static_cast<double>(there.keptMost), static_cast<double>(gone.lean), static_cast<double>(gone.leanMost),
                  static_cast<double>(gone.keptLeast), static_cast<double>(gone.keptMost), static_cast<double>(back.lean),
                  static_cast<double>(light.lean), static_cast<double>(gone.keptRising), static_cast<double>(bowed.lean),
                  static_cast<double>(bowed.leanMost));
    check(there.keptLeast == 1.0f && sameAsWas && there.lean > 15.0f,
          "with what it leans on where it was modelled, the hair is as it always was, to the bit, and keeps its lean (over 15 degrees)", detail);
    check(gone.asleep && gone.leanMost < 4.0f && gone.keptMost < 0.01f,
          "with what it leaned on gone from under it, every lock hangs plumb (within 4 degrees) and lies still", detail);
    check(back.lean > 15.0f && back.keptLeast == 1.0f, "with it back, the locks lean on it again (a function of the pose, not of what went before)", detail);
    check(gone.keptRising == 1.0f && risingSame, "a lock modelled rising is never turned down: the same, to the bit, whatever the body does", detail);
    check(light.lean > 15.0f, "at a Weight of 0 the style is kept whatever the pose: the locks keep their lean with the body gone", detail);
    check(bowed.leanMost < 6.0f, "a head bowed 45 degrees hangs its hair anew: every lock plumb (within 6 degrees), whatever is as near as it was", detail);
}

/// `--bench`: the Sim's own cost. 120 locks of 30 to 60 cm hang from a head that nods and turns for
/// as long as the run lasts (nothing sleeps), over a floor and one ball for a head — a collision
/// that costs next to nothing, so what is timed is the motion's own arithmetic. One line a setting:
/// the default, a Weight of 0 (no hang: the style rides the head), a Sway of 0.5 (the carry) and a
/// head that stands still (everything asleep: what a tick costs when nothing moves).
int runBench() {
    std::vector<hair::Guide>        guides;
    std::vector<std::vector<float>> marginHead, marginBody;
    int                             joints = 0, nodes = 0;
    const float                     lengths[] = {0.30f, 0.45f, 0.60f};
    for (int i = 0; i < 120; ++i) {
        hair::Guide g = makeGuide(-170.0f + 340.0f * static_cast<float>(i) / 119.0f, lengths[i % 3], Cards::Flat);
        g.firstJoint = joints;
        joints += static_cast<int>(g.rest.size()) - 1;
        nodes += static_cast<int>(g.rest.size());
        marginHead.emplace_back(g.rest.size(), 0.01f);
        marginBody.emplace_back(g.rest.size(), 0.0f);
        guides.push_back(std::move(g));
    }
    const glm::vec3 ballCentre(0.0f, 1.62f, 0.0f);
    const float     ballRadius = 0.09f;
    struct Case {
        const char* name;
        float       weight, sway;
        bool        still;
    };
    const Case cases[] = {{"the default", 1.0f, 1.0f, false},
                          {"weight 0 (no hang)", 0.0f, 1.0f, false},
                          {"sway 0.5 (the carry)", 1.0f, 0.5f, false},
                          {"the head still (asleep)", 1.0f, 1.0f, true}};
    std::printf("%d locks, %d nodes, %d joints; 600 ticks of 1/60 s each\n", static_cast<int>(guides.size()), nodes, joints);
    for (const Case& c : cases) {
        double best = 1.0e30;
        int    asleepEnd = 0;
        for (int round = 0; round < 3; ++round) {
            hair::Sim sim;
            sim.setup(guides, joints, marginHead, marginBody);
            glm::mat4 head(1.0f);
            sim.rigid(head);
            hair::Settings settings;
            settings.weight = c.weight;
            settings.sway = c.sway;
            const hair::Collide collide = [&](glm::vec3& p, float mh, float, float reach, float, float, glm::vec3& carried) -> int {
                int by = 0;
                carried = glm::vec3(0.0f);
                const float keep = kFloorMargin + std::max(0.0f, reach);
                if (p.y < keep) {
                    p.y = keep;
                    by |= hair::kPushedByFloor;
                }
                const glm::vec3 from = p - glm::vec3(head * glm::vec4(ballCentre, 1.0f));
                const float     d = glm::length(from);
                if (d < ballRadius + mh && d > 1.0e-6f) {
                    p += from * ((ballRadius + mh - d) / d);
                    by |= hair::kPushedBySkin;
                }
                return by;
            };
            if (c.still) {
                for (int tick = 0; tick < 900; ++tick) {
                    sim.step(head, kDown, kTick, collide, settings); // (to rest, untimed)
                }
            }
            const auto t0 = std::chrono::steady_clock::now();
            for (int tick = 1; tick <= 600; ++tick) {
                if (!c.still) {
                    const float t = static_cast<float>(tick) * kTick;
                    head = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 1.62f, 0.0f)) *
                           glm::rotate(glm::mat4(1.0f), 0.6f * std::sin(2.1f * t), glm::vec3(1.0f, 0.0f, 0.0f)) *
                           glm::rotate(glm::mat4(1.0f), 0.5f * std::sin(1.3f * t), glm::vec3(0.0f, 1.0f, 0.0f)) *
                           glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1.62f, 0.0f));
                }
                sim.step(head, kDown, kTick, collide, settings);
            }
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            best = std::min(best, ms);
            asleepEnd = sim.asleep();
        }
        std::printf("  %-26s %7.1f us a tick (%d of %d locks asleep at the end)\n", c.name, best * 1000.0 / 600.0, asleepEnd,
                    static_cast<int>(guides.size()));
    }
    return 0;
}

/// `--digest`: one line per part — the builder's guides and bindings, then every run's motion and
/// where it ended — and one for the whole.
int printDigest() {
    Digest whole;
    const auto line = [&whole](const std::string& name, const Digest& d) {
        std::printf("%016llx  %s\n", static_cast<unsigned long long>(d.h), name.c_str());
        whole.add(d.h);
    };
    {
        const BuildResult r = buildHair();
        Digest            d;
        for (const hair::Guide& g : r.build.guides) {
            d.all(g.rest);
            d.all(g.held);
            d.all(g.cards);
            d.add(g.spacing);
            d.add(g.firstJoint);
            for (const std::vector<glm::vec3>& e : g.spread) {
                d.all(e);
            }
        }
        for (const std::vector<hair::Binding>& b : r.build.bindings) {
            // (A card's binding is its first two slots: hashed as the two-slot binding was, joints
            // then weights, so that the digest reads the same as before the slots grew to four.)
            d.add(static_cast<std::uint64_t>(b.size()));
            for (const hair::Binding& one : b) {
                d.bytes(&one.joint[0], 2 * sizeof(one.joint[0]));
                d.bytes(&one.weight[0], 2 * sizeof(one.weight[0]));
            }
        }
        d.add(r.build.jointCount);
        d.add(r.build.cards);
        d.add(r.build.freeNodes);
        d.add(r.build.heldGuides);
        d.add(r.build.longest);
        d.all(r.build.rootAtMin);
        line("the builder", d);
    }
    for (const Scenario& s : scenarios()) {
        Digest d;
        run(s, false, &d);
        line(s.name, d);
    }
    for (const float hold : {1.0f, 0.0f}) {
        Digest d;
        runSlot(hold, 600, &d);
        line("a slot, hold " + std::to_string(hold).substr(0, 3), d);
    }
    for (const float hold : {1.0f, 0.0f}) {
        Digest d;
        runFlicker(hold, 0.04f, 600, &d);
        line("a flicker, hold " + std::to_string(hold).substr(0, 3), d);
    }
    line("ALL", whole);
    return 0;
}

} // namespace


/// Three locks of STRAIGHT cards hanging straight down behind the head, eight cards a lock, 30 cm
/// long, a row every 2.5 mm: fine enough to read how a strand turns from row to row once its lock
/// has bent.
Zone makeFineZone() {
    Zone            zone;
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const float     azimuths[] = {-60.0f, 0.0f, 60.0f};
    for (const float azimuth : azimuths) {
        const float     az = radians(azimuth);
        const glm::vec3 back(std::sin(az), 0.0f, -std::cos(az));
        const glm::vec3 across(std::cos(az), 0.0f, std::sin(az));
        for (int k = 0; k < 8; ++k) {
            const glm::vec3 root = kHeadBind + 0.10f * back + across * (0.004f * (static_cast<float>(k) - 3.5f));
            addCard(zone, [=](float drop) { return root - up * drop; }, across, 0.01f, 0.30f, false, 0.0025f);
        }
    }
    return zone;
}

/// How the strands of makeFineZone() turn once every free lock is BENT EVENLY — each segment turned
/// @p degreesANode further than the one before it, about the lock's own across — and the cards
/// skinned to it by the bindings the builder made.
struct BentStrands {
    int   rows = 0;        ///< Rows read (between a card's first 4 cm and its last 4).
    int   against = 0;     ///< ... at which the strand turns AGAINST the lock's bend (by over 0.05 degrees).
    float sharpest = 0.0f; ///< The sharpest turn from row to row (degrees) ...
    float mean = 0.0f;     ///< ... and the mean.
};

BentStrands bendFineZone(float degreesANode) {
    const Zone        zone = makeFineZone();
    const hair::Build b = buildZone(zone);
    BentStrands       out;
    if (b.bindings.empty()) {
        return out;
    }
    const std::vector<hair::Binding>& bindings = b.bindings.front();
    // Each joint's transform (bind space to bent): a segment's, turned about its lock's across by
    // (s + 1) steps and pivoted at its node as bent.
    std::vector<glm::mat4> joint(static_cast<std::size_t>(std::max(0, b.jointCount)), glm::mat4(1.0f));
    std::vector<glm::vec3> axisOfJoint(joint.size(), glm::vec3(0.0f));
    for (const hair::Guide& g : b.guides) {
        if (!g.free() || g.rest.size() < 2) {
            continue;
        }
        glm::vec3 across = glm::cross(g.rest.back() - g.rest.front(), g.rest.front() - kHeadBind);
        across = glm::length(across) > 1.0e-9f ? glm::normalize(across) : glm::vec3(1.0f, 0.0f, 0.0f);
        glm::vec3 at = g.rest.front();
        for (std::size_t s = 0; s + 1 < g.rest.size(); ++s) {
            const glm::mat4 turn = glm::rotate(glm::mat4(1.0f), radians(degreesANode * static_cast<float>(s + 1)), across);
            const std::size_t j = static_cast<std::size_t>(g.firstJoint) + s;
            if (j < joint.size()) {
                joint[j] = glm::translate(glm::mat4(1.0f), at) * turn * glm::translate(glm::mat4(1.0f), -g.rest[s]);
                axisOfJoint[j] = across;
            }
            at += glm::vec3(turn * glm::vec4(g.rest[s + 1] - g.rest[s], 0.0f));
        }
    }
    // Each vertex as skinned, and the bend's axis its strand turns about.
    std::vector<glm::vec3> posed(zone.positions.size());
    std::vector<glm::vec3> axis(zone.positions.size(), glm::vec3(0.0f));
    for (std::size_t v = 0; v < zone.positions.size() && v < bindings.size(); ++v) {
        glm::vec3 p(0.0f);
        float     whole = 0.0f;
        for (int k = 0; k < hair::kBindSlots; ++k) {
            const std::int32_t j = bindings[v].joint[k];
            const float        w = bindings[v].weight[k];
            if (j == hair::kBindToHead) {
                p += w * zone.positions[v];
                whole += w;
            } else if (j >= 0 && static_cast<std::size_t>(j) < joint.size()) {
                p += w * glm::vec3(joint[static_cast<std::size_t>(j)] * glm::vec4(zone.positions[v], 1.0f));
                whole += w;
                axis[v] = axisOfJoint[static_cast<std::size_t>(j)];
            }
        }
        posed[v] = whole > 0.0f ? p / whole : zone.positions[v];
    }
    // Card by card (two vertices a row, in order): the middle of each row, and the turn there.
    double sum = 0.0;
    for (std::size_t first = 0; first < zone.positions.size();) {
        std::size_t end = first;
        while (end < zone.positions.size() && zone.cardOf[end] == zone.cardOf[first]) {
            ++end;
        }
        const int rows = static_cast<int>(end - first) / 2;
        const int skip = 16; // (4 cm of rows at each end: the held root, the tip's last half segment)
        for (int r = skip + 1; r + 1 < rows - skip; ++r) {
            const auto mid = [&](int row) {
                return 0.5f * (posed[first + 2 * static_cast<std::size_t>(row)] + posed[first + 2 * static_cast<std::size_t>(row) + 1]);
            };
            const glm::vec3 a = mid(r) - mid(r - 1), c = mid(r + 1) - mid(r);
            const float     la = glm::length(a), lc = glm::length(c);
            if (la < 1.0e-9f || lc < 1.0e-9f) {
                continue;
            }
            const glm::vec3 cross = glm::cross(a, c) / (la * lc);
            const float     turn = std::asin(std::clamp(glm::length(cross), 0.0f, 1.0f)) * 180.0f / kPi;
            const bool      back = glm::dot(cross, axis[first + 2 * static_cast<std::size_t>(r)]) < 0.0f;
            ++out.rows;
            out.against += back && turn > 0.05f ? 1 : 0;
            out.sharpest = std::max(out.sharpest, turn);
            sum += static_cast<double>(turn);
        }
        first = end;
    }
    out.mean = out.rows > 0 ? static_cast<float>(sum / static_cast<double>(out.rows)) : 0.0f;
    return out;
}

/// A card made here for the rounding (hair/hairround.h): @p rows rows of two vertices along
/// @p centreAt(row), @p across apart, the texture's v from 0 to 1 along it.
struct RoundCard {
    std::vector<glm::vec3>     positions;
    std::vector<glm::vec2>     uvs;
    std::vector<std::uint32_t> indices;
};

RoundCard makeRoundCard(int rows, const std::function<glm::vec3(int)>& centreAt, const glm::vec3& across) {
    RoundCard card;
    for (int r = 0; r < rows; ++r) {
        for (int side = 0; side < 2; ++side) {
            card.positions.push_back(centreAt(r) + across * (side == 0 ? -0.004f : 0.004f));
            card.uvs.emplace_back(static_cast<float>(side), static_cast<float>(r) / static_cast<float>(rows - 1));
        }
    }
    for (int r = 0; r + 1 < rows; ++r) {
        const std::uint32_t a = 2u * static_cast<std::uint32_t>(r);
        card.indices.insert(card.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
    }
    return card;
}

/// THE HAIR, ROUNDED (hair/hairround.h): a curl modelled as a helix in straight pieces of 45
/// degrees, a straight card, and a card that is no grid.
void checkRounding() {
    section("the rounding: a curl modelled in straight pieces is cut finer along its curve, and nothing modelled moves");
    const float     radius = 0.01f, rise = 0.002f;
    const glm::vec3 axisDir(0.0f, -1.0f, 0.0f);
    const auto      onHelix = [&](float turns) {
        const float a = 2.0f * kPi * turns;
        return glm::vec3(radius * std::cos(a), 0.0f, radius * std::sin(a)) + axisDir * (rise * 8.0f * turns);
    };
    RoundCard curl = makeRoundCard(17, [&](int r) { return onHelix(static_cast<float>(r) / 8.0f); }, axisDir);
    hair::MeshIn mesh;
    mesh.positions = &curl.positions;
    mesh.uvs = &curl.uvs;
    mesh.indices = &curl.indices;
    const hair::Rounded rounded = hair::roundCards(mesh);
    // Where each added point stands: off the true helix (its distance from the helix's axis less
    // the radius), against the 0.76 mm the middle of a straight piece stands inside it.
    float offCurve = 0.0f, offCurveEnds = 0.0f;
    int   outside = 0;
    for (const hair::RoundedVertex& made : rounded.added) {
        glm::vec3 p(0.0f);
        for (int k = 0; k < 4; ++k) {
            outside += made.from[k] >= curl.positions.size() ? 1 : 0;
            p += made.weight[k] * curl.positions[std::min<std::size_t>(made.from[k], curl.positions.size() - 1)];
        }
        // (The card's two rails are helices of the same radius, one 8 mm along the axis from the other.)
        // (An END interval's curve leaves the card's last point straight on — nothing beyond says how
        // it turns — and stands further in: read apart.)
        const std::size_t row = std::min(made.from[1], made.from[2]) / 2;
        float&            off = row == 0 || row + 2 >= 17 ? offCurveEnds : offCurve;
        off = std::max(off, std::abs(std::sqrt(p.x * p.x + p.z * p.z) - radius));
    }
    // The triangles: as many as the rows make, every index in range, each facing as the card's did
    // (the helix's own outward side, by the triangle's place).
    std::vector<glm::vec3> all = curl.positions;
    for (const hair::RoundedVertex& made : rounded.added) {
        glm::vec3 p(0.0f);
        for (int k = 0; k < 4; ++k) {
            p += made.weight[k] * curl.positions[std::min<std::size_t>(made.from[k], curl.positions.size() - 1)];
        }
        all.push_back(p);
    }
    const auto facing = [&](const std::vector<glm::vec3>& positions, const std::vector<std::uint32_t>& indices, int& wrong, int& bad) {
        for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
            if (indices[i] >= positions.size() || indices[i + 1] >= positions.size() || indices[i + 2] >= positions.size()) {
                ++bad;
                continue;
            }
            const glm::vec3& a = positions[indices[i]];
            const glm::vec3& b = positions[indices[i + 1]];
            const glm::vec3& c = positions[indices[i + 2]];
            const glm::vec3  centre = (a + b + c) / 3.0f;
            const glm::vec3  outward(centre.x, 0.0f, centre.z);
            wrong += glm::dot(glm::cross(b - a, c - a), outward) < 0.0f ? 1 : 0;
        }
    };
    int wrongBefore = 0, badBefore = 0, wrongAfter = 0, badAfter = 0;
    facing(curl.positions, curl.indices, wrongBefore, badBefore);
    facing(all, rounded.indices, wrongAfter, badAfter);
    const std::size_t rowsAfter = all.size() / 2;
    const bool        sameFacing = (wrongBefore == 0 && wrongAfter == 0) ||
                                   (wrongBefore == static_cast<int>(curl.indices.size() / 3) && wrongAfter == static_cast<int>(rounded.indices.size() / 3));
    char              detail[420];
    std::snprintf(detail, sizeof detail,
                  "%d card(s), %d a grid, %d rounded: %zu vertices added to %zu, %zu triangles (were %zu); an added point at most %.3f mm "
                  "off the curve (%.3f in the card's first and last pieces); the sharpest turn %.1f degrees, was %.1f; %d triangle(s) facing the other way (%d before), %d with an "
                  "index out of range, %d source(s) out of range",
                  rounded.cards, rounded.grids, rounded.rounded, rounded.added.size(), curl.positions.size(), rounded.indices.size() / 3,
                  curl.indices.size() / 3, static_cast<double>(offCurve * 1000.0f), static_cast<double>(offCurveEnds * 1000.0f),
                  static_cast<double>(rounded.sharpestAfter),
                  static_cast<double>(rounded.sharpestBefore), wrongAfter, wrongBefore, badAfter, outside);
    check(rounded.changed() && rounded.rounded == 1 && rounded.added.size() >= 2 * 16 * 2, "a curl in 45-degree pieces is cut into three pieces or more a piece", detail);
    check(rounded.changed() && offCurve < 0.0001f && offCurveEnds < 0.0006f && outside == 0,
          "each new point lies on the curve through the modelled ones (within a tenth of a millimetre; a straight piece's middle is 0.76 off)", detail);
    check(rounded.changed() && rounded.sharpestBefore > 40.0f && rounded.sharpestAfter < 0.4f * rounded.sharpestBefore, "the sharpest turn along the card is under two fifths of what it was", detail);
    check(rounded.changed() && rounded.indices.size() == 6 * (rowsAfter - 1) && badAfter == 0 && sameFacing,
          "the card is whole: two triangles a row interval, facing as they did", detail);

    // A straight card has nothing to round; a card that is no grid (a row of three vertices among
    // rows of two) is left as modelled.
    RoundCard straight = makeRoundCard(12, [](int r) { return glm::vec3(0.0f, -0.01f * static_cast<float>(r), 0.0f); }, glm::vec3(1.0f, 0.0f, 0.0f));
    hair::MeshIn straightMesh;
    straightMesh.positions = &straight.positions;
    straightMesh.uvs = &straight.uvs;
    straightMesh.indices = &straight.indices;
    const hair::Rounded straightRounded = hair::roundCards(straightMesh);
    RoundCard odd = makeRoundCard(17, [&](int r) { return onHelix(static_cast<float>(r) / 8.0f); }, axisDir);
    {
        // (A vertex in the middle of the third row interval's edge, its quad cut into three triangles.)
        const std::uint32_t extra = static_cast<std::uint32_t>(odd.positions.size());
        odd.positions.push_back(0.5f * (odd.positions[4] + odd.positions[6]));
        odd.uvs.push_back(0.5f * (odd.uvs[4] + odd.uvs[6]));
        std::vector<std::uint32_t> indices(odd.indices.begin(), odd.indices.begin() + 12);
        indices.insert(indices.end(), {4u, 5u, extra, extra, 5u, 7u, extra, 7u, 6u});
        indices.insert(indices.end(), odd.indices.begin() + 18, odd.indices.end());
        odd.indices = indices;
    }
    hair::MeshIn oddMesh;
    oddMesh.positions = &odd.positions;
    oddMesh.uvs = &odd.uvs;
    oddMesh.indices = &odd.indices;
    const hair::Rounded oddRounded = hair::roundCards(oddMesh);
    char                detail2[200];
    std::snprintf(detail2, sizeof detail2, "the straight card: %d grid(s), %d rounded, %zu added; the card that is no grid: %d grid(s), %d rounded, %zu added",
                  straightRounded.grids, straightRounded.rounded, straightRounded.added.size(), oddRounded.grids, oddRounded.rounded,
                  oddRounded.added.size());
    check(straightRounded.grids == 1 && !straightRounded.changed(), "a straight card is left as it is", detail2);
    check(oddRounded.grids == 0 && !oddRounded.changed(), "a card that is no grid of rows is left as modelled", detail2);

    // A CARD STAYS A CARD: a curl of 700 rows (1,400 vertices) would be cut to several times the
    // most vertices a piece may have and still be read as a card; it is left as modelled.
    RoundCard long_ = makeRoundCard(700, [&](int r) { return onHelix(static_cast<float>(r) / 8.0f); }, axisDir);
    hair::MeshIn longMesh;
    longMesh.positions = &long_.positions;
    longMesh.uvs = &long_.uvs;
    longMesh.indices = &long_.indices;
    const hair::Rounded longRounded = hair::roundCards(longMesh);
    char                detail3[200];
    std::snprintf(detail3, sizeof detail3, "a curl of %zu vertices: %d grid(s), %d rounded, %zu added (a piece of over 4000 vertices is read as no card)",
                  long_.positions.size(), longRounded.grids, longRounded.rounded, longRounded.added.size());
    check(longRounded.grids == 1 && long_.positions.size() + longRounded.added.size() <= 4000,
          "a card is not cut past the size at which it would stop being read as a card", detail3);
}

/// A strand hung on a lock that has bent (hair/hairbuild.cpp's bindingAt).
void checkStrandsFlow() {
    section("the binding: a strand hung on a bent lock turns evenly along it");
    const BentStrands bent = bendFineZone(12.0f);
    char              detail[260];
    std::snprintf(detail, sizeof detail,
                  "every lock bent 12 degrees a node: %d rows read, %d turning against the bend; the sharpest turn from row to row %.2f "
                  "degrees, the mean %.2f (a node is 8 rows: 1.5 a row, evenly)",
                  bent.rows, bent.against, static_cast<double>(bent.sharpest), static_cast<double>(bent.mean));
    check(bent.rows > 1000 && bent.against == 0, "no row of a strand turns against its lock's bend", detail);
    check(bent.rows > 1000 && bent.sharpest < 1.5f * bent.mean, "no row turns half again as sharply as the rows do on average", detail);

}

/// LONG HAIR THAT PARTS BELOW 30 CM: at three places round the back of the head, sixteen cards
/// hanging straight down together for 30 cm, side by side — and from there every other one runs on
/// 6 cm further BACK and the rest 6 cm further FORWARD (the way long hair parts at a shoulder), to
/// 55 cm. Forty-eight cards: six locks.
Zone makePartingZone() {
    Zone            zone;
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const float     azimuths[] = {-50.0f, 0.0f, 50.0f};
    for (const float azimuth : azimuths) {
        const float     az = radians(azimuth);
        const glm::vec3 back(std::sin(az), 0.0f, -std::cos(az));
        const glm::vec3 across(std::cos(az), 0.0f, std::sin(az));
        for (int k = 0; k < 16; ++k) {
            const glm::vec3 root = kHeadBind + 0.10f * back + across * (0.003f * (static_cast<float>(k) - 7.5f));
            const float     side = k % 2 == 0 ? 1.0f : -1.0f;
            const auto      centreAt = [=](float drop) {
                const float t = std::clamp((drop - 0.30f) / 0.10f, 0.0f, 1.0f);
                return root - up * drop + back * (side * 0.06f * t * t * (3.0f - 2.0f * t));
            };
            addCard(zone, centreAt, across, 0.01f, 0.55f);
        }
    }
    return zone;
}

/// The locks of long hair (hair/hairbuild.cpp's groupLocks, kFeatureFarS).
void checkLongLocks() {
    section("the builder: long hair that parts below 30 cm is not one lock on both sides of the parting");
    const Zone       zone = makePartingZone();
    hair::BuildInput in;
    hair::MeshIn     mesh;
    mesh.positions = &zone.positions;
    mesh.uvs = &zone.uvs;
    mesh.indices = &zone.indices;
    in.meshes.push_back(mesh);
    in.headSkin = ballPoints(kHeadBind, kHeadRadius, 3000);
    in.headJoint = kHeadBind - glm::vec3(0.0f, 0.07f, 0.0f);
    const hair::Build build = hair::buildGuides(in);
    // Per guide: which sides of the parting its cards run on to (a card's side is its number's
    // parity, as made), and how far its cards' tips stand from its own.
    std::vector<int> sides(build.guides.size(), 0);
    float            mostOff = 0.0f;
    int              bound = 0;
    for (std::size_t v = 0; !build.bindings.empty() && v < build.bindings.front().size() && v < zone.positions.size(); ++v) {
        const hair::Binding& b = build.bindings.front()[v];
        for (std::size_t gi = 0; gi < build.guides.size(); ++gi) {
            const hair::Guide& g = build.guides[gi];
            const int          segments = static_cast<int>(g.rest.size()) - 1;
            if (b.joint[0] < g.firstJoint || b.joint[0] >= g.firstJoint + segments) {
                continue;
            }
            ++bound;
            sides[gi] |= zone.cardOf[v] % 2 == 0 ? 1 : 2;
            if (zone.rowCentre[v].y < g.rest.back().y + 0.02f) {
                const glm::vec3 d = zone.rowCentre[v] - g.rest.back();
                mostOff = std::max(mostOff, glm::length(glm::vec3(d.x, 0.0f, d.z)));
            }
        }
    }
    int both = 0, free = 0;
    for (std::size_t gi = 0; gi < build.guides.size(); ++gi) {
        both += sides[gi] == 3 ? 1 : 0;
        free += build.guides[gi].free() ? 1 : 0;
    }
    char detail[260];
    std::snprintf(detail, sizeof detail,
                  "%d cards in %zu locks (%d hang), %d of %zu vertices bound; %d locks hold cards from both sides of the parting; the "
                  "cards' ends stand at most %.1f mm aside of their lock's tip",
                  build.cards, build.guides.size(), free, bound, zone.positions.size(), both, static_cast<double>(mostOff * 1000.0f));
    check(build.cards == 48 && free == 6 && bound == static_cast<int>(zone.positions.size()), "48 long cards read, in six locks that hang", detail);
    check(free == 6 && both == 0, "no lock holds cards from both sides of the parting", detail);
    check(free == 6 && mostOff < 0.04f, "no card's end stands 4 cm aside of its lock's tip", detail);
}

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {{"--trace", 1}, {"--digest", 0}, {"--bench", 0}}, kUsage); code >= 0) {
        return code;
    }
    if (argc >= 2 && std::strcmp(argv[1], "--bench") == 0) {
        return runBench();
    }
    if (argc >= 2 && std::strcmp(argv[1], "--digest") == 0) {
        return printDigest();
    }
    if (argc >= 3) {
        std::vector<Scenario> named = scenarios();
        for (Scenario& s : moreScenarios()) {
            named.push_back(std::move(s));
        }
        for (Scenario& s : settleScenarios()) {
            named.push_back(std::move(s));
        }
        for (const Scenario& s : named) {
            if (s.name.find(argv[2]) != std::string::npos) {
                std::printf("%s:\n", s.name.c_str());
                const Result r = run(s, true);
                std::printf("  last moving tick %d, travel at the end %.4f m/s, floor %.1f mm, head %.1f mm, body %.1f mm, from rest %.1f mm, "
                            "cards %.1f mm (guide %d node %d), from where the settle left it %.2f mm (the settle took %d ticks)\n",
                            r.lastMoving, static_cast<double>(r.travelEnd), static_cast<double>(r.floorWorst * 1000.0f),
                            static_cast<double>(r.headWorst * 1000.0f), static_cast<double>(r.bodyWorst * 1000.0f),
                            static_cast<double>(r.fromRest * 1000.0f), static_cast<double>(r.cardsWorst * 1000.0f), r.cardsGuide, r.cardsNode,
                            static_cast<double>(r.fromSettle * 1000.0f), r.settleTicks);
                return 0;
            }
        }
        std::fprintf(stderr, "no scenario named %s\n", argv[2]);
        return 2;
    }
    section("what reads as hair");
    for (const char* name : {"Hair", "HairBack", "hair_long_01", "Ponytail", "Bangs"}) {
        check(hair::nameIsHair(name), std::string(name) + " reads as hair");
    }
    for (const char* name : {"Eyelashes", "EyebrowLeft", "Beard", "HairScalp", "Torso"}) {
        check(!hair::nameIsHair(name), std::string(name) + " does not");
    }
    for (const char* name : {"Hair Clip", "Hairband", "Long Hair Sticks", "HairPins_02"}) {
        check(hair::nameIsHair(name) && hair::nameIsHairAccessory(name), std::string(name) + " is worn in the hair: no hairstyle");
    }
    for (const char* name : {"Long Hair", "Classic Bun Hair", "Ponytail"}) {
        check(!hair::nameIsHairAccessory(name), std::string(name) + " is a hairstyle");
    }
    {
        const Zone   shell = makeShellZone();
        hair::MeshIn mesh;
        mesh.positions = &shell.positions;
        mesh.uvs = &shell.uvs;
        mesh.indices = &shell.indices;
        check(!hair::isCardZone(mesh), "a solid hair shell is no card zone");
    }
    {
        // A DAMAGED FILE: one texture coordinate that is no number. (Read as cards, its rows of
        // equal v had no end: the import never came back.)
        Zone damaged = makeHairZone();
        damaged.uvs[damaged.uvs.size() / 2].y = std::numeric_limits<float>::quiet_NaN();
        hair::MeshIn mesh;
        mesh.positions = &damaged.positions;
        mesh.uvs = &damaged.uvs;
        mesh.indices = &damaged.indices;
        const bool          cards = hair::isCardZone(mesh);
        const hair::Rounded rounded = hair::roundCards(mesh);
        std::size_t         bad = 0;
        for (const std::uint32_t i : rounded.indices) {
            bad += i >= damaged.positions.size() + rounded.added.size() ? 1 : 0;
        }
        check(!cards && bad == 0, "a zone with a texture coordinate that is no number is no card zone, and is read at once");
    }

    section("the builder: a card rides the part of its lock it lies beside, and its lock reaches as far as its cards");
    {
        const BuildResult r = buildHair();
        int               freeGuides = 0;
        for (const hair::Guide& g : r.build.guides) {
            freeGuides += g.free() ? 1 : 0;
        }
        char detail[320];
        std::snprintf(detail, sizeof detail,
                      "%d cards, %d guides (%d free), %d of %d vertices bound to a free guide, %d of them more than 5 mm along their lock "
                      "from where their card lies, at most %.1f mm; a card past its guide's tip by %.1f mm at most; under the tip's "
                      "reach %.1f mm (guide %d)",
                      r.build.cards, static_cast<int>(r.build.guides.size()), freeGuides, r.bound, r.vertices, r.offAlong,
                      static_cast<double>(r.worstAlong * 1000.0f), static_cast<double>(r.worstPast * 1000.0f),
                      static_cast<double>(r.worstUnder * 1000.0f), r.worstGuide);
        check(r.cardZone && r.build.cards == 48 && freeGuides >= 6, "48 cards read, in six free locks or more", detail);
        check(r.bound == r.vertices, "every vertex bound to a free guide", detail);
        check(r.offAlong * 50 <= r.bound && r.worstAlong <= 0.01f,
              "a vertex rides its lock within 5 mm of where its card lies along it (one in fifty at most, none past 1 cm)", detail);
        check(r.worstPast <= 0.005f, "a lock's guide runs as far as its cards (none runs on past its tip by more than 5 mm, stiff)",
              detail);
        check(r.worstUnder <= 0.001f, "hanging straight down, no card stands under what its lock's tip reaches", detail);
    }

    section("the builder: cards painted the other way round in their zone root themselves at their end by the head");
    {
        const BuildResult r = buildHair(true);
        int               freeGuides = 0, offScalp = 0, notHanging = 0;
        float             worstRoot = 0.0f;
        for (const hair::Guide& g : r.build.guides) {
            if (!g.free()) {
                continue;
            }
            ++freeGuides;
            const float root = glm::length(g.rest.front() - kHeadBind) - kHeadRadius;
            worstRoot = std::max(worstRoot, root);
            offScalp += root > 0.03f ? 1 : 0;
            notHanging += g.rest.back().y > g.rest.front().y - 0.10f ? 1 : 0;
        }
        char detail[240];
        std::snprintf(detail, sizeof detail,
                      "%d cards, %d of them rooted by their own ends against their zone's vote; %d free guides, %d rooted more than 3 cm "
                      "off the scalp (the worst %.1f mm off it), %d not hanging 10 cm down from their root",
                      r.build.cards, r.build.rootsOwn, freeGuides, offScalp, static_cast<double>(worstRoot * 1000.0f), notHanging);
        check(r.build.cards == 48 && r.build.rootsOwn == 12, "the twelve cards painted the other way round choose the end by the head",
              detail);
        check(freeGuides >= 6 && offScalp == 0, "every lock is rooted on the scalp (within 3 cm of the head's skin)", detail);
        check(notHanging == 0, "every lock hangs down from its root", detail);
    }

    section("the builder: a card whose texture runs at a slant across it is read along its length, not from edge to edge");
    {
        const hair::Build b = buildZone(makeSlantedZone());
        int               freeGuides = 0, tooLong = 0, tooShort = 0, notHanging = 0;
        float             longest = 0.0f, shortest = std::numeric_limits<float>::max();
        for (const hair::Guide& g : b.guides) {
            if (!g.free()) {
                continue;
            }
            ++freeGuides;
            const float length = g.spacing * static_cast<float>(g.rest.size() - 1);
            longest = std::max(longest, length);
            shortest = std::min(shortest, length);
            tooLong += length > 0.25f ? 1 : 0;
            tooShort += length < 0.16f ? 1 : 0;
            notHanging += g.rest.back().y > g.rest.front().y - 0.15f ? 1 : 0;
        }
        char detail[240];
        std::snprintf(detail, sizeof detail,
                      "%d cards 20 cm long, %d free guides from %.1f to %.1f mm long: %d over 25 cm, %d under 16 cm, %d not hanging "
                      "15 cm down from their root",
                      b.cards, freeGuides, static_cast<double>((freeGuides > 0 ? shortest : 0.0f) * 1000.0f),
                      static_cast<double>(longest * 1000.0f), tooLong, tooShort, notHanging);
        check(b.cards == 24 && freeGuides >= 6, "24 cards read, in six free locks or more", detail);
        check(freeGuides > 0 && tooLong == 0 && tooShort == 0, "every lock is about as long as its cards (16 to 25 cm for cards of 20)",
              detail);
        check(freeGuides > 0 && notHanging == 0, "every lock hangs down from its root", detail);
    }

    section("the builder: a curly lock's guide flows along the lock, in segments of one length; its curls are its cards'");
    {
        const hair::Build b = buildZone(makeCurlyZone());
        int               freeGuides = 0, uneven = 0, sharp = 0;
        float             shortest = std::numeric_limits<float>::max(), longest = 0.0f, mostTurn = 0.0f;
        for (const hair::Guide& g : b.guides) {
            if (!g.free()) {
                continue;
            }
            ++freeGuides;
            float gShort = std::numeric_limits<float>::max(), gLong = 0.0f;
            for (std::size_t n = 0; n + 1 < g.rest.size(); ++n) {
                const float len = glm::length(g.rest[n + 1] - g.rest[n]);
                gShort = std::min(gShort, len);
                gLong = std::max(gLong, len);
                if (n >= 1) {
                    const glm::vec3 a = g.rest[n] - g.rest[n - 1], c = g.rest[n + 1] - g.rest[n];
                    const float     la = glm::length(a), lc = glm::length(c);
                    if (la > 1.0e-9f && lc > 1.0e-9f) {
                        const float turn = std::acos(std::clamp(glm::dot(a, c) / (la * lc), -1.0f, 1.0f)) * 180.0f / kPi;
                        mostTurn = std::max(mostTurn, turn);
                        sharp += turn > 20.0f ? 1 : 0;
                    }
                }
            }
            shortest = std::min(shortest, gShort);
            longest = std::max(longest, gLong);
            uneven += gShort < 0.9f * gLong ? 1 : 0;
        }
        char detail[300];
        std::snprintf(detail, sizeof detail,
                      "%d curly cards, %d free guides; segments from %.1f to %.1f mm, %d guides with a segment under nine tenths of its "
                      "longest; %d turns over 20 degrees, the sharpest %.1f degrees",
                      b.cards, freeGuides, static_cast<double>((freeGuides > 0 ? shortest : 0.0f) * 1000.0f),
                      static_cast<double>(longest * 1000.0f), uneven, sharp, static_cast<double>(mostTurn));
        check(b.cards == 48 && freeGuides >= 6, "48 curly cards read, in six free locks or more", detail);
        check(freeGuides > 0 && uneven == 0, "every guide's segments are one length (within a tenth)", detail);
        check(freeGuides > 0 && sharp == 0, "no guide turns by more than 20 degrees from one segment to the next", detail);
    }

    checkRounding();
    checkStrandsFlow();
    checkLongLocks();
    checkBraids();
    checkCreepingHead();
    checkLeanKept();

    section("the builder: a lock lying round the skull keeps to its cards' line, a centimetre off the skin (the flow is twiced)");
    {
        // THE FLOW TWICED (hairbuild.cpp's flowGuide): a Gaussian alone draws a curve in toward its
        // centre by sigma^2 / 2R — 3 mm round this head, which put a test figure's guide 2.5 mm
        // into her skin and its collision then pushed it out of the shape as modelled. Measured
        // 2026-12-19: twiced the nodes stand 7.6 mm off the skin at the nearest and 8.4 on average
        // round the skull; the Gaussian alone, 5.1 and 6.6; no flow at all, 8.2 and 9.1 (the
        // centreline's own smoothing, smoothGuide, draws the lock in by the last millimetre).
        const hair::Build b = buildZone(makeWrappedZone());
        int               guides = 0, held = 0;
        float             nearest = std::numeric_limits<float>::max(), meanArc = 0.0f;
        int               arcNodes = 0;
        for (const hair::Guide& g : b.guides) {
            ++guides;
            held += g.free() ? 0 : 1;
            for (const glm::vec3& p : g.rest) {
                const float off = glm::length(p - kHeadBind) - kHeadRadius;
                nearest = std::min(nearest, off);
                if (p.y > kHeadBind.y + 0.01f) {
                    meanArc += off;
                    ++arcNodes;
                }
            }
        }
        meanArc = arcNodes > 0 ? meanArc / static_cast<float>(arcNodes) : 0.0f;
        char detail[260];
        std::snprintf(detail, sizeof detail,
                      "%d guides; their nodes stand %.2f mm off the head's skin at the nearest, %.2f mm on average where they lie round "
                      "the skull (%d nodes); the cards' middles stand 10 mm off it",
                      guides, static_cast<double>(nearest * 1000.0f), static_cast<double>(meanArc * 1000.0f), arcNodes);
        check(guides >= 3 && held == 0 && arcNodes > 0, "the three locks lying round the skull make free guides", detail);
        check(guides > 0 && nearest >= 0.007f && meanArc >= 0.008f,
              "each guide keeps near its cards' line round the skull (7 mm off the skin at the nearest, 8 on average: not drawn in)", detail);
    }

    section("the chains: hair a file hangs from bones of its own hangs from them, each strand where its bones carry it");
    {
        const ChainAvatar a = makeChainAvatar();
        const hair::Build b = buildChainAvatar(a);
        const bool        three = b.chains == 3 && b.guides.size() == 3;
        char              detail[360];
        std::snprintf(detail, sizeof detail, "%d chains made into guides, %zu guides, %d held whole, %d hair joints", b.chains, b.guides.size(),
                      b.heldGuides, b.jointCount);
        check(three && b.guides[0].free() && b.guides[1].free() && !b.guides[2].free() && b.heldGuides == 1,
              "three chains, three guides: the twin tails hang free, the 4 cm bang is held whole (short hair rides the head)", detail);
        if (three) {
            const hair::Guide& left = b.guides[0];
            const hair::Guide& right = b.guides[1];
            const auto         lengthOf = [](const hair::Guide& g) { return g.spacing * static_cast<float>(g.rest.size() - 1); };
            std::snprintf(detail, sizeof detail,
                          "the left tail's guide %.1f mm (the file's end), the right's %.1f mm (its end read off its vertices); held at the root "
                          "%.2f / %.2f, at the tip %.2f / %.2f; the tips %.0f / %.0f mm under the roots",
                          static_cast<double>(lengthOf(left) * 1000.0f), static_cast<double>(lengthOf(right) * 1000.0f),
                          static_cast<double>(left.held.front()), static_cast<double>(right.held.front()), static_cast<double>(left.held.back()),
                          static_cast<double>(right.held.back()), static_cast<double>((left.rest.front().y - left.rest.back().y) * 1000.0f),
                          static_cast<double>((right.rest.front().y - right.rest.back().y) * 1000.0f));
            check(std::abs(lengthOf(left) - 0.30f) <= 0.005f && std::abs(lengthOf(right) - 0.30f) <= 0.005f,
                  "each tail's guide runs the whole strand, to the end the file marked or to where its last bone's vertices reach", detail);
            check(left.held.front() >= 0.999f && right.held.front() >= 0.999f && left.held.back() < 0.001f && right.held.back() < 0.001f &&
                      left.rest.back().y < left.rest.front().y - 0.2f && right.rest.back().y < right.rest.front().y - 0.2f,
                  "each tail is held at its root on the scalp and hangs free below it", detail);

            // Every vertex of the strands: bound, its weights whole, the head's share where the file
            // gave it, and where its bones carry it along its tail.
            const std::vector<hair::Binding>& bindings = b.bindings.front();
            int   tailVertices = 0, unbound = 0, notWhole = 0, headWrong = 0, bangWrong = 0;
            float worstOff = 0.0f, worstSum = 0.0f;
            for (std::size_t v = 0; v < a.positions.size() && v < bindings.size(); ++v) {
                const hair::Binding& bv = bindings[v];
                float                sum = 0.0f, head = 0.0f;
                for (int k = 0; k < hair::kBindSlots; ++k) {
                    if (bv.joint[k] != -1) {
                        sum += bv.weight[k];
                        head += bv.joint[k] == hair::kBindToHead ? bv.weight[k] : 0.0f;
                    }
                }
                if (a.strand[v] == 2) {
                    bangWrong += bv.joint[0] == hair::kBindToHead && bv.weight[0] == 1.0f && bv.joint[1] == -1 ? 0 : 1;
                    continue;
                }
                if (a.strand[v] < 0) {
                    continue;
                }
                ++tailVertices;
                if (bv.joint[0] == -1) {
                    ++unbound;
                    continue;
                }
                worstSum = std::max(worstSum, std::abs(sum - 1.0f));
                notWhole += std::abs(sum - 1.0f) > 1.0e-4f ? 1 : 0;
                headWrong += std::abs(head - a.headShare[v]) > 1.0e-4f ? 1 : 0;
                const hair::Guide& g = b.guides[static_cast<std::size_t>(a.strand[v])];
                const auto [lo, hi] = chainPlace(bv, g);
                const float lies = a.along[v] / g.spacing;
                const float off = lo < 0.0f ? 99.0f : lies < lo ? lo - lies : lies > hi ? lies - hi : 0.0f;
                worstOff = std::max(worstOff, off);
            }
            std::snprintf(detail, sizeof detail,
                          "%d tail vertices, %d unbound, %d whose weights are not whole (at worst %.6f off), %d whose head share is not the file's; "
                          "at most %.2f nodes along the tail from where its ring lies; %d bang vertices not on the head",
                          tailVertices, unbound, notWhole, static_cast<double>(worstSum), headWrong, static_cast<double>(worstOff), bangWrong);
            check(tailVertices > 0 && unbound == 0 && notWhole == 0, "every vertex of a tail hangs from it, its weights whole", detail);
            check(headWrong == 0, "... what the file gave the head of it stays the head's (four fifths at a strand's root)", detail);
            check(worstOff <= 0.25f, "... and it rides its tail where its ring lies along it (within a quarter node)", detail);
            check(bangWrong == 0, "every vertex of the bang held whole rides the head", detail);

            // The two vertices between the tails: the second tail's share on that tail's joint, and
            // the head's after them — four slots.
            const std::size_t bridge = a.positions.size() - 2;
            const auto        shareOn = [&](const hair::Binding& bv, const hair::Guide* g) {
                float w = 0.0f;
                for (int k = 0; k < hair::kBindSlots; ++k) {
                    const bool on = g == nullptr ? bv.joint[k] == hair::kBindToHead
                                                 : bv.joint[k] >= g->firstJoint && bv.joint[k] < g->firstJoint + static_cast<int>(g->rest.size()) - 1;
                    w += on ? bv.weight[k] : 0.0f;
                }
                return w;
            };
            const hair::Binding& b06 = bindings[bridge];
            const hair::Binding& b05 = bindings[bridge + 1];
            std::snprintf(detail, sizeof detail,
                          "weighted 0.6 / 0.4: %.3f on the left tail, %.3f on the right, %.3f on the head; weighted 0.5 / 0.3 / 0.2: %.3f, %.3f, "
                          "%.3f (slots %d %d %d %d)",
                          static_cast<double>(shareOn(b06, &left)), static_cast<double>(shareOn(b06, &right)), static_cast<double>(shareOn(b06, nullptr)),
                          static_cast<double>(shareOn(b05, &left)), static_cast<double>(shareOn(b05, &right)), static_cast<double>(shareOn(b05, nullptr)),
                          b05.joint[0], b05.joint[1], b05.joint[2], b05.joint[3]);
            check(std::abs(shareOn(b06, &left) - 0.6f) < 1.0e-4f && std::abs(shareOn(b06, &right) - 0.4f) < 1.0e-4f &&
                      shareOn(b06, nullptr) == 0.0f && std::abs(shareOn(b05, &left) - 0.5f) < 1.0e-4f &&
                      std::abs(shareOn(b05, &right) - 0.3f) < 1.0e-4f && std::abs(shareOn(b05, nullptr) - 0.2f) < 1.0e-4f,
                  "a vertex between two tails hangs from both by the file's weights, and the head keeps its share", detail);

            // The tails' spread: what keeps a strand, not only its line, off the floor and the body —
            // the strand's thickness; and at the node of the vertices between the tails, as far as
            // they stand (hair between two chains is both chains': a curtain's section is its width).
            float              spreadWorst = 0.0f, sharedReach = 0.0f;
            const std::size_t  sharedNode = static_cast<std::size_t>(std::lround(3.5f * kTailBone / left.spacing));
            const auto         farthestAt = [](const hair::Guide& g, std::size_t n) {
                float farthest = 0.0f;
                for (const glm::vec3& e : g.spread[n]) {
                    farthest = std::max(farthest, glm::length(e));
                }
                return farthest;
            };
            for (const hair::Guide* g : {&left, &right}) {
                for (std::size_t n = 5; n + 3 < g->rest.size(); ++n) {
                    if (n == sharedNode) {
                        sharedReach = std::max(sharedReach, farthestAt(*g, n));
                        continue;
                    }
                    spreadWorst = std::max(spreadWorst, std::abs(farthestAt(*g, n) - kTailRadius));
                }
            }
            const float sharedAt = glm::length(a.positions.back() - alongLine(tailLine(-1.0f), 3.5f * kTailBone));
            std::snprintf(detail, sizeof detail,
                          "the farthest a node's spread reaches across a tail, %.1f mm at worst from its %.0f mm strand; at node %zu, of the "
                          "vertices between the tails, %.1f mm (they stand %.1f mm off it)",
                          static_cast<double>(spreadWorst * 1000.0f), static_cast<double>(kTailRadius * 1000.0f), sharedNode,
                          static_cast<double>(sharedReach * 1000.0f), static_cast<double>(sharedAt * 1000.0f));
            check(spreadWorst <= 0.0015f, "each tail's nodes keep how thick its strand is (its spread)", detail);
            check(std::abs(sharedReach - sharedAt) <= 0.002f,
                  "... and a node reaches the vertices it shares with the next tail (hair between two chains is both chains')", detail);

            // Built beside card hair: the chains' guides numbered on after the cards', and nothing of
            // the chains otherwise changed.
            const hair::Build both = buildChainAvatar(a, true);
            const std::size_t cardGuides = both.guides.size() >= 3 ? both.guides.size() - 3 : 0;
            int               cardJoints = 0, moved = 0;
            for (std::size_t gi = 0; gi < cardGuides; ++gi) {
                const hair::Guide& g = both.guides[gi];
                cardJoints = g.free() ? std::max(cardJoints, g.firstJoint + static_cast<int>(g.rest.size()) - 1) : cardJoints;
            }
            const int shift = both.guides.size() >= 3 ? both.guides[cardGuides].firstJoint : -1;
            for (std::size_t v = 0; both.bindings.size() == 2 && v < bindings.size() && v < both.bindings[1].size(); ++v) {
                for (int k = 0; k < hair::kBindSlots; ++k) {
                    const int was = bindings[v].joint[k];
                    const int now = both.bindings[1][v].joint[k];
                    moved += (was >= 0 ? now != was + shift : now != was) || both.bindings[1][v].weight[k] != bindings[v].weight[k] ? 1 : 0;
                }
            }
            std::snprintf(detail, sizeof detail,
                          "%d cards in %zu guides with %d joints, then %d chains from joint %d; %d binding slots of the chain zone otherwise moved",
                          both.cards, cardGuides, cardJoints, both.chains, shift, moved);
            check(both.cards == 48 && both.chains == 3 && shift == cardJoints && moved == 0,
                  "beside card hair the chains' guides are numbered on after the cards', and nothing else of them changes", detail);

            // The tails as the Sim moves them: they hang, swing with the head and lie on the floor,
            // and come to rest out of the floor, the head and the body.
            const glm::mat4 onBack = glm::rotate(glm::mat4(1.0f), radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
            const glm::vec3 onBackMiddle(0.0f, kHeadRadius + 0.015f, 0.0f);
            std::vector<Scenario> runs(3);
            runs[0].name = "the tails standing";
            runs[0].ticks = 120;
            runs[0].head = [](int) { return glm::mat4(1.0f); };
            runs[1].name = "the tails, the head turned quickly";
            runs[1].head = [](int tick) {
                const float t = std::min(1.0f, static_cast<float>(tick) / 15.0f);
                return placed(glm::rotate(glm::mat4(1.0f), radians(60.0f) * t * t * (3.0f - 2.0f * t), glm::vec3(0.0f, 1.0f, 0.0f)), kHeadBind);
            };
            runs[1].body = [](int) { return glm::mat4(1.0f); };
            runs[2].name = "the tails on her back, hold 0.0";
            runs[2].hold = 0.0f;
            runs[2].head = [=](int) { return placed(onBack, onBackMiddle); };
            for (Scenario& s : runs) {
                s.guides = {left, right};
                const Result r = run(s, false);
                std::snprintf(detail, sizeof detail,
                              "last moving tick %d of %d, floor %.1f mm, head %.1f mm, body %.1f mm, from rest %.1f mm, cards in the floor %.1f mm",
                              r.lastMoving, s.ticks, static_cast<double>(r.floorWorst * 1000.0f), static_cast<double>(r.headWorst * 1000.0f),
                              static_cast<double>(r.bodyWorst * 1000.0f), static_cast<double>(r.fromRest * 1000.0f),
                              static_cast<double>(r.cardsWorst * 1000.0f));
                check(r.lastMoving < s.ticks - 60 && r.floorWorst <= 0.002f && r.headWorst <= 0.002f && r.bodyWorst <= 0.003f &&
                          r.cardsWorst <= 0.002f,
                      s.name + ": comes to rest, out of the floor, the head and the body", detail);
                if (s.ticks == 120) {
                    check(r.fromRest < 0.005f, s.name + ": the tails stand as modelled", detail);
                }
            }
        }
    }

    section("an upswept lock stands as modelled; the hair's weight and sway");
    {
        const auto describe = [](const Scenario& s, const Result& r) {
            char out[320];
            std::snprintf(out, sizeof out,
                          "%s: last moving tick %d of %d, %.4f m/s at the end, moved %.2f m/s summed over the ticks, floor %.1f mm, head %.1f mm, "
                          "body %.1f mm, from its style %.1f mm",
                          s.name.c_str(), r.lastMoving, s.ticks, static_cast<double>(r.travelEnd), static_cast<double>(r.travelSum),
                          static_cast<double>(r.floorWorst * 1000.0f), static_cast<double>(r.headWorst * 1000.0f),
                          static_cast<double>(r.bodyWorst * 1000.0f), static_cast<double>(r.fromRest * 1000.0f));
            return std::string(out);
        };
        const auto runNamed = [&](const std::string& name, std::string& detail) {
            const Scenario s = moreScenario(name);
            const Result   r = run(s, false);
            detail += (detail.empty() ? "" : "; ") + describe(s, r);
            return r;
        };
        const auto clean = [](const Result& r, int ticks) {
            return r.lastMoving < ticks - 60 && r.floorWorst <= 0.002f && r.headWorst <= 0.002f && r.bodyWorst <= 0.003f;
        };
        {
            std::string  detail;
            const Result r = runNamed("standing, an upswept lock", detail);
            // (Within 8 mm: what follow-the-leader's velocity correction leaves of a curl — the
            // hanging part above it is handed a spurious downward velocity at every substep, which
            // the curl takes across it. Gravity along the rising segments left unlifted, the flip
            // sank 4 cm.)
            check(r.fromRest < 0.008f, "standing as imported, an upswept crest and a lock flipped up at its end stand as modelled (within 8 mm)",
                  detail);
            check(clean(r, 240), "... comes to rest, out of the head", detail);
        }
        {
            std::string  detail;
            const Result w0 = runNamed("standing, an upswept lock, weight 0.0", detail);
            const Result w1 = runNamed("standing, an upswept lock, weight 1.0", detail);
            const Result w2 = runNamed("standing, an upswept lock, weight 2.0", detail);
            check(w2.fromRest > 0.02f && w0.fromRest < 0.005f && w1.fromRest < 0.005f,
                  "THE WEIGHT: at 2 an upswept lock droops more than 2 cm; at 0 and 1 it stands as styled", detail);
            check(clean(w2, 300) && clean(w0, 300), "... comes to rest, out of the head", detail);
        }
        {
            std::string  detail;
            const Result w0 = runNamed("on her side, weight 0.0", detail);
            const Result w1 = runNamed("on her side, weight 1.0", detail);
            check(w0.fromRest * 2.0f < w1.fromRest, "on her side at weight 0 the hair keeps its style (half as far off it as at 1, or less)",
                  detail);
            check(clean(w0, 600), "... comes to rest, out of the floor, the head and the body", detail);
        }
        {
            std::string  detail;
            const Result s0 = runNamed("head turned quickly, sway 0.0", detail);
            const Result s1 = runNamed("head turned quickly, sway 1.0", detail);
            const Result s2 = runNamed("head turned quickly, sway 2.0", detail);
            // (By how far its tips still travel once the head has stopped. By the last tick it
            // moved — the measure until the air's drag grew with speed, 2026-12-19 — sway 1 and 2
            // now fall asleep within two ticks of each other, 50 and 48: what the sway adds is
            // travel, and the faster the hair goes the sooner the air has stopped it.)
            check(s0.bouncePath < s1.bouncePath && s1.bouncePath < s2.bouncePath,
                  "THE SWAY: after a quick turn of the head the hair's tips travel on the further the more it sways (0, 1, 2)",
                  detail);
            check(s0.travelSum < s1.travelSum && s1.travelSum < s2.travelSum, "... and moves the more in all", detail);
            check(clean(s0, 600) && clean(s2, 600), "... and comes to rest at sway 0 and 2", detail);
            char bounce[480];
            std::snprintf(bounce, sizeof bounce,
                          "at sway 1, once the head stopped: its tips up to %.1f mm from where they end, swung back past it by %.1f mm at "
                          "most, turned back %d times at most, at %.2f m/s at most, over %.1f mm of path at most (at sway 0: %.1f mm, %d, "
                          "%.2f m/s, %.1f mm; at sway 2: %.1f mm, %d, %.2f m/s, %.1f mm)",
                          static_cast<double>(s1.bounceLag * 1000.0f), static_cast<double>(s1.bounceOver * 1000.0f), s1.bounceSwings,
                          static_cast<double>(s1.bounceSpeed), static_cast<double>(s1.bouncePath * 1000.0f),
                          static_cast<double>(s0.bounceOver * 1000.0f), s0.bounceSwings, static_cast<double>(s0.bounceSpeed),
                          static_cast<double>(s0.bouncePath * 1000.0f), static_cast<double>(s2.bounceOver * 1000.0f), s2.bounceSwings,
                          static_cast<double>(s2.bounceSpeed), static_cast<double>(s2.bouncePath * 1000.0f));
            check(s1.bounceOver <= 0.005f && s1.bounceSwings <= 1 && s1.bounceSpeed <= 0.5f,
                  "THE HAIR IS LIGHT: after a quick turn of the head no tip swings back past where it comes to rest by more than 5 mm, "
                  "nor turns back more than once, nor goes faster than half a metre a second once the head has stopped",
                  std::string(bounce) + "; " + detail);
            // (The air's drag grows with speed — Settings::airDrag: 0.15 m/s and 26 mm; with a
            // damping of 20 at every speed, POSESTUDIO_HAIR_AIR_LINEAR, 0.34 m/s and 35 mm.)
            check(s1.bounceSpeed <= 0.25f && s1.bouncePath <= 0.030f,
                  "... nor faster than a quarter of a metre a second, nor further than 3 cm in all (the air stops light hair the "
                  "harder the faster it goes)",
                  std::string(bounce) + "; " + detail);
        }
        {
            std::string  detail;
            const Result w1 = runNamed("dropped, weight 1.0", detail);
            const Result w0 = runNamed("dropped, weight 0.0", detail);
            char drop[320];
            std::snprintf(drop, sizeof drop,
                          "while she falls, the free nodes up to %.1f mm off their styled places as the head carries them at weight 1 "
                          "(%.1f mm at any tick, the landing's included); at weight 0 %.1f mm while she falls, %.1f mm at any tick",
                          static_cast<double>(w1.swingDuring * 1000.0f), static_cast<double>(w1.swingMost * 1000.0f),
                          static_cast<double>(w0.swingDuring * 1000.0f), static_cast<double>(w0.swingMost * 1000.0f));
            // (Within 6 cm at weight 1: the air's light drag, and the spring's lift, which in a fall
            // no longer answers any weight. Damped on its speed through the air, as the round of
            // 2026-12-19 first damped the light hair, it was left 163 mm behind. Within 15 mm at
            // weight 0: what the fall does to a chain carried whole, 6 to 9 mm whatever the
            // damping; not carried, the falling head swept through the weightless hair, 50 mm.)
            check(w1.swingDuring <= 0.06f, "THE DROP: a figure let fall onto the floor does not leave her hair behind in the air",
                  std::string(drop) + "; " + detail);
            check(w0.swingMost <= 0.015f, "... and at weight 0 the hair keeps its style while she falls and lands",
                  std::string(drop) + "; " + detail);
            check(clean(w1, 600) && clean(w0, 600), "... and comes to rest, out of the head and the body", detail);
        }
        {
            // THE HANG (hairsim_detail.h's kHangLength): the styled shape re-hung past the head's
            // hold. Carried whole by the head, tilt and all (POSESTUDIO_HAIR_STYLE_RIDES_HEAD, the
            // hair before 2026-12-19), a node sags a hand's width from its styled place and no
            // further, and long hair on a bent head stands out in the air: these read 45 to 60
            // degrees.
            std::string detail, floats;
            bool        hangs = true, rests = true, keeps = true;
            for (const char* bend : {"head bent back", "head bent forward", "head bent to the side"}) {
                const Result w1 = runNamed(std::string(bend) + ", weight 1.0", detail);
                const Result w0 = runNamed(std::string(bend) + ", weight 0.0", detail);
                char one[200];
                std::snprintf(one, sizeof one,
                              "%s: at weight 1 its free segments stand %.1f degrees from hanging on average (%.1f at most, %d of them); "
                              "at weight 0 %.1f degrees; ",
                              bend, static_cast<double>(w1.floatMean), static_cast<double>(w1.floatMost), w1.floatCount,
                              static_cast<double>(w0.floatMean));
                floats += one;
                hangs = hangs && w1.floatCount >= 20 && w1.floatMean <= 12.0f;
                rests = rests && clean(w1, 900) && clean(w0, 900);
                keeps = keeps && w0.floatMean >= 40.0f;
            }
            check(hangs,
                  "THE HANG: long hair on a head bent far back, far forward and to the side falls until it hangs (its free segments "
                  "within 12 degrees of hanging on average): it does not stand out in the air with the head's tilt",
                  floats + detail);
            // (Not "within so far of its style": carried with a head bent that far, the style lies
            // through the shoulders and the back, and the body keeps it out.)
            check(keeps, "... and at weight 0 it keeps its style with the head, tilt and all (more than 40 degrees from hanging)",
                  floats + detail);
            check(rests, "... and comes to rest, out of the head and the body", floats + detail);
        }
    }

    section("settled (a pose loaded, an undo): the hair stays where the settle left it");
    {
        int         drifted = 0, awake = 0, dirty = 0, count = 0, apart = 0, longest = 0;
        float       worstDrift = 0.0f, worstApart = 0.0f;
        int         latest = -1;
        std::string worstName, latestName, dirtyName, apartName, longestName;
        for (const Scenario& s : settleScenarios()) {
            const Result r = run(s, false);
            // (Where the hair comes to rest by itself, from rigid, in the scenario's 600 ticks: what
            // the settle stands for.)
            Scenario unsettled = s;
            unsettled.settled = false;
            unsettled.ticks = 600;
            const Result natural = run(unsettled, false);
            float off = 0.0f;
            for (std::size_t g = 0; g < r.settledAt.size() && g < natural.end.size(); ++g) {
                for (std::size_t n = 0; n < r.settledAt[g].size() && n < natural.end[g].size(); ++n) {
                    off = std::max(off, glm::length(r.settledAt[g][n] - natural.end[g][n]));
                }
            }
            if (off > worstApart) {
                worstApart = off;
                apartName = s.name;
            }
            apart += off > 0.02f ? 1 : 0;
            if (r.settleTicks > longest) {
                longest = r.settleTicks;
                longestName = s.name;
            }
            ++count;
            if (r.fromSettle > worstDrift) {
                worstDrift = r.fromSettle;
                worstName = s.name;
            }
            if (r.lastMoving > latest) {
                latest = r.lastMoving;
                latestName = s.name;
            }
            drifted += r.fromSettle > 0.002f ? 1 : 0;
            awake += r.lastMoving >= 30 ? 1 : 0;
            if (!(r.floorWorst <= 0.002f && r.headWorst <= 0.002f && r.bodyWorst <= 0.003f)) {
                ++dirty;
                dirtyName = s.name;
            }
        }
        char detail[720];
        std::snprintf(detail, sizeof detail,
                      "%d settled runs of 240 ticks; the furthest a node went from where the settle left it %.2f mm (%s); the last tick "
                      "the hair moved %d (%s); %d runs with a node in the floor, the head or the body%s%s; the settle took %d ticks at "
                      "most (%s); where it rests %.1f mm at most from where the hair comes to rest by itself (%s)",
                      count, static_cast<double>(worstDrift * 1000.0f), worstName.c_str(), latest, latestName.empty() ? "none" : latestName.c_str(),
                      dirty, dirty > 0 ? ", e.g. " : "", dirtyName.c_str(), longest, longestName.c_str(), static_cast<double>(worstApart * 1000.0f),
                      apartName.c_str());
        check(drifted == 0, "settled standing, on her back and on her side, at every hold and weight and at sway 0 and 2, no node goes 2 mm from "
                            "where the settle left it",
              detail);
        check(awake == 0, "... and the hair moves for under half a second after it", detail);
        check(dirty == 0, "... with nothing in the floor, the head or the body", detail);
        check(apart == 0, "... and it rests within 2 cm of where the hair comes to rest by itself, every node", detail);
        // The damping coming to rest is the nodes' the body or the floor holds (kRestFrom's note):
        // raised for the nodes in free air too, the hair still falling into place falls slower and
        // the longest settle takes 242 ticks (195 as built; measured 2026-12-19 with the head's
        // margin at most 2.5 cm — 218 and 177 at 4 cm).
        // (307 since the air's drag grows with speed, 2026-12-19 — the limp hair of a style hold
        // of 0 sliding into place on the floor, motion nothing drives; 337 with the drag on what
        // falls too, POSESTUDIO_HAIR_AIR_DRAG_ALL.)
        check(longest <= 325, "... and no settle takes over 325 ticks (what still falls into place falls at its own pace)", detail);
    }

    section("two skins: a slot narrower than the margins, and a push that flickers");
    for (const float hold : {1.0f, 0.0f}) {
        const int     ticks = 600;
        const SkinRun r = runSlot(hold, ticks);
        char          detail[160];
        std::snprintf(detail, sizeof detail, "last moving tick %d of %d, deepest in the walls %.1f mm, asleep %d", r.lastMoving, ticks,
                      static_cast<double>(r.deepest * 1000.0f), r.asleep);
        const std::string name = "a slot closing on a lock, hold " + std::to_string(hold).substr(0, 3);
        check(r.lastMoving < ticks - 60, name + ": comes to rest", detail);
        check(r.deepest <= 0.001f, name + ": nothing in the walls", detail);
    }
    for (const float hold : {1.0f, 0.0f}) {
        const int     ticks = 600;
        const SkinRun r = runFlicker(hold, 0.04f, ticks);
        char          detail[160];
        std::snprintf(detail, sizeof detail, "last moving tick %d of %d, deepest in the skin %.1f mm, asleep %d", r.lastMoving, ticks,
                      static_cast<double>(r.deepest * 1000.0f), r.asleep);
        const std::string name = "a lock on a skin whose push flickers, hold " + std::to_string(hold).substr(0, 3);
        check(r.lastMoving < ticks - 60, name + ": comes to rest", detail);
        check(r.deepest <= 0.001f, name + ": nothing in the skin", detail);
    }

    section("the hair comes to rest, out of the floor, the head and the body");
    for (const Scenario& s : scenarios()) {
        const Result r = run(s, false);
        char         detail[280];
        std::snprintf(detail, sizeof detail,
                      "last moving tick %d of %d, %.4f m/s at the end, floor %.1f mm, head %.1f mm, body %.1f mm, from rest %.1f mm, cards in the floor %.1f mm",
                      r.lastMoving, s.ticks, static_cast<double>(r.travelEnd), static_cast<double>(r.floorWorst * 1000.0f),
                      static_cast<double>(r.headWorst * 1000.0f), static_cast<double>(r.bodyWorst * 1000.0f),
                      static_cast<double>(r.fromRest * 1000.0f), static_cast<double>(r.cardsWorst * 1000.0f));
        check(r.lastMoving < s.ticks - 60, s.name + ": comes to rest", detail);
        check(r.floorWorst <= 0.002f && r.headWorst <= 0.002f && r.bodyWorst <= 0.003f, s.name + ": nothing in the floor, the head or the body",
              detail);
        check(r.cardsWorst <= 0.002f, s.name + ": no card's edge in the floor", detail);
        if (s.name == "on her back, hold 1.0") {
            // (37 ticks since the hair hangs — THE HANG: what a lying head no longer holds up falls
            // straight to the floor; 50 with the air's growing drag on what falls too —
            // Settings::airDrag's note, POSESTUDIO_HAIR_AIR_DRAG_ALL: slow motion — and 23 with
            // none. Before the hang: 105, 127 and 78, against a gate of 116.)
            check(r.lastMoving <= 44, "on her back: what falls into place falls at its own pace (the hair lies still within 44 ticks)", detail);
        }
        if (s.name == "standing") {
            check(r.fromRest < 0.005f, "standing: the hair stands as modelled", detail);
        }
    }
    return checktool::finish();
}
