// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file report.h
 * @brief The harness's reporting: each phase records named metrics (Gate), the ones with a limit
 *        are GATES, and the Report tallies pass/fail/skip and prints one block per phase.
 *
 * Gates are regression guards set from measured behaviour, not specs — a phase gates the metrics
 * that once failed, and prints the rest as `info` rows under --verbose. `--only <substring>`
 * filters phases through Report::wants — by the KEY each phase block asks for (`kneel`, `bench`),
 * not by the name it prints; `--only =<key>` asks for one key exactly; `--list` prints the keys.
 */

#ifndef IKHARNESS_REPORT_H
#define IKHARNESS_REPORT_H

#include <string>
#include <utility>
#include <vector>

namespace ikharness {

struct Gate {
    std::string name;
    double      value = 0.0;
    double      limit = 0.0;
    bool        lessIsBetter = true;
    bool        gated = true;
};

struct Report {
    int  phases = 0;
    int  failedPhases = 0;
    int  skippedPhases = 0;
    bool verbose = false;
    /// --only: empty = every phase; `=key` = the phases of exactly that key; else the phases whose
    /// key CONTAINS the text (`kneel` runs kneel, kneel-allfours, kneel-heels, ...).
    std::string only;
    /// --list: NOTHING runs - wants() answers false and records each key it is asked, under the
    /// group named last (group()). The list is then the code's own, in running order.
    bool listing = false;
    mutable std::vector<std::pair<std::string, std::vector<std::string>>> listed;

    /// Whether the phase block keyed @p key is to run (see `only`, `listing`).
    bool wants(const std::string& key) const;
    /// Names the group the keys asked next belong to (a phase family); only --list reads it.
    void group(const char* name) const;

    /// Prints the phase block and tallies it: a phase FAILS when any gated metric is past its
    /// limit or is not a number (gatePasses). Info rows print only in verbose mode.
    void phase(const std::string& name, const std::vector<Gate>& gates);

    void skip(const std::string& name, const char* why);
};

/// Whether @p g holds: an info row always does; a gated one when its value is a NUMBER on the
/// right side of its limit. A NaN or an infinity fails whichever way the gate reads - a solve
/// that blew up must never read as green.
bool gatePasses(const Gate& g);

/// A gated metric that must stay at or below @p limit.
Gate gateMax(const char* name, double value, double limit);
/// A gated metric that must stay at or above @p limit.
Gate gateMin(const char* name, double value, double limit);
/// An ungated metric, printed under --verbose.
Gate info(const char* name, double value);

} // namespace ikharness

#endif // IKHARNESS_REPORT_H
