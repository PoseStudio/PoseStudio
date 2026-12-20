// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file resourcecounters.cpp
 * @brief The Monitor's text rules: Windows' graphics counter names, Linux's /proc files. See
 *        resourcecounters.h.
 */

#include "resourcecounters.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <sstream>

namespace pose::resourcecounters {

namespace {

/// @p text cut at every underscore.
std::vector<std::string> tokensOf(const std::string& text) {
    std::vector<std::string> tokens;
    std::string              token;
    for (const char c : text) {
        if (c == '_') {
            tokens.push_back(token);
            token.clear();
        } else {
            token.push_back(c);
        }
    }
    tokens.push_back(token);
    return tokens;
}

/// A whole number in @p base, all of @p text; false for anything else.
bool numberOf(const std::string& text, int base, std::uint64_t& value) {
    if (text.empty()) {
        return false;
    }
    char*                    end = nullptr;
    const unsigned long long read = std::strtoull(text.c_str(), &end, base);
    if (end == nullptr || *end != '\0') {
        return false;
    }
    value = read;
    return true;
}

bool sameCard(const GpuInstance& instance, std::uint32_t luidHigh, std::uint32_t luidLow) {
    return instance.valid && instance.luidHigh == luidHigh && instance.luidLow == luidLow;
}

/// The number after "<key>:" on a line of @p text, in kB — /proc/meminfo's and status's form.
bool kilobytesOf(const std::string& text, const std::string& key, std::uint64_t& bytes) {
    std::istringstream lines(text);
    std::string        line;
    while (std::getline(lines, line)) {
        if (line.compare(0, key.size(), key) != 0 || line.size() <= key.size() || line[key.size()] != ':') {
            continue;
        }
        std::istringstream rest(line.substr(key.size() + 1));
        std::uint64_t      kilobytes = 0;
        if (rest >> kilobytes) {
            bytes = kilobytes * 1024ULL;
            return true;
        }
        return false;
    }
    return false;
}

} // namespace

GpuInstance parseGpuCounterInstance(const std::string& name) {
    GpuInstance                    instance;
    const std::vector<std::string> tokens = tokensOf(name);
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        std::uint64_t value = 0;
        if (tokens[i] == "pid" && i + 1 < tokens.size() && numberOf(tokens[i + 1], 10, value)) {
            instance.hasPid = true;
            instance.pid = static_cast<std::uint32_t>(value);
            ++i;
        } else if (tokens[i] == "luid" && i + 2 < tokens.size()) {
            std::uint64_t low = 0;
            if (numberOf(tokens[i + 1], 16, value) && numberOf(tokens[i + 2], 16, low)) {
                instance.valid = true;
                instance.luidHigh = static_cast<std::uint32_t>(value);
                instance.luidLow = static_cast<std::uint32_t>(low);
                i += 2;
            }
        } else if (tokens[i] == "eng" && i + 1 < tokens.size() && numberOf(tokens[i + 1], 10, value)) {
            instance.engine = static_cast<int>(value);
            ++i;
        }
    }
    return instance;
}

float gpuBusyPercent(const std::vector<GpuValue>& values, std::uint32_t luidHigh, std::uint32_t luidLow, long long pid) {
    // Each engine's use, summed over the processes counted; the busiest engine is the answer.
    std::map<int, double> engines;
    for (const GpuValue& value : values) {
        const GpuInstance instance = parseGpuCounterInstance(value.instance);
        if (!sameCard(instance, luidHigh, luidLow) || instance.engine < 0 || !instance.hasPid) {
            continue;
        }
        if (pid != kEveryProcess && static_cast<long long>(instance.pid) != pid) {
            continue;
        }
        if (value.value > 0.0) {
            engines[instance.engine] += value.value;
        }
    }
    double busiest = 0.0;
    for (const auto& engine : engines) {
        busiest = std::max(busiest, engine.second);
    }
    return static_cast<float>(std::clamp(busiest, 0.0, 100.0));
}

std::uint64_t gpuMemoryBytes(const std::vector<GpuValue>& values, std::uint32_t luidHigh, std::uint32_t luidLow,
                             long long pid) {
    double bytes = 0.0;
    for (const GpuValue& value : values) {
        const GpuInstance instance = parseGpuCounterInstance(value.instance);
        if (!sameCard(instance, luidHigh, luidLow)) {
            continue;
        }
        const bool counted = pid == kEveryProcess ? !instance.hasPid
                                                  : (instance.hasPid && static_cast<long long>(instance.pid) == pid);
        if (counted && value.value > 0.0) {
            bytes += value.value;
        }
    }
    return static_cast<std::uint64_t>(bytes);
}

bool cpuPackageWatts(const std::vector<GpuValue>& values, float& watts) {
    static const char kPackage[] = "_PKG";
    const std::size_t length = sizeof(kPackage) - 1;
    double            milliwatts = 0.0;
    bool              any = false;
    for (const GpuValue& value : values) {
        const std::string& name = value.instance;
        if (name.size() < length) {
            continue;
        }
        bool package = true;
        for (std::size_t i = 0; i < length && package; ++i) {
            const char c = name[name.size() - length + i];
            package = (c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c) == kPackage[i];
        }
        if (package) {
            any = true;
            milliwatts += std::max(value.value, 0.0);
        }
    }
    watts = static_cast<float>(milliwatts * 0.001);
    return any;
}

bool busiestDiskPercent(const std::vector<GpuValue>& idle, float& percent) {
    double busiest = 0.0;
    bool   any = false;
    for (const GpuValue& value : idle) {
        if (value.instance == "_Total") {
            continue;
        }
        any = true;
        busiest = std::max(busiest, 100.0 - value.value);
    }
    percent = static_cast<float>(std::clamp(busiest, 0.0, 100.0));
    return any;
}

double diskTotal(const std::vector<GpuValue>& values) {
    double sum = 0.0;
    for (const GpuValue& value : values) {
        if (value.instance == "_Total") {
            return std::max(value.value, 0.0);
        }
        sum += std::max(value.value, 0.0);
    }
    return sum;
}

CpuTicks parseProcStat(const std::string& text) {
    // "cpu  user nice system idle iowait irq softirq steal guest guest_nice" — the whole
    // processor's line is the first; guest time is counted in user's already.
    CpuTicks           ticks;
    std::istringstream lines(text);
    std::string        line;
    while (std::getline(lines, line)) {
        if (line.compare(0, 4, "cpu ") != 0) {
            continue;
        }
        std::istringstream fields(line.substr(4));
        std::uint64_t      value = 0;
        int                count = 0;
        while (count < 8 && fields >> value) {
            ticks.total += value;
            if (count == 3 || count == 4) {
                ticks.idle += value;
            }
            ++count;
        }
        ticks.valid = count >= 4;
        break;
    }
    return ticks;
}

float busyPercent(const CpuTicks& before, const CpuTicks& now) {
    if (!before.valid || !now.valid || now.total <= before.total) {
        return 0.0f;
    }
    const double total = static_cast<double>(now.total - before.total);
    const double idle = now.idle >= before.idle ? static_cast<double>(now.idle - before.idle) : 0.0;
    return static_cast<float>(std::clamp(100.0 * (total - idle) / total, 0.0, 100.0));
}

MemoryInfo parseMeminfo(const std::string& text) {
    MemoryInfo info;
    info.valid = kilobytesOf(text, "MemTotal", info.totalBytes) && kilobytesOf(text, "MemAvailable", info.availableBytes) &&
                 info.totalBytes > 0;
    return info;
}

bool parseProcessTicks(const std::string& text, std::uint64_t& ticks) {
    // "pid (name) state ppid … utime stime …": the name may hold anything, so the fields are
    // counted from its LAST closing bracket — state is the first after it, utime and stime the
    // twelfth and thirteenth.
    const std::size_t bracket = text.rfind(')');
    if (bracket == std::string::npos) {
        return false;
    }
    std::istringstream fields(text.substr(bracket + 1));
    std::string        field;
    std::uint64_t      user = 0;
    std::uint64_t      system = 0;
    for (int index = 1; index <= 13; ++index) {
        if (!(fields >> field)) {
            return false;
        }
        if (index == 12 && !numberOf(field, 10, user)) {
            return false;
        }
        if (index == 13 && !numberOf(field, 10, system)) {
            return false;
        }
    }
    ticks = user + system;
    return true;
}

bool parseProcessMemory(const std::string& text, std::uint64_t& bytes) {
    return kilobytesOf(text, "VmRSS", bytes);
}

} // namespace pose::resourcecounters
