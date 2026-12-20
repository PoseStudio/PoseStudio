// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file nvmlreader.cpp
 * @brief NVIDIA's monitoring library, loaded if the driver installed it. See nvmlreader.h.
 *
 * WHERE THE LIBRARY IS LOOKED FOR — by its full path where the system says where its own files
 * are, never by a bare name on Windows (a bare name is searched for in the program's folder
 * and the working directory first: a file planted there would be loaded):
 *   - <SystemRoot>/System32/nvml.dll — where a current Windows driver puts it;
 *   - <ProgramW6432>/NVIDIA Corporation/NVSMI/nvml.dll — where older drivers did;
 *   - libnvidia-ml.so.1, by the loader's own search — Linux (neither variable is set there).
 */

#include "nvmlreader.h"

#include <QDir>
#include <QFileInfo>
#include <QLibrary>
#include <QString>

#include <algorithm>

namespace pose {

namespace {

// The library's own types and numbers, as its documentation gives them.
using NvmlDevice = void*; // (an opaque handle)
struct NvmlMemory {
    unsigned long long total;
    unsigned long long free;
    unsigned long long used;
};
struct NvmlUtilization {
    unsigned int gpu;    // percent of the last sample period the card was busy
    unsigned int memory; // (its memory controller: not what is read here)
};
constexpr int          kNvmlSuccess = 0;
constexpr int          kNvmlTemperatureGpu = 0;
constexpr unsigned int kNvmlNameLength = 96;

using InitFn = int (*)();
using ShutdownFn = int (*)();
using CountFn = int (*)(unsigned int*);
using HandleFn = int (*)(unsigned int, NvmlDevice*);
using NameFn = int (*)(NvmlDevice, char*, unsigned int);
using MemoryFn = int (*)(NvmlDevice, NvmlMemory*);
using UtilizationFn = int (*)(NvmlDevice, NvmlUtilization*);
using TemperatureFn = int (*)(NvmlDevice, int, unsigned int*);
using PowerFn = int (*)(NvmlDevice, unsigned int*);

template <typename Fn>
Fn resolved(QLibrary& library, const char* symbol) {
    return reinterpret_cast<Fn>(library.resolve(symbol));
}

/// The library's files to try, in order (see the file comment).
QStringList candidates() {
    QStringList     files;
    const QString systemRoot = qEnvironmentVariable("SystemRoot");
    if (!systemRoot.isEmpty()) {
        files << QDir(systemRoot).filePath(QStringLiteral("System32/nvml.dll"));
    }
    const QString programs = qEnvironmentVariable("ProgramW6432");
    if (!programs.isEmpty()) {
        files << QDir(programs).filePath(QStringLiteral("NVIDIA Corporation/NVSMI/nvml.dll"));
    }
    return files;
}

} // namespace

struct NvmlReader::Library {
    QLibrary                 library;
    bool                     started = false;
    ShutdownFn               shutdown = nullptr;
    MemoryFn                 memory = nullptr;
    UtilizationFn            utilization = nullptr;
    TemperatureFn            temperature = nullptr;
    PowerFn                  power = nullptr;
    std::vector<NvmlDevice>  devices;
    std::vector<std::string> names;
};

NvmlReader::NvmlReader() : m_library(std::make_unique<Library>()) {
    Library& lib = *m_library;
    bool     loaded = false;
    if (qEnvironmentVariableIsSet("POSESTUDIO_MONITOR_NO_NVML")) {
        return; // (the A/B: the system's own counters alone)
    }
    for (const QString& file : candidates()) {
        if (QFileInfo::exists(file)) {
            lib.library.setFileName(file);
            loaded = lib.library.load();
            if (loaded) {
                break;
            }
        }
    }
    if (!loaded && qEnvironmentVariable("SystemRoot").isEmpty()) {
        lib.library.setFileNameAndVersion(QStringLiteral("nvidia-ml"), 1);
        loaded = lib.library.load();
    }
    if (!loaded) {
        return;
    }
    const InitFn   init = resolved<InitFn>(lib.library, "nvmlInit_v2");
    const CountFn  count = resolved<CountFn>(lib.library, "nvmlDeviceGetCount_v2");
    const HandleFn handle = resolved<HandleFn>(lib.library, "nvmlDeviceGetHandleByIndex_v2");
    const NameFn   name = resolved<NameFn>(lib.library, "nvmlDeviceGetName");
    lib.shutdown = resolved<ShutdownFn>(lib.library, "nvmlShutdown");
    lib.memory = resolved<MemoryFn>(lib.library, "nvmlDeviceGetMemoryInfo");
    lib.utilization = resolved<UtilizationFn>(lib.library, "nvmlDeviceGetUtilizationRates");
    lib.temperature = resolved<TemperatureFn>(lib.library, "nvmlDeviceGetTemperature");
    lib.power = resolved<PowerFn>(lib.library, "nvmlDeviceGetPowerUsage");
    if (init == nullptr || count == nullptr || handle == nullptr || name == nullptr || lib.shutdown == nullptr) {
        return; // (a library of another kind under the name: left alone)
    }
    if (init() != kNvmlSuccess) {
        return; // (the driver is not running: no card to read)
    }
    lib.started = true;
    unsigned int cards = 0;
    if (count(&cards) != kNvmlSuccess) {
        return;
    }
    for (unsigned int index = 0; index < cards; ++index) {
        NvmlDevice device = nullptr;
        if (handle(index, &device) != kNvmlSuccess || device == nullptr) {
            continue;
        }
        char text[kNvmlNameLength] = {};
        if (name(device, text, kNvmlNameLength) != kNvmlSuccess) {
            text[0] = '\0';
        }
        text[kNvmlNameLength - 1] = '\0';
        lib.devices.push_back(device);
        lib.names.emplace_back(text);
    }
}

NvmlReader::~NvmlReader() {
    if (m_library != nullptr && m_library->started && m_library->shutdown != nullptr) {
        m_library->shutdown();
    }
}

bool NvmlReader::available() const {
    return m_library != nullptr && !m_library->devices.empty();
}

const std::vector<std::string>& NvmlReader::names() const {
    return m_library->names;
}

std::vector<NvmlReader::Card> NvmlReader::read() {
    std::vector<Card> cards;
    Library&          lib = *m_library;
    cards.reserve(lib.devices.size());
    for (std::size_t index = 0; index < lib.devices.size(); ++index) {
        Card             card;
        const NvmlDevice device = lib.devices[index];
        card.name = lib.names[index];
        NvmlUtilization busy{};
        if (lib.utilization != nullptr && lib.utilization(device, &busy) == kNvmlSuccess) {
            card.busyValid = true;
            card.busyPercent = static_cast<float>(std::min(busy.gpu, 100u));
        }
        NvmlMemory memory{};
        if (lib.memory != nullptr && lib.memory(device, &memory) == kNvmlSuccess && memory.total > 0) {
            card.memoryValid = true;
            card.memoryUsedBytes = memory.used;
            card.memoryTotalBytes = memory.total;
        }
        unsigned int degrees = 0;
        if (lib.temperature != nullptr && lib.temperature(device, kNvmlTemperatureGpu, &degrees) == kNvmlSuccess) {
            card.temperatureValid = true;
            card.temperatureC = static_cast<float>(degrees);
        }
        unsigned int milliwatts = 0;
        if (lib.power != nullptr && lib.power(device, &milliwatts) == kNvmlSuccess) {
            card.powerValid = true;
            card.powerWatts = static_cast<float>(milliwatts) / 1000.0f;
        }
        cards.push_back(card);
    }
    return cards;
}

} // namespace pose
