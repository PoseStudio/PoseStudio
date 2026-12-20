// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_monitor.cpp
 * @brief The monitor check (CTest `monitor-check`): the Render window's Performance tab below its
 *        widgets — src/render/monitor.
 *
 * WHAT IT HOLDS:
 *   - the rules the readers apply to what a system hands them (resourcecounters.h): Windows'
 *     graphics counter names read and put together per card and per process — a card as busy as
 *     its busiest engine, never the engines summed; a card's memory from its own instances, a
 *     process's from that process's — and Linux's /proc files;
 *   - the readings kept (ResourceHistory): the newest N in order, the marks;
 *   - THE TIME THE GRAPHS SHOW (resourceSpanShown): the last minute before any run, from a little
 *     before the last run began once there is one, two runs back to back as one, never a sliver,
 *     never further back than the readings kept;
 *   - THE SAMPLER'S THREAD over the stand-in computer (POSESTUDIO_MONITOR_FAKE): readings arrive
 *     in order on a clock of a second each, the cards are told, it stops, keeps what it has and
 *     goes on from there when started again;
 *   - THIS COMPUTER READ FOR REAL through the platform's reader and the sampler: every number
 *     that is read lies in its range (a share within 0..100, memory in use no more than there
 *     is), this process is found, and a reading is cheap. Which numbers a machine GIVES is its
 *     own (a build server has no graphics card; a card's driver may say no temperature): those
 *     are printed, not required.
 *
 * `--watch [seconds]` is the tool's way to LOOK at a machine: the real sampler's readings printed
 * as they come, a line each, with what the reading cost.
 */

#include "checktool.h"

#include "resourcecounters.h"
#include "resourcereader.h"
#include "resourcesample.h"
#include "resourcesampler.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QSysInfo>
#include <QThread>
#include <QTimer>

#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

using checktool::check;
using checktool::note;
using checktool::section;
using namespace pose;
namespace counters = pose::resourcecounters;

namespace {

const char* const kUsage =
    "PoseStudioMonitorCheck             run the checks\n"
    "PoseStudioMonitorCheck --watch [s] print this computer's readings as they come, for s seconds (default 10)\n";

constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;

// ---------------------------------------------------------------------------------------------
// The counter names
// ---------------------------------------------------------------------------------------------

void checkCounterNames() {
    section("Windows' graphics counters: what an instance's name says");
    const counters::GpuInstance engine = counters::parseGpuCounterInstance("pid_1234_luid_0x00000000_0x0000D3A2_phys_0_eng_3_engtype_3D");
    check(engine.valid && engine.hasPid && engine.pid == 1234 && engine.luidHigh == 0 && engine.luidLow == 0xD3A2 && engine.engine == 3,
          "an engine's instance: the process, the card's id, the engine");
    const counters::GpuInstance compute = counters::parseGpuCounterInstance("pid_77_luid_0x00000001_0x0001ABCD_phys_0_eng_12_engtype_Compute_0");
    check(compute.valid && compute.pid == 77 && compute.luidHigh == 1 && compute.luidLow == 0x1ABCD && compute.engine == 12,
          "an engine whose type has an underscore and a number of its own");
    const counters::GpuInstance card = counters::parseGpuCounterInstance("luid_0x00000000_0x0000D3A2_phys_0");
    check(card.valid && !card.hasPid && card.engine == -1 && card.luidLow == 0xD3A2, "a card's memory instance names no process and no engine");
    const counters::GpuInstance process = counters::parseGpuCounterInstance("pid_4321_luid_0x00000000_0x0000D3A2_phys_0");
    check(process.valid && process.hasPid && process.pid == 4321 && process.engine == -1, "a process's memory instance");
    check(!counters::parseGpuCounterInstance("").valid && !counters::parseGpuCounterInstance("_Total").valid &&
              !counters::parseGpuCounterInstance("pid_12_luid_zz_0x1_phys_0").valid && !counters::parseGpuCounterInstance("luid_0x1").valid,
          "a name that names no card is none");
}

void checkCounterSums() {
    section("Windows' graphics counters: a card's and a process's numbers");
    const std::uint32_t a = 0xD3A2; // the card looked at
    const std::uint32_t b = 0xBEEF; // another card
    const auto name = [](int pid, std::uint32_t luid, int engine) {
        char text[128];
        std::snprintf(text, sizeof(text), "pid_%d_luid_0x00000000_0x%08X_phys_0_eng_%d_engtype_X", pid, luid, engine);
        return std::string(text);
    };
    const std::vector<counters::GpuValue> busy = {
        {name(10, a, 0), 30.0}, {name(11, a, 0), 25.0}, // engine 0: 55 in all
        {name(10, a, 1), 40.0},                         // engine 1: 40
        {name(12, a, 5), 70.0},                         // engine 5: 70 — the busiest
        {name(10, b, 0), 99.0},                         // another card
        {"pid_10_luid_0x00000000_0x0000D3A2_phys_0", 88.0}, // (no engine: no part of how busy)
    };
    check(checktool::nearly(counters::gpuBusyPercent(busy, 0, a, counters::kEveryProcess), 70.0f, 0.001f),
          "a card is as busy as its busiest engine, each engine summed over its processes");
    check(checktool::nearly(counters::gpuBusyPercent(busy, 0, a, 10), 40.0f, 0.001f), "a process is as busy as its busiest engine");
    check(checktool::nearly(counters::gpuBusyPercent(busy, 0, a, 11), 25.0f, 0.001f) &&
              checktool::nearly(counters::gpuBusyPercent(busy, 0, a, 999), 0.0f, 0.001f),
          "another process's share, and none for a process that is not on the card");
    check(checktool::nearly(counters::gpuBusyPercent(busy, 0, b, counters::kEveryProcess), 99.0f, 0.001f), "the other card has its own");
    const std::vector<counters::GpuValue> over = {{name(1, a, 0), 80.0}, {name(2, a, 0), 60.0}};
    check(checktool::nearly(counters::gpuBusyPercent(over, 0, a, counters::kEveryProcess), 100.0f, 0.001f), "never over 100");

    const std::vector<counters::GpuValue> memory = {
        {"luid_0x00000000_0x0000D3A2_phys_0", 4.0e9},
        {"luid_0x00000000_0x0000BEEF_phys_0", 1.0e9},
        {"pid_10_luid_0x00000000_0x0000D3A2_phys_0", 3.0e9},
        {"pid_11_luid_0x00000000_0x0000D3A2_phys_0", 0.5e9},
        {"pid_10_luid_0x00000000_0x0000BEEF_phys_0", 0.25e9},
    };
    check(counters::gpuMemoryBytes(memory, 0, a, counters::kEveryProcess) == 4000000000ULL,
          "a card's memory is its own instance's, the processes' not added to it");
    check(counters::gpuMemoryBytes(memory, 0, a, 10) == 3000000000ULL && counters::gpuMemoryBytes(memory, 0, b, 10) == 250000000ULL,
          "a process's memory, card by card");
    check(counters::gpuMemoryBytes(memory, 0, a, 999) == 0 && counters::gpuMemoryBytes(memory, 7, a, counters::kEveryProcess) == 0,
          "nothing for a process or a card that is not there");
}

void checkPowerAndDisks() {
    section("Windows' power and disk counters");
    // The meters of one processor, as this laptop names them (milliwatts).
    const std::vector<counters::GpuValue> meters = {
        {"RAPL_Package0_DRAM", 3000.0}, {"RAPL_Package0_PKG", 48000.0}, {"RAPL_Package0_PP0", 36000.0},
        {"RAPL_Package0_PP1", 500.0},   {"_Total", 0.0},
    };
    float watts = -1.0f;
    check(counters::cpuPackageWatts(meters, watts) && checktool::nearly(watts, 48.0f, 0.001f),
          "the processor's power is its package's meter: its parts' meters and the memory's are not added");
    std::vector<counters::GpuValue> two = meters;
    two.push_back({"RAPL_Package1_PKG", 52000.0});
    check(counters::cpuPackageWatts(two, watts) && checktool::nearly(watts, 100.0f, 0.001f), "two processors: both packages");
    check(counters::cpuPackageWatts({{"rapl_package0_pkg", 20000.0}}, watts) && checktool::nearly(watts, 20.0f, 0.001f),
          "the name's case does not matter");
    watts = 7.0f;
    check(!counters::cpuPackageWatts({{"RAPL_Package0_PP0", 36000.0}, {"_Total", 0.0}, {"PKG_other", 5.0}}, watts) && watts == 0.0f,
          "no package's meter: no power is said");

    // Two disks: one all but idle, one at work four fifths of the time; their mean in _Total.
    const std::vector<counters::GpuValue> idle = {{"0 D:", 99.0}, {"1 C:", 20.0}, {"_Total", 59.5}};
    float busy = -1.0f;
    check(counters::busiestDiskPercent(idle, busy) && checktool::nearly(busy, 80.0f, 0.001f),
          "the disks are as busy as the busiest of them, not their mean");
    check(counters::busiestDiskPercent({{"0 C:", 100.6}}, busy) && busy == 0.0f &&
              counters::busiestDiskPercent({{"0 C:", -3.0}}, busy) && busy == 100.0f,
          "never under 0 or over 100");
    check(!counters::busiestDiskPercent({{"_Total", 50.0}}, busy) && !counters::busiestDiskPercent({}, busy), "no disk: nothing is said");
    check(checktool::nearly(counters::diskTotal({{"0 D:", 5.0e6}, {"1 C:", 2.0e6}, {"_Total", 7.0e6}}), 7.0e6, 1.0) &&
              checktool::nearly(counters::diskTotal({{"0 D:", 5.0e6}, {"1 C:", 2.0e6}}), 7.0e6, 1.0) &&
              counters::diskTotal({{"_Total", -4.0}}) == 0.0,
          "what the disks read or write: all of them together, once, never negative");
}

// ---------------------------------------------------------------------------------------------
// /proc
// ---------------------------------------------------------------------------------------------

void checkProcFiles() {
    section("Linux's /proc files");
    const counters::CpuTicks before = counters::parseProcStat("cpu  100 0 50 800 50 0 0 0 0 0\ncpu0 50 0 25 400 25 0 0 0 0 0\n");
    const counters::CpuTicks after = counters::parseProcStat("cpu  160 0 70 840 60 0 10 0 0 0\ncpu0 80 0 35 420 30 0 5 0 0 0\n");
    check(before.valid && before.total == 1000 && before.idle == 850, "the processor's line: all its ticks, and the idle ones");
    // 140 ticks went by, 50 of them idle (40 idle + 10 waiting): 90 of 140 busy.
    check(after.valid && checktool::nearly(counters::busyPercent(before, after), 100.0f * 90.0f / 140.0f, 0.01f),
          "how busy it was between two readings");
    check(counters::busyPercent(after, after) == 0.0f && counters::busyPercent(counters::CpuTicks(), after) == 0.0f,
          "no time gone by, or no reading before: not busy");
    check(!counters::parseProcStat("intr 1 2 3\n").valid && !counters::parseProcStat("").valid, "a text without the line reads nothing");

    const counters::MemoryInfo memory = counters::parseMeminfo("MemTotal:       32768000 kB\nMemFree:         1000000 kB\nMemAvailable:   16384000 kB\n");
    check(memory.valid && memory.totalBytes == 32768000ULL * 1024ULL && memory.availableBytes == 16384000ULL * 1024ULL,
          "the memory: all of it, and what is free to use");
    check(!counters::parseMeminfo("MemTotal: 5 kB\n").valid, "a memory text without what is free reads nothing");

    std::uint64_t ticks = 0;
    check(counters::parseProcessTicks("4242 (Pose Studio) (x)) S 1 4242 4242 0 -1 4194304 100 0 0 0 730 270 0 0 20 0 30 0 100 0 0\n", ticks) && ticks == 1000,
          "a process's ticks, past a name with spaces and brackets");
    check(!counters::parseProcessTicks("garbage", ticks) && !counters::parseProcessTicks("1 (x) S 1 2", ticks), "a text that is no process's reads nothing");
    std::uint64_t bytes = 0;
    check(counters::parseProcessMemory("Name:\tx\nVmPeak:\t 900000 kB\nVmRSS:\t  524288 kB\nThreads:\t4\n", bytes) && bytes == 524288ULL * 1024ULL,
          "a process's memory in use");
    check(!counters::parseProcessMemory("Name:\tx\n", bytes), "a status without it reads nothing");
}

// ---------------------------------------------------------------------------------------------
// The readings kept
// ---------------------------------------------------------------------------------------------

void checkHistory() {
    section("The readings kept");
    ResourceHistory history(5);
    for (int i = 0; i < 3; ++i) {
        ResourceSample sample;
        sample.seconds = i;
        history.add(sample);
    }
    check(history.size() == 3 && history.at(0).seconds == 0.0 && history.newest().seconds == 2.0, "fewer than it holds: all of them, oldest first");
    history.addMarker({1.0, "began"});
    for (int i = 3; i < 12; ++i) {
        ResourceSample sample;
        sample.seconds = i;
        history.add(sample);
    }
    bool ordered = history.size() == 5;
    for (std::size_t i = 0; ordered && i < history.size(); ++i) {
        ordered = history.at(i).seconds == static_cast<double>(7 + i);
    }
    check(ordered && history.added() == 12, "more than it holds: the newest five, in order");
    history.addMarker({11.0, "ended"});
    check(history.markers().size() == 1 && history.markers().front().text == "ended", "a mark older than every reading kept is let go");
    history.clear();
    check(history.empty() && history.markers().empty(), "cleared");
}

// ---------------------------------------------------------------------------------------------
// The time the graphs show
// ---------------------------------------------------------------------------------------------

void checkSpan() {
    section("The time the graphs show");
    // A history of a reading a second from @p first to @p last.
    const auto readings = [](ResourceHistory& history, int first, int last) {
        for (int i = first; i <= last; ++i) {
            ResourceSample sample;
            sample.seconds = i;
            history.add(sample);
        }
    };
    check(resourceSpanShown(ResourceHistory()).to == 0.0, "nothing read: nothing shown");
    {
        ResourceHistory history;
        readings(history, 0, 10);
        const ResourceSpan span = resourceSpanShown(history);
        check(span.to == 10.0 && span.from == 10.0 - kSpanLeastSeconds, "a window just opened: the least there is to show, not a sliver");
    }
    {
        ResourceHistory history;
        readings(history, 0, 400);
        const ResourceSpan span = resourceSpanShown(history);
        check(span.to == 400.0 && span.from == 400.0 - kSpanIdleSeconds, "no run among the readings: the last minute");
        history.addMarker({200.0, "note", false});
        check(resourceSpanShown(history).from == 400.0 - kSpanIdleSeconds, "a mark that begins nothing changes nothing");
    }
    {
        ResourceHistory history;
        readings(history, 0, 400);
        history.addMarker({100.0, "Cycles", true});
        check(resourceSpanShown(history).from == 100.0 - kSpanLeadSeconds, "a run under way: from a little before it began");
        history.addMarker({130.0, "done", false});
        check(resourceSpanShown(history).from == 100.0 - kSpanLeadSeconds, "a run that has ended: still from before it began");
        // Render AI: its Cycles render, then at once the AI pass — one run.
        history.addMarker({131.0, "AI", true});
        check(resourceSpanShown(history).from == 100.0 - kSpanLeadSeconds, "a pass begun as the render ended: both are shown");
        history.addMarker({300.0, "done", false});
        // Another render, well after: it alone.
        history.addMarker({350.0, "Cycles", true});
        check(resourceSpanShown(history).from == 350.0 - kSpanLeadSeconds, "a run begun well after the last ended: that run alone");
    }
    {
        ResourceHistory history;
        readings(history, 0, 400);
        history.addMarker({395.0, "Cycles", true});
        const ResourceSpan span = resourceSpanShown(history);
        check(span.from == 400.0 - kSpanLeastSeconds, "a run just begun: still the least there is to show");
    }
    {
        // A run that began before the oldest reading kept: from the oldest.
        ResourceHistory history(100);
        readings(history, 0, 50);
        history.addMarker({20.0, "AI", true});
        readings(history, 51, 400);
        const ResourceSpan span = resourceSpanShown(history);
        check(history.at(0).seconds == 301.0 && span.from == 301.0 && span.to == 400.0, "a long run: no further back than the readings kept");
    }
}

// ---------------------------------------------------------------------------------------------
// The sampler's thread
// ---------------------------------------------------------------------------------------------

/// The event loop run until @p done or @p ms have gone by; whether it was done.
bool waitUntil(const std::function<bool()>& done, int ms) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < ms) {
        QEventLoop loop;
        QTimer::singleShot(10, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return done();
}

void checkSamplerOverStandIn() {
    section("The sampler's thread, over the stand-in computer");
    qputenv("POSESTUDIO_MONITOR_FAKE", "1");
    qputenv("POSESTUDIO_MONITOR_INTERVAL_MS", "20");
    ResourceSampler sampler;
    int             announced = 0;
    int             cardsTold = 0;
    QObject::connect(&sampler, &ResourceSampler::sampled, [&announced] { ++announced; });
    QObject::connect(&sampler, &ResourceSampler::adaptersChanged, [&cardsTold] { ++cardsTold; });
    check(!sampler.running() && sampler.history().empty(), "made: nothing runs and nothing is read");
    sampler.start();
    check(sampler.running(), "started");
    if (!check(waitUntil([&sampler] { return sampler.history().size() >= 25; }, 8000), "readings arrive")) {
        return;
    }
    bool inOrder = true;
    for (std::size_t i = 0; i < sampler.history().size(); ++i) {
        inOrder = inOrder && sampler.history().at(i).seconds == static_cast<double>(i);
    }
    check(inOrder, "in order, on the stand-in's clock of a second a reading");
    check(announced > 0 && cardsTold == 1 && sampler.adapters().size() == 2 && sampler.adapters().front().name == "Stand-in Card",
          "the readings are announced and the cards told once");
    const ResourceSample& first = sampler.history().at(0);
    const ResourceSample& late = sampler.history().at(24);
    check(!first.cpuValid && first.memoryValid && late.cpuValid, "the first reading has no rate yet, the memory at once");
    check(!first.helper.valid && late.helper.valid && late.cards[0].helper.sharedBytes > 0 && first.cards[0].helper.sharedBytes == 0,
          "the stand-in's story: the helper comes, and its work spills into shared memory");
    sampler.mark(QStringLiteral("marked"));
    check(sampler.history().markers().size() == 1 && sampler.history().markers().front().text == "marked", "a moment marked");

    sampler.stop();
    const std::size_t kept = sampler.history().size();
    const int         announcedAtStop = announced;
    check(!sampler.running() && kept >= 25, "stopped: the thread is gone, the readings stay");
    waitUntil([] { return false; }, 120);
    check(sampler.history().size() == kept && announced == announcedAtStop, "stopped: nothing more is read");
    sampler.start();
    check(waitUntil([&sampler, kept] { return sampler.history().size() >= kept + 5; }, 8000) &&
              sampler.history().newest().seconds > sampler.history().at(kept - 1).seconds,
          "started again: it goes on from where it was");
    sampler.stop();
    sampler.stop(); // (twice: nothing)
    check(!sampler.running(), "stopped twice");
    qunsetenv("POSESTUDIO_MONITOR_FAKE");
    qunsetenv("POSESTUDIO_MONITOR_INTERVAL_MS");
}

// ---------------------------------------------------------------------------------------------
// This computer
// ---------------------------------------------------------------------------------------------

/// Whether every number @p sample holds lies in its range; what is off is noted.
bool inRange(const ResourceSample& sample, const std::vector<ResourceAdapter>& adapters) {
    bool ok = true;
    const auto share = [&ok](bool valid, float value, const char* what) {
        if (valid && !(value >= 0.0f && value <= 100.0f)) {
            note("%s is %.2f", what, static_cast<double>(value));
            ok = false;
        }
    };
    share(sample.cpuValid, sample.cpuPercent, "the processor's share");
    share(sample.app.valid, sample.app.cpuPercent, "this process's share");
    share(sample.helper.valid, sample.helper.cpuPercent, "the helper's share");
    if (sample.memoryValid && (sample.memoryTotalBytes == 0 || sample.memoryBytes > sample.memoryTotalBytes)) {
        note("the memory in use is %.2f GB of %.2f", sample.memoryBytes / kGiB, sample.memoryTotalBytes / kGiB);
        ok = false;
    }
    share(sample.diskValid, sample.diskBusyPercent, "the disks' share");
    if (sample.cpuPowerValid && !(sample.cpuPowerWatts >= 0.0f && sample.cpuPowerWatts < 2000.0f)) {
        note("the processor's power is %.1f W", static_cast<double>(sample.cpuPowerWatts));
        ok = false;
    }
    if (sample.diskValid && !(sample.diskReadBytesPerSecond >= 0.0 && sample.diskWriteBytesPerSecond >= 0.0 &&
                              sample.diskReadBytesPerSecond < 1.0e12 && sample.diskWriteBytesPerSecond < 1.0e12)) {
        note("the disks read %.0f and write %.0f bytes a second", sample.diskReadBytesPerSecond, sample.diskWriteBytesPerSecond);
        ok = false;
    }
    if (sample.cardCount < 0 || sample.cardCount > kMostResourceAdapters || static_cast<std::size_t>(sample.cardCount) != adapters.size()) {
        note("%d cards read, %zu listed", sample.cardCount, adapters.size());
        return false;
    }
    for (int i = 0; i < sample.cardCount; ++i) {
        const ResourceCard& card = sample.cards[i];
        share(card.busyValid, card.busyPercent, "a card's load");
        share(card.app.valid, card.app.busyPercent, "this process's load on a card");
        if (card.temperatureValid && !(card.temperatureC > -50.0f && card.temperatureC < 200.0f)) {
            note("a card's temperature is %.1f", static_cast<double>(card.temperatureC));
            ok = false;
        }
        if (card.powerValid && !(card.powerWatts >= 0.0f && card.powerWatts < 2000.0f)) {
            note("a card's power is %.1f W", static_cast<double>(card.powerWatts));
            ok = false;
        }
    }
    return ok;
}

void printSample(const ResourceSample& sample, const std::vector<ResourceAdapter>& adapters, double costMs) {
    std::string line;
    char        text[256];
    std::snprintf(text, sizeof(text), "%7.1f s  cpu %s  mem %s", sample.seconds,
                  sample.cpuValid ? (std::to_string(static_cast<int>(std::lround(sample.cpuPercent))) + " %").c_str() : "-",
                  sample.memoryValid ? (std::to_string(sample.memoryBytes / (1024 * 1024)) + " of " + std::to_string(sample.memoryTotalBytes / (1024 * 1024)) + " MB").c_str() : "-");
    line += text;
    if (sample.app.valid) {
        std::snprintf(text, sizeof(text), "  self %.1f %% %llu MB", static_cast<double>(sample.app.cpuPercent),
                      static_cast<unsigned long long>(sample.app.memoryBytes / (1024 * 1024)));
        line += text;
    }
    if (sample.cpuPowerValid) {
        std::snprintf(text, sizeof(text), "  cpu %.0f W", static_cast<double>(sample.cpuPowerWatts));
        line += text;
    }
    if (sample.diskValid) {
        std::snprintf(text, sizeof(text), "  disk %.0f %% r %.1f w %.1f MB/s", static_cast<double>(sample.diskBusyPercent),
                      sample.diskReadBytesPerSecond * 1.0e-6, sample.diskWriteBytesPerSecond * 1.0e-6);
        line += text;
    }
    for (int i = 0; i < sample.cardCount; ++i) {
        const ResourceCard& card = sample.cards[i];
        std::snprintf(text, sizeof(text), "  |  %s: load %s  own %s  shared %s  self %llu+%llu MB",
                      static_cast<std::size_t>(i) < adapters.size() ? adapters[static_cast<std::size_t>(i)].name.c_str() : "?",
                      card.busyValid ? (std::to_string(static_cast<int>(std::lround(card.busyPercent))) + " %").c_str() : "-",
                      card.memoryValid ? (std::to_string(card.dedicatedBytes / (1024 * 1024)) + " MB").c_str() : "-",
                      card.memoryValid ? (std::to_string(card.sharedBytes / (1024 * 1024)) + " MB").c_str() : "-",
                      static_cast<unsigned long long>(card.app.dedicatedBytes / (1024 * 1024)),
                      static_cast<unsigned long long>(card.app.sharedBytes / (1024 * 1024)));
        line += text;
        if (card.temperatureValid || card.powerValid) {
            std::snprintf(text, sizeof(text), "  %.0f C %.0f W", static_cast<double>(card.temperatureC), static_cast<double>(card.powerWatts));
            line += text;
        }
    }
    std::snprintf(text, sizeof(text), "  [read in %.2f ms]", costMs);
    line += text;
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
}

void checkThisComputer() {
    section("This computer, read for real");
    // The reader by itself, on this thread: two readings a moment apart (a rate needs two).
    std::unique_ptr<ResourceReader>    reader = makeResourceReader();
    const std::vector<ResourceAdapter> adapters = reader->adapters();
    check(adapters.size() <= static_cast<std::size_t>(kMostResourceAdapters), "no more cards than a reading holds");
    for (const ResourceAdapter& adapter : adapters) {
        note("a card: %s, %.1f GB of its own", adapter.name.c_str(), adapter.dedicatedBytes / kGiB);
    }
    const long long self = static_cast<long long>(QCoreApplication::applicationPid());
    ResourceSample  first;
    reader->read(first, self);
    // (Something for the processor to have done meanwhile.)
    volatile double work = 0.0;
    QElapsedTimer   busy;
    busy.start();
    while (busy.elapsed() < 250) {
        work = work + std::sqrt(static_cast<double>(busy.nsecsElapsed()));
    }
    ResourceSample  second;
    QElapsedTimer   cost;
    cost.start();
    reader->read(second, self);
    const double costMs = static_cast<double>(cost.nsecsElapsed()) * 1.0e-6;
    check(inRange(first, adapters) && inRange(second, adapters), "every number read lies in its range");
    // What a system gives is its own; Windows and Linux give the processor, the memory and the
    // process — there those are required.
    const QString kernel = QSysInfo::kernelType();
    const bool    known = kernel == QLatin1String("winnt") || kernel == QLatin1String("linux");
    if (known) {
        check(second.memoryValid && second.memoryBytes > 0, "the memory is read");
        check(second.cpuValid, "the processor is read, from the second reading on");
        check(second.app.valid && second.app.memoryBytes > 1024 * 1024, "this process is found, with its memory");
        check(second.helper.valid && second.helper.memoryBytes == second.app.memoryBytes,
              "a process named by its id is read as this one is (the helper's way)");
        check(second.app.cpuPercent > 0.0f, "this process, kept busy meanwhile, took some of the processor",
              std::to_string(second.app.cpuPercent) + " %");
    } else {
        note("this system (%s) is not one the monitor reads: nothing is required of it", kernel.toUtf8().constData());
    }
    check(costMs < 500.0, "a reading is cheap", std::to_string(costMs) + " ms");
    printSample(second, adapters, costMs);
    reader.reset();

    // … and through the sampler's thread.
    qputenv("POSESTUDIO_MONITOR_INTERVAL_MS", "60");
    ResourceSampler sampler;
    sampler.setHelperProcess(self);
    sampler.start();
    const bool arrived = waitUntil([&sampler] { return sampler.history().size() >= 4; }, 15000);
    sampler.stop();
    qunsetenv("POSESTUDIO_MONITOR_INTERVAL_MS");
    if (check(arrived, "the sampler reads this computer on its thread")) {
        bool ok = true;
        for (std::size_t i = 0; i < sampler.history().size(); ++i) {
            ok = ok && inRange(sampler.history().at(i), sampler.adapters());
            ok = ok && (i == 0 || sampler.history().at(i).seconds > sampler.history().at(i - 1).seconds);
        }
        check(ok, "its readings are in range and in time's order");
        check(sampler.lastReadMs() > 0.0 && sampler.lastReadMs() < 500.0, "it says what a reading cost",
              std::to_string(sampler.lastReadMs()) + " ms");
    }
}

int watch(int seconds) {
    ResourceSampler sampler;
    std::size_t     printed = 0;
    QObject::connect(&sampler, &ResourceSampler::sampled, [&] {
        for (; printed < sampler.history().size(); ++printed) {
            printSample(sampler.history().at(printed), sampler.adapters(), sampler.lastReadMs());
        }
    });
    sampler.setHelperProcess(QCoreApplication::applicationPid());
    sampler.start();
    QEventLoop loop;
    QTimer::singleShot(seconds * 1000, &loop, &QEventLoop::quit);
    loop.exec();
    sampler.stop();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {{"--watch", 0}}, kUsage); code >= 0) {
        return code;
    }
    QCoreApplication app(argc, argv);
    if (argc > 1 && std::string_view(argv[1]) == "--watch") {
        return watch(argc > 2 ? std::max(1, std::atoi(argv[2])) : 10);
    }
    for (const char* lever : {"POSESTUDIO_NO_MONITOR", "POSESTUDIO_MONITOR_FAKE", "POSESTUDIO_MONITOR_INTERVAL_MS", "POSESTUDIO_MONITOR_TRACE"}) {
        qunsetenv(lever);
    }
    checkCounterNames();
    checkCounterSums();
    checkPowerAndDisks();
    checkProcFiles();
    checkHistory();
    checkSpan();
    checkSamplerOverStandIn();
    checkThisComputer();
    return checktool::finish();
}
