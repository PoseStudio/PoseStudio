// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file resourcereader_win.cpp
 * @brief The Monitor's reader on WINDOWS (the build lists this file there alone: resourcereader.h).
 *
 * WHERE EACH NUMBER COMES FROM:
 *   - the processor: GetSystemTimes — the idle, kernel and user time of every core since the
 *     reading before;
 *   - the memory: GlobalMemoryStatusEx;
 *   - a process (PoseStudio, the AI helper): GetProcessTimes over the time gone by and the core
 *     count, and its working set (K32GetProcessMemoryInfo);
 *   - the graphics cards: the system's own list (DXGI: name, memory of its own, the id — a
 *     "luid" — every counter names it by), software renderers left out, the card with the most
 *     memory of its own first;
 *   - how busy a card is and its memory, as a whole and per process: the PERFORMANCE COUNTERS
 *     the Task Manager reads ("GPU Engine", "GPU Adapter Memory", "GPU Process Memory" — every
 *     brand of card; Windows 10 of 2017 and later). ONE query holds the five counters, each over
 *     every instance (`*`), collected once a reading; what the instances mean is
 *     resourcecounters.h's;
 *   - the processor's power: the "Energy Meter" counter's package meter (the processor's own
 *     running count of the energy it has used, which Windows publishes where the processor keeps
 *     one — most of Intel's; where it does not, the number is not valid);
 *   - the disks: "PhysicalDisk" — each disk's idle time (the busiest is the answer) and what is
 *     read and written, all disks together. Both ride the SAME query and the same one
 *     collection a reading as the cards' counters: nothing is asked of a disk or the processor
 *     itself, the system keeps these counts whether anyone reads them or not;
 *   - NOT the processor's temperature: resourcesample.h says why;
 *   - an NVIDIA card's temperature, power, and how busy it says it is itself (which counts its
 *     CUDA and OptiX work as the driver sees it): nvmlreader.h, matched to the system's card by
 *     name — ASKED ONLY WHILE THE CARD IS IN USE by the system's counters (below).
 *
 * TWO THINGS A LAPTOP TAUGHT (measured 2026-12-16, an RTX 3060 beside an Intel chip):
 *   - ASKING THE NVIDIA LIBRARY WAKES A SLEEPING CARD. A laptop powers its second card down
 *     while nothing uses it; every question to the library then took 540-660 ms and brought the
 *     card from 6 to 16-19 W — a monitor that costs what it measures. The system's counters ask
 *     the card nothing. So the library is loaded and asked only while the counters say the card
 *     is in use (kCardInUse*), and for kNvidiaLingerReadings after; asleep, its temperature and
 *     power are simply not valid (the graph says the card is idle). Without the counters the
 *     library is the only source and is asked always.
 *   - A VIRTUAL MONITOR'S ADAPTER IS LISTED UNDER THE REAL CARD'S NAME (a headset's link, a
 *     remote-desktop display: each has an id of its own and reports the name and memory of the
 *     card that draws for it). The counters know only the real cards, so a listed card the
 *     "GPU Adapter Memory" counter has no instance for is dropped; without the counters, a card
 *     of the same name, maker and model as one before it.
 *
 * A counter set this Windows does not have, a card the counters do not name, a driver without the
 * library: that number is left not valid. Nothing here throws, and nothing waits on anything.
 */

#include "nvmlreader.h"
#include "resourcecounters.h"
#include "resourcereader.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <dxgi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace pose {

namespace {

using resourcecounters::GpuValue;
using resourcecounters::kEveryProcess;

/// A card is IN USE (awake, so its own library may be asked) from this share of load …
constexpr float kCardInUsePercent = 1.0f;
/// … or with this much of its own memory taken.
constexpr std::uint64_t kCardInUseBytes = 16ull * 1024ull * 1024ull;
/// The NVIDIA library goes on being asked this many readings after its card was last in use
/// (its temperature as it cools; the card is not asleep the moment its work ends).
constexpr int kNvidiaLingerReadings = 5;
/// The card's own count of its load over the engines' by this much: work the system does not
/// count per process (the file comment of resourcesample.h's ResourceCardProcess).
constexpr float kUncountedLoadPercent = 15.0f;
/// NVIDIA's id among the makers of cards.
constexpr unsigned kNvidiaVendor = 0x10DE;

std::uint64_t ticksOf(const FILETIME& time) {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | static_cast<std::uint64_t>(time.dwLowDateTime);
}

/// A wide string as UTF-8.
std::string utf8Of(const wchar_t* text) {
    const int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 1) {
        return std::string();
    }
    std::string out(static_cast<std::size_t>(length - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), length, nullptr, nullptr);
    return out;
}

/// ONE PROCESS's clock: its handle and the times read last, for the share of the processor it
/// took since.
class ProcessClock {
public:
    ProcessClock() = default;
    ~ProcessClock() { close(); }
    ProcessClock(const ProcessClock&) = delete;
    ProcessClock& operator=(const ProcessClock&) = delete;

    /// This process itself (a handle that needs no closing).
    void watchSelf() {
        close();
        m_handle = GetCurrentProcess();
        m_owned = false;
        m_pid = static_cast<long long>(GetCurrentProcessId());
    }
    /// Process @p pid (0: none). A change of process starts its clock afresh.
    void watch(long long pid) {
        if (pid == m_pid) {
            return;
        }
        close();
        m_pid = pid;
        if (pid > 0) {
            m_handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
            m_owned = m_handle != nullptr;
        }
    }
    long long pid() const { return m_handle != nullptr ? m_pid : 0; }

    /// The process read now; not valid when it is gone (or none is watched). @p seconds: on the
    /// reader's clock; @p cores: how many the computer has.
    ResourceProcess read(double seconds, int cores) {
        ResourceProcess out;
        if (m_handle == nullptr) {
            return out;
        }
        DWORD exitCode = 0;
        if (m_owned && (!GetExitCodeProcess(m_handle, &exitCode) || exitCode != STILL_ACTIVE)) {
            return out; // (it has ended: its handle is closed when another process is watched)
        }
        FILETIME created{}, exited{}, kernel{}, user{};
        if (!GetProcessTimes(m_handle, &created, &exited, &kernel, &user)) {
            return out;
        }
        const std::uint64_t ticks = ticksOf(kernel) + ticksOf(user); // (100 ns each)
        PROCESS_MEMORY_COUNTERS memory{};
        memory.cb = sizeof(memory);
        if (K32GetProcessMemoryInfo(m_handle, &memory, sizeof(memory))) {
            out.memoryBytes = static_cast<std::uint64_t>(memory.WorkingSetSize);
        }
        if (m_seen && seconds > m_seconds && ticks >= m_ticks && cores > 0) {
            const double used = static_cast<double>(ticks - m_ticks) * 1.0e-7;
            out.cpuPercent = static_cast<float>(std::clamp(100.0 * used / ((seconds - m_seconds) * cores), 0.0, 100.0));
        }
        out.valid = true;
        m_seen = true;
        m_ticks = ticks;
        m_seconds = seconds;
        return out;
    }

private:
    void close() {
        if (m_owned && m_handle != nullptr) {
            CloseHandle(m_handle);
        }
        m_handle = nullptr;
        m_owned = false;
        m_seen = false;
        m_pid = 0;
    }

    HANDLE        m_handle = nullptr;
    bool          m_owned = false;
    long long     m_pid = 0;
    bool          m_seen = false;
    std::uint64_t m_ticks = 0;
    double        m_seconds = 0;
};

class WindowsReader final : public ResourceReader {
public:
    WindowsReader() {
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        m_cores = std::max(1, static_cast<int>(info.dwNumberOfProcessors));
        m_app.watchSelf();
        findCards();
        openCounters();
        dropUncountedCards();
        if (m_cards.size() > static_cast<std::size_t>(kMostResourceAdapters)) {
            m_cards.resize(static_cast<std::size_t>(kMostResourceAdapters));
        }
    }
    ~WindowsReader() override {
        if (m_query != nullptr) {
            PdhCloseQuery(m_query);
        }
    }

    std::vector<ResourceAdapter> adapters() const override {
        std::vector<ResourceAdapter> out;
        for (const Card& card : m_cards) {
            out.push_back(card.adapter);
        }
        return out;
    }

    void read(ResourceSample& sample, long long helperProcess) override {
        const double seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - m_started).count();
        readProcessor(sample);
        readMemory(sample);
        sample.app = m_app.read(seconds, m_cores);
        m_helper.watch(helperProcess);
        sample.helper = m_helper.read(seconds, m_cores);
        // (One collection a reading, for every counter of the query.)
        const bool collected = m_query != nullptr && PdhCollectQueryData(m_query) == ERROR_SUCCESS;
        readPowerAndDisks(sample, collected);
        readCards(sample, collected);
    }

private:
    struct Card {
        ResourceAdapter adapter;
        std::uint32_t   luidHigh = 0;
        std::uint32_t   luidLow = 0;
        unsigned        vendor = 0;
        unsigned        device = 0;
        int             nvml = -1; ///< its place among the NVIDIA library's cards (-1: not one of them, or not asked yet)
        bool            countedBefore = true; ///< the engines accounted for the card's own count of its load, last reading
    };

    // THE CARDS: the system's list, software renderers and memoryless entries left out, each id
    // once, the most memory of its own first.
    void findCards() {
        IDXGIFactory1* factory = nullptr;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || factory == nullptr) {
            return;
        }
        IDXGIAdapter1* adapter = nullptr;
        for (UINT index = 0; factory->EnumAdapters1(index, &adapter) != DXGI_ERROR_NOT_FOUND; ++index) {
            if (adapter == nullptr) {
                break;
            }
            DXGI_ADAPTER_DESC1 desc{};
            const bool         described = SUCCEEDED(adapter->GetDesc1(&desc));
            adapter->Release();
            adapter = nullptr;
            if (!described || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0 ||
                (desc.DedicatedVideoMemory == 0 && desc.SharedSystemMemory == 0)) {
                continue;
            }
            Card card;
            card.adapter.name = utf8Of(desc.Description);
            card.adapter.dedicatedBytes = static_cast<std::uint64_t>(desc.DedicatedVideoMemory);
            card.adapter.sharedBytes = static_cast<std::uint64_t>(desc.SharedSystemMemory);
            card.luidHigh = static_cast<std::uint32_t>(desc.AdapterLuid.HighPart);
            card.luidLow = static_cast<std::uint32_t>(desc.AdapterLuid.LowPart);
            card.vendor = desc.VendorId;
            card.device = desc.DeviceId;
            const bool listed = std::any_of(m_cards.begin(), m_cards.end(), [&card](const Card& other) {
                return other.luidHigh == card.luidHigh && other.luidLow == card.luidLow;
            });
            if (!listed) {
                m_cards.push_back(card);
            }
        }
        factory->Release();
        std::stable_sort(m_cards.begin(), m_cards.end(), [](const Card& a, const Card& b) {
            return a.adapter.dedicatedBytes > b.adapter.dedicatedBytes;
        });
    }

    /// The cards the counters do not know are dropped (a virtual monitor's adapter: the file
    /// comment); without the counters, a card that repeats one before it.
    void dropUncountedCards() {
        std::vector<GpuValue> counted;
        const bool known = m_query != nullptr && PdhCollectQueryData(m_query) == ERROR_SUCCESS &&
                           valuesOf(m_cardDedicated, counted) && !counted.empty();
        std::vector<Card> kept;
        for (const Card& card : m_cards) {
            bool keep = false;
            if (known) {
                keep = std::any_of(counted.begin(), counted.end(), [&card](const GpuValue& value) {
                    const resourcecounters::GpuInstance instance = resourcecounters::parseGpuCounterInstance(value.instance);
                    return instance.valid && instance.luidHigh == card.luidHigh && instance.luidLow == card.luidLow;
                });
            } else {
                keep = std::none_of(kept.begin(), kept.end(), [&card](const Card& other) {
                    return other.vendor == card.vendor && other.device == card.device && other.adapter.name == card.adapter.name;
                });
            }
            if (keep) {
                kept.push_back(card);
            }
        }
        m_cards = std::move(kept);
    }

    /// The NVIDIA library loaded (once) and its cards matched to the system's by name (two cards
    /// of one name: in the library's order).
    void openNvidia() {
        if (m_nvml != nullptr) {
            return;
        }
        m_nvml = std::make_unique<NvmlReader>();
        if (!m_nvml->available()) {
            return;
        }
        std::vector<bool> taken(m_nvml->names().size(), false);
        for (Card& card : m_cards) {
            for (std::size_t n = 0; card.vendor == kNvidiaVendor && n < m_nvml->names().size(); ++n) {
                if (!taken[n] && m_nvml->names()[n] == card.adapter.name) {
                    taken[n] = true;
                    card.nvml = static_cast<int>(n);
                    break;
                }
            }
        }
    }

    void openCounters() {
        if (PdhOpenQueryW(nullptr, 0, &m_query) != ERROR_SUCCESS) {
            m_query = nullptr;
            return;
        }
        const auto add = [this](const wchar_t* path) {
            PDH_HCOUNTER counter = nullptr;
            return PdhAddEnglishCounterW(m_query, path, 0, &counter) == ERROR_SUCCESS ? counter : nullptr;
        };
        if (!m_cards.empty()) {
            m_engineBusy = add(L"\\GPU Engine(*)\\Utilization Percentage");
            m_cardDedicated = add(L"\\GPU Adapter Memory(*)\\Dedicated Usage");
            m_cardShared = add(L"\\GPU Adapter Memory(*)\\Shared Usage");
            m_processDedicated = add(L"\\GPU Process Memory(*)\\Dedicated Usage");
            m_processShared = add(L"\\GPU Process Memory(*)\\Shared Usage");
        }
        // (A counter set this computer does not have leaves its counter null: not valid.)
        m_cpuPower = add(L"\\Energy Meter(*)\\Power");
        m_diskIdle = add(L"\\PhysicalDisk(*)\\% Idle Time");
        m_diskRead = add(L"\\PhysicalDisk(*)\\Disk Read Bytes/sec");
        m_diskWrite = add(L"\\PhysicalDisk(*)\\Disk Write Bytes/sec");
    }

    /// The processor's power and the disks, from the counters as collected (resourcecounters.h
    /// has the rules).
    void readPowerAndDisks(ResourceSample& sample, bool collected) {
        if (!collected) {
            return;
        }
        if (valuesOf(m_cpuPower, m_computerValues)) {
            sample.cpuPowerValid = resourcecounters::cpuPackageWatts(m_computerValues, sample.cpuPowerWatts);
        }
        if (valuesOf(m_diskIdle, m_computerValues)) {
            sample.diskValid = resourcecounters::busiestDiskPercent(m_computerValues, sample.diskBusyPercent);
        }
        if (sample.diskValid) {
            if (valuesOf(m_diskRead, m_computerValues)) {
                sample.diskReadBytesPerSecond = resourcecounters::diskTotal(m_computerValues);
            }
            if (valuesOf(m_diskWrite, m_computerValues)) {
                sample.diskWriteBytesPerSecond = resourcecounters::diskTotal(m_computerValues);
            }
        }
    }

    void readProcessor(ResourceSample& sample) {
        FILETIME idle{}, kernel{}, user{};
        if (!GetSystemTimes(&idle, &kernel, &user)) {
            return;
        }
        // (The kernel's time includes the idle time.)
        resourcecounters::CpuTicks now;
        now.valid = true;
        now.total = ticksOf(kernel) + ticksOf(user);
        now.idle = ticksOf(idle);
        if (m_processor.valid && now.total > m_processor.total) {
            sample.cpuValid = true;
            sample.cpuPercent = resourcecounters::busyPercent(m_processor, now);
        }
        m_processor = now;
    }

    void readMemory(ResourceSample& sample) {
        MEMORYSTATUSEX memory{};
        memory.dwLength = sizeof(memory);
        if (GlobalMemoryStatusEx(&memory) && memory.ullTotalPhys > 0) {
            sample.memoryValid = true;
            sample.memoryTotalBytes = memory.ullTotalPhys;
            sample.memoryBytes = memory.ullTotalPhys - std::min(memory.ullAvailPhys, memory.ullTotalPhys);
        }
    }

    /// Every instance of @p counter with its value, as collected last; false when the counter
    /// has nothing to say yet (a rate before its second collection) or is not there.
    bool valuesOf(PDH_HCOUNTER counter, std::vector<GpuValue>& values) {
        values.clear();
        if (counter == nullptr) {
            return false;
        }
        DWORD      bytes = 0;
        DWORD      count = 0;
        PDH_STATUS status = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, nullptr);
        if (status != static_cast<PDH_STATUS>(PDH_MORE_DATA) || bytes == 0) {
            return false;
        }
        // (The items and the names they point at, in one block the call fills; a counter set grown
        // between the two calls asks for more, and is read at the next reading.)
        m_buffer.resize((static_cast<std::size_t>(bytes) + sizeof(PDH_FMT_COUNTERVALUE_ITEM_W) - 1) /
                        sizeof(PDH_FMT_COUNTERVALUE_ITEM_W));
        bytes = static_cast<DWORD>(m_buffer.size() * sizeof(PDH_FMT_COUNTERVALUE_ITEM_W));
        status = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, m_buffer.data());
        if (status != ERROR_SUCCESS) {
            return false;
        }
        values.reserve(count);
        for (DWORD i = 0; i < count; ++i) {
            const PDH_FMT_COUNTERVALUE_ITEM_W& item = m_buffer[i];
            if (item.szName == nullptr ||
                (item.FmtValue.CStatus != PDH_CSTATUS_VALID_DATA && item.FmtValue.CStatus != PDH_CSTATUS_NEW_DATA)) {
                continue; // (an instance that appeared since the collection before: no rate yet)
            }
            GpuValue value;
            for (const wchar_t* c = item.szName; *c != L'\0'; ++c) {
                value.instance.push_back(static_cast<char>(*c & 0x7F)); // (the names are plain ASCII)
            }
            value.value = item.FmtValue.doubleValue;
            values.push_back(std::move(value));
        }
        return true;
    }

    void readCards(ResourceSample& sample, bool collected) {
        sample.cardCount = static_cast<int>(m_cards.size());
        if (m_cards.empty()) {
            return;
        }
        const bool busyRead = collected && valuesOf(m_engineBusy, m_busyValues);
        const bool cardRead = collected && valuesOf(m_cardDedicated, m_dedicatedValues) && valuesOf(m_cardShared, m_sharedValues);
        const bool processRead = collected && valuesOf(m_processDedicated, m_processDedicatedValues) &&
                                 valuesOf(m_processShared, m_processSharedValues);
        // Is an NVIDIA card in use? Only then is its own library asked (the file comment).
        bool nvidiaInUse = false;
        for (const Card& card : m_cards) {
            if (card.vendor != kNvidiaVendor) {
                continue;
            }
            if (!busyRead && !cardRead) {
                nvidiaInUse = true; // (no counters: the library is the only word there is)
            } else {
                const bool busy = busyRead && resourcecounters::gpuBusyPercent(m_busyValues, card.luidHigh, card.luidLow, kEveryProcess) >= kCardInUsePercent;
                const bool holds = cardRead && resourcecounters::gpuMemoryBytes(m_dedicatedValues, card.luidHigh, card.luidLow, kEveryProcess) >= kCardInUseBytes;
                nvidiaInUse = nvidiaInUse || busy || holds;
            }
        }
        m_nvidiaLinger = nvidiaInUse ? kNvidiaLingerReadings : std::max(0, m_nvidiaLinger - 1);
        std::vector<NvmlReader::Card> nvidia;
        if (nvidiaInUse || m_nvidiaLinger > 0) {
            openNvidia();
            if (m_nvml->available()) {
                nvidia = m_nvml->read();
            }
        }
        const long long pids[2] = {m_app.pid(), m_helper.pid()};
        for (std::size_t index = 0; index < m_cards.size(); ++index) {
            Card&         card = m_cards[index];
            ResourceCard& out = sample.cards[index];
            if (busyRead) {
                out.busyValid = true;
                out.busyPercent = resourcecounters::gpuBusyPercent(m_busyValues, card.luidHigh, card.luidLow, kEveryProcess);
            }
            if (cardRead) {
                out.memoryValid = true;
                out.dedicatedBytes = resourcecounters::gpuMemoryBytes(m_dedicatedValues, card.luidHigh, card.luidLow, kEveryProcess);
                out.sharedBytes = resourcecounters::gpuMemoryBytes(m_sharedValues, card.luidHigh, card.luidLow, kEveryProcess);
            }
            ResourceCardProcess* const processes[2] = {&out.app, &out.helper};
            for (int p = 0; p < 2; ++p) {
                if (pids[p] <= 0 || !(busyRead || processRead)) {
                    continue;
                }
                processes[p]->valid = true;
                if (busyRead) {
                    processes[p]->busyValid = true;
                    processes[p]->busyPercent = resourcecounters::gpuBusyPercent(m_busyValues, card.luidHigh, card.luidLow, pids[p]);
                }
                if (processRead) {
                    processes[p]->dedicatedBytes =
                        resourcecounters::gpuMemoryBytes(m_processDedicatedValues, card.luidHigh, card.luidLow, pids[p]);
                    processes[p]->sharedBytes =
                        resourcecounters::gpuMemoryBytes(m_processSharedValues, card.luidHigh, card.luidLow, pids[p]);
                }
            }
            // The card's own word, where its driver has one: its temperature and power, and how
            // busy it is by its own count where that is more (compute work the system's engines
            // show under names of their own is in it for certain).
            if (card.nvml >= 0 && static_cast<std::size_t>(card.nvml) < nvidia.size()) {
                const NvmlReader::Card& own = nvidia[static_cast<std::size_t>(card.nvml)];
                if (own.busyValid) {
                    // (Work the engines do not show — CUDA, OptiX — is nobody's by the system's
                    // count: a process's share of the load is then not known. resourcesample.h.)
                    // Two readings running, or a lone reading in which the engines happen to
                    // agree would show as a dot on the graph.
                    const bool counted = out.busyValid && own.busyPercent <= out.busyPercent + kUncountedLoadPercent;
                    if (!counted || !card.countedBefore) {
                        out.app.busyValid = false;
                        out.helper.busyValid = false;
                    }
                    card.countedBefore = counted;
                    out.busyPercent = out.busyValid ? std::max(out.busyPercent, own.busyPercent) : own.busyPercent;
                    out.busyValid = true;
                }
                if (!out.memoryValid && own.memoryValid) {
                    out.memoryValid = true;
                    out.dedicatedBytes = own.memoryUsedBytes;
                }
                out.temperatureValid = own.temperatureValid;
                out.temperatureC = own.temperatureC;
                out.powerValid = own.powerValid;
                out.powerWatts = own.powerWatts;
            }
        }
    }

    std::chrono::steady_clock::time_point m_started = std::chrono::steady_clock::now();
    int                        m_cores = 1;
    resourcecounters::CpuTicks m_processor;
    ProcessClock               m_app;
    ProcessClock               m_helper;
    std::vector<Card>          m_cards;
    std::unique_ptr<NvmlReader> m_nvml;          ///< made when an NVIDIA card is first in use
    int                         m_nvidiaLinger = 0; ///< readings the library is still asked for after its card's last use

    PDH_HQUERY   m_query = nullptr;
    PDH_HCOUNTER m_engineBusy = nullptr;
    PDH_HCOUNTER m_cardDedicated = nullptr;
    PDH_HCOUNTER m_cardShared = nullptr;
    PDH_HCOUNTER m_processDedicated = nullptr;
    PDH_HCOUNTER m_processShared = nullptr;
    PDH_HCOUNTER m_cpuPower = nullptr;
    PDH_HCOUNTER m_diskIdle = nullptr;
    PDH_HCOUNTER m_diskRead = nullptr;
    PDH_HCOUNTER m_diskWrite = nullptr;
    std::vector<GpuValue> m_computerValues;
    std::vector<PDH_FMT_COUNTERVALUE_ITEM_W> m_buffer;
    std::vector<GpuValue> m_busyValues, m_dedicatedValues, m_sharedValues, m_processDedicatedValues, m_processSharedValues;
};

} // namespace

std::unique_ptr<ResourceReader> makeResourceReader() {
    return std::make_unique<WindowsReader>();
}

} // namespace pose
