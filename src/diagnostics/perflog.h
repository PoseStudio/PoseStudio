// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file perflog.h
 * @brief THE PERFORMANCE LOG: how long the application's operations take, kept for the session.
 *
 * Three things, all cheap enough to be always on:
 *
 *   - A SCOPE (`PerfLog::Scope scope("import.figure");`) times one operation. When it ends the
 *     time joins the operation's running figures (how often, in all, the longest, the last) and,
 *     if it took long enough to matter, one line goes to the log: `[perf] import.figure 3120 ms`.
 *     While it runs the operation is ACTIVE: a crash report and the hang watchdog say what the
 *     application was in the middle of (activeOps — read without a lock, so a crash handler may).
 *   - record() files a time measured elsewhere (a render that ends in another function than
 *     it began in).
 *   - frame() files one viewport frame's work — two atomics, no lock: called per frame.
 *
 * The figures are written to the log when the session ends (AppLog::finish) and travel in an
 * error report (ErrorReporter): a report then says how this computer was doing, not only what
 * went wrong.
 *
 * std only — no Qt, no Vulkan: any layer of the application may time itself. AN OPERATION'S NAME
 * MUST BE A STRING LITERAL (it is kept by pointer, and read by a crash handler after the scope's
 * frame may be gone): "area.what", lower case, e.g. "import.figure", "render.cycles".
 */

#ifndef POSESTUDIO_PERFLOG_H
#define POSESTUDIO_PERFLOG_H

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace PerfLog {

/// One operation's figures for the session so far.
struct Stat {
    std::string   name;
    std::uint64_t count = 0;
    double        totalMs = 0.0;
    double        maxMs = 0.0;
    double        lastMs = 0.0;
};

/// The viewport's frames for the session so far (the work of drawing one, on the GUI thread).
struct Frames {
    std::uint64_t count = 0;
    double        totalMs = 0.0;
    double        maxMs = 0.0;
    std::uint64_t over33 = 0;   ///< frames whose work took over 33 ms (under 30 a second)
    std::uint64_t over100 = 0;  ///< … over 100 ms: a visible hitch
    std::uint64_t over1000 = 0; ///< … over a second: a stall
};

/// Files one time under @p name (a string literal). Thread-safe.
void record(const char* name, double ms);

/// Every operation's figures, by name. Thread-safe.
std::vector<Stat> stats();

/// Files one viewport frame's work. Lock-free.
void frame(double ms) noexcept;
Frames frames() noexcept;

/// The operations running now, the oldest first: at most @p max pointers to their names are put
/// into @p out; returns how many. Lock-free and allocation-free (a crash handler calls it).
int activeOps(const char* out[], int max) noexcept;

/// Where a finished scope's line goes (the log). Null by default: nothing is printed. @p note is
/// the scope's note ("" for none).
using Sink = void (*)(const char* name, double ms, const char* note);
void setSink(Sink sink) noexcept;

/// Milliseconds since the process's performance clock was first read (its first use: start()).
double sinceStartMs() noexcept;
/// Reads the clock for the first time: call first thing in main().
void start() noexcept;

/// One timed operation. Not copyable; lives on the stack of the function that does the work.
class Scope {
public:
    /// @p name: a string literal. @p logAtLeastMs: the least time worth a line in the log (the
    /// figures are kept whatever it took).
    explicit Scope(const char* name, double logAtLeastMs = 50.0) noexcept;
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

    /// A word about this run of the operation, for its log line ("fbx", "2048x1152").
    void setNote(std::string note) { m_note = std::move(note); }
    double elapsedMs() const noexcept;
    /// Ends the scope now (its destructor then does nothing): for an operation that ends before
    /// its function does.
    void finish();

private:
    const char*                           m_name;
    double                                m_logAtLeastMs;
    std::chrono::steady_clock::time_point m_began;
    std::string                           m_note;
    int                                   m_slot = -1;
    bool                                  m_done = false;
};

} // namespace PerfLog

#endif // POSESTUDIO_PERFLOG_H
