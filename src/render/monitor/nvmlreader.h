// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file nvmlreader.h
 * @brief An NVIDIA card's own numbers — how busy, its memory, its temperature and power — read
 *        through the monitoring library its DRIVER installs (NVML: `nvml.dll`, `libnvidia-ml`).
 *
 * The library is LOADED AT RUN TIME, if it is there (QLibrary): nothing of NVIDIA's is compiled
 * or linked in, no header of theirs is included (the handful of functions used are declared
 * here by their documented signatures), and a computer without an NVIDIA driver simply has no
 * reader. It is the library `nvidia-smi` itself reads.
 *
 * Made and used on one thread (the sampler's).
 */

#ifndef POSESTUDIO_NVMLREADER_H
#define POSESTUDIO_NVMLREADER_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace pose {

class NvmlReader {
public:
    /// One card, read now. A number the card does not give is left not valid.
    struct Card {
        std::string   name;
        bool          busyValid = false;
        float         busyPercent = 0;
        bool          memoryValid = false;
        std::uint64_t memoryUsedBytes = 0;
        std::uint64_t memoryTotalBytes = 0;
        bool          temperatureValid = false;
        float         temperatureC = 0;
        bool          powerValid = false;
        float         powerWatts = 0;
    };

    /// Loads the library and counts its cards; with none (no NVIDIA driver, or one too old)
    /// available() is false and read() returns nothing.
    NvmlReader();
    ~NvmlReader();
    NvmlReader(const NvmlReader&) = delete;
    NvmlReader& operator=(const NvmlReader&) = delete;

    bool available() const;
    /// The cards' names, in the library's order (found once).
    const std::vector<std::string>& names() const;
    /// Every card, read now, in that order.
    std::vector<Card> read();

private:
    struct Library;
    std::unique_ptr<Library> m_library;
};

} // namespace pose

#endif // POSESTUDIO_NVMLREADER_H
