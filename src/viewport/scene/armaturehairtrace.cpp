// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturehairtrace.cpp
 * @brief THE HAIR, the Armature's side: WHAT IS READ OF IT — the traces (POSESTUDIO_HAIR_TRACE:
 *        what setHair took in, each tick's fastest node, fold, swing and pushes) and the measures
 *        the scripted tests read (how far the hair swings from riding the head, how deep a node
 *        stands in the skin, how low it hangs over the floor). Nothing here changes the hair.
 *        armaturehair.cpp has the lifecycle, hair.h the model. Qt-free (std + GLM).
 */

#include "armature.h"
#include "armaturehair_detail.h"

#include "ikmath.h" // normalizedFrame
#include "ikrig.h"
#include "skinshell.h"
#include "softbodysettings.h" // hairWeight (the hang's share: hairOffHangMm)

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace pose {

using namespace hairdetail;

namespace hairdetail {

void reportHair(const std::vector<hair::Guide>& guides, int jointCount, int headBone, std::size_t fieldCount,
                const std::vector<std::vector<float>>& restHead, const std::vector<std::vector<float>>& restBody) {
    int free = 0;
    for (const hair::Guide& g : guides) {
        free += g.free() ? 1 : 0;
    }
    std::fprintf(stderr, "[hair] %zu guides (%d free), %d joints, hanging from bone %d; %zu fields to keep out of\n", guides.size(), free,
                 jointCount, headBone, fieldCount);
    // The rest distances: how many free nodes stand inside the head's skin, the body's.
    int   insideHead = 0, insideBody = 0, nodes = 0;
    float headLo = 1.0e9f, bodyLo = 1.0e9f;
    for (std::size_t g = 0; g < guides.size(); ++g) {
        for (std::size_t n = 0; n < guides[g].rest.size(); ++n) {
            if (guides[g].held[n] >= 0.999f) {
                continue;
            }
            ++nodes;
            insideHead += restHead[g][n] < 0.0f ? 1 : 0;
            insideBody += restBody[g][n] < 0.0f ? 1 : 0;
            headLo = std::min(headLo, restHead[g][n]);
            bodyLo = std::min(bodyLo, restBody[g][n]);
        }
    }
    std::fprintf(stderr, "[hair] %d free nodes: %d inside the head's skin as modelled (deepest %.1f mm), %d inside the body's (deepest %.1f mm)\n",
                 nodes, insideHead, static_cast<double>(headLo * 1000.0f), insideBody, static_cast<double>(bodyLo * 1000.0f));
    // How far the free nodes' cards stand from their centrelines (the spread the floor reads).
    std::vector<float> widest;
    for (const hair::Guide& g : guides) {
        for (std::size_t n = 0; n < g.spread.size() && n < g.held.size(); ++n) {
            if (g.held[n] >= 0.999f) {
                continue;
            }
            float most = 0.0f;
            for (const glm::vec3& e : g.spread[n]) {
                most = std::max(most, glm::length(e));
            }
            widest.push_back(most);
        }
    }
    if (!widest.empty()) {
        std::sort(widest.begin(), widest.end());
        const auto at = [&widest](float share) {
            return static_cast<double>(widest[std::min(widest.size() - 1, static_cast<std::size_t>(share * static_cast<float>(widest.size())))] * 1000.0f);
        };
        std::fprintf(stderr, "[hair] the free nodes' cards stand off their centrelines by %.1f mm (median), %.1f (90%%), %.1f at most\n", at(0.5f),
                     at(0.9f), static_cast<double>(widest.back() * 1000.0f));
    }
    // Guides that turn sharply as modelled (a centreline that doubles back).
    for (std::size_t g = 0; g < guides.size(); ++g) {
        const std::vector<glm::vec3>& r = guides[g].rest;
        for (std::size_t n = 1; n + 1 < r.size(); ++n) {
            const glm::vec3 a = r[n] - r[n - 1], b = r[n + 1] - r[n];
            const float     la = glm::length(a), lb = glm::length(b);
            if (la < 1.0e-6f || lb < 1.0e-6f) {
                continue;
            }
            const float turn = std::acos(std::clamp(glm::dot(a, b) / (la * lb), -1.0f, 1.0f)) * 57.29578f;
            if (turn > 60.0f) {
                std::fprintf(stderr, "[hair] guide %zu (%zu nodes, %s) turns %.0f deg at node %zu: segments %.1f and %.1f mm\n", g, r.size(),
                             guides[g].free() ? "free" : "held", static_cast<double>(turn), n, static_cast<double>(la * 1000.0f),
                             static_cast<double>(lb * 1000.0f));
                if (kHairTrace >= 3) {
                    for (std::size_t k = 0; k < r.size(); ++k) {
                        std::fprintf(stderr, "[hair]   node %zu (%.4f %.4f %.4f) held %.2f\n", k, static_cast<double>(r[k].x),
                                     static_cast<double>(r[k].y), static_cast<double>(r[k].z), static_cast<double>(guides[g].held[k]));
                    }
                }
            }
        }
    }
}

void traceHeadMove(const glm::mat4& was, const glm::mat4& now) {
    const glm::quat qa = glm::normalize(glm::quat_cast(glm::mat3(was))), qb = glm::normalize(glm::quat_cast(glm::mat3(now)));
    const float     turn = 2.0f * std::acos(std::min(1.0f, std::abs(glm::dot(qa, qb)))) * 57.29578f;
    std::fprintf(stderr, "[hair-head] tick %d: the head moved %.1f mm and turned %.2f deg since the last step\n", g_traceTick,
                 static_cast<double>(glm::length(glm::vec3(now[3]) - glm::vec3(was[3])) * 1000.0f), static_cast<double>(turn));
}

void traceHairTick(const hair::Sim& sim, float dt, float stepMs, float swingMean, float swingMost, bool still) {
    // The most-folded chain (the largest turn between two segments).
    float foldMost = 0.0f;
    int   foldGuide = -1, foldNode = -1;
    for (std::size_t g = 0; g < sim.guides().size(); ++g) {
        const std::vector<glm::vec3>& x = sim.nodes()[g];
        for (std::size_t n = 1; n + 1 < x.size(); ++n) {
            const glm::vec3 a = x[n] - x[n - 1], b = x[n + 1] - x[n];
            const float     la = glm::length(a), lb = glm::length(b);
            if (la > 1.0e-6f && lb > 1.0e-6f) {
                const float turn = std::acos(std::clamp(glm::dot(a, b) / (la * lb), -1.0f, 1.0f)) * 57.29578f;
                if (turn > foldMost) {
                    foldMost = turn;
                    foldGuide = static_cast<int>(g);
                    foldNode = static_cast<int>(n);
                }
            }
        }
    }
    // The fastest node, and how many move faster than a centimetre a second.
    float fastest = 0.0f;
    int   fastGuide = -1, fastNode = -1, fastCount = 0;
    for (std::size_t g = 0; g < sim.velocities().size(); ++g) {
        for (std::size_t n = 0; n < sim.velocities()[g].size(); ++n) {
            const float speed = glm::length(sim.velocities()[g][n]);
            fastCount += speed > 0.01f ? 1 : 0;
            if (speed > fastest) {
                fastest = speed;
                fastGuide = static_cast<int>(g);
                fastNode = static_cast<int>(n);
            }
        }
    }
    int         travelGuide = -1, travelNode = -1, tickGuide = -1, tickNode = -1;
    const float travel = sim.fastestTravel(travelGuide, travelNode);
    const float tickTravel = sim.tickTravel(tickGuide, tickNode);
    std::fprintf(stderr, "[hair-fast] tick %d: %d nodes over 1 cm/s, the fastest %.3f m/s (guide %d node %d of %zu); travels %.3f m/s (guide %d node %d); over the tick %.3f m/s (guide %d node %d)\n",
                 g_traceTick, fastCount, static_cast<double>(fastest), fastGuide, fastNode,
                 fastGuide >= 0 ? sim.nodes()[static_cast<std::size_t>(fastGuide)].size() : std::size_t{0}, static_cast<double>(travel), travelGuide,
                 travelNode, static_cast<double>(tickTravel), tickGuide, tickNode);
    std::fprintf(stderr, "[hair-tick] %d dt %.4f (%.2f ms) swing %.1f/%.1f mm, fold %.0f deg (guide %d node %d), pushes head %d body %d floor %d (most %.1f mm)%s\n",
                 g_traceTick++, static_cast<double>(dt), static_cast<double>(stepMs), static_cast<double>(swingMean), static_cast<double>(swingMost),
                 static_cast<double>(foldMost), foldGuide, foldNode, g_pushHead, g_pushBody, g_pushFloor, static_cast<double>(g_pushMost * 1000.0f),
                 still ? " still" : "");
    g_pushHead = g_pushBody = g_pushFloor = 0;
    g_pushMost = 0.0f;
}

} // namespace hairdetail

void Armature::hairSwingMm(float& mean, float& most, int* countOut) const {
    mean = most = 0.0f;
    const glm::mat4 head = hairHeadSkin();
    int             count = 0;
    for (std::size_t g = 0; g < m_hair.guides().size(); ++g) {
        const hair::Guide& guide = m_hair.guides()[g];
        if (!guide.free()) {
            continue;
        }
        for (std::size_t n = 0; n < guide.rest.size(); ++n) {
            if (guide.held[n] >= 0.999f) {
                continue;
            }
            const glm::vec3 rigid = glm::vec3(head * glm::vec4(guide.rest[n], 1.0f));
            const float     d = glm::length(m_hair.nodes()[g][n] - rigid) * 1000.0f;
            mean += d;
            most = std::max(most, d);
            ++count;
        }
    }
    if (count > 0) {
        mean /= static_cast<float>(count);
    }
    if (countOut != nullptr) {
        *countOut = count; // (the nodes averaged: a reading of several figures' hair weighs each by it)
    }
}

void Armature::hairFloatDeg(float& mean, float& most, int* countOut) const {
    int count = 0;
    m_hair.floating(hairHeadSkin(), hairGravity(), mean, most, count);
    if (countOut != nullptr) {
        *countOut = count; // (the segments averaged: a reading of several figures' hair weighs each by it)
    }
}

void Armature::hairLeanDeg(float& mean, float& most, int* countOut) const {
    int count = 0;
    m_hair.leaning(hairGravity(), mean, most, count);
    if (countOut != nullptr) {
        *countOut = count; // (the locks averaged)
    }
}

void Armature::hairOffHangMm(float& mean, float& most, int* countOut) const {
    int count = 0;
    m_hair.fromHang(hairHeadSkin(), hairGravity(), softbody::hairWeight(), mean, most, count);
    mean *= 1000.0f;
    most *= 1000.0f;
    if (countOut != nullptr) {
        *countOut = count;
    }
}

float Armature::hairDepthMm(std::string* where) const {
    // How much deeper than as modelled a node stands in the body's skin (the fields as posed) —
    // of the nodes the simulation keeps out of it: a guide's root and a node held whole ride the
    // head, and where they stand is the head's (the collision's own rule: hairsubstep.cpp's step
    // 3, follow). Counted with them, a nape root riding the head read 5.8 mm in the neck's skin
    // under a bowed head, which no step of the hair could have changed.
    // "As modelled" is the MARGIN the collision keeps the node at (Sim::marginHead / marginBody:
    // what the fields read at its styled place, their rim readings included), the collision's own
    // number: read off the valid readings alone, a node that stands deep in a shoulder as modelled
    // — where no field names its bone's skin at bind — was allowed nothing, and read 52 mm "deeper
    // than modelled" the moment a pose brought a field to name it, with no step having moved it.
    const IkRig*     rig = hairRig();
    const SkinShell* shell = rig != nullptr ? rig->skin() : nullptr;
    if (shell == nullptr || m_hair.empty()) {
        return 0.0f;
    }
    float worst = 0.0f;
    for (std::size_t g = 0; g < m_hair.guides().size(); ++g) {
        const hair::Guide& guide = m_hair.guides()[g];
        if (!guide.free()) {
            continue;
        }
        for (std::size_t n = 1; n < guide.rest.size(); ++n) {
            if (guide.held[n] >= 0.999f) {
                continue;
            }
            const glm::vec3& p = m_hair.nodes()[g][n];
            for (std::size_t f = 0; f < m_hairFieldBones.size(); ++f) {
                const std::size_t b = static_cast<std::size_t>(m_hairFieldBones[f]);
                const glm::mat3   turn = normalizedFrame(m_poseGlobal[b]);
                float             d = 0.0f, validity = 0.0f, slope = 1.0f;
                glm::vec3         out(0.0f);
                if (!shell->field(static_cast<int>(b)).sample(glm::transpose(turn) * (p - glm::vec3(m_poseGlobal[b][3])), d, out, validity, slope) ||
                    validity < kHairFieldValidity) {
                    continue;
                }
                const float allowed = std::min(0.0f, m_hairFieldHead[f] ? m_hair.marginHead()[g][n] : m_hair.marginBody()[g][n]);
                const float depth = (allowed - d) * 1000.0f;
                if (depth > worst) {
                    worst = depth;
                    if (where != nullptr) {
                        *where = "guide " + std::to_string(g) + " node " + std::to_string(n) + " of " +
                                 std::to_string(guide.rest.size()) + ", in the skin of " + boneName(b);
                    }
                }
            }
        }
    }
    return worst;
}

float Armature::hairFloorMm() const {
    float lowest = 1.0e9f;
    for (const std::vector<glm::vec3>& nodes : m_hair.nodes()) {
        for (const glm::vec3& p : nodes) {
            lowest = std::min(lowest, (m_transform * glm::vec4(p, 1.0f)).y);
        }
    }
    return lowest < 1.0e8f ? lowest * 1000.0f : 0.0f;
}

} // namespace pose
