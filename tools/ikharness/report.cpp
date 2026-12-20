// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file report.cpp
 * @brief Report printing and tallying (see report.h).
 */

#include "report.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ikharness {

bool Report::wants(const std::string& key) const {
    if (listing) {
        if (listed.empty()) {
            listed.emplace_back("", std::vector<std::string>{});
        }
        std::vector<std::string>& keys = listed.back().second;
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) { // (a key several blocks share: once)
            keys.push_back(key);
        }
        return false;
    }
    if (only.empty()) {
        return true;
    }
    if (only[0] == '=') {
        return key.compare(0, std::string::npos, only, 1, std::string::npos) == 0;
    }
    return key.find(only) != std::string::npos;
}

void Report::group(const char* name) const {
    if (listing) {
        listed.emplace_back(name, std::vector<std::string>{});
    }
}

bool gatePasses(const Gate& g) {
    return !g.gated || (std::isfinite(g.value) && (g.lessIsBetter ? g.value <= g.limit : g.value >= g.limit));
}

void Report::phase(const std::string& name, const std::vector<Gate>& gates) {
    ++phases;
    // ONE verdict per gate (gatePasses), for the phase's tally and for the row's mark alike. They
    // were two predicates - `value > limit` fails the phase, `value <= limit` leaves the row
    // unmarked - which agree on every number and on no NaN: a solve that blew up printed
    // `nan <= 5.0000   <-- FAIL` under a [PASS], with the exit code 0.
    bool ok = true;
    for (const Gate& g : gates) {
        ok = ok && gatePasses(g);
    }
    if (!ok) {
        ++failedPhases;
    }
    std::printf("%s %s\n", ok ? "[PASS]" : "[FAIL]", name.c_str());
    for (const Gate& g : gates) {
        const bool gateOk = gatePasses(g);
        if (g.gated) {
            std::printf("       %-34s %10.4f  %s %.4f%s\n", g.name.c_str(), g.value,
                        g.lessIsBetter ? "<=" : ">=", g.limit, gateOk ? "" : "   <-- FAIL");
        } else if (verbose) {
            std::printf("       %-34s %10.4f\n", g.name.c_str(), g.value);
        }
    }
}

void Report::skip(const std::string& name, const char* why) {
    ++phases;
    ++skippedPhases;
    std::printf("[SKIP] %s (%s)\n", name.c_str(), why);
}

Gate gateMax(const char* name, double value, double limit) { return {name, value, limit, true, true}; }
Gate gateMin(const char* name, double value, double limit) { return {name, value, limit, false, true}; }
Gate info(const char* name, double value) { return {name, value, 0.0, true, false}; }

} // namespace ikharness
