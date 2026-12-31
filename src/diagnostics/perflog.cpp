// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file perflog.cpp
 * @brief The performance log: the session's operation times (see perflog.h).
 */
#include "perflog.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>

namespace PerfLog {

namespace {

using Clock = std::chrono::steady_clock;

// THE ACTIVE OPERATIONS: a few slots of name pointers. A scope takes the first empty one and
// empties it when it ends; a reader (a crash handler, the hang watchdog) loads each slot once.
// No lock anywhere: a reader that races a scope's end sees the operation or does not, and either
// is a true answer for the instant it asked.
constexpr int kSlots = 16;
std::atomic<const char*>   g_active[kSlots];
// (When each slot was taken, as a count that only grows: activeOps lists the oldest first, which
// is the order the operations were entered in — the outermost before what it called.)
std::atomic<std::uint64_t> g_activeOrder[kSlots];
std::atomic<std::uint64_t> g_orderNext{1};

std::atomic<Sink> g_sink{nullptr};

struct Table {
    std::mutex                  mutex;
    std::map<std::string, Stat> stats;
};
Table& table() {
    static Table instance; // (a function static: a scope in another file's static initializer finds it made)
    return instance;
}

// The frames' figures as atomics: frame() is on the viewport's hot path.
std::atomic<std::uint64_t> g_frames{0};
std::atomic<std::uint64_t> g_frameMicros{0};
std::atomic<std::uint64_t> g_frameMaxMicros{0};
std::atomic<std::uint64_t> g_over33{0};
std::atomic<std::uint64_t> g_over100{0};
std::atomic<std::uint64_t> g_over1000{0};

Clock::time_point& startPoint() {
    static Clock::time_point began = Clock::now();
    return began;
}

} // namespace

void start() noexcept {
    (void) startPoint();
}

double sinceStartMs() noexcept {
    return std::chrono::duration<double, std::milli>(Clock::now() - startPoint()).count();
}

void record(const char* name, double ms) {
    if (name == nullptr || !(ms >= 0.0)) {
        return; // (a time that is no number is no time)
    }
    Table& t = table();
    const std::lock_guard<std::mutex> lock(t.mutex);
    Stat& stat = t.stats[name];
    if (stat.name.empty()) {
        stat.name = name;
    }
    stat.count += 1;
    stat.totalMs += ms;
    stat.maxMs = std::max(stat.maxMs, ms);
    stat.lastMs = ms;
}

std::vector<Stat> stats() {
    Table& t = table();
    const std::lock_guard<std::mutex> lock(t.mutex);
    std::vector<Stat> out;
    out.reserve(t.stats.size());
    for (const auto& entry : t.stats) {
        out.push_back(entry.second);
    }
    return out;
}

void frame(double ms) noexcept {
    if (!(ms >= 0.0)) {
        return;
    }
    const auto micros = static_cast<std::uint64_t>(ms * 1000.0);
    g_frames.fetch_add(1, std::memory_order_relaxed);
    g_frameMicros.fetch_add(micros, std::memory_order_relaxed);
    std::uint64_t most = g_frameMaxMicros.load(std::memory_order_relaxed);
    while (micros > most && !g_frameMaxMicros.compare_exchange_weak(most, micros, std::memory_order_relaxed)) {
    }
    if (ms > 33.0) {
        g_over33.fetch_add(1, std::memory_order_relaxed);
    }
    if (ms > 100.0) {
        g_over100.fetch_add(1, std::memory_order_relaxed);
    }
    if (ms > 1000.0) {
        g_over1000.fetch_add(1, std::memory_order_relaxed);
    }
}

Frames frames() noexcept {
    Frames f;
    f.count = g_frames.load(std::memory_order_relaxed);
    f.totalMs = static_cast<double>(g_frameMicros.load(std::memory_order_relaxed)) / 1000.0;
    f.maxMs = static_cast<double>(g_frameMaxMicros.load(std::memory_order_relaxed)) / 1000.0;
    f.over33 = g_over33.load(std::memory_order_relaxed);
    f.over100 = g_over100.load(std::memory_order_relaxed);
    f.over1000 = g_over1000.load(std::memory_order_relaxed);
    return f;
}

int activeOps(const char* out[], int max) noexcept {
    // Read every slot once, then put what was found in the order it was entered (an insertion
    // sort over at most kSlots entries, on the stack).
    const char*   names[kSlots];
    std::uint64_t order[kSlots];
    int           found = 0;
    for (int i = 0; i < kSlots; ++i) {
        const char* name = g_active[i].load(std::memory_order_acquire);
        if (name != nullptr) {
            names[found] = name;
            order[found] = g_activeOrder[i].load(std::memory_order_relaxed);
            ++found;
        }
    }
    for (int i = 1; i < found; ++i) {
        const char*         name = names[i];
        const std::uint64_t at = order[i];
        int                 j = i - 1;
        while (j >= 0 && order[j] > at) {
            names[j + 1] = names[j];
            order[j + 1] = order[j];
            --j;
        }
        names[j + 1] = name;
        order[j + 1] = at;
    }
    const int count = std::min(found, max);
    for (int i = 0; i < count; ++i) {
        out[i] = names[i];
    }
    return count;
}

void setSink(Sink sink) noexcept {
    g_sink.store(sink);
}

Scope::Scope(const char* name, double logAtLeastMs) noexcept
    : m_name(name), m_logAtLeastMs(logAtLeastMs), m_began(Clock::now()) {
    for (int i = 0; i < kSlots; ++i) {
        const char* empty = nullptr;
        if (g_active[i].compare_exchange_strong(empty, name, std::memory_order_acq_rel)) {
            g_activeOrder[i].store(g_orderNext.fetch_add(1, std::memory_order_relaxed), std::memory_order_relaxed);
            m_slot = i;
            break;
        }
    }
    // (Every slot taken — sixteen operations deep, or as many at once: this one is timed all the
    // same and simply not listed as active.)
}

double Scope::elapsedMs() const noexcept {
    return std::chrono::duration<double, std::milli>(Clock::now() - m_began).count();
}

void Scope::finish() {
    if (m_done) {
        return;
    }
    m_done = true;
    const double ms = elapsedMs();
    if (m_slot >= 0) {
        g_active[m_slot].store(nullptr, std::memory_order_release);
    }
    record(m_name, ms);
    if (ms >= m_logAtLeastMs) {
        if (const Sink sink = g_sink.load()) {
            sink(m_name, ms, m_note.c_str());
        }
    }
}

Scope::~Scope() {
    // (A destructor must not throw: the table's lock and the sink's print are the only things
    // here that could, and an operation's time is not worth ending the program over.)
    try {
        finish();
    } catch (...) {
    }
}

} // namespace PerfLog
