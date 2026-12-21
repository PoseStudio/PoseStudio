// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairbuild.cpp
 * @brief THE HAIR, BUILT (hair.h's steps 2-4): the cards every hair zone holds (haircards.cpp)
 *        grouped into LOCKS, a GUIDE chain per lock with what of it is HELD to the head, and
 *        where each vertex of a card goes along its guide (THE BINDING), with each node's SPREAD
 *        across the lock. Qt-free (std + GLM).
 *
 * buildGuides is an ORCHESTRATOR over the steps, in this order:
 *   craniumOf      the head's skin above the ears: what holds a guide's root;
 *   readCards      1. every zone's cards (zoneCards), and which end of each zone's cards is the root;
 *   groupLocks     2. the cards grouped by their whole shape: k-means over their places at fixed
 *                     lengths along them, from farthest-point starts (the same every run);
 *   makeGuide      3. a lock's guide: its cards averaged by arc length (lockCentreline), smoothed
 *                     (smoothGuide), made to FLOW — smoothed along its own length over a few
 *                     centimetres and resampled a node every 2 cm along it (flowGuide) — held from
 *                     the root while it lies on the cranium (holdOnCranium); addGuide numbers a
 *                     free guide's joints;
 *   bindCards      4. each vertex of a free lock's card placed along its guide where its card
 *                     lies (placeAlong, placeOf) and bound to the segment there (bindingAt), its
 *                     offset across the lock gathered into its node's spread (acrossLock); a card
 *                     of a lock held whole rides the head (bindToHead); finishSpread keeps each
 *                     node's extreme offsets.
 */

#include "hairbuild.h"
#include "hairbuild_detail.h"

#include "envlever.h"
#include "smoothstep.h" // smooth01

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace pose::hair {

namespace {

using detail::Card;
using detail::PointGrid;
using detail::acrossLock;
using detail::addGuide;
using detail::bindingAt;
using detail::holdOnCranium;
using detail::nearestOnGuide;
using detail::noSpread;
using detail::placeAt;
using detail::SpreadAt;
using detail::SpreadDirections;

// --- The A/B levers (util/envlever.h reads them: each is the behaviour before the rule it names) --

/// A guide as long as its lock's TYPICAL card (85 of a hundred), as before 2026-12-17
/// (POSESTUDIO_HAIR_GUIDE_TYPICAL): the longer cards ran on past its tip, rigid with the last
/// segment, and pointing down went through the floor by what they ran on.
const bool kGuideTypical = pose::envSet("POSESTUDIO_HAIR_GUIDE_TYPICAL");
/// What a card runs on past its guide's tip is no part of the tip's spread, as before 2026-12-17
/// (POSESTUDIO_HAIR_TIP_FLAT).
const bool kTipFlat = pose::envSet("POSESTUDIO_HAIR_TIP_FLAT");
/// Each vertex bound at its card's own arc length, as before 2026-12-17
/// (POSESTUDIO_HAIR_BIND_BY_ARC): a wavy card's length runs ahead of its lock's, a card that grows
/// lower on the head starts behind it, and either rode a part of its lock it does not lie on.
const bool kBindByArc = pose::envSet("POSESTUDIO_HAIR_BIND_BY_ARC");
/// The guide as its cards average, as before 2026-12-19 (POSESTUDIO_HAIR_GUIDE_AS_AVERAGED): no
/// flow (flowGuide) — a curly lock's guide follows its curls at a node every 2 cm of card, zig-zags
/// with segments down to 2 mm and turns of up to 143 degrees as modelled, and the cards hung on
/// those segments swing and fold where it bends.
const bool kGuideAsAveraged = pose::envSet("POSESTUDIO_HAIR_GUIDE_AS_AVERAGED");
/// The flow as one Gaussian, as first built that day (POSESTUDIO_HAIR_FLOW_SHRINKS): smoothed so,
/// a guide that wraps the head is drawn in toward the skull by sigma^2 / 2R — 3.4 mm round a skull
/// of 9 cm, 7 mm round the nape — and a lock whose styled place then lies in the skin was held
/// there, half pushed out by the skin field's rim, at a weight of 0.
const bool kFlowShrinks = pose::envSet("POSESTUDIO_HAIR_FLOW_SHRINKS");
/// A vertex bound to its segment and ONE neighbour by straight ramps, as before 2026-12-19
/// (POSESTUDIO_HAIR_BIND_TENT; bindingAt's note): a strand's direction breaks half way along every
/// segment of a lock that has bent — steps, a segment long, down the strand.
const bool kBindTent = pose::envSet("POSESTUDIO_HAIR_BIND_TENT");
/// The locks grouped by their cards' first 30 cm alone, as before 2026-12-19
/// (POSESTUDIO_HAIR_LOCKS_NEAR_ONLY; kFeatureFarS's note): on a long hairstyle a lock of cards from
/// both sides of a shoulder had a guide with 15 nodes in the shoulder as modelled, up to 48 mm deep
/// (nodes the collision lets stay as deep as they are modelled), and cards standing 18 cm off it.
const bool kLocksNearOnly = pose::envSet("POSESTUDIO_HAIR_LOCKS_NEAR_ONLY");

// --- The numbers ---------------------------------------------------------------------------------

/// The lock features (step 2): a card's places at these lengths from its root (the root twice: where
/// a lock grows from weighs most), carried on straight past a short card's tip.
constexpr float kFeatureS[] = {0.0f, 0.0f, 0.03f, 0.06f, 0.10f, 0.15f, 0.22f, 0.30f};
constexpr int   kFeatureCount = static_cast<int>(sizeof(kFeatureS) / sizeof(kFeatureS[0]));
/// ... and, in hair long enough to reach them, at these lengths too — where a shorter card is at its
/// TIP (not carried on: over that distance its direction would outweigh its place). Long hair parts
/// at the shoulders, some 30 to 40 cm from where it grows: compared over their first 30 cm alone,
/// cards that lie together that far and then run down in FRONT of a shoulder and BEHIND it were one
/// lock, whose guide — their mean — ran through the shoulder (kLocksNearOnly's note).
constexpr float kFeatureFarS[] = {0.40f, 0.52f};
constexpr int   kFeatureFarCount = static_cast<int>(sizeof(kFeatureFarS) / sizeof(kFeatureFarS[0]));

/// Over how much of its length before its end a card's say in its lock's centreline fades (m), and
/// how many passes of smoothing the centreline takes (step 3).
constexpr float kCardEndFade = 0.04f;
constexpr int   kGuideSmoothPasses = 2;
/// THE FLOW (step 3): the length along a guide over which its line is smoothed (m, the Gaussian's
/// sigma, scaled to the figure) — longer than a curl, so that a curly lock's guide is the path the
/// lock takes and its curls are its cards' to carry. (Averaged card by card at equal arc length, a
/// test figure's frizzy locks had guides whose segments ran from 2 to 20 mm, median 16, with turns of
/// up to 143 degrees as modelled: a few millimetres of motion turned a 6 mm segment 84 degrees, and
/// the cards hung on it, standing up to 6 cm off the guide, folded over themselves in steps.)
constexpr float kGuideFlow = 0.025f;

// --- The cranium, and step 1: the cards ------------------------------------------------------------

/// THE CRANIUM: the head's skin above the ears — above 0.45 of the way from the head's joint to the
/// top of its skin. Hair held there rides the head; hair beside the face and over the nape hangs
/// (hair.h, step 3).
std::vector<glm::vec3> craniumOf(const BuildInput& in) {
    float top = std::numeric_limits<float>::lowest();
    for (const glm::vec3& p : in.headSkin) {
        top = std::max(top, p.y);
    }
    const float            cut = in.headJoint.y + 0.45f * (top - in.headJoint.y);
    std::vector<glm::vec3> craniumPoints;
    for (const glm::vec3& p : in.headSkin) {
        if (p.y > cut) {
            craniumPoints.push_back(p);
        }
    }
    return craniumPoints;
}

/// 1. Every zone's CARDS (haircards.cpp's zoneCards), in zone order: each zone's bindings sized to
/// its vertices on the way, and which end of its cards is the root recorded (Build::rootAtMin, and
/// the cards that chose the other end themselves: Build::rootsOwn).
std::vector<Card> readCards(const BuildInput& in, const PointGrid& head, Build& out) {
    std::vector<Card> cards;
    for (std::size_t m = 0; m < in.meshes.size(); ++m) {
        const MeshIn& mesh = in.meshes[m];
        out.bindings[m].resize(mesh.positions != nullptr ? mesh.positions->size() : 0);
        if (mesh.bones != nullptr) {
            continue; // (a chain zone: the chains' step binds it)
        }
        std::vector<Card> strips;
        bool              rootAtMin = true;
        int               ownRoots = 0;
        if (!detail::zoneCards(mesh, static_cast<int>(m), &head, strips, rootAtMin, &ownRoots)) {
            continue;
        }
        out.rootAtMin[m] = rootAtMin ? 1 : 0;
        out.rootsOwn += ownRoots;
        for (Card& c : strips) {
            cards.push_back(std::move(c));
        }
    }
    return cards;
}

// --- Step 2: the locks ------------------------------------------------------------------------------

/// The cards grouped into locks.
struct Locks {
    std::size_t      count = 0; ///< How many locks were sought (a lock may end with no card).
    std::vector<int> of;        ///< Per card: its lock.
};

/// 2. LOCKS: k-means over the cards' whole shapes (their places along their length: kFeatureS, and
/// kFeatureFarS in long hair), a
/// lock per eight cards (6 to 120), from farthest-point starts so that a run is the same every time.
Locks groupLocks(const std::vector<Card>& cards, float scale) {
    // A card's FEATURE: its places at these lengths along it (kFeatureS and kFeatureFarS, scaled to the
    // figure), x y z each — two cards are near when they lie together from root to tip.
    // (The far lengths: as many as the hair's longest card reaches.)
    float longest = 0.0f;
    for (const Card& card : cards) {
        longest = std::max(longest, card.length());
    }
    int farCount = 0; // (`far` and `near` are a Windows header's words.)
    while (!kLocksNearOnly && farCount < kFeatureFarCount && kFeatureFarS[farCount] * scale <= longest) {
        ++farCount;
    }
    const int          features = kFeatureCount + farCount;
    const std::size_t  dims = static_cast<std::size_t>(features) * 3;
    std::vector<float> feature(cards.size() * dims);
    for (std::size_t c = 0; c < cards.size(); ++c) {
        for (int f = 0; f < features; ++f) {
            const bool      isNear = f < kFeatureCount;
            const glm::vec3 p = placeAt(cards[c].line, cards[c].lineS, (isNear ? kFeatureS[f] : kFeatureFarS[f - kFeatureCount]) * scale, isNear);
            feature[c * dims + static_cast<std::size_t>(f) * 3 + 0] = p.x;
            feature[c * dims + static_cast<std::size_t>(f) * 3 + 1] = p.y;
            feature[c * dims + static_cast<std::size_t>(f) * 3 + 2] = p.z;
        }
    }
    const auto distance2 = [&](std::size_t c, const float* centre) {
        float d = 0.0f;
        for (std::size_t k = 0; k < dims; ++k) {
            const float e = feature[c * dims + k] - centre[k];
            d += e * e;
        }
        return d;
    };
    Locks locks;
    locks.count = std::min(cards.size(), static_cast<std::size_t>(std::clamp(static_cast<int>(cards.size()) / 8, 6, 120)));
    std::vector<float> centres(locks.count * dims);
    {
        // Farthest-point starts, from the card nearest the mean (the same every run).
        std::vector<float> mean(dims, 0.0f);
        for (std::size_t c = 0; c < cards.size(); ++c) {
            for (std::size_t k = 0; k < dims; ++k) {
                mean[k] += feature[c * dims + k];
            }
        }
        for (float& v : mean) {
            v /= static_cast<float>(cards.size());
        }
        std::size_t first = 0;
        float       best = std::numeric_limits<float>::max();
        for (std::size_t c = 0; c < cards.size(); ++c) {
            const float d = distance2(c, mean.data());
            if (d < best) {
                best = d;
                first = c;
            }
        }
        std::vector<float> nearestStart(cards.size(), std::numeric_limits<float>::max());
        std::size_t        pick = first;
        for (std::size_t l = 0; l < locks.count; ++l) {
            std::copy_n(&feature[pick * dims], dims, &centres[l * dims]);
            float farthest = -1.0f;
            for (std::size_t c = 0; c < cards.size(); ++c) {
                nearestStart[c] = std::min(nearestStart[c], distance2(c, &centres[l * dims]));
                if (nearestStart[c] > farthest) {
                    farthest = nearestStart[c];
                    pick = c;
                }
            }
        }
    }
    // Up to twenty rounds of Lloyd's: each card to its nearest centre, then each centre to the mean
    // of its cards (a centre left with no card keeps its place, and its lock stays empty). A round
    // that moves no card ends them: the centres are that grouping's means already, and every round
    // after it would find the same.
    locks.of.assign(cards.size(), 0);
    std::vector<int>   before;
    std::vector<float> sum(locks.count * dims);
    std::vector<int>   count(locks.count);
    for (int iteration = 0; iteration < 20; ++iteration) {
        before = locks.of;
        for (std::size_t c = 0; c < cards.size(); ++c) {
            float best = std::numeric_limits<float>::max();
            for (std::size_t l = 0; l < locks.count; ++l) {
                const float d = distance2(c, &centres[l * dims]);
                if (d < best) {
                    best = d;
                    locks.of[c] = static_cast<int>(l);
                }
            }
        }
        if (iteration > 0 && locks.of == before) {
            break;
        }
        std::fill(sum.begin(), sum.end(), 0.0f);
        std::fill(count.begin(), count.end(), 0);
        for (std::size_t c = 0; c < cards.size(); ++c) {
            const std::size_t l = static_cast<std::size_t>(locks.of[c]);
            ++count[l];
            for (std::size_t k = 0; k < dims; ++k) {
                sum[l * dims + k] += feature[c * dims + k];
            }
        }
        for (std::size_t l = 0; l < locks.count; ++l) {
            if (count[l] > 0) {
                for (std::size_t k = 0; k < dims; ++k) {
                    centres[l * dims + k] = sum[l * dims + k] / static_cast<float>(count[l]);
                }
            }
        }
    }
    return locks;
}

// --- Step 3: the guides -----------------------------------------------------------------------------

/// A lock's centreline at @p nodes nodes @p spacing apart: each node the mean of the lock's cards
/// @p members at its arc length — a card's say fading over the last @p fade of it, so that the guide
/// does not jump where a card ends (near the tip, where few cards are left, it zig-zagged by a
/// centimetre from node to node). (The mean of the cards' STEPS from node to node, begun at their
/// roots' mean, was built 2026-12-19 for a lock whose guide crosses a shoulder, and is not kept: it
/// crossed as before — such a lock's cards lie on both sides of the shoulder, groupLocks' note.)
std::vector<glm::vec3> lockCentreline(const std::vector<Card>& cards, const std::vector<int>& members, float spacing, int nodes, float fade) {
    std::vector<glm::vec3> rest;
    for (int n = 0; n < nodes; ++n) {
        const float s = spacing * static_cast<float>(n);
        glm::vec3   sum(0.0f);
        float       weight = 0.0f;
        for (const int c : members) {
            const Card& card = cards[static_cast<std::size_t>(c)];
            const float w = smooth01(0.0f, fade, card.length() - s + 0.25f * fade);
            if (w > 0.0f) {
                sum += w * placeAt(card.line, card.lineS, s, false);
                weight += w;
            }
        }
        if (weight < 1.0e-4f) {
            sum = glm::vec3(0.0f);
            weight = 0.0f;
            for (const int c : members) {
                const Card& card = cards[static_cast<std::size_t>(c)];
                sum += placeAt(card.line, card.lineS, s, false);
                weight += 1.0f;
            }
        }
        rest.push_back(sum / weight);
    }
    return rest;
}

/// Two passes of smoothing along the lock past its first segment (the tip pulled toward the line
/// the lock comes in on): a centreline, not the lock's every card.
void smoothGuide(std::vector<glm::vec3>& rest) {
    for (int pass = 0; pass < kGuideSmoothPasses && rest.size() >= 3; ++pass) {
        std::vector<glm::vec3> smoothed = rest;
        for (std::size_t n = 2; n + 1 < rest.size(); ++n) {
            smoothed[n] = 0.25f * rest[n - 1] + 0.5f * rest[n] + 0.25f * rest[n + 1];
        }
        const std::size_t last = rest.size() - 1;
        smoothed[last] = 0.5f * rest[last] + 0.5f * (2.0f * rest[last - 1] - rest[last - 2]);
        rest.swap(smoothed);
    }
}


/// THE FLOW: the centreline @p rest smoothed along its own length — a Gaussian of @p sigma (m) over
/// its arc length, each end held where it is (the line continued past it by its point reflection,
/// which leaves the end and the way the line leaves it as they were) — and resampled a node every
/// @p spacing or a little less along it (@p used: the spacing taken). A guide that turns as its
/// lock does, in segments of one length: the curls are what its cards carry (kGuideFlow's note).
/// TWICE, as a statistician "twices" a smoother: the line smoothed (G), the result smoothed again
/// (G G), and the guide 2 G - G G — which takes the curls out as the Gaussian does (to a twentieth
/// of their swing at a pitch of 6 cm, against a thirtieth) and leaves the lock's larger turns
/// where they are: a Gaussian alone draws a curve in toward its centre by sigma^2 / 2R (a guide
/// round the skull sank 3.4 mm into it, round the nape 7), twiced by under a tenth of that.
std::vector<glm::vec3> flowGuide(const std::vector<glm::vec3>& rest, float spacing, float sigma, float& used) {
    used = spacing;
    if (rest.size() < 3 || !(sigma > 0.0f) || !(spacing > 0.0f)) {
        return rest;
    }
    std::vector<float> s(rest.size(), 0.0f);
    for (std::size_t n = 1; n < rest.size(); ++n) {
        s[n] = s[n - 1] + glm::length(rest[n] - rest[n - 1]);
    }
    const float length = s.back();
    if (length < 1.0e-5f) {
        return rest;
    }
    // The line at a fine step (a quarter of the spacing at most), then smoothed.
    const int              steps = std::max(2, static_cast<int>(std::ceil(length / (0.25f * spacing))));
    const float            step = length / static_cast<float>(steps);
    std::vector<glm::vec3> fine(static_cast<std::size_t>(steps) + 1);
    for (int i = 0; i <= steps; ++i) {
        fine[static_cast<std::size_t>(i)] = placeAt(rest, s, step * static_cast<float>(i), false);
    }
    const float        sigmaSteps = sigma / step;
    const int          reach = std::min(steps, static_cast<int>(std::ceil(3.0f * sigmaSteps)));
    std::vector<float> w(static_cast<std::size_t>(reach) + 1);
    for (int k = 0; k <= reach; ++k) {
        w[static_cast<std::size_t>(k)] = std::exp(-0.5f * static_cast<float>(k * k) / (sigmaSteps * sigmaSteps));
    }
    // (One pass of the Gaussian over a line @p in of the fine steps, its ends held by their point
    // reflections.)
    const auto gaussian = [&](const std::vector<glm::vec3>& in) {
        const auto at = [&](int j) {
            if (j < 0) {
                return 2.0f * in.front() - in[static_cast<std::size_t>(-j)];
            }
            if (j > steps) {
                return 2.0f * in.back() - in[static_cast<std::size_t>(2 * steps - j)];
            }
            return in[static_cast<std::size_t>(j)];
        };
        std::vector<glm::vec3> out(in.size());
        for (int i = 0; i <= steps; ++i) {
            glm::vec3 sum(0.0f);
            float     weight = 0.0f;
            for (int k = -reach; k <= reach; ++k) {
                const float wk = w[static_cast<std::size_t>(std::abs(k))];
                sum += wk * at(i + k);
                weight += wk;
            }
            out[static_cast<std::size_t>(i)] = sum / weight;
        }
        return out;
    };
    std::vector<glm::vec3> smooth = gaussian(fine);
    if (!kFlowShrinks) {
        const std::vector<glm::vec3> twice = gaussian(smooth);
        for (std::size_t i = 0; i < smooth.size(); ++i) {
            smooth[i] = 2.0f * smooth[i] - twice[i];
        }
    }
    std::vector<float> smoothS(fine.size(), 0.0f);
    for (std::size_t i = 1; i < smooth.size(); ++i) {
        smoothS[i] = smoothS[i - 1] + glm::length(smooth[i] - smooth[i - 1]);
    }
    // A node every spacing (or a little less) along the smoothed line.
    const float smoothLength = smoothS.back();
    const int   nodes = std::max(2, static_cast<int>(std::ceil(smoothLength / spacing - 1.0e-4f)) + 1);
    used = smoothLength / static_cast<float>(nodes - 1);
    std::vector<glm::vec3> out(static_cast<std::size_t>(nodes));
    for (int n = 0; n < nodes; ++n) {
        out[static_cast<std::size_t>(n)] = placeAt(smooth, smoothS, used * static_cast<float>(n), false);
    }
    return out;
}

/// THE REACH: the guide @p rest (nodes @p used apart) carried on straight past its tip as far as any
/// of the lock's cards @p members lies beyond it — the furthest point of their centrelines whose
/// nearest place on the guide is past its last node — and resampled a node every @p spacing or a
/// little less (@p used: the spacing taken). A card that runs on past its guide's tip is carried
/// rigidly by the last segment, standing out stiff; a lock's longest cards (its lowest-rooted, its
/// curliest) end past the tip of their average. (A test zone's staggered lock had a card 18 mm past
/// its guide's tip, with the guide as long as its longest card by arc length — the rule as built.)
void reachCards(std::vector<glm::vec3>& rest, const std::vector<Card>& cards, const std::vector<int>& members, float spacing, float& used) {
    if (rest.size() < 2) {
        return;
    }
    const int       segments = static_cast<int>(rest.size()) - 1;
    const glm::vec3 last = rest.back() - rest[rest.size() - 2];
    const float     lastLen = glm::length(last);
    if (lastLen < 1.0e-6f) {
        return;
    }
    float past = 0.0f;
    for (const int c : members) {
        for (const glm::vec3& p : cards[static_cast<std::size_t>(c)].line) {
            const float q = nearestOnGuide(rest, p, 0.0f, static_cast<float>(segments));
            past = std::max(past, (q - static_cast<float>(segments)) * lastLen);
        }
    }
    if (past < 0.1f * spacing) {
        return;
    }
    // The line with its straight run on, resampled.
    std::vector<glm::vec3> line = rest;
    line.push_back(rest.back() + last * (past / lastLen));
    std::vector<float> s(line.size(), 0.0f);
    for (std::size_t n = 1; n < line.size(); ++n) {
        s[n] = s[n - 1] + glm::length(line[n] - line[n - 1]);
    }
    const int nodes = std::max(2, static_cast<int>(std::ceil(s.back() / spacing - 1.0e-4f)) + 1);
    used = s.back() / static_cast<float>(nodes - 1);
    rest.resize(static_cast<std::size_t>(nodes));
    for (int n = 0; n < nodes; ++n) {
        rest[static_cast<std::size_t>(n)] = placeAt(line, s, used * static_cast<float>(n), false);
    }
}

/// 3. The GUIDE of the lock whose cards are @p members: its centreline (lockCentreline, a node every
/// @p spacing or a little less), smoothed (smoothGuide), made to flow (flowGuide) and to reach as far
/// as its cards do (reachCards), and what of it is held (holdOnCranium).
/// @p length: how long it is (m) — as long as the lock's longest card.
Guide makeGuide(const std::vector<Card>& cards, const std::vector<int>& members, float spacing, float scale, const PointGrid& cranium,
                float& length) {
    std::vector<float> lengths;
    for (const int c : members) {
        lengths.push_back(cards[static_cast<std::size_t>(c)].length());
    }
    std::sort(lengths.begin(), lengths.end());
    // The lock's TYPICAL length (as long as 85 of a hundred of its cards: what says whether it is
    // held whole), and the guide's: as long as its longest card, so that no card runs on past the
    // guide's tip (rigidly, with the last segment: a test figure's locks had cards 2 to 12 cm longer
    // than their guide, standing out stiff and pointing into the floor).
    const float typical = lengths[std::min(lengths.size() - 1, static_cast<std::size_t>(std::ceil(0.85 * static_cast<double>(lengths.size()))) - 1)];
    length = kGuideTypical ? typical : lengths.back();
    const int nodes = std::max(2, static_cast<int>(std::ceil(length / spacing)) + 1);
    Guide     g;
    g.spacing = length / static_cast<float>(nodes - 1);
    g.cards = members;
    g.rest = lockCentreline(cards, members, g.spacing, nodes, kCardEndFade * scale);
    smoothGuide(g.rest);
    if (!kGuideAsAveraged) {
        g.rest = flowGuide(g.rest, spacing, kGuideFlow * scale, g.spacing);
        reachCards(g.rest, cards, members, spacing, g.spacing);
    }
    holdOnCranium(g, typical, scale, cranium);
    return g;
}


// --- Step 4: the binding, and each node's spread ----------------------------------------------------




/// Where along guide @p g each point of @p card's centerline lies, in nodes (2.5 is half way from
/// node 2 to node 3): the nearest place on the guide, searched from where the point before it lay,
/// a little back and on by up to twice the card's own step (a card does not run back up its lock,
/// nor jump to another turn of it). (kBindByArc: at the point's own arc length.) For a point that
/// stands OFF the guide the nearest place stands still outside each node's turn and jumps inside
/// it, by the point's distance times the turn — a millimetre or two on a guide that flows
/// (flowGuide: turns of a few degrees), a hundredth of a node on the hair check's locks; a
/// reading continuous across the nodes was built and measured no better, and is not kept.
std::vector<float> placeAlong(const Card& card, const Guide& g) {
    const int          segments = static_cast<int>(g.rest.size()) - 1;
    std::vector<float> placed(card.line.size(), 0.0f);
    for (std::size_t j = 0; j < card.line.size(); ++j) {
        if (kBindByArc) {
            placed[j] = card.lineS[j] / g.spacing;
        } else if (j == 0) {
            placed[j] = nearestOnGuide(g.rest, card.line[j], 0.0f, static_cast<float>(segments));
        } else {
            const float step = (card.lineS[j] - card.lineS[j - 1]) / g.spacing;
            placed[j] = nearestOnGuide(g.rest, card.line[j], placed[j - 1] - 0.5f, placed[j - 1] + 2.0f * step + 1.0f);
        }
    }
    return placed;
}

/// Where along its guide (in nodes) a vertex @p vs metres along its card lies: between the places
/// of the two points of the card's centerline about it (@p placed, from placeAlong).
float placeOf(const Card& card, const std::vector<float>& placed, float vs) {
    if (placed.size() == 1) {
        return placed.front();
    }
    const auto        it = std::upper_bound(card.lineS.begin(), card.lineS.end(), vs);
    const std::size_t j = std::min(placed.size() - 2, static_cast<std::size_t>(std::max<std::ptrdiff_t>(1, it - card.lineS.begin())) - 1);
    const float       span = card.lineS[j + 1] - card.lineS[j];
    const float       t = span > 1.0e-9f ? std::clamp((vs - card.lineS[j]) / span, 0.0f, 1.0f) : 0.0f;
    return placed[j] + t * (placed[j + 1] - placed[j]);
}



/// The cards of a lock held whole ride the head rigidly — short hair is the head's, whatever bones
/// the file weighted it to.
void bindToHead(const Card& card, std::vector<Binding>& bindings) {
    Binding b;
    b.joint[0] = kBindToHead;
    b.weight[0] = 1.0f;
    for (const int v : card.vertices) {
        bindings[static_cast<std::size_t>(v)] = b;
    }
}

/// Binds the vertices of @p card, a card of the FREE guide @p g, where its card lies along the
/// guide (@p bindings, per vertex of its zone), and gathers how far they stand across the lock into
/// its nodes' @p spread.
void bindCard(const Card& card, const Guide& g, const std::vector<glm::vec3>& positions, const SpreadDirections& dirs,
              std::vector<SpreadAt>& spread, std::vector<Binding>& bindings) {
    const int segments = static_cast<int>(g.rest.size()) - 1;
    if (spread.empty()) {
        spread.assign(g.rest.size(), noSpread());
    }
    const std::vector<float> placed = placeAlong(card, g);
    for (std::size_t k = 0; k < card.vertices.size(); ++k) {
        const float on = placeOf(card, placed, card.vertexS[k]);
        const float q = std::clamp(on, 0.0f, static_cast<float>(segments));
        const int   seg = std::min(static_cast<int>(q), segments - 1);
        const float f = q - static_cast<float>(seg);
        // Its node's spread: the furthest the lock's cards stand across it, along each direction.
        const glm::vec3 o = acrossLock(g, seg, f, on, segments, positions[static_cast<std::size_t>(card.vertices[k])]);
        SpreadAt&       at = spread[static_cast<std::size_t>(std::clamp(static_cast<int>(std::lround(q)), 0, segments))];
        for (int d = 0; d < kSpreadDirections; ++d) {
            const float along = glm::dot(o, dirs.d[d]);
            if (along > at.most[d]) {
                at.most[d] = along;
                at.point[d] = o;
            }
        }
        bindings[static_cast<std::size_t>(card.vertices[k])] = bindingAt(g, seg, f, segments);
    }
}

/// Each guide's Guide::spread from what its cards gathered: per node, the offsets that stand
/// furthest along the fixed directions (beyond a tenth of a millimetre), each once.
void finishSpread(const std::vector<std::vector<SpreadAt>>& spreadOf, Build& out) {
    for (std::size_t gi = 0; gi < out.guides.size(); ++gi) {
        Guide& g = out.guides[gi];
        g.spread.assign(g.rest.size(), {});
        if (gi >= spreadOf.size() || spreadOf[gi].empty()) {
            continue;
        }
        for (std::size_t n = 0; n < g.rest.size() && n < spreadOf[gi].size(); ++n) {
            for (int d = 0; d < kSpreadDirections; ++d) {
                const glm::vec3& point = spreadOf[gi][n].point[d];
                if (spreadOf[gi][n].most[d] > 1.0e-4f &&
                    std::find(g.spread[n].begin(), g.spread[n].end(), point) == g.spread[n].end()) {
                    g.spread[n].push_back(point);
                }
            }
        }
    }
}

/// 4. THE BINDING of every card: a card of a free lock follows its guide where it lies along it
/// (bindCard), a card of a lock held whole rides the head (bindToHead); how far its vertices stand
/// across the lock is gathered into @p spreadOf (per guide: buildGuides makes each node's SPREAD of
/// it, finishSpread; hairbuild.h's Guide::spread).
void bindCards(const BuildInput& in, const std::vector<Card>& cards, const Locks& locks, const std::vector<int>& guideOfLock,
               std::vector<std::vector<SpreadAt>>& spreadOf, Build& out) {
    const SpreadDirections dirs;
    for (std::size_t c = 0; c < cards.size(); ++c) {
        const int gi = guideOfLock[static_cast<std::size_t>(locks.of[c])];
        if (gi < 0) {
            continue;
        }
        const Guide&          g = out.guides[static_cast<std::size_t>(gi)];
        const Card&           card = cards[c];
        std::vector<Binding>& bindings = out.bindings[static_cast<std::size_t>(card.mesh)];
        if (!g.free()) {
            bindToHead(card, bindings);
            continue;
        }
        bindCard(card, g, *in.meshes[static_cast<std::size_t>(card.mesh)].positions, dirs, spreadOf[static_cast<std::size_t>(gi)], bindings);
    }
}

/// Steps 1-4, THE CARDS: every zone's cards (readCards), grouped into locks (groupLocks), a guide per
/// lock (makeGuide, addGuide), and each card's vertices bound (bindCards) — guides a node apart every
/// @p spacing, held where they lie on the @p cranium; what each guide's vertices stand across it
/// gathered into @p spreadOf (one per guide, in Build::guides' order).
void guidesFromCards(const BuildInput& in, const PointGrid& head, const PointGrid& cranium, float spacing, float scale,
                     std::vector<std::vector<SpreadAt>>& spreadOf, Build& out) {
    // 1. CARDS, zone by zone.
    const std::vector<Card> cards = readCards(in, head, out);
    out.cards = static_cast<int>(cards.size());
    if (cards.size() < 2) {
        return;
    }

    // 2. LOCKS: the cards grouped by their whole shapes.
    const Locks locks = groupLocks(cards, scale);

    // 3. THE GUIDES, a lock each, and what of each is held.
    std::vector<int> guideOfLock(locks.count, -1);
    for (std::size_t l = 0; l < locks.count; ++l) {
        std::vector<int> members;
        for (std::size_t c = 0; c < cards.size(); ++c) {
            if (locks.of[c] == static_cast<int>(l)) {
                members.push_back(static_cast<int>(c));
            }
        }
        if (members.empty()) {
            continue;
        }
        float length = 0.0f;
        Guide g = makeGuide(cards, members, spacing, scale, cranium, length);
        guideOfLock[l] = addGuide(std::move(g), length, out);
    }

    // 4. THE BINDING, and what each node's vertices stand across its guide.
    spreadOf.resize(out.guides.size());
    bindCards(in, cards, locks, guideOfLock, spreadOf, out);
}

} // namespace

// --- What the cards' steps and the chains' share (their words: hairbuild_detail.h) ----------------

namespace detail {

glm::vec3 placeAt(const std::vector<glm::vec3>& line, const std::vector<float>& lineS, float s, bool extrapolate) {
    if (line.size() == 1) {
        return line.front();
    }
    if (s >= lineS.back()) {
        if (!extrapolate) {
            return line.back();
        }
        const glm::vec3 d = line.back() - line[line.size() - 2];
        const float     l = glm::length(d);
        return line.back() + (l > 1.0e-9f ? d / l : glm::vec3(0.0f)) * (s - lineS.back());
    }
    if (s <= 0.0f) {
        return line.front();
    }
    const auto        it = std::upper_bound(lineS.begin(), lineS.end(), s);
    const std::size_t k = static_cast<std::size_t>(std::max<std::ptrdiff_t>(1, it - lineS.begin())) - 1;
    const float       span = lineS[k + 1] - lineS[k];
    const float       t = span > 1.0e-9f ? (s - lineS[k]) / span : 0.0f;
    return line[k] + t * (line[k + 1] - line[k]);
}

float nearestOnGuide(const std::vector<glm::vec3>& rest, const glm::vec3& p, float from, float to) {
    const int segments = static_cast<int>(rest.size()) - 1;
    if (segments < 1) {
        return 0.0f;
    }
    const int first = std::clamp(static_cast<int>(std::floor(from)), 0, segments - 1);
    const int last = std::clamp(static_cast<int>(std::floor(to)), first, segments - 1);
    float     best = std::numeric_limits<float>::max();
    float     q = static_cast<float>(first);
    for (int s = first; s <= last; ++s) {
        const glm::vec3& a = rest[static_cast<std::size_t>(s)];
        const glm::vec3  d = rest[static_cast<std::size_t>(s) + 1] - a;
        const float      len2 = glm::dot(d, d);
        float            f = len2 > 1.0e-18f ? glm::dot(p - a, d) / len2 : 0.0f;
        f = std::clamp(f, 0.0f, s == segments - 1 ? std::numeric_limits<float>::max() : 1.0f);
        const glm::vec3 off = p - (a + f * d);
        const float     dist2 = glm::dot(off, off);
        if (dist2 < best) {
            best = dist2;
            q = static_cast<float>(s) + f;
        }
    }
    return q;
}

void holdOnCranium(Guide& g, float typical, float scale, const PointGrid& cranium) {
    g.held.assign(g.rest.size(), 1.0f);
    if (typical >= 0.08f * scale) {
        for (std::size_t n = 1; n < g.rest.size(); ++n) {
            const float onSkull = 1.0f - smooth01(0.03f * scale, 0.05f * scale, cranium.nearest(g.rest[n], 0.12f * scale));
            g.held[n] = std::min(onSkull, g.held[n - 1]);
        }
    }
}

int addGuide(Guide&& g, float length, Build& out) {
    const bool anyFree = std::any_of(g.held.begin(), g.held.end(), [](float h) { return h < 0.999f; });
    if (anyFree) {
        g.firstJoint = out.jointCount;
        out.jointCount += static_cast<int>(g.rest.size()) - 1;
        out.freeNodes += static_cast<int>(std::count_if(g.held.begin(), g.held.end(), [](float h) { return h < 0.999f; }));
    } else {
        ++out.heldGuides;
    }
    out.longest = std::max(out.longest, length);
    out.guides.push_back(std::move(g));
    return static_cast<int>(out.guides.size()) - 1;
}

glm::vec3 acrossLock(const Guide& g, int seg, float f, float on, int segments, const glm::vec3& vertex) {
    const glm::vec3& a = g.rest[static_cast<std::size_t>(seg)];
    const glm::vec3& z = g.rest[static_cast<std::size_t>(seg) + 1];
    const glm::vec3  t = glm::length(z - a) > 1.0e-9f ? glm::normalize(z - a) : glm::vec3(0.0f, -1.0f, 0.0f);
    glm::vec3        o = vertex - glm::mix(a, z, f);
    const float      past = glm::dot(o, t);
    if (on <= static_cast<float>(segments) || past < 0.0f || kTipFlat) {
        o -= t * past;
    }
    return o;
}

namespace {

/// The binding by straight ramps (kBindTent, and what a chain's vertex has room for is its smooth
/// twin, bindingOfTwo): the segment's joint, and the nearer neighbour's by how near.
Binding bindingByRamps(const Guide& g, int seg, float f, int segments, bool smooth) {
    Binding b;
    b.joint[0] = g.firstJoint + seg;
    b.weight[0] = 1.0f;
    // (How much of the neighbour: a straight ramp from nothing half way along the segment to a half
    // at the node — or the raised cosine through the same two values, level at both.)
    const auto share = [smooth](float fromMiddle) {
        if (!smooth) {
            return fromMiddle;
        }
        const float s = std::sin(0.5f * 3.14159265f * fromMiddle);
        return s * s;
    };
    if (f < 0.5f && seg > 0) {
        b.joint[1] = g.firstJoint + seg - 1;
        b.weight[1] = share(0.5f - f);
        b.weight[0] = 1.0f - b.weight[1];
    } else if (f >= 0.5f && seg < segments - 1) {
        b.joint[1] = g.firstJoint + seg + 1;
        b.weight[1] = share(f - 0.5f);
        b.weight[0] = 1.0f - b.weight[1];
    }
    return b;
}

} // namespace

Binding bindingAt(const Guide& g, int seg, float f, int segments) {
    if (kBindTent) {
        return bindingByRamps(g, seg, f, segments, false);
    }
    // THE SMOOTH BLEND: the quadratic B-spline's three weights over the segment before, this one
    // and the next — a half and a half at a node, three quarters and an eighth each side half way
    // along — whose slope has no break anywhere along the guide. (By straight ramps — the segment
    // alone half way along it, half and half at a node — the blend was continuous and its SLOPE
    // was not: where a lock had bent, a strand's direction broke half way along every segment by
    // about the turn between the segments about it, and the strand stepped at the guide's spacing.)
    const float before = 0.5f * (1.0f - f) * (1.0f - f);
    const float after = 0.5f * f * f;
    Binding     b;
    int         slot = 0;
    b.joint[slot] = g.firstJoint + seg;
    b.weight[slot++] = 1.0f - before - after;
    // (Before the first segment is THE HEAD, which the root rides; past the last, the last itself
    // carried on — its share stays the segment's.)
    if (before > 0.0f) {
        b.joint[slot] = seg > 0 ? g.firstJoint + seg - 1 : kBindToHead;
        b.weight[slot++] = before;
    }
    if (after > 0.0f) {
        if (seg < segments - 1) {
            b.joint[slot] = g.firstJoint + seg + 1;
            b.weight[slot++] = after;
        } else {
            b.weight[0] += after;
        }
    }
    return b;
}

Binding bindingOfTwo(const Guide& g, int seg, float f, int segments) {
    return bindingByRamps(g, seg, f, segments, !kBindTent);
}

} // namespace detail

Build buildGuides(const BuildInput& in) {
    Build out;
    out.bindings.resize(in.meshes.size());
    out.rootAtMin.assign(in.meshes.size(), -1);
    if (in.headSkin.empty()) {
        return out;
    }
    const float                        scale = std::max(0.25f, in.sizeScale);
    const float                        spacing = 0.02f * scale;
    const PointGrid                    head(in.headSkin, 0.01f);
    const std::vector<glm::vec3>       craniumPoints = craniumOf(in);
    const PointGrid                    cranium(craniumPoints, 0.01f);
    std::vector<std::vector<SpreadAt>> spreadOf;

    // 1-4. THE CARDS: locks of cards, a guide each.
    guidesFromCards(in, head, cranium, spacing, scale, spreadOf, out);

    // 5. THE CHAINS a file hangs hair from, a guide each (hairchains.cpp).
    detail::guidesFromChains(in, spacing, scale, cranium, spreadOf, out);

    // Each node's spread, from what its vertices gathered.
    finishSpread(spreadOf, out);
    return out;
}

} // namespace pose::hair
