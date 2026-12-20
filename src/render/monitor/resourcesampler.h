// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file resourcesampler.h
 * @brief THE MONITOR'S SAMPLER: reads the computer once a second ON A THREAD OF ITS OWN and keeps
 *        the last half hour of readings for whoever draws them (monitorpanel.h).
 *
 * WHY A THREAD. A reading asks the operating system for a few hundred counters (every program's
 * share of every graphics card); that takes milliseconds, sometimes tens of them — nothing to a
 * computer, a stutter to a window. The thread reads, the window's thread only receives: neither
 * the Render window nor a render ever waits on a reading.
 *
 * WHAT IT COSTS A RENDER: a reading a second (lastReadMs says how long each takes — the Monitor
 * tab shows it), no work on a graphics card at all, half a megabyte of readings kept. Nothing
 * runs while it is stopped: no thread, no counter open.
 *
 * HOW IT IS USED (the Render window: renderwindow.cpp's syncMonitor): start() while the window
 * is shown or anything renders, stop() otherwise; the readings stay across a stop, and the
 * graphs show the time not watched as a gap. setHelperProcess says which process the AI helper
 * is, each time one is told of a reading (it comes and goes).
 *
 * THE THREAD'S RULES: the reader (resourcereader.h) is made, used and destroyed on the thread;
 * what the thread hands over — the cards it found, each reading — goes through one mutex into
 * this object, which lives on the thread that made it (the window's) and says sampled() there.
 * stop() and the destructor JOIN the thread: nothing of it outlives the sampler (a reading in
 * flight is waited for: milliseconds).
 *
 * LEVERS: POSESTUDIO_NO_MONITOR=1 (start() does nothing: the A/B of a render's time with and
 * without the sampler), POSESTUDIO_MONITOR_INTERVAL_MS=<n> (a reading every n ms),
 * POSESTUDIO_MONITOR_FAKE=1 (a stand-in computer whose numbers are a function of the reading's
 * number, on a clock of a second a reading whatever the interval: what a scripted run draws, so
 * that its pictures are the same on every machine), POSESTUDIO_MONITOR_TRACE=1 (each reading's
 * cost on the log).
 */

#ifndef POSESTUDIO_RESOURCESAMPLER_H
#define POSESTUDIO_RESOURCESAMPLER_H

#include "resourcesample.h"

#include <QObject>
#include <QString>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace pose {

class ResourceSampler : public QObject {
    Q_OBJECT

public:
    explicit ResourceSampler(QObject* parent = nullptr);
    ~ResourceSampler() override;

    /// Whether the sampler is switched off for this run (POSESTUDIO_NO_MONITOR).
    static bool disabled();

    /// Starts reading (nothing when it runs already, or when disabled()).
    void start();
    /// Stops reading and waits for the thread to end. The readings kept stay.
    void stop();
    bool running() const { return m_thread.joinable(); }

    /// The AI helper's process id (0: none runs). Read by the thread at its next reading.
    void setHelperProcess(qint64 pid) { m_helperProcess.store(static_cast<long long>(pid)); }

    /// The readings kept, oldest first, and the moments marked.
    const ResourceHistory& history() const { return m_history; }
    /// The graphics cards the reader found (empty until its first reading; the most memory first).
    const std::vector<ResourceAdapter>& adapters() const { return m_adapters; }
    /// Now, on the readings' clock (seconds).
    double now() const;
    /// How far apart readings are taken (seconds) — a longer step between two is a gap.
    double intervalSeconds() const;
    /// How long the last reading took the thread (milliseconds; 0 before any).
    double lastReadMs() const { return m_lastReadMs.load(); }

    /// Marks this moment on the graphs with @p text ("Cycles", "AI", "done"); @p begins: a render
    /// or a pass begins here (what the graphs show starts from the last such moment:
    /// resourceSpanShown).
    void mark(const QString& text, bool begins = false);

signals:
    /// One or more readings were added to history() (said on the sampler's own thread).
    void sampled();
    /// adapters() is known, or has changed.
    void adaptersChanged();

private:
    void run();   ///< the thread
    void drain(); ///< the window's thread: what the reading thread handed over, into the history

    ResourceHistory              m_history;
    std::vector<ResourceAdapter> m_adapters;

    std::thread                  m_thread;
    std::mutex                   m_mutex; // guards the four below
    std::condition_variable      m_wake;
    bool                         m_stop = false;
    std::vector<ResourceSample>  m_pending;
    std::vector<ResourceAdapter> m_pendingAdapters;
    bool                         m_adaptersPending = false;

    std::atomic<long long> m_helperProcess{0};
    std::atomic<double>    m_lastReadMs{0.0};
    std::chrono::steady_clock::time_point m_epoch;
    std::uint64_t          m_fakeReadings = 0; // (the thread's: the stand-in computer's clock)
    bool                   m_fake = false;
    int                    m_intervalMs = 1000;
};

} // namespace pose

#endif // POSESTUDIO_RESOURCESAMPLER_H
