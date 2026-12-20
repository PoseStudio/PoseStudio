// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file resourcesample.h
 * @brief THE MONITOR'S DATA: one reading of what the computer is doing (ResourceSample), the
 *        graphics cards it has (ResourceAdapter), and the readings kept (ResourceHistory).
 *
 * Plain data, std only — no Qt, no platform header: the readers (resourcereader.h) fill it, the
 * sampler (resourcesampler.h) keeps it, the Performance tab (monitorpanel.h) draws it, and the check
 * tool (tools/monitor) reads it without any of them.
 *
 * WHAT IS READ, and of whom. Three subjects, each with the same few numbers:
 *   - THE COMPUTER: how busy its processor is and what power it draws, how much of its memory
 *     is in use, how busy its disks are and what is read from and written to them;
 *   - POSESTUDIO, this process — a Cycles render runs in it;
 *   - THE AI HELPER, the AI Enhance pass's own process (engines/enhance), while there is one.
 * And per GRAPHICS CARD: how busy it is, its own (DEDICATED) memory in use, and the SHARED memory
 * — the computer's memory the card's driver borrows once the card's own is full, which is what
 * makes a render crawl — for the card as a whole and for each of the two processes; and, where
 * its driver says, the card's temperature and the power it draws.
 *
 * NOT READ: THE PROCESSOR'S TEMPERATURE. Windows gives programs none: a processor's own sensor is
 * read through a kernel driver (what the hardware monitors install), and the one thing the system
 * does offer, its ACPI "thermal zone", is on many computers a fixed number — on the laptop this
 * was written on, 80.05 degrees at idle and flat out alike (measured 2026-12-16). A number that
 * is not the processor's temperature is not shown as one.
 *
 * EVERY NUMBER CARRIES WHETHER IT WAS READ. A platform, a driver or a card that does not say
 * something leaves it not valid, and the tab then says "not available" where it would have drawn
 * a line: nothing here is ever guessed.
 */

#ifndef POSESTUDIO_RESOURCESAMPLE_H
#define POSESTUDIO_RESOURCESAMPLE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pose {

/// The most graphics cards a reading holds (the cards beyond are not read: a workstation with
/// more shows its first four by memory).
constexpr int kMostResourceAdapters = 4;

/// ONE GRAPHICS CARD, as the computer names it — what does not change from reading to reading.
struct ResourceAdapter {
    std::string   name;               ///< "NVIDIA GeForce RTX 3060 Laptop GPU"
    std::uint64_t dedicatedBytes = 0; ///< the card's own memory (0: not said — an integrated chip has little or none)
    std::uint64_t sharedBytes = 0;    ///< the most of the computer's memory its driver may borrow (0: not said)
};

/// A PROCESS's share of the computer: PoseStudio's, or the AI helper's.
struct ResourceProcess {
    bool          valid = false;   ///< the process is there and was read
    float         cpuPercent = 0;  ///< of the WHOLE processor (every core): comparable with the computer's
    std::uint64_t memoryBytes = 0; ///< the memory it has in use (its working set)
};

/// A process's share of one graphics card.
struct ResourceCardProcess {
    bool          valid = false;
    /// Whether busyPercent is KNOWN. The system counts a process's work on a card engine by
    /// engine, and some work it does not count at all (an NVIDIA card's CUDA and OptiX work under
    /// Windows shows on no engine): where the card says it is far busier than its engines add
    /// up to, whose work that is cannot be told, and a process's share is not valid.
    bool          busyValid = false;
    float         busyPercent = 0;    ///< its busiest engine on the card
    std::uint64_t dedicatedBytes = 0; ///< of the card's own memory
    std::uint64_t sharedBytes = 0;    ///< of the computer's memory, borrowed for it
};

/// ONE GRAPHICS CARD in one reading.
struct ResourceCard {
    bool          busyValid = false;
    float         busyPercent = 0;     ///< the card's busiest engine (what a task manager shows)
    bool          memoryValid = false;
    std::uint64_t dedicatedBytes = 0;  ///< of its own memory, in use by every program
    std::uint64_t sharedBytes = 0;     ///< of the computer's memory, borrowed by every program
    bool          temperatureValid = false;
    float         temperatureC = 0;
    bool          powerValid = false;
    float         powerWatts = 0;
    ResourceCardProcess app;    ///< PoseStudio on this card
    ResourceCardProcess helper; ///< the AI helper on this card
};

/// ONE READING.
struct ResourceSample {
    double        seconds = 0;        ///< when, on the sampler's own clock (seconds since it was made)
    bool          cpuValid = false;
    float         cpuPercent = 0;     ///< the whole processor, 0..100
    bool          memoryValid = false;
    std::uint64_t memoryBytes = 0;    ///< the computer's memory in use
    std::uint64_t memoryTotalBytes = 0;
    bool          cpuPowerValid = false;
    float         cpuPowerWatts = 0;  ///< what the processor draws: its package(s) — cores, cache, built-in graphics
    bool          diskValid = false;
    float         diskBusyPercent = 0;         ///< the BUSIEST disk's active time, 0..100
    double        diskReadBytesPerSecond = 0;  ///< read from every disk, by every program
    double        diskWriteBytesPerSecond = 0; ///< written to every disk
    ResourceProcess app;              ///< PoseStudio
    ResourceProcess helper;           ///< the AI helper (not valid while none runs)
    int           cardCount = 0;      ///< how many of cards[] were read (the adapters' order)
    ResourceCard  cards[kMostResourceAdapters];
};

/// A MOMENT WORTH MARKING on the graphs: a render began, the AI Enhance pass ended.
struct ResourceMarker {
    double      seconds = 0;
    std::string text;
    bool        begins = false; ///< a render or a pass BEGAN here (false: it ended, or a plain mark)
};

/// THE READINGS KEPT: the newest @p capacity of them, oldest first — a ring (a reading a second
/// for half an hour is 1,800). Not thread-safe: it is the sampler's, on the thread that owns it.
class ResourceHistory {
public:
    explicit ResourceHistory(std::size_t capacity = 1800) : m_capacity(capacity > 0 ? capacity : 1) {
        m_samples.reserve(m_capacity);
    }

    void add(const ResourceSample& sample) {
        if (m_samples.size() < m_capacity) {
            m_samples.push_back(sample);
        } else {
            m_samples[m_first] = sample;
            m_first = (m_first + 1) % m_capacity;
        }
        ++m_added;
    }
    void addMarker(const ResourceMarker& marker) {
        m_markers.push_back(marker);
        // (Markers older than every reading kept say nothing any more.)
        while (m_markers.size() > 1 && !empty() && m_markers.front().seconds < at(0).seconds) {
            m_markers.erase(m_markers.begin());
        }
    }
    void clear() {
        m_samples.clear();
        m_markers.clear();
        m_first = 0;
    }

    std::size_t size() const { return m_samples.size(); }
    bool        empty() const { return m_samples.empty(); }
    std::size_t capacity() const { return m_capacity; }
    /// Reading @p index, 0 the oldest kept.
    const ResourceSample& at(std::size_t index) const { return m_samples[(m_first + index) % m_samples.size()]; }
    const ResourceSample& newest() const { return at(size() - 1); }
    /// How many readings were ever added (the kept ones are the last size() of them).
    std::uint64_t added() const { return m_added; }
    const std::vector<ResourceMarker>& markers() const { return m_markers; }

private:
    std::size_t                 m_capacity;
    std::size_t                 m_first = 0;
    std::uint64_t               m_added = 0;
    std::vector<ResourceSample> m_samples;
    std::vector<ResourceMarker> m_markers;
};

/// THE TIME THE GRAPHS SHOW, chosen by what happened (the Performance tab had a Span list
/// first — 1, 5 or 30 minutes — and the user asked what it was for): FROM A FEW SECONDS BEFORE
/// THE LAST RUN BEGAN UNTIL NOW — the stretch one came to look at, whether it took twenty seconds
/// or twenty minutes — and before any run, the last minute.
///   - "the last run" is the last mark that begins something, and with it the run right before
///     it when that one ended no more than kSpanChainSeconds earlier (Render AI's Cycles render
///     and the AI pass that follows it are one run);
///   - never less than kSpanLeastSeconds (a window just opened is not a sliver), and no further
///     back than the readings kept (half an hour).
struct ResourceSpan {
    double from = 0;
    double to = 0;
};
inline constexpr double kSpanLeadSeconds = 5.0;   ///< shown before the run began
inline constexpr double kSpanChainSeconds = 5.0;  ///< an end and a beginning this close are one run
inline constexpr double kSpanIdleSeconds = 60.0;  ///< shown while no run is among the readings kept
inline constexpr double kSpanLeastSeconds = 30.0; ///< the least shown

inline ResourceSpan resourceSpanShown(const ResourceHistory& history) {
    ResourceSpan span;
    if (history.empty()) {
        return span;
    }
    span.to = history.newest().seconds;
    const double oldest = history.at(0).seconds;
    const std::vector<ResourceMarker>& marks = history.markers();
    double began = span.to - kSpanIdleSeconds + kSpanLeadSeconds;
    for (std::size_t i = marks.size(); i-- > 0;) {
        if (!marks[i].begins) {
            continue;
        }
        // The last beginning — and the run before it, as long as each ended right before the next began.
        std::size_t first = i;
        while (first >= 2 && !marks[first - 1].begins && marks[first - 2].begins &&
               marks[first].seconds - marks[first - 1].seconds <= kSpanChainSeconds) {
            first -= 2;
        }
        began = marks[first].seconds;
        break;
    }
    span.from = began - kSpanLeadSeconds;
    if (span.from < oldest) {
        span.from = oldest;
    }
    if (span.to - span.from < kSpanLeastSeconds) {
        span.from = span.to - kSpanLeastSeconds;
    }
    return span;
}

} // namespace pose

#endif // POSESTUDIO_RESOURCESAMPLE_H
