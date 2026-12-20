// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairframes.cpp
 * @brief THE HAIR, ITS FRAMES: how each segment of a chain is turned — the rotation that takes its
 *        rest direction to where it points now, carried from the head down the chain, and near
 *        the floor rolled about the segment so that its cards LIE FLAT — what that means for how
 *        far a node's cards reach below it (the floor's line reads it: Sim::floorLine), and the
 *        hair joints written from it. Qt-free (std + GLM).
 *
 * THE JOINTS: a segment's rotation is the least rotation taking its rest direction, as the segment
 * before it carries it, to where it points now — starting from the head's rotation at the root —
 * and its translation puts its first node where it is. No segment twists of its own: what turns a
 * lock about itself is the chain above it, and the floor's roll (steerFrames).
 */

#include "hairsim.h"
#include "hairsim_detail.h"

#include "envlever.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace pose::hair {

using namespace detail; // (the motion's constants and helpers: hairsim_detail.h)

namespace {

/// A/B lever: nothing lies flat — the cards keep the roll the chain's bends give them, as before
/// the roll (POSESTUDIO_HAIR_NO_FLAT).
const bool kNoFlat = pose::envSet("POSESTUDIO_HAIR_NO_FLAT");
/// A SQUEEZED SEGMENT POINTS WHERE THE CHAIN GOES ON. The collision has the last word in a
/// substep, so a node caught between the head and the floor can be left a few millimetres from the
/// node before it, a 2 cm segment squeezed to a stub — and which way a stub points is noise: a
/// lock's first free node, laid on by the head at a style hold of 0, stood 3 mm from its root,
/// below it, and the segment was drawn its whole length that way, its cards 8 mm through the
/// floor. A segment shorter than kSqueezedFull of its length is turned toward the node AFTER the
/// next (the chord over the stub), wholly from kSqueezedFrom of it. POSESTUDIO_HAIR_SQUEEZED_AS_IS
/// draws it the way the stub points.
const bool      kSqueezedAsIs = pose::envSet("POSESTUDIO_HAIR_SQUEEZED_AS_IS");
constexpr float kSqueezedFrom = 0.3f, kSqueezedFull = 0.7f;

/// The least rotation taking the unit vector @p a to the unit vector @p b.
glm::quat rotationBetween(const glm::vec3& a, const glm::vec3& b) {
    const float d = glm::dot(a, b);
    if (d < -0.999999f) {
        // Opposite: half a turn about any axis square to a.
        glm::vec3 axis = glm::cross(glm::vec3(1.0f, 0.0f, 0.0f), a);
        if (glm::dot(axis, axis) < 1.0e-6f) {
            axis = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), a);
        }
        return glm::angleAxis(3.14159265f, glm::normalize(axis));
    }
    const glm::vec3 c = glm::cross(a, b);
    return glm::normalize(glm::quat(1.0f + d, c.x, c.y, c.z));
}

/// @p a brought into (-pi, pi].
float wrapPi(float a) {
    a = std::fmod(a + 3.14159265f, kTwoPi);
    if (a < 0.0f) {
        a += kTwoPi;
    }
    return a - 3.14159265f;
}

/// How far the cards of @p h (a section's table) stand out at the angle @p a, read between its steps.
float sectionAt(const float* h, float a) {
    float f = a / kTwoPi * static_cast<float>(kSectionSteps);
    f -= std::floor(f / static_cast<float>(kSectionSteps)) * static_cast<float>(kSectionSteps);
    const int   k = std::min(static_cast<int>(f), kSectionSteps - 1);
    const float t = f - static_cast<float>(k);
    return h[k] * (1.0f - t) + h[(k + 1) % kSectionSteps] * t;
}

} // namespace

void Sim::steerFrames(std::size_t g, const glm::vec3* x, const glm::quat& headQ, const glm::vec3& gravityDir, bool steer, bool remember) {
    const Guide&      guide = m_guides[g];
    const std::size_t count = guide.rest.size();
    if (m_frames.size() < count) {
        m_frames.resize(count);
    }
    const bool      flat = steer && !kNoFlat && g < m_section.size() && g < m_flatSide.size();
    const glm::vec3 up(m_floor);
    glm::quat       q = headQ;
    for (std::size_t s = 0; s + 1 < count; ++s) {
        const glm::vec3 rest = guide.rest[s + 1] - guide.rest[s];
        glm::vec3       now = x[s + 1] - x[s];
        const float     restLen = glm::length(rest);
        float           nowLen = glm::length(now);
        if (!kSqueezedAsIs && s + 2 < count && nowLen < kSqueezedFull * restLen) {
            // (A squeezed segment: kSqueezedAsIs's note.)
            const glm::vec3 chord = x[s + 2] - x[s];
            const float     chordLen = glm::length(chord);
            if (chordLen > 1.0e-9f) {
                const float     t = std::clamp((nowLen / std::max(restLen, 1.0e-9f) - kSqueezedFrom) / (kSqueezedFull - kSqueezedFrom), 0.0f, 1.0f);
                const float     own = t * t * (3.0f - 2.0f * t);
                const glm::vec3 dir = (nowLen > 1.0e-9f ? now / nowLen : glm::vec3(0.0f)) * own + (chord / chordLen) * (1.0f - own);
                const float     dirLen = glm::length(dir);
                if (dirLen > 1.0e-6f) {
                    now = dir / dirLen;
                    nowLen = 1.0f;
                }
            }
        }
        if (restLen > 1.0e-9f && nowLen > 1.0e-9f) {
            q = glm::normalize(rotationBetween(glm::normalize(q * (rest / restLen)), now / nowLen) * q);
        }
        // LYING FLAT (kFlatBand's note): near the floor, the segment rolled so that the side of
        // its cards that stands out least faces down.
        if (flat && s < m_section[g].size() && nowLen > 1.0e-9f && guide.held[s + 1] < 0.999f) {
            const Section&  sec = m_section[g][s];
            const glm::vec3 d = glm::conjugate(q) * gravityDir; // (the world's down in the segment's rest frame)
            const float     du = glm::dot(d, sec.u), dv = glm::dot(d, sec.v);
            const float     across = std::sqrt(du * du + dv * dv); // (1 lying level, 0 upright)
            int             pick = -1;
            if (across > 1.0e-3f && sec.hMax > sec.hMin + 1.0e-5f) {
                const float lowest = std::min(glm::dot(up, x[s]), glm::dot(up, x[s + 1])) + m_floor.w;
                const float w = std::clamp(1.0f + (across * sec.hMax + m_floorMargin - lowest) / kFlatBand, 0.0f, 1.0f);
                if (w > 0.0f) {
                    const float at = std::atan2(dv, du);
                    // The side that stands out least within a quarter turn of the way down as the
                    // chain carries the segment ...
                    float bestH = 1.0e9f, bestTurn = 0.0f;
                    for (int k = 0; k < kSectionSteps; ++k) {
                        const float turn = wrapPi(sectionAngle(k) - at);
                        if (std::abs(turn) > kQuarterTurn + 1.0e-4f) {
                            continue;
                        }
                        if (sec.h[k] < bestH - 1.0e-6f || (sec.h[k] < bestH + 1.0e-6f && std::abs(turn) < std::abs(bestTurn))) {
                            bestH = sec.h[k];
                            bestTurn = turn;
                            pick = k;
                        }
                    }
                    // ... unless the side it lay on before still lies near enough (kFlatKeepTurn's note).
                    const int before = m_flatSide[g][s];
                    if (before >= 0 && before != pick) {
                        const float turn = wrapPi(sectionAngle(before) - at);
                        if (std::abs(turn) <= kFlatKeepTurn && sec.h[before] <= bestH + kFlatKeepShare * (sec.hMax - sec.hMin)) {
                            pick = before;
                            bestH = sec.h[before];
                            bestTurn = turn;
                        }
                    }
                    // Rolled by w of the way there (by less where the cards would come up by little).
                    const float gain = across * (sectionAt(sec.h, at) - bestH);
                    if (pick >= 0 && gain > 0.0f) {
                        const float roll = -bestTurn * w * std::min(1.0f, gain / kFlatGain);
                        q = glm::normalize(glm::angleAxis(roll, now / nowLen) * q);
                    }
                }
            }
            if (remember) {
                m_flatSide[g][s] = pick;
            }
        }
        m_frames[s] = q;
    }
}

void Sim::cardReach(std::size_t g, const glm::vec3* x, const glm::quat& headQ, const glm::vec3& gravityDir) {
    const Guide&      guide = m_guides[g];
    const std::size_t count = guide.rest.size();
    if (m_reach.size() < count) {
        m_reach.resize(count);
    }
    // The frames as writeJoints draws them, from the nodes as they stand.
    steerFrames(g, x, headQ, gravityDir, true, false);
    // Per node, the most its cards reach along the world's down, in the frames of the segments
    // either side of it (its cards are bound to both, blended across it).
    for (std::size_t n = 0; n < count; ++n) {
        float reach = 0.0f;
        if (n < guide.spread.size() && count >= 2) {
            for (std::size_t s = n > 0 ? n - 1 : 0; s <= n && s + 1 < count; ++s) {
                const glm::vec3 down = glm::conjugate(m_frames[s]) * gravityDir; // (the world's down in the rest frame)
                for (const glm::vec3& e : guide.spread[n]) {
                    reach = std::max(reach, glm::dot(down, e));
                }
            }
        }
        m_reach[n] = reach;
    }
}

void Sim::writeJoints(const glm::mat4& head, bool steer) {
    const glm::mat3 headTurn = glm::mat3(head);
    const glm::quat headQ = glm::normalize(glm::quat_cast(headTurn));
    const glm::mat4 toHead = glm::inverse(head);
    for (std::size_t g = 0; g < m_guides.size(); ++g) {
        const Guide& guide = m_guides[g];
        if (!guide.free()) {
            continue;
        }
        steerFrames(g, m_x[g].data(), headQ, m_gravityPrev, steer, steer);
        for (std::size_t s = 0; s + 1 < guide.rest.size(); ++s) {
            const glm::quat q = m_frames[s];
            glm::mat4       skin = glm::mat4_cast(q);
            skin[3] = glm::vec4(m_x[g][s] - q * guide.rest[s], 1.0f);
            const std::size_t joint = static_cast<std::size_t>(guide.firstJoint) + s;
            if (joint < m_headRelative.size()) {
                m_headRelative[joint] = toHead * skin;
            }
        }
    }
}

} // namespace pose::hair
