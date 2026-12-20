// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file resourcesampler.cpp
 * @brief The Monitor's sampler: the reading thread and what it hands the window's. See
 *        resourcesampler.h.
 */

#include "resourcesampler.h"

#include "resourcereader.h"

#include <QDebug>
#include <QMetaObject>

#include <algorithm>
#include <cmath>
#include <utility>

namespace pose {

namespace {

constexpr int kDefaultIntervalMs = 1000;
constexpr int kLeastIntervalMs = 20;

constexpr std::uint64_t kGiB = 1024ULL * 1024ULL * 1024ULL;

/// THE STAND-IN COMPUTER (POSESTUDIO_MONITOR_FAKE): two graphics cards and numbers that are a
/// function of the reading's number alone — a scripted run's pictures and expectations are then
/// the same on every machine. Its story, reading by reading: an idle computer; from reading 6 a
/// render (the processor and the card busy, the card's memory filling); from reading 12 the AI
/// helper beside it; from reading 18 the card's own memory full and the helper's work spilling
/// into the computer's (SHARED memory rising) — what the Monitor is there to show.
class FakeReader final : public ResourceReader {
public:
    std::vector<ResourceAdapter> adapters() const override {
        return {{"Stand-in Card", 12 * kGiB, 16 * kGiB}, {"Stand-in Integrated", kGiB / 2, 8 * kGiB}};
    }

    void read(ResourceSample& sample, long long) override {
        const std::uint64_t n = m_reading++;
        const double        wave = 0.5 + 0.5 * std::sin(static_cast<double>(n) * 0.7);
        const bool          rendering = n >= 6;
        const bool          helper = n >= 12;
        const bool          spilling = n >= 18;
        sample.cpuValid = n > 0;
        sample.cpuPercent = static_cast<float>(rendering ? 55.0 + 25.0 * wave : 8.0 + 6.0 * wave);
        sample.memoryValid = true;
        sample.memoryTotalBytes = 32 * kGiB;
        sample.memoryBytes = (rendering ? 14 : 10) * kGiB + (spilling ? (n - 18) * kGiB / 4 : 0);
        sample.cpuPowerValid = n > 0;
        sample.cpuPowerWatts = static_cast<float>(rendering ? 62.0 + 20.0 * wave : 14.0 + 4.0 * wave);
        // (The helper loads its model as it comes: the disk is busy for a few readings.)
        const bool loading = n >= 12 && n < 16;
        sample.diskValid = n > 0;
        sample.diskBusyPercent = static_cast<float>(loading ? 85.0 + 10.0 * wave : 3.0 + 2.0 * wave);
        sample.diskReadBytesPerSecond = loading ? 900.0e6 : 0.4e6;
        sample.diskWriteBytesPerSecond = rendering ? 2.5e6 : 0.2e6;
        sample.app.valid = true;
        sample.app.cpuPercent = static_cast<float>(rendering ? 30.0 + 20.0 * wave : 2.0);
        sample.app.memoryBytes = (rendering ? 3 : 2) * kGiB;
        sample.helper.valid = helper;
        sample.helper.cpuPercent = helper ? static_cast<float>(6.0 + 4.0 * wave) : 0.0f;
        sample.helper.memoryBytes = helper ? 5 * kGiB : 0;
        sample.cardCount = 2;
        ResourceCard& card = sample.cards[0];
        card.busyValid = n > 0;
        card.busyPercent = static_cast<float>(rendering ? 90.0 + 10.0 * wave : 4.0);
        card.memoryValid = true;
        card.app.valid = true;
        card.app.busyValid = true;
        card.app.busyPercent = rendering && !helper ? card.busyPercent : (helper ? 10.0f : 2.0f);
        card.app.dedicatedBytes = (rendering ? 4 : 1) * kGiB;
        card.helper.valid = helper;
        card.helper.busyValid = helper;
        card.helper.busyPercent = helper ? card.busyPercent - 10.0f : 0.0f;
        card.helper.dedicatedBytes = helper ? std::min<std::uint64_t>((n - 11) * kGiB, 7 * kGiB) : 0;
        card.helper.sharedBytes = spilling ? std::min<std::uint64_t>((n - 17) * kGiB / 2, 4 * kGiB) : 0;
        card.dedicatedBytes = std::min<std::uint64_t>(kGiB / 2 + card.app.dedicatedBytes + card.helper.dedicatedBytes, 12 * kGiB);
        card.sharedBytes = kGiB / 8 + card.helper.sharedBytes;
        card.temperatureValid = true;
        card.temperatureC = static_cast<float>(rendering ? std::min(48.0 + static_cast<double>(n - 6) * 1.5, 74.0) : 44.0);
        card.powerValid = true;
        card.powerWatts = rendering ? 140.0f : 22.0f;
        ResourceCard& integrated = sample.cards[1];
        integrated.busyValid = n > 0;
        integrated.busyPercent = static_cast<float>(3.0 + 2.0 * wave);
        integrated.memoryValid = true;
        integrated.dedicatedBytes = kGiB / 8;
        integrated.sharedBytes = kGiB / 2;
        integrated.app.valid = true;
        integrated.app.busyValid = true;
        integrated.helper.valid = helper;
        integrated.helper.busyValid = helper;
    }

private:
    std::uint64_t m_reading = 0;
};

bool traced() {
    static const bool on = qEnvironmentVariableIsSet("POSESTUDIO_MONITOR_TRACE");
    return on;
}

} // namespace

ResourceSampler::ResourceSampler(QObject* parent)
    : QObject(parent),
      m_epoch(std::chrono::steady_clock::now()),
      m_fake(qEnvironmentVariableIsSet("POSESTUDIO_MONITOR_FAKE")) {
    bool      given = false;
    const int asked = qEnvironmentVariableIntValue("POSESTUDIO_MONITOR_INTERVAL_MS", &given);
    m_intervalMs = given ? std::max(kLeastIntervalMs, asked) : kDefaultIntervalMs;
}

ResourceSampler::~ResourceSampler() {
    stop();
}

bool ResourceSampler::disabled() {
    static const bool off = qEnvironmentVariableIsSet("POSESTUDIO_NO_MONITOR");
    return off;
}

void ResourceSampler::start() {
    if (running() || disabled()) {
        return;
    }
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = false;
    }
    m_thread = std::thread([this] { run(); });
}

void ResourceSampler::stop() {
    if (!running()) {
        return;
    }
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    m_thread.join();
    drain(); // (what it read last)
}

double ResourceSampler::now() const {
    if (m_fake) {
        // (The stand-in computer's clock: a second a reading, whatever the interval.)
        return m_history.empty() ? 0.0 : m_history.newest().seconds;
    }
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - m_epoch).count();
}

double ResourceSampler::intervalSeconds() const {
    return m_fake ? 1.0 : static_cast<double>(m_intervalMs) / 1000.0;
}

void ResourceSampler::mark(const QString& text, bool begins) {
    m_history.addMarker({now(), text.toStdString(), begins});
}

// THE THREAD: a reader of its own, a reading at once (the memory's numbers are there from the
// first; the rates from the second) and one every interval after, each handed over and announced.
void ResourceSampler::run() {
    std::unique_ptr<ResourceReader> reader;
    if (m_fake) {
        reader = std::make_unique<FakeReader>();
    } else {
        reader = makeResourceReader();
    }
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        m_pendingAdapters = reader->adapters();
        m_adaptersPending = true;
    }
    auto next = std::chrono::steady_clock::now();
    for (;;) {
        const auto     began = std::chrono::steady_clock::now();
        ResourceSample sample;
        reader->read(sample, m_helperProcess.load());
        const auto ended = std::chrono::steady_clock::now();
        sample.seconds = m_fake ? static_cast<double>(m_fakeReadings++) : std::chrono::duration<double>(ended - m_epoch).count();
        const double cost = std::chrono::duration<double, std::milli>(ended - began).count();
        m_lastReadMs.store(cost);
        if (traced()) {
            qInfo().noquote() << QStringLiteral("[monitor] a reading in %1 ms").arg(cost, 0, 'f', 2);
        }
        {
            const std::lock_guard<std::mutex> lock(m_mutex);
            m_pending.push_back(sample);
        }
        QMetaObject::invokeMethod(this, [this] { drain(); }, Qt::QueuedConnection);

        // The next reading an interval after this one was due (a reading that took long does not
        // push the ones after it back; one that took longer than the interval is followed at once).
        next += std::chrono::milliseconds(m_intervalMs);
        if (next < ended) {
            next = ended;
        }
        std::unique_lock<std::mutex> lock(m_mutex);
        if (m_wake.wait_until(lock, next, [this] { return m_stop; })) {
            break;
        }
    }
}

void ResourceSampler::drain() {
    std::vector<ResourceSample>  samples;
    std::vector<ResourceAdapter> adapters;
    bool                         newAdapters = false;
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        samples.swap(m_pending);
        if (m_adaptersPending) {
            adapters.swap(m_pendingAdapters);
            m_adaptersPending = false;
            newAdapters = true;
        }
    }
    if (newAdapters) {
        const bool same = adapters.size() == m_adapters.size() &&
                          std::equal(adapters.begin(), adapters.end(), m_adapters.begin(),
                                     [](const ResourceAdapter& a, const ResourceAdapter& b) { return a.name == b.name; });
        m_adapters = std::move(adapters);
        if (!same) {
            emit adaptersChanged();
        }
    }
    if (samples.empty()) {
        return;
    }
    for (const ResourceSample& sample : samples) {
        m_history.add(sample);
    }
    emit sampled();
}

} // namespace pose
