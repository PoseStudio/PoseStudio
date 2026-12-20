// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file splatcloud_detail.h
 * @brief What two of SplatCloud's translation units share: the counting sort's bin count and the
 *        rule for how many chunks (threads) a sort runs over. PRIVATE to scene/splatcloud*.cpp —
 *        the constructor (splatcloud.cpp) sizes the sort's scratch by them, the sort
 *        (splatcloud_sort.cpp) runs by them. Std only.
 */

#ifndef SPLATCLOUD_DETAIL_H
#define SPLATCLOUD_DETAIL_H

#include <algorithm>
#include <cstddef>
#include <thread>

namespace pose::splatdetail {

inline constexpr std::size_t kBins = 65536; ///< The depth is quantized to 16 bits for the counting sort.

/// The chunks (= the most threads at once, through parallelfor.h: a thread claims a chunk) a sort
/// of @p n splats runs over, at most @p cap.
inline int chunkCountFor(std::size_t n, int cap) {
    const unsigned hw = std::thread::hardware_concurrency();
    const int      workers = static_cast<int>(hw > 1 ? hw : 1);
    // A chunk per MILLION splats: measured 2026-11-05 on 600k (a 16-core laptop), one thread sorts
    // in 4-6 ms where ten took 20-32 — each pass spawned its threads afresh then (parallelfor.h
    // runs over a pool since 2026-12-02; the rule has not been measured again) and every chunk
    // zeroes and prefix-sums its own 65,536-bin histogram, so under a million the threads cost
    // more than they save.
    const int      byWork = static_cast<int>((n + 999999) / 1000000);
    return std::max(1, std::min({workers * 2, 32, std::max(1, cap), std::max(1, byWork)}));
}

} // namespace pose::splatdetail

#endif // SPLATCLOUD_DETAIL_H
