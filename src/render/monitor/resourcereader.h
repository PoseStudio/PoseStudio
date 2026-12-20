// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file resourcereader.h
 * @brief WHO READS THE COMPUTER for the Monitor: the interface, and the platform's reader.
 *
 * A reader is made, used and destroyed ON THE SAMPLER'S THREAD (resourcesampler.h): it may hold
 * what the system hands out per thread, and nothing of it is touched from another.
 *
 * ONE READER A PLATFORM, CHOSEN BY THE BUILD (CMakeLists.txt lists one of the two files):
 *   - resourcereader_win.cpp — Windows: the processor and the memory from the system's own
 *     calls, the graphics cards from the system's list of them and its performance counters
 *     (every brand, per process), an NVIDIA card's temperature and power from its driver's
 *     monitoring library (nvmlreader.h);
 *   - resourcereader_proc.cpp — elsewhere: Linux's /proc files and the NVIDIA library; on a
 *     system with neither (macOS) every number is "not available".
 * No platform `#if` in either: the build picks the file.
 */

#ifndef POSESTUDIO_RESOURCEREADER_H
#define POSESTUDIO_RESOURCEREADER_H

#include "resourcesample.h"

#include <memory>
#include <vector>

namespace pose {

class ResourceReader {
public:
    virtual ~ResourceReader() = default;

    /// The graphics cards, the one with the most memory of its own first (at most
    /// kMostResourceAdapters). Found once, when the reader is made: a reading's cards[] are in
    /// this order.
    virtual std::vector<ResourceAdapter> adapters() const = 0;

    /// One reading into @p sample (its `seconds` is the caller's). @p helperProcess: the AI
    /// helper's process id, 0 while none runs. Numbers that are rates (how busy) are over the time
    /// since the reading before: the first reading's are not valid.
    virtual void read(ResourceSample& sample, long long helperProcess) = 0;
};

/// The platform's reader (never null).
std::unique_ptr<ResourceReader> makeResourceReader();

} // namespace pose

#endif // POSESTUDIO_RESOURCEREADER_H
