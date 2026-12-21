// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairsim.cpp
 * @brief THE HAIR, MOVING — the Sim's life: the guides taken in (setup), the style hold's
 *        stiffness, sleep and waking, the hair carried with the head between steps (transport), a
 *        TICK (step), and the hair put rigid with the head or at rest under it (rigid, settle).
 *        Qt-free (std + GLM).
 *
 * A TICK (step), in order:
 *   1. the style hold's stiffnesses (only when the hold changed) and the floor as a unit plane;
 *   2. anything that moved the head or turned the world's down wakes the hair;
 *   3. THE FLOOR'S LINE under each node for the tick (floorLine: kReachBand's note);
 *   4. the substeps (hairsubstep.cpp), an even count of at most 1/240 s each, with the head
 *      interpolated across the tick — a node in free air damped as light hair is, on its speed
 *      against the head's motion (Settings::airDamping), one the body or the floor holds lightly —
 *      and the damping of the nodes the body or the floor holds, and the free nodes' drag, raised
 *      once the hair has lain still a while (kRestFrom's note);
 *   5. the joints from where the nodes went (hairframes.cpp's writeJoints);
 *   6. what moved over the tick, and SLEEP for the guides that have lain quiet or still (measureTick).
 */

#include "hairsim.h"
#include "hairsim_detail.h"

#include "envlever.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>

namespace pose::hair {

using namespace detail; // (the motion's constants and helpers: hairsim_detail.h)

namespace {

// --- The A/B levers (util/envlever.h reads them: each is the behaviour before the rule it names) --

/// No sleep: every guide simulated at every tick (POSESTUDIO_HAIR_NO_SLEEP).
const bool kNoSleep = pose::envSet("POSESTUDIO_HAIR_NO_SLEEP");
/// No sleep within a ball: only a guide that travels less than kSleepSpeed sleeps
/// (POSESTUDIO_HAIR_NO_STILL_BALL).
const bool kNoStillBall = pose::envSet("POSESTUDIO_HAIR_NO_STILL_BALL");
/// No damping coming to rest: the hair damped alike however long it has lain still
/// (POSESTUDIO_HAIR_NO_REST_DAMPING).
const bool kNoRestDamping = pose::envSet("POSESTUDIO_HAIR_NO_REST_DAMPING");
/// The damping coming to rest raising the free nodes' damping against the head's motion too
/// (POSESTUDIO_HAIR_REST_DAMPS_AIR; kRestFrom's note): what still falls into place falls slower,
/// and the hair check's longest settle takes 242 ticks where it takes 195.
const bool kRestDampsAir = pose::envSet("POSESTUDIO_HAIR_REST_DAMPS_AIR");
/// The air's damping the same at every speed, 20 a second, as before it grew with the speed
/// (POSESTUDIO_HAIR_AIR_LINEAR; Settings::airDrag's note): after a quick move the hair coasts past
/// its rest by half of what it trailed, and swings back.
const bool kAirLinear = pose::envSet("POSESTUDIO_HAIR_AIR_LINEAR");
/// The weight below 1 carrying nothing (POSESTUDIO_HAIR_WEIGHT_NO_CARRY; Settings::weight's note).
const bool kWeightNoCarry = pose::envSet("POSESTUDIO_HAIR_WEIGHT_NO_CARRY");
/// The head's travel measured from the last tick, not from where the hair last woke (kWakeMove's note).
const bool kWakeByTick = pose::envSet("POSESTUDIO_HAIR_WAKE_BY_TICK");
/// POSESTUDIO_HAIR_LEAN_TRACE=1: each lock THE LEAN reads (Sim::leaning), as it is read — its lean
/// from plumb, how many of its segments nothing pushed, and how much of its modelled lean its
/// nodes keep and how far their trend falls (on average over those segments).
const bool kLeanTrace = pose::envSet("POSESTUDIO_HAIR_LEAN_TRACE");
/// The free nodes' drag without the damping coming to rest (POSESTUDIO_HAIR_DRAG_NO_REST;
/// kRestFrom's note): a lock laid on the floor on its cards' edges never comes to rest.
const bool kDragNoRest = pose::envSet("POSESTUDIO_HAIR_DRAG_NO_REST");
/// The floor's line risen to the cards' reach at once also where that pushes the node up
/// (POSESTUDIO_HAIR_REACH_AT_ONCE).
const bool kReachAtOnce = pose::envSet("POSESTUDIO_HAIR_REACH_AT_ONCE");
/// THE SETTLE as first built: a damping of 12, 90 ticks at most, ended at the first tick under a
/// centimetre a second from the twentieth on (POSESTUDIO_HAIR_SETTLE_FIRST_SLOW).
const bool kSettleFirstSlow = pose::envSet("POSESTUDIO_HAIR_SETTLE_FIRST_SLOW");
/// THE HANG's length at a style hold of 1 (POSESTUDIO_HAIR_HANG_LENGTH, m; kHangLength's note).
const float kHangLengthUsed = pose::envNonEmptyOr("POSESTUDIO_HAIR_HANG_LENGTH", kHangLength);

// --- Helpers ----------------------------------------------------------------------------------------

/// The head's transform @p t of the way from @p a to @p b (rotations slerped, places mixed).
glm::mat4 between(const glm::mat4& a, const glm::mat4& b, float t) {
    if (t >= 1.0f) {
        return b;
    }
    const glm::quat qa = glm::normalize(glm::quat_cast(glm::mat3(a)));
    const glm::quat qb = glm::normalize(glm::quat_cast(glm::mat3(b)));
    glm::mat4       m = glm::mat4_cast(glm::slerp(qa, qb, t));
    m[3] = glm::vec4(glm::mix(glm::vec3(a[3]), glm::vec3(b[3]), t), 1.0f);
    return m;
}

/// Whether the head moved or turned between @p a and @p b by more than the sleep's wake marks.
bool headMoved(const glm::mat4& a, const glm::mat4& b) {
    if (glm::length(glm::vec3(b[3]) - glm::vec3(a[3])) > kWakeMove) {
        return true;
    }
    for (int c = 0; c < 3; ++c) {
        if (glm::length(glm::vec3(b[c]) - glm::vec3(a[c])) > kWakeTurn) {
            return true;
        }
    }
    return false;
}

/// The turn at each node of @p guide as modelled: between the segment into it and the one out of
/// it (the root's segment into it is the head's straight continuation of the first segment: 0).
std::vector<float> restTurnsOf(const Guide& guide) {
    std::vector<float> turns(guide.rest.size(), 0.0f);
    for (std::size_t n = 1; n + 1 < guide.rest.size(); ++n) {
        const glm::vec3 a = guide.rest[n] - guide.rest[n - 1], b = guide.rest[n + 1] - guide.rest[n];
        const float     la = glm::length(a), lb = glm::length(b);
        if (la > 1.0e-9f && lb > 1.0e-9f) {
            turns[n] = std::acos(std::clamp(glm::dot(a, b) / (la * lb), -1.0f, 1.0f));
        }
    }
    return turns;
}

/// The TREND of each segment of @p guide as modelled (kTrendLength's note) — the directions of
/// its segments past the part the head holds whole, averaged about the segment by a Gaussian of
/// their distance along the lock — per node (the segment into it; the root's is the first's), and
/// how far each counts as FALLING (kFallsNone's note). The rest frame is the model's: its down is -y.
void trendOf(const Guide& guide, std::vector<glm::vec3>& trend, std::vector<float>& falls) {
    const std::size_t count = guide.rest.size();
    const glm::vec3   down(0.0f, -1.0f, 0.0f);
    trend.assign(count, down);
    falls.assign(count, 0.0f);
    std::vector<float> arc(count, 0.0f); // (how far along the lock each segment's middle lies)
    float              along = 0.0f;
    for (std::size_t n = 1; n < count; ++n) {
        const float len = glm::length(guide.rest[n] - guide.rest[n - 1]);
        arc[n] = along + 0.5f * len;
        along += len;
    }
    for (std::size_t n = 1; n < count; ++n) {
        glm::vec3 sum(0.0f);
        for (std::size_t m = 1; m < count; ++m) {
            if (guide.held[m] >= 0.999f) {
                continue; // (held whole: the scalp's way, not the lock's)
            }
            const glm::vec3 seg = guide.rest[m] - guide.rest[m - 1];
            const float     len = glm::length(seg);
            if (len < 1.0e-9f) {
                continue;
            }
            const float d = (arc[m] - arc[n]) / kTrendLength;
            sum += seg * std::exp(-0.5f * d * d); // (by its length too: a longer segment is more of the lock)
        }
        const float     sumLen = glm::length(sum);
        const glm::vec3 own = guide.rest[n] - guide.rest[n - 1];
        const float     ownLen = glm::length(own);
        trend[n] = sumLen > 1.0e-9f ? sum / sumLen : ownLen > 1.0e-9f ? own / ownLen : down;
        falls[n] = glm::smoothstep(kFallsNone, kFallsFull, glm::dot(trend[n], down));
    }
    if (count > 1) {
        trend[0] = trend[1];
        falls[0] = falls[1];
    }
}

} // namespace

// --- The guides taken in ----------------------------------------------------------------------------

Sim::Section Sim::crossSection(const Guide& guide, std::size_t s) {
    Section         sec;
    const glm::vec3 seg = guide.rest[s + 1] - guide.rest[s];
    const float     segLen = glm::length(seg);
    const glm::vec3 t = segLen > 1.0e-9f ? seg / segLen : glm::vec3(0.0f, -1.0f, 0.0f);
    const glm::vec3 ref = std::abs(t.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
    sec.u = glm::normalize(glm::cross(t, ref));
    sec.v = glm::cross(t, sec.u); // (u x v = t)
    sec.hMin = 1.0e9f;
    sec.hMax = 0.0f;
    for (int k = 0; k < kSectionSteps; ++k) {
        const float     a = sectionAngle(k);
        const glm::vec3 dir = std::cos(a) * sec.u + std::sin(a) * sec.v;
        float           most = 0.0f;
        for (std::size_t n = s; n <= s + 1 && n < guide.spread.size(); ++n) {
            for (const glm::vec3& e : guide.spread[n]) {
                most = std::max(most, glm::dot(dir, e));
            }
        }
        sec.h[k] = most;
        sec.hMin = std::min(sec.hMin, most);
        sec.hMax = std::max(sec.hMax, most);
    }
    return sec;
}

void Sim::setup(const std::vector<Guide>& guides, int jointCount, std::vector<std::vector<float>> marginHead,
                std::vector<std::vector<float>> marginBody) {
    m_guides = guides;
    m_jointCount = jointCount;
    m_marginHead = std::move(marginHead);
    m_marginBody = std::move(marginBody);
    m_x.assign(m_guides.size(), {});
    m_v.assign(m_guides.size(), {});
    m_corr.assign(m_guides.size(), {});
    m_k.assign(m_guides.size(), {});
    m_hang.assign(m_guides.size(), {});
    m_len.assign(m_guides.size(), {});
    m_restTurn.assign(m_guides.size(), {});
    m_trend.assign(m_guides.size(), {});
    m_falls.assign(m_guides.size(), {});
    m_kept.assign(m_guides.size(), {});
    m_restNear.clear();
    m_restNearPlumb.clear();
    m_restNearHold = m_restNearShare = -1.0f;
    m_reachUsed.assign(m_guides.size(), {});
    m_squash.assign(m_guides.size(), {});
    m_skinPush.assign(m_guides.size(), {});
    m_touched.assign(m_guides.size(), {});
    m_asleep.assign(m_guides.size(), 0);
    m_quiet.assign(m_guides.size(), 0);
    m_held.assign(m_guides.size(), 0);
    m_ball.assign(m_guides.size(), {});
    m_section.assign(m_guides.size(), {});
    m_flatSide.assign(m_guides.size(), {});
    for (std::size_t g = 0; g < m_guides.size(); ++g) {
        const Guide& guide = m_guides[g];
        m_x[g] = guide.rest;
        m_reachUsed[g].assign(guide.rest.size(), 0.0f);
        m_squash[g].assign(guide.rest.size(), 0.0f);
        m_skinPush[g].assign(guide.rest.size(), glm::vec3(0.0f));
        m_touched[g].assign(guide.rest.size(), 0);
        m_v[g].assign(guide.rest.size(), glm::vec3(0.0f));
        m_corr[g].assign(guide.rest.size(), glm::vec3(0.0f));
        for (std::size_t n = 0; n + 1 < guide.rest.size(); ++n) {
            m_len[g].push_back(glm::length(guide.rest[n + 1] - guide.rest[n]));
        }
        m_restTurn[g] = restTurnsOf(guide);
        trendOf(guide, m_trend[g], m_falls[g]);
        m_kept[g].assign(guide.rest.size(), 1.0f);
        if (m_marginHead.size() <= g) {
            m_marginHead.resize(g + 1);
        }
        if (m_marginBody.size() <= g) {
            m_marginBody.resize(g + 1);
        }
        m_marginHead[g].resize(guide.rest.size(), 0.0f);
        m_marginBody[g].resize(guide.rest.size(), 0.0f);
        // Each segment's CROSS-SECTION (Section): how far its cards — its two nodes' spreads —
        // stand out from the centreline in each direction square to it as modelled.
        const std::size_t segments = guide.rest.size() > 0 ? guide.rest.size() - 1 : 0;
        m_section[g].assign(segments, Section());
        m_flatSide[g].assign(segments, -1);
        for (std::size_t s = 0; s < segments; ++s) {
            m_section[g][s] = crossSection(guide, s);
        }
    }
    m_headRelative.assign(static_cast<std::size_t>(std::max(0, jointCount)), glm::mat4(1.0f));
    m_jointRigid.assign(m_headRelative.size(), 0);
    for (const Guide& guide : m_guides) {
        for (std::size_t s = 0; guide.free() && s + 1 < guide.rest.size(); ++s) {
            const std::size_t j = static_cast<std::size_t>(guide.firstJoint) + s;
            if (j < m_jointRigid.size()) {
                m_jointRigid[j] = guide.held[s] >= 0.999f && guide.held[s + 1] >= 0.999f ? 1 : 0;
            }
        }
    }
    m_headPrev = glm::mat4(1.0f);
    m_kHold = -1.0f;
    m_moving = false;
}

// --- The style hold --------------------------------------------------------------------------------

void Sim::stiffness(const Settings& settings) {
    if (settings.hold == m_kHold) {
        return;
    }
    m_kHold = settings.hold;
    wake();
    const float hold = std::max(0.0f, settings.hold);
    const float tip = hold > 1.0e-4f ? kGravity * hold * hold / kTipSag : 0.0f;
    for (std::size_t g = 0; g < m_guides.size(); ++g) {
        const Guide& guide = m_guides[g];
        m_k[g].assign(guide.rest.size(), 0.0f);
        m_hang[g].assign(guide.rest.size(), 0.0f);
        // How far each node is past the last node held whole (the stiffness falls from there).
        int lastHeld = 0;
        for (std::size_t n = 0; n < guide.rest.size(); ++n) {
            if (guide.held[n] >= 0.999f) {
                lastHeld = static_cast<int>(n);
            }
        }
        for (std::size_t n = 0; n < guide.rest.size(); ++n) {
            const float past = std::max(0.0f, static_cast<float>(static_cast<int>(n) - lastHeld)) * guide.spacing;
            const float k = tip + (kRootStiffening - 1.0f) * tip * std::exp(-past / kStiffFall);
            m_k[g][n] = k + guide.held[n] * kHeldStiffness * std::max(hold, 0.25f);
            // THE HANG (kHangLength's note): how far the styled direction has gone over to the
            // hung one this far past the held part — a partly held node by its free share.
            const float length = kHangLengthUsed * hold;
            const float over = past <= 0.0f ? 0.0f : length > 1.0e-6f ? 1.0f - std::exp(-past / length) : 1.0f;
            m_hang[g][n] = over * (1.0f - std::clamp(guide.held[n], 0.0f, 1.0f));
        }
    }
}

void Sim::floating(const glm::mat4& head, const glm::vec3& gravityDir, float& mean, float& most, int& count) const {
    mean = most = 0.0f;
    count = 0;
    const glm::quat heading = headingOf(glm::normalize(glm::quat_cast(glm::mat3(head))), -gravityDir);
    for (std::size_t g = 0; g < m_guides.size() && g < m_x.size(); ++g) {
        const Guide& guide = m_guides[g];
        if (!guide.free()) {
            continue;
        }
        int lastHeld = 0;
        for (std::size_t n = 0; n < guide.rest.size(); ++n) {
            if (guide.held[n] >= 0.999f) {
                lastHeld = static_cast<int>(n);
            }
        }
        for (std::size_t n = 1; n < guide.rest.size() && n < m_x[g].size(); ++n) {
            const float past = static_cast<float>(static_cast<int>(n) - 1 - lastHeld) * guide.spacing;
            const bool  pushed = g < m_touched.size() && n < m_touched[g].size() && (m_touched[g][n] != 0 || m_touched[g][n - 1] != 0);
            if (past < kFloatPast || pushed) {
                continue;
            }
            // (As THE HANG has the segment: the heading's, its trend to plumb by what of its lean
            // the node no longer keeps.)
            const float     turned = !kLeanKept && g < m_kept.size() && n < m_kept[g].size() ? (1.0f - m_kept[g][n]) * m_falls[g][n] : 0.0f;
            const glm::vec3 hung = (turned > 0.0f ? plumbed(g, n, heading, gravityDir, turned) : heading) * (guide.rest[n] - guide.rest[n - 1]);
            const glm::vec3 now = m_x[g][n] - m_x[g][n - 1];
            const float     lh = glm::length(hung), ln = glm::length(now);
            if (lh < 1.0e-9f || ln < 1.0e-9f) {
                continue;
            }
            const float deg = glm::degrees(std::acos(std::clamp(glm::dot(hung, now) / (lh * ln), -1.0f, 1.0f)));
            mean += deg;
            most = std::max(most, deg);
            ++count;
        }
    }
    if (count > 0) {
        mean /= static_cast<float>(count);
    }
}

glm::quat Sim::plumbed(std::size_t g, std::size_t n, const glm::quat& q, const glm::vec3& gravityDir, float share) const {
    const glm::vec3 way = q * m_trend[g][n];
    const glm::vec3 axis = glm::cross(way, gravityDir);
    const float     s = glm::length(axis);
    if (s < 1.0e-6f) {
        return q; // (plumb already — or straight up, which no way round is the short one for)
    }
    const float angle = std::atan2(s, glm::dot(way, gravityDir));
    return glm::normalize(glm::angleAxis(share * angle, axis / s) * q);
}

void Sim::hungPlaces(std::size_t g, const glm::mat4& headM, const glm::quat& hq, const glm::quat& heading, const glm::vec3& gravityDir,
                     float hangShare, Lean lean, glm::vec3* placed, glm::quat* frame) const {
    const Guide&              guide = m_guides[g];
    const std::vector<float>& hangOf = m_hang[g];
    // (HAIR FALLS STRAIGHT DOWN, kLeanKeptWithin's note: what of its lean each node keeps.)
    const float* kept = lean == Lean::AsKept && !kLeanKept && g < m_kept.size() && m_kept[g].size() == guide.rest.size() ? m_kept[g].data() : nullptr;
    glm::vec3    at(0.0f);
    for (std::size_t n = 0; n < guide.rest.size(); ++n) {
        // (The node's segment into it in the head's frame turned over to the hung one by the
        // node's share — the short way round, which a heading is never far from.)
        const float over = hangShare * hangOf[n];
        glm::quat   q = over <= 0.0f ? hq : over >= 0.9995f ? heading : glm::normalize(glm::slerp(hq, heading, over));
        if (n == 0 || over <= 0.0f) {
            at = apply(headM, guide.rest[n]); // (the held part: where the head carries it)
        } else {
            // ... and its trend to plumb by what of its lean it no longer keeps (a node that keeps
            // it whole: the arithmetic as it was).
            const float turned = kept != nullptr ? over * (1.0f - kept[n]) * m_falls[g][n] : lean == Lean::None ? over * m_falls[g][n] : 0.0f;
            if (turned > 0.0f) {
                q = plumbed(g, n, q, gravityDir, turned);
            }
            at += q * (guide.rest[n] - guide.rest[n - 1]);
        }
        placed[n] = at;
        frame[n] = q;
    }
}

void Sim::support(const glm::mat4& head, const glm::vec3& gravityDir, const Settings& settings, const Skin& skin) {
    // HAIR FALLS STRAIGHT DOWN (kLeanKeptWithin's note). Asked once a tick, for the pose the tick
    // ends in, at the TWO places a node may hang at — its styled place with every lean kept, and
    // the place it would hang at plumb — each against her skin's distance at that place as she
    // was modelled: a function of the pose alone, so what a node keeps does not depend on where
    // the hair is or was. The greater of the two differences decides, smoothed along the lock (a
    // node and its two neighbours), so the hung shape has no kink where her skin's distance does.
    // (One place alone, the leaning one, read the same distance by chance often enough — hair
    // hanging before a bowed face stands as far from the face as it stood from the neck — that a
    // fifth of a long hairstyle's locks kept a third of their lean in a deep bow.)
    const bool  asked = !kLeanKept && !kStyleRidesHead && static_cast<bool>(skin);
    const float hangShare = std::clamp(settings.weight, 0.0f, 1.0f);
    const float hold = std::max(settings.hold, 0.25f);
    const float within = kLeanKeptWithin * hold, gone = kLeanGoneFrom * hold;
    const glm::quat hq = glm::normalize(glm::quat_cast(glm::mat3(head)));
    const glm::quat heading = headingOf(hq, -gravityDir);
    // (How far the head is tilted from upright: the turn between its rotation and its heading.)
    const float tiltDeg = glm::degrees(2.0f * std::acos(std::clamp(std::abs(glm::dot(hq, heading)), 0.0f, 1.0f)));
    const float upright = kLeanTiltGone > kLeanTiltFrom ? 1.0f - glm::smoothstep(kLeanTiltFrom, kLeanTiltGone, tiltDeg) : 1.0f;
    if (asked) {
        // As modelled: at the nodes' own places, once; at the places they would hang at plumb on
        // the figure standing as imported, for the hold and the share those places are made by.
        std::size_t most = 0;
        for (const Guide& guide : m_guides) {
            most = std::max(most, guide.rest.size());
        }
        if (m_supportPlaced.size() < most) {
            m_supportPlaced.resize(most);
            m_supportPlumb.resize(most);
            m_supportFrame.resize(most);
            m_supportRaw.resize(most);
        }
        if (m_restNear.size() != m_guides.size()) {
            m_restNear.assign(m_guides.size(), {});
            for (std::size_t g = 0; g < m_guides.size(); ++g) {
                for (const glm::vec3& p : m_guides[g].rest) {
                    m_restNear[g].push_back(std::min(skin.modelled(p, kNearMost), kNearMost));
                }
            }
            m_restNearHold = -1.0f;
        }
        if (m_restNearPlumb.size() != m_guides.size() || m_restNearHold != m_kHold || m_restNearShare != hangShare) {
            const glm::quat none(1.0f, 0.0f, 0.0f, 0.0f);
            m_restNearPlumb.assign(m_guides.size(), {});
            for (std::size_t g = 0; g < m_guides.size(); ++g) {
                const std::size_t count = m_guides[g].rest.size();
                if (!m_guides[g].free()) {
                    continue;
                }
                hungPlaces(g, glm::mat4(1.0f), none, none, glm::vec3(0.0f, -1.0f, 0.0f), hangShare, Lean::None, m_supportPlumb.data(), m_supportFrame.data());
                for (std::size_t n = 0; n < count; ++n) {
                    m_restNearPlumb[g].push_back(std::min(skin.modelled(m_supportPlumb[n], kNearMost), kNearMost));
                }
            }
            m_restNearHold = m_kHold;
            m_restNearShare = hangShare;
        }
    }
    for (std::size_t g = 0; g < m_guides.size() && g < m_kept.size(); ++g) {
        const Guide&      guide = m_guides[g];
        const std::size_t count = guide.rest.size();
        if (!guide.free() || (g < m_asleep.size() && m_asleep[g] != 0)) {
            continue;
        }
        std::vector<float>& kept = m_kept[g];
        if (!asked || m_restNear[g].size() != count || m_restNearPlumb[g].size() != count || kept.size() != count) {
            std::fill(kept.begin(), kept.end(), 1.0f);
            continue;
        }
        hungPlaces(g, head, hq, heading, gravityDir, hangShare, Lean::Whole, m_supportPlaced.data(), m_supportFrame.data());
        hungPlaces(g, head, hq, heading, gravityDir, hangShare, Lean::None, m_supportPlumb.data(), m_supportFrame.data());
        for (std::size_t n = 0; n < count; ++n) {
            m_supportRaw[n] = 1.0f;
            if (guide.held[n] >= 0.999f || !(m_falls[g][n] > 0.0f)) {
                continue;
            }
            const float leaning = std::abs(std::min(skin.now(m_supportPlaced[n], kNearMost), kNearMost) - m_restNear[g][n]);
            const float plumb = kLeanOnePlace ? 0.0f : std::abs(std::min(skin.now(m_supportPlumb[n], kNearMost), kNearMost) - m_restNearPlumb[g][n]);
            m_supportRaw[n] = upright * (1.0f - glm::smoothstep(within, gone, std::max(leaning, plumb)));
        }
        for (std::size_t n = 0; n < count; ++n) {
            const float before = m_supportRaw[n > 0 ? n - 1 : n], after = m_supportRaw[n + 1 < count ? n + 1 : n];
            kept[n] = 0.25f * before + 0.5f * m_supportRaw[n] + 0.25f * after;
        }
    }
}

void Sim::leaning(const glm::vec3& gravityDir, float& mean, float& most, int& count) const {
    mean = most = 0.0f;
    count = 0;
    for (std::size_t g = 0; g < m_guides.size() && g < m_x.size(); ++g) {
        const Guide& guide = m_guides[g];
        if (!guide.free()) {
            continue;
        }
        int lastHeld = 0;
        for (std::size_t n = 0; n < guide.rest.size(); ++n) {
            if (guide.held[n] >= 0.999f) {
                lastHeld = static_cast<int>(n);
            }
        }
        glm::vec3 way(0.0f), styled(0.0f);
        int       segments = 0, pushedSegments = 0;
        float     kept = 0.0f, falls = 0.0f;
        for (std::size_t n = 1; n < guide.rest.size() && n < m_x[g].size(); ++n) {
            const float past = static_cast<float>(static_cast<int>(n) - 1 - lastHeld) * guide.spacing;
            const bool  pushed = g < m_touched.size() && n < m_touched[g].size() && (m_touched[g][n] != 0 || m_touched[g][n - 1] != 0);
            if (past < kFloatPast || pushed) {
                pushedSegments += past >= kFloatPast ? 1 : 0;
                continue;
            }
            way += m_x[g][n] - m_x[g][n - 1];
            styled += guide.rest[n] - guide.rest[n - 1];
            kept += m_kept[g][n];
            falls += m_falls[g][n];
            ++segments;
        }
        const float len = glm::length(way), styledLen = glm::length(styled);
        if (segments < kLeanLeast || len < 1.0e-9f || styledLen < 1.0e-9f || -styled.y / styledLen < kLeanHangs) {
            continue; // (too little of it free, or styled level or rising: kLeanHangs)
        }
        const float deg = glm::degrees(std::acos(std::clamp(glm::dot(way, gravityDir) / len, -1.0f, 1.0f)));
        if (kLeanTrace) {
            std::fprintf(stderr, "[hair-lean] lock %zu: %.1f deg from plumb over %d segments (%d more pushed), %zu nodes, kept %.2f, falls %.2f, asleep %d\n", g,
                         static_cast<double>(deg), segments, pushedSegments, guide.rest.size(), static_cast<double>(kept / static_cast<float>(segments)),
                         static_cast<double>(falls / static_cast<float>(segments)), g < m_asleep.size() ? static_cast<int>(m_asleep[g]) : -1);
        }
        mean += deg;
        most = std::max(most, deg);
        ++count;
    }
    if (count > 0) {
        mean /= static_cast<float>(count);
    }
}

void Sim::fromHang(const glm::mat4& head, const glm::vec3& gravityDir, float weight, float& mean, float& most, int& count) const {
    mean = most = 0.0f;
    count = 0;
    const glm::quat hq = glm::normalize(glm::quat_cast(glm::mat3(head)));
    const glm::quat heading = headingOf(hq, -gravityDir);
    const float     hangShare = kStyleRidesHead ? 0.0f : std::clamp(weight, 0.0f, 1.0f);
    std::vector<glm::vec3> placed;
    std::vector<glm::quat> frame;
    for (std::size_t g = 0; g < m_guides.size() && g < m_x.size(); ++g) {
        const Guide& guide = m_guides[g];
        if (!guide.free() || m_x[g].size() < guide.rest.size()) {
            continue;
        }
        placed.resize(guide.rest.size());
        frame.resize(guide.rest.size());
        hungPlaces(g, head, hq, heading, gravityDir, hangShare, Lean::AsKept, placed.data(), frame.data());
        for (std::size_t n = 0; n < guide.rest.size(); ++n) {
            if (guide.held[n] >= 0.999f) {
                continue;
            }
            const float off = glm::length(m_x[g][n] - placed[n]);
            mean += off;
            most = std::max(most, off);
            ++count;
        }
    }
    if (count > 0) {
        mean /= static_cast<float>(count);
    }
}

// --- Sleep and waking, and the hair carried with the head ------------------------------------------------

void Sim::wake() {
    std::fill(m_asleep.begin(), m_asleep.end(), 0);
    std::fill(m_quiet.begin(), m_quiet.end(), 0);
    std::fill(m_held.begin(), m_held.end(), 0);
    m_still = 0.0f;
}

int Sim::asleep() const {
    int count = 0;
    for (std::size_t g = 0; g < m_asleep.size() && g < m_guides.size(); ++g) {
        count += m_guides[g].free() && m_asleep[g] != 0 ? 1 : 0;
    }
    return count;
}

bool Sim::allAsleep() const {
    for (std::size_t g = 0; g < m_guides.size(); ++g) {
        if (m_guides[g].free() && (g >= m_asleep.size() || m_asleep[g] == 0)) {
            return false;
        }
    }
    return true;
}

void Sim::transport(const glm::mat4& headNow) {
    const bool      woken = headMoved(m_headPrev, headNow);
    const glm::mat4 move = headNow * glm::inverse(m_headPrev);
    if (woken) {
        wake();
    }
    // (Carried whole, the hair is where it was to the head: the place its travel is measured from
    // goes along — or is this one, where it woke.)
    m_headWake = woken ? headNow : move * m_headWake;
    const glm::mat3 turn(move);
    for (std::size_t g = 0; g < m_guides.size(); ++g) {
        for (std::size_t n = 0; n < m_x[g].size(); ++n) {
            m_x[g][n] = apply(move, m_x[g][n]);
            m_v[g][n] = turn * m_v[g][n];
        }
    }
    m_headPrev = headNow;
}

// --- A tick, and its parts ----------------------------------------------------------------------------

void Sim::takeFloor(const Settings& settings) {
    const glm::vec3 up(settings.floor);
    const float     l = glm::length(up);
    m_floor = l > 1.0e-9f ? settings.floor / l : glm::vec4(0.0f, 1.0f, 0.0f, 0.0f);
    m_floorMargin = l > 1.0e-9f ? settings.floorMargin / l : settings.floorMargin;
}

void Sim::floorLine(float dt, const glm::vec3& gravityDir) {
    const glm::quat headQ = glm::normalize(glm::quat_cast(glm::mat3(m_headPrev)));
    for (std::size_t g = 0; g < m_guides.size(); ++g) {
        if (!m_guides[g].free() || m_asleep[g] != 0) {
            continue;
        }
        cardReach(g, m_x[g].data(), headQ, gravityDir);
        std::vector<float>& used = m_reachUsed[g];
        used.resize(m_x[g].size(), 0.0f);
        const float rise = kReachRise * dt;
        for (std::size_t n = 0; n < used.size(); ++n) {
            const float target = m_reach[n];
            if (target > used[n]) {
                // At once up to where the node stands (no push), past that at kReachRise.
                const float clear = glm::dot(glm::vec3(m_floor), m_x[g][n]) + m_floor.w - m_floorMargin;
                used[n] = kReachAtOnce ? target : std::min(target, std::max(used[n], clear) + rise);
            } else if (target < used[n] - kReachBand) {
                used[n] = target + kReachBand;
            }
        }
    }
}

void Sim::measureTick(float dt) {
    // Moving while some node still TRAVELS over the tick, not while some velocity is over the mark:
    // a node held in contact may carry a velocity the contact takes back each substep, and one held
    // where its length and the skin meet may flick between two places a tenth of a millimetre apart
    // on alternate substeps — over the tick (an even count of substeps), nowhere.
    float went = 0.0f;
    m_tickGuide = m_tickNode = -1;
    const float quietTravel = kSleepSpeed * dt;
    for (std::size_t g = 0; g < m_x.size() && g < m_xStart.size(); ++g) {
        float guideWent = 0.0f;
        for (std::size_t n = 0; n < m_x[g].size() && n < m_xStart[g].size(); ++n) {
            const glm::vec3 d = m_x[g][n] - m_xStart[g][n];
            const float     d2 = glm::dot(d, d);
            guideWent = std::max(guideWent, d2);
            if (d2 > went) {
                went = d2;
                m_tickGuide = static_cast<int>(g);
                m_tickNode = static_cast<int>(n);
            }
        }
        // SLEEP (kSleepSpeed's note): quiet for long enough, the guide stops where it lies.
        if (!m_guides[g].free() || m_asleep[g] != 0 || kNoSleep) {
            continue;
        }
        m_quiet[g] = guideWent < quietTravel * quietTravel ? m_quiet[g] + 1 : 0;
        // (kStillBall's note: within the ball about where the guide stood when it was last re-set.)
        bool inBall = !kNoStillBall && m_held[g] > 0 && m_ball[g].size() == m_x[g].size();
        for (std::size_t n = 0; inBall && n < m_x[g].size(); ++n) {
            const glm::vec3 d = m_x[g][n] - m_ball[g][n];
            inBall = glm::dot(d, d) < kStillBall * kStillBall;
        }
        if (inBall) {
            ++m_held[g];
        } else {
            m_ball[g] = m_x[g];
            m_held[g] = 1;
        }
        if (m_quiet[g] >= kSleepTicks || m_held[g] > kStillTicks) {
            m_asleep[g] = 1;
            std::fill(m_v[g].begin(), m_v[g].end(), glm::vec3(0.0f));
            std::fill(m_corr[g].begin(), m_corr[g].end(), glm::vec3(0.0f));
        }
    }
    m_tickTravel = dt > 0.0f ? std::sqrt(went) / dt : 0.0f;
    m_moving = went > (kMovingSpeed * dt) * (kMovingSpeed * dt);
}

bool Sim::step(const glm::mat4& head, const glm::vec3& gravityDir, float dt, const Collide& collide, const Settings& settings,
               const Skin& skin) {
    if (m_jointCount == 0) {
        return false;
    }
    if (!(dt > 0.0f) || !std::isfinite(dt)) {
        return m_moving; // (no time passed: nothing moves, and a substep of no length divides by it)
    }
    stiffness(settings);
    takeFloor(settings);
    // (A new weight or sway moves where the hair rests, or how: it wakes.)
    if (settings.weight != m_weightUsed || settings.sway != m_swayUsed) {
        m_weightUsed = settings.weight;
        m_swayUsed = settings.sway;
        wake();
    }
    // (The head moved or turned, or the world's down turned, since the hair last woke for them:
    // nothing sleeps. kWakeMove's note.)
    if (headMoved(kWakeByTick ? m_headPrev : m_headWake, head) ||
        glm::length(gravityDir - (kWakeByTick ? m_gravityPrev : m_gravityWake)) > kWakeTurn) {
        wake();
        m_headWake = head;
        m_gravityWake = gravityDir;
    }
    m_gravityPrev = gravityDir;
    // HAIR FALLS STRAIGHT DOWN: what of its modelled lean each node keeps in the pose this tick
    // ends in (kLeanKeptWithin's note).
    support(head, gravityDir, settings, skin);
    // (An even count, so that a flick between two places on alternate substeps is no travel:
    // measureTick.)
    int substeps = std::max(1, static_cast<int>(std::ceil(dt / kSubstep - 1.0e-4f)));
    substeps += substeps & 1;
    const float h = dt / static_cast<float>(substeps);
    m_travel = 0.0f;
    m_travelGuide = m_travelNode = -1;
    m_travelSubstep = h;
    m_xStart = m_x;
    // The floor's line under each node this tick: its cards' reach as the lock lies now, risen to
    // at once, let down only past kReachBand (kReachBand's note).
    floorLine(dt, gravityDir);
    // (kRestFrom's note: how long nothing has woken the hair, this tick included.)
    m_still += dt;
    // THE SWAY (Settings::sway): above 1 the dampings are divided by it; below 1 the free nodes are
    // carried by its share of the head's motion as they go — or by what THE WEIGHT lacks of 1, the
    // larger (Settings::weight's note). The damping coming to rest is left whole, and raises the held
    // nodes' damping and the free nodes' drag, not their damping against the head's motion
    // (kRestFrom's note).
    const float sway = std::clamp(settings.sway, 0.0f, 2.0f);
    const float weight = std::clamp(settings.weight, 0.0f, 2.0f);
    const float carry = std::max(sway < 1.0f ? 1.0f - sway : 0.0f, kWeightNoCarry ? 0.0f : 1.0f - std::min(weight, 1.0f));
    const float rest = kNoRestDamping ? 0.0f : kRestDamping * glm::smoothstep(kRestFrom, kRestFull, m_still);
    const float damping = settings.damping / std::max(sway, 1.0f) + rest;
    const float airDamping = (kAirAsContact ? settings.damping : kAirLinear ? 20.0f : settings.airDamping) / std::max(sway, 1.0f) +
                             (kRestDampsAir ? rest : 0.0f);
    // (The air's drag grows with the speed against the head's motion: Settings::airDrag.)
    const float airDrag = kAirAsContact || kAirLinear ? 0.0f : settings.airDrag / std::max(sway, 1.0f);
    const float drag = settings.damping / std::max(sway, 1.0f) + (kDragNoRest ? 0.0f : rest);
    // (The head at a substep's start is the head at the end of the one before: worked out once.)
    glm::mat4 headBefore = between(m_headPrev, head, 0.0f);
    for (int i = 1; i <= substeps; ++i) {
        const float     phase = static_cast<float>(i) / static_cast<float>(substeps);
        const float     phasePrev = static_cast<float>(i - 1) / static_cast<float>(substeps);
        const glm::mat4 headNow = between(m_headPrev, head, phase);
        substep(headBefore, headNow, gravityDir, h, damping, airDamping, airDrag, drag, std::max(0.0f, settings.hold), weight, carry,
                phasePrev, phase, collide);
        headBefore = headNow;
    }
    m_headPrev = head;
    writeJoints(head, true);
    measureTick(dt);
    return m_moving;
}

// --- Rigid with the head, stopped, at rest -------------------------------------------------------------

void Sim::rigid(const glm::mat4& head) {
    wake();
    for (std::size_t g = 0; g < m_guides.size(); ++g) {
        for (std::size_t n = 0; n < m_x[g].size(); ++n) {
            m_x[g][n] = apply(head, m_guides[g].rest[n]);
            m_v[g][n] = glm::vec3(0.0f);
        }
        if (g < m_reachUsed.size()) {
            std::fill(m_reachUsed[g].begin(), m_reachUsed[g].end(), 0.0f);
        }
        if (g < m_squash.size()) {
            std::fill(m_squash[g].begin(), m_squash[g].end(), 0.0f);
        }
        if (g < m_skinPush.size()) {
            std::fill(m_skinPush[g].begin(), m_skinPush[g].end(), glm::vec3(0.0f));
        }
        if (g < m_touched.size()) {
            std::fill(m_touched[g].begin(), m_touched[g].end(), 0);
        }
        if (g < m_flatSide.size()) {
            std::fill(m_flatSide[g].begin(), m_flatSide[g].end(), -1);
        }
        if (g < m_kept.size()) {
            std::fill(m_kept[g].begin(), m_kept[g].end(), 1.0f); // (as modelled: every lean kept)
        }
    }
    m_headPrev = head;
    m_headWake = head;
    writeJoints(head, false);
    m_moving = false;
}

void Sim::stop() {
    for (std::size_t g = 0; g < m_v.size(); ++g) {
        std::fill(m_v[g].begin(), m_v[g].end(), glm::vec3(0.0f));
        std::fill(m_corr[g].begin(), m_corr[g].end(), glm::vec3(0.0f));
    }
    m_moving = false;
}

int Sim::settle(const glm::mat4& head, const glm::vec3& gravityDir, const Collide& collide, const Settings& settings,
                const Skin& skin) {
    if (m_jointCount == 0) {
        return 0;
    }
    // From rigid with the head, the hair stepped AS IT MOVES (its own damping, the sway at no more
    // than 1) until EVERY free lock sleeps where it lies (kSleepSpeed's note), kSettleMostTicks at
    // most: where the hair comes to rest by itself — within a millimetre or two, the hair check
    // says. (The first cut ended at the first tick under a centimetre a second, at a damping of 12:
    // heavily damped hair CREEPS, so it was left creeping and the ticks after the settle carried it
    // on — lying on her side the hair slid 3 cm after an undo at the default settings, 17 cm at a
    // style hold of 0, and on her back at a weight of 2 it went 22 cm, over four seconds. Run until
    // it slept at that damping, it slept mid-creep, up to 28 cm from where it rests by itself.
    // Asleep, nothing after the settle moves it until the head does.)
    rigid(head);
    Settings heavy = settings;
    if (kSettleFirstSlow) {
        heavy.damping = std::max(settings.damping, 12.0f);
    }
    heavy.sway = std::min(settings.sway, 1.0f); // (where it rests is the sway's no part: no less damping)
    // (With the air's growing drag, as the hair moves when it is seen: limp hair comes to rest where
    // its way there leaves it — settled without it, at a style hold of 0 on her back the hair lay
    // 22 cm from where it comes to rest by itself.)
    int freeGuides = 0;
    for (const Guide& guide : m_guides) {
        freeGuides += guide.free() ? 1 : 0;
    }
    int       ticks = 0;
    const int most = kSettleFirstSlow ? 90 : kSettleMostTicks;
    for (int tick = 0; tick < most; ++tick) {
        const bool moving = step(head, gravityDir, 1.0f / 60.0f, collide, heavy, skin);
        ticks = tick + 1;
        if (kSettleFirstSlow ? (!moving && tick >= 20) : asleep() >= freeGuides) {
            break;
        }
    }
    stop();
    // (The settings the steps after go on with: a sway the settle held at 1 is no change of sway,
    // which would wake the hair it has just put to sleep.)
    m_swayUsed = settings.sway;
    m_weightUsed = settings.weight;
    return ticks;
}

} // namespace pose::hair
