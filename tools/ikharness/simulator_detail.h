// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file simulator_detail.h
 * @brief What the two halves of the drag-loop simulator share and nothing else needs:
 *        simulator.cpp (the public entry points and the idle-joint pass) and scenariorun.cpp (the
 *        measured run, ScenarioRun). Inline, so that each is defined once.
 */

#ifndef IKHARNESS_SIMULATOR_DETAIL_H
#define IKHARNESS_SIMULATOR_DETAIL_H

#include "simulator.h"

#include "armature.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstddef>
#include <random>
#include <string>
#include <vector>

namespace ikharness {

/// The bone list with every local bind translation scaled by @p scale (a 0.54 child).
inline std::vector<pose::ArmatureBone> scaledBones(const std::vector<pose::ArmatureBone>& bones, float scale) {
    std::vector<pose::ArmatureBone> out = bones;
    for (pose::ArmatureBone& b : out) {
        b.localBindTranslation *= scale;
    }
    return out;
}

/// The bones a comma-separated list of canonical names resolves to on @p arm (the trace probes').
inline std::vector<int> resolveBoneList(const pose::Armature& arm, const char* commaSeparated) {
    std::vector<int> out;
    const std::string names(commaSeparated != nullptr ? commaSeparated : "");
    std::size_t from = 0;
    while (from <= names.size()) {
        const std::size_t comma = names.find(',', from);
        const std::string name = names.substr(from, comma == std::string::npos ? std::string::npos : comma - from);
        from = comma == std::string::npos ? names.size() + 1 : comma + 1;
        const int idx = resolveBone(arm, name);
        if (idx >= 0) {
            out.push_back(idx);
        }
    }
    return out;
}

/// The REVERSAL OVERLAP of a step against the step before it (m): how far it goes back over
/// the previous one — 0 when it does not, or when either is no step at all. @p stepMoved is the
/// caller's own test that THIS step is one (each tremble measure keeps the test it was gated on).
inline double reversalOverlap(const glm::vec3& step, const glm::vec3& prevStep, bool stepMoved) {
    const float pl = glm::length(prevStep);
    if (pl > 1e-6f && stepMoved) {
        const float against = -glm::dot(step, prevStep) / pl;
        if (against > 0.0f) {
            return std::min(static_cast<double>(against), static_cast<double>(pl));
        }
    }
    return 0.0;
}

/// THE SCRIPTED CURSOR at @p tick (it mirrors VulkanWindow::benchAdvance): on the path segment the
/// tick falls in, @p start plus the two waypoints' offsets blended by the tick's share of the
/// segment. @p timing gives the ticks and @p offsets the offsets — the same list, except under
/// Scenario::toRest, whose offsets are replaced. Writes @p raw and the segment @p seg; false, with
/// @p raw untouched, once the tick is past the last waypoint (mouse-up).
inline bool scriptedCursor(const std::vector<Waypoint>& timing, const std::vector<Waypoint>& offsets, int tick,
                           const glm::vec3& start, glm::vec3& raw, std::size_t& seg) {
    seg = timing.size();
    for (std::size_t s = 1; s < timing.size(); ++s) {
        if (tick <= timing[s].tick) {
            const float f = static_cast<float>(tick - timing[s - 1].tick) /
                            static_cast<float>(timing[s].tick - timing[s - 1].tick);
            raw = start + glm::mix(offsets[s - 1].offset, offsets[s].offset, f);
            seg = s - 1;
            break;
        }
    }
    return seg < timing.size();
}

/// The cursor's per-tick NOISE (Scenario::cursorNoise): one draw per axis, each within +-@p amount.
/// The one definition for the measured run and the idle pass, which must draw the same noise.
inline void addCursorNoise(glm::vec3& raw, std::mt19937& rng, std::uniform_real_distribution<float>& noise,
                           float amount) {
    // THE ORDER IS Z, Y, X - and stated, since 2026-12-01. Until then the three draws were the
    // arguments of one constructor call, `glm::vec3(noise(rng), noise(rng), noise(rng))`, whose
    // order of evaluation the language leaves to the compiler: MSVC takes them right to left, the
    // noisy phases' gates are calibrated on what that gives, and a compiler that goes left to right
    // would have run those phases under another cursor. Three statements in MSVC's order are the
    // same numbers on MSVC (the eight reference rigs' noisy phases byte-identical) and the same
    // DRAWS everywhere. (The distribution's mapping of a draw onto [-1, 1) is still the standard
    // library's own: another library may differ in the last digits.)
    const float nz = noise(rng);
    const float ny = noise(rng);
    const float nx = noise(rng);
    raw += glm::vec3(nx, ny, nz) * amount;
}

} // namespace ikharness

#endif // IKHARNESS_SIMULATOR_DETAIL_H
