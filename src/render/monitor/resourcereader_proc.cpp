// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file resourcereader_proc.cpp
 * @brief The Monitor's reader where the build is not Windows' (the build lists this file there
 *        alone: resourcereader.h) — Linux's /proc files and NVIDIA's library.
 *
 * WHERE EACH NUMBER COMES FROM:
 *   - the processor: /proc/stat's tick counts, since the reading before;
 *   - the memory: /proc/meminfo (all of it, less what is free to use);
 *   - a process: /proc/<pid>/stat's ticks as a share of the processor's own over the same time
 *     (the same unit, so no tick rate is asked of the system), and /proc/<pid>/status's VmRSS;
 *   - the graphics cards: the NVIDIA library's (nvmlreader.h) — how busy, the memory, the
 *     temperature, the power. Other cards, and a process's share of a card, are not read here.
 *
 * A system without /proc (macOS) reads none of the files: every number is left not valid and the
 * Monitor says "not available". Plain std file reading: nothing of a platform's own is included.
 *
 * UNBUILT on the development machines (Windows): the text rules it calls are held by the check
 * tool on every platform (tools/monitor), this file's own thirty lines of file reading are not.
 */

#include "nvmlreader.h"
#include "resourcecounters.h"
#include "resourcereader.h"

#include <QCoreApplication>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>

namespace pose {

namespace {

/// A small text file, whole; "" when it cannot be read.
std::string textOf(const std::string& path) {
    std::ifstream file(path);
    if (!file) {
        return std::string();
    }
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

class ProcReader final : public ResourceReader {
public:
    ProcReader() : m_self(static_cast<long long>(QCoreApplication::applicationPid())) {
        // The cards: the NVIDIA library's, each with the memory it says it has.
        if (m_nvml.available()) {
            for (const NvmlReader::Card& card : m_nvml.read()) {
                if (m_adapters.size() >= static_cast<std::size_t>(kMostResourceAdapters)) {
                    break;
                }
                ResourceAdapter adapter;
                adapter.name = card.name;
                adapter.dedicatedBytes = card.memoryValid ? card.memoryTotalBytes : 0;
                m_adapters.push_back(adapter);
            }
        }
    }

    std::vector<ResourceAdapter> adapters() const override { return m_adapters; }

    void read(ResourceSample& sample, long long helperProcess) override {
        const resourcecounters::CpuTicks now = resourcecounters::parseProcStat(textOf("/proc/stat"));
        if (now.valid && m_processor.valid && now.total > m_processor.total) {
            sample.cpuValid = true;
            sample.cpuPercent = resourcecounters::busyPercent(m_processor, now);
        }
        const resourcecounters::MemoryInfo memory = resourcecounters::parseMeminfo(textOf("/proc/meminfo"));
        if (memory.valid) {
            sample.memoryValid = true;
            sample.memoryTotalBytes = memory.totalBytes;
            sample.memoryBytes = memory.totalBytes - std::min(memory.availableBytes, memory.totalBytes);
        }
        sample.app = process(m_self, m_selfTicks, m_selfSeen, now);
        if (helperProcess != m_helper) {
            m_helper = helperProcess;
            m_helperSeen = false;
        }
        sample.helper = process(m_helper, m_helperTicks, m_helperSeen, now);
        m_processor = now;

        if (m_nvml.available()) {
            const std::vector<NvmlReader::Card> cards = m_nvml.read();
            sample.cardCount = static_cast<int>(std::min<std::size_t>(cards.size(), static_cast<std::size_t>(kMostResourceAdapters)));
            for (int index = 0; index < sample.cardCount; ++index) {
                const NvmlReader::Card& own = cards[static_cast<std::size_t>(index)];
                ResourceCard&           out = sample.cards[index];
                out.busyValid = own.busyValid;
                out.busyPercent = own.busyPercent;
                out.memoryValid = own.memoryValid;
                out.dedicatedBytes = own.memoryUsedBytes;
                out.temperatureValid = own.temperatureValid;
                out.temperatureC = own.temperatureC;
                out.powerValid = own.powerValid;
                out.powerWatts = own.powerWatts;
            }
        }
    }

private:
    /// Process @p pid read now: its memory, and its share of the processor's ticks since the
    /// reading before (@p ticks and @p seen are its own memory of that reading).
    ResourceProcess process(long long pid, std::uint64_t& ticks, bool& seen, const resourcecounters::CpuTicks& now) const {
        ResourceProcess out;
        if (pid <= 0) {
            return out;
        }
        const std::string folder = "/proc/" + std::to_string(pid);
        std::uint64_t     own = 0;
        if (!resourcecounters::parseProcessTicks(textOf(folder + "/stat"), own)) {
            seen = false;
            return out; // (the process is gone, or there is no /proc)
        }
        resourcecounters::parseProcessMemory(textOf(folder + "/status"), out.memoryBytes);
        if (seen && now.valid && m_processor.valid && now.total > m_processor.total && own >= ticks) {
            const double share = static_cast<double>(own - ticks) / static_cast<double>(now.total - m_processor.total);
            out.cpuPercent = static_cast<float>(std::clamp(100.0 * share, 0.0, 100.0));
        }
        out.valid = true;
        seen = true;
        ticks = own;
        return out;
    }

    resourcecounters::CpuTicks m_processor;
    long long                  m_self = 0;
    std::uint64_t              m_selfTicks = 0;
    bool                       m_selfSeen = false;
    long long                  m_helper = 0;
    std::uint64_t              m_helperTicks = 0;
    bool                       m_helperSeen = false;
    NvmlReader                 m_nvml;
    std::vector<ResourceAdapter> m_adapters;
};

} // namespace

std::unique_ptr<ResourceReader> makeResourceReader() {
    return std::make_unique<ProcReader>();
}

} // namespace pose
