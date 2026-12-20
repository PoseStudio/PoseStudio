// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file splatcloud_sort.cpp
 * @brief SplatCloud's FAR-FIRST DRAW ORDER: the counting sort along the view direction
 *        (sortForView), the per-frame decision whether the order is stale and where it is sorted
 *        (prepareFrame: on the calling thread for a desktop frame, handed to the worker in VR
 *        Mode), and the worker thread's loop with its hand-over (workerLoop). See splatcloud.h
 *        for the design and the members' locking rules; the upload and the draw are
 *        splatcloud.cpp, the CPU pick splatcloud_pick.cpp.
 *
 * THE THREADING IN ONE PLACE: m_mutex guards the request (m_wanted, m_askDir, m_askModel), the
 * worker's state (m_busy, m_quit) and the finished result (m_resultReady, m_orderBack and the
 * view it is for). The sort itself runs UNLOCKED and its scratch (m_depth, m_keys, m_hist,
 * m_world) is used by one thread at a time: the GUI thread sorts only after withdrawing any
 * request and waiting out a sort in flight; the worker sorts into m_orderWork alone and swaps it
 * into m_orderBack under the lock.
 */

#include "splatcloud.h"

#include "camera.h"
#include "envlever.h" // envIntOr, envSet
#include "parallelfor.h"
#include "splatcloud_detail.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <thread>

namespace pose {

namespace {

using splatdetail::chunkCountFor;
using splatdetail::kBins;

/// A view that turned less than this since the last sort keeps the order: the order is a
/// function of the view direction alone, and so small a turn can swap only two splats whose
/// depths differ by less than the angle times their lateral separation — a millimetre or two
/// across a capture — while a tracked head turns by that much every frame it is held still.
constexpr float kResortDeg = 0.05f;
const float     kResortCos = std::cos(glm::radians(kResortDeg));

/// How many threads a sort runs over at most (a chunk is one thread's: parallelfor.h). The caps
/// were set when parallelfor.h started a thread per chunk for each of a sort's three passes: a
/// 16-core box spawning 48 threads a sort — several hundred a second once a headset's every
/// frame asks for one — spent as long spawning as sorting, and starved the VR runtime's own
/// threads beside it; a few threads did the sort in the same time with no storm. The loop runs
/// over a pool since 2026-12-02 — nothing is started per sort — and the caps stand as measured:
/// the VR runtime still wants its cores. POSESTUDIO_SPLAT_SORT_THREADS=<n> is the desktop frames' lever,
/// POSESTUDIO_SPLAT_WORKER_THREADS=<n> the VR worker's (the measuring levers behind the defaults).
// (At least one thread, whatever the lever says.)
const int kDesktopChunks = std::max(1, envIntOr("POSESTUDIO_SPLAT_SORT_THREADS", 32));
const int kWorkerChunks = std::max(1, envIntOr("POSESTUDIO_SPLAT_WORKER_THREADS", 4));

} // namespace

void SplatCloud::sortForView(const glm::vec3& viewDir, const glm::mat4& model, std::vector<uint32_t>& out,
                             int wantedChunks) {
    const std::size_t n = m_count;
    if (n == 0) {
        return;
    }
    // POSESTUDIO_SPLAT_TRACE=1: the sort's cost per view change, the number that says when a
    // GPU sort is due.
    static const bool kTrace = envSet("POSESTUDIO_SPLAT_TRACE");
    const auto        t0 = std::chrono::steady_clock::now();
    out.resize(n);
    const int         chunks = std::clamp(wantedChunks, 1, m_maxChunks);
    const std::size_t chunkSize = (n + static_cast<std::size_t>(chunks) - 1) / static_cast<std::size_t>(chunks);
    auto range = [&](int c, std::size_t& lo, std::size_t& hi) {
        lo = static_cast<std::size_t>(c) * chunkSize;
        hi = std::min(n, lo + chunkSize);
    };
    // The centres through the model matrix, re-done when it moved.
    if (model != m_worldFor) {
        parallelFor(chunks, [&](int c) {
            std::size_t lo, hi;
            range(c, lo, hi);
            for (std::size_t i = lo; i < hi; ++i) {
                m_world[i] = glm::vec3(model * glm::vec4(m_positions[i], 1.0f));
            }
        });
        m_worldFor = model;
    }
    // The depth along the view direction (the view matrix's third row's direction; view z
    // points at the eye, so the distance is its negative — the row's constant term orders
    // nothing and is left out), and each chunk's range of it.
    parallelFor(chunks, [&](int c) {
        std::size_t lo, hi;
        range(c, lo, hi);
        float cmin = std::numeric_limits<float>::max();
        float cmax = std::numeric_limits<float>::lowest();
        for (std::size_t i = lo; i < hi; ++i) {
            const glm::vec3& w = m_world[i];
            const float      d = -(viewDir.x * w.x + viewDir.y * w.y + viewDir.z * w.z);
            m_depth[i] = d;
            cmin = std::min(cmin, d);
            cmax = std::max(cmax, d);
        }
        m_chunkMin[static_cast<std::size_t>(c)] = cmin;
        m_chunkMax[static_cast<std::size_t>(c)] = cmax;
    });
    float dmin = std::numeric_limits<float>::max();
    float dmax = std::numeric_limits<float>::lowest();
    for (int c = 0; c < chunks; ++c) {
        dmin = std::min(dmin, m_chunkMin[static_cast<std::size_t>(c)]);
        dmax = std::max(dmax, m_chunkMax[static_cast<std::size_t>(c)]);
    }
    if (!(dmax - dmin > 1e-6f)) {
        dmax = dmin + 1e-6f;
    }
    const float scale = static_cast<float>(kBins - 1) / (dmax - dmin);
    // The keys — far first: the farthest splat gets key 0 — and a histogram per chunk.
    parallelFor(chunks, [&](int c) {
        std::size_t lo, hi;
        range(c, lo, hi);
        uint32_t* hist = &m_hist[static_cast<std::size_t>(c) * kBins];
        std::fill(hist, hist + kBins, 0u);
        for (std::size_t i = lo; i < hi; ++i) {
            const float    t = (m_depth[i] - dmin) * scale;
            const uint32_t bin = static_cast<uint32_t>(std::clamp(t, 0.0f, static_cast<float>(kBins - 1)));
            const auto     key = static_cast<uint16_t>(kBins - 1 - bin);
            m_keys[i] = key;
            ++hist[key];
        }
    });
    // The prefix sums, bin-major across the chunks: each chunk's histogram becomes its starts.
    uint32_t running = 0;
    for (std::size_t b = 0; b < kBins; ++b) {
        for (int c = 0; c < chunks; ++c) {
            uint32_t& h = m_hist[static_cast<std::size_t>(c) * kBins + b];
            const uint32_t count = h;
            h = running;
            running += count;
        }
    }
    // The scatter: each chunk writes into its own starts, so the chunks never collide.
    parallelFor(chunks, [&](int c) {
        std::size_t lo, hi;
        range(c, lo, hi);
        uint32_t* start = &m_hist[static_cast<std::size_t>(c) * kBins];
        for (std::size_t i = lo; i < hi; ++i) {
            out[start[m_keys[i]]++] = static_cast<uint32_t>(i);
        }
    });
    if (kTrace) {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::fprintf(stderr, "[splat] sorted %zu splats far-first in %.1f ms over %d threads\n", m_count, ms, chunks);
    }
}

void SplatCloud::prepareFrame(const Camera& camera, const glm::mat4& model, uint32_t frameIndex, bool asyncSort) {
    if (m_count == 0) {
        return;
    }
    // The view DIRECTION (the view matrix's third row, which the sort reads the depth along):
    // the order is a function of it alone, so a dolly, a pan and a headset's second eye — the
    // same orientation, six centimetres over — re-sort nothing, and a turn under kResortDeg (a
    // tracked head's jitter, frame to frame) keeps the last order.
    const glm::mat4 view = camera.view();
    glm::vec3       dir(view[0][2], view[1][2], view[2][2]);
    const float     len = glm::length(dir);
    dir = len > 1e-6f ? dir / len : glm::vec3(0.0f, 0.0f, 1.0f);
    auto turnedFrom = [&](const glm::vec3& last) { return glm::dot(dir, last) < kResortCos; };

    std::unique_lock<std::mutex> lock(m_mutex);
    // A sort the worker finished since the last frame lands now: its order is the draw's.
    if (m_resultReady) {
        m_order.swap(m_orderBack);
        m_lastDir = m_resultDir;
        m_lastModel = m_resultModel;
        m_sorted = true;
        ++m_sortVersion;
        m_resultReady = false;
    }
    const bool stale = !m_sorted || turnedFrom(m_lastDir) || model != m_lastModel;
    if (stale && (!asyncSort || !m_sorted)) {
        // On this thread: a desktop frame (its view's own order, exactly), and the very first
        // order, which the first frame cannot do without. Never beside the worker: a request it
        // has not taken is withdrawn, a sort it is running waited out and superseded.
        m_wanted = false;
        m_cv.wait(lock, [&] { return !m_busy; });
        m_resultReady = false;
        lock.unlock();
        sortForView(dir, model, m_order, chunkCountFor(m_count, kDesktopChunks));
        lock.lock();
        m_lastDir = dir;
        m_lastModel = model;
        m_sorted = true;
        ++m_sortVersion;
    } else if (stale) {
        // VR Mode: the worker sorts for this view (the latest asked for wins) and this frame
        // draws the last order landed. A view the worker is already on is not asked for again.
        const bool asked = m_wanted || m_busy;
        if (!asked || turnedFrom(m_askDir) || model != m_askModel) {
            m_askDir = dir;
            m_askModel = model;
            m_wanted = true;
            if (!m_worker.joinable()) {
                m_worker = std::thread([this] { workerLoop(); });
            }
            m_cv.notify_all();
        }
    }
    lock.unlock();
    if (m_uploaded[frameIndex] != m_sortVersion) {
        std::memcpy(m_orderBuffers[frameIndex].mappedData(), m_order.data(), sizeof(uint32_t) * m_count);
        m_uploaded[frameIndex] = m_sortVersion;
    }
}

void SplatCloud::workerLoop() {
    std::unique_lock<std::mutex> lock(m_mutex);
    for (;;) {
        m_cv.wait(lock, [&] { return m_quit || m_wanted; });
        if (m_quit) {
            return;
        }
        const glm::vec3 dir = m_askDir;
        const glm::mat4 model = m_askModel;
        m_wanted = false;
        m_busy = true;
        lock.unlock();
        sortForView(dir, model, m_orderWork, chunkCountFor(m_count, kWorkerChunks));
        lock.lock();
        m_orderBack.swap(m_orderWork); // (the hand-over: a result prepareFrame has not taken is superseded)
        m_resultDir = dir;
        m_resultModel = model;
        m_resultReady = true;
        m_busy = false;
        m_cv.notify_all(); // a frame waiting the sort out (prepareFrame's own-thread path)
    }
}

} // namespace pose
