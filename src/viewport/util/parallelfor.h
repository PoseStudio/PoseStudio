// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file parallelfor.h
 * @brief A tiny index-parallel loop for the engine's CPU-heavy loops (pure std, no Qt/Vulkan).
 *
 * Used wherever an embarrassingly parallel loop's single-threaded cost is user-visible: the IBL
 * environment bake, the figure importer's corrective scan and subdivision, the resolver's
 * document prefetch, the ambient-occlusion bake, the texture decode and gutter fill, the cartoon
 * maps, the splat sort, the overlay compositor, displacement, a render capture's posed-mesh bake
 * and the read-backs' unpacking. Indices are claimed atomically, so items of uneven cost still
 * balance across cores. Lives in viewport/util because it belongs to no layer — rendering/,
 * scene/, import/ and the Qt-facing services all use it.
 *
 * THE THREADS ARE A POOL, ONE FOR THE PROCESS (since 2026-12-02). Until then every call started
 * its threads and joined them — "every caller runs once per user action, so a pool would buy
 * nothing measurable". On a quiet machine that all but held (a figure's import takes 2.9 s over
 * the pool where it took 3.0). On a busy one it did not: a thread that has just been started
 * waits for the scheduler before it runs at all, the caller waited for every one of them to
 * END, and a bake is dozens of loops in a row — under sixteen busy loops on a sixteen-thread
 * machine a figure's import took 13 s where over the pool it takes 6, and the cartoon-map check
 * 40 to 110 s where it takes 3 to 5. (One big loop gains nothing either way: the occlusion
 * bake.) The pool's threads are asleep between calls and are woken, not started; and THE CALLER
 * NEVER WAITS FOR A THREAD THAT HAS NOT BEGUN: it works through the indices itself, and at the
 * end waits only for the workers that are inside a call of fn — a call costs what its own share
 * of the work costs.
 *
 * WHO MAY CALL IT, AND FROM WHERE: any thread, at any time, from any number of threads at once —
 * the GUI thread (imports, a render capture, read-backs), QtConcurrent's workers (the
 * environment bake, the cartoon maps), the VR splat-sort worker, the check tools' lanes — and
 * FROM INSIDE ANOTHER CALL'S BODY (a render capture displaces its zones side by side, and each
 * displacement runs loops of its own). What makes all of that safe is one rule: a call's own
 * thread is always one of its workers and stays with it until every index is claimed, so a call
 * finishes even if no pool thread ever comes — the pool only ever makes a call faster. Nothing a
 * thread waits for can be waiting for that thread: the one wait is the caller's, at the end, for
 * workers that are running fn — and those are held up by nothing of the pool's.
 *
 * HOW THE WORKERS ARE SHARED. The pool has one thread fewer than the machine has cores (the
 * caller is the last). Every call in flight is on the pool's list; a worker with nothing to do
 * takes the call that has unclaimed indices and the FEWEST workers on it, and stays until its
 * indices run out — or until another call is posted: it then finishes the index it is on and
 * chooses again. So two calls at once (an import on the GUI thread while a panorama bakes) share
 * the workers about evenly within one index's time, a call nested in another's body draws
 * workers from its siblings, and when one ends its workers go to what is left. With one call in
 * flight — nearly always — all of that is: every worker joins it.
 *
 * WHAT A CALLER MAY RELY ON, as before: fn(i) runs exactly once for each i (unless an fn threw),
 * on SOME thread — at most `count` threads are in a call at once (the splat sort's chunk count
 * is its thread cap) and at most the machine's cores; nothing says which thread runs which
 * index, nor that a thread is new (a worker's thread-local state lives as long as the process).
 *
 * SHUTDOWN: NOTHING IS SHUT DOWN. The pool is never destroyed and its threads are never joined:
 * between calls they sleep on a condition variable, holding no lock and touching nothing but the
 * pool, and the process's end ends them where they sleep — as it ends the operating system's
 * own pool threads. That is deliberate. A pool destroyed at static-destruction time would have
 * to be safe against a later call (a static's destructor that bakes something), and joining
 * there makes threads EXIT late in the process's life: Qt adopts a native thread that has run
 * Qt code (the texture decode does) and tidies up after it when it exits — with the application
 * object gone and the process on its way out, a race nobody needs. Asleep, a thread is in
 * nobody's way. What must not happen is the same as ever: a call still IN FLIGHT when the
 * process exits (its workers would be ended in the middle of fn). The application has none by
 * then — Qt waits for its QtConcurrent tasks before the application object goes, the splat
 * cloud joins its sort worker, everything else is called from the GUI thread — and a new caller
 * on a thread of its own must be joined before exit, as it had to be when the threads were
 * started per call.
 *
 * POSESTUDIO_PARALLEL_SPAWN=1 runs every call the old way — its own threads, started and joined
 * (spawnFor below): the A/B for a result that differs or a hang, and the measure of what the
 * pool buys. POSESTUDIO_PARALLEL_TRACE=1 prints, when the process ends in the ordinary way, how
 * many calls went over the pool, how many of them from inside another call's body, and the most
 * callers there were at once.
 */

#ifndef PARALLELFOR_H
#define PARALLELFOR_H

#include "envlever.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace pose {

namespace parallelfor_detail {

/// POSESTUDIO_PARALLEL_SPAWN: every call starts and joins its own threads, as until 2026-12-02.
/// (Read once.)
inline bool spawnPerCall() {
    static const bool spawn = envSet("POSESTUDIO_PARALLEL_SPAWN");
    return spawn;
}

/// THE LOOP AS IT WAS (and is under POSESTUDIO_PARALLEL_SPAWN): min(count, cores) threads, the
/// caller among them, started for this call and joined at its end. Kept whole, so that the lever
/// is the old behaviour and not a likeness of it.
template <typename Fn>
void spawnFor(int count, Fn&& fn) {
    const unsigned hw = std::thread::hardware_concurrency();
    const int workers = std::min(count, static_cast<int>(hw > 1 ? hw : 1));
    if (workers <= 1) {
        for (int i = 0; i < count; ++i) {
            fn(i);
        }
        return;
    }
    std::atomic<int>   next{0};
    std::atomic<bool>  failed{false};
    std::exception_ptr error; // the first exception a worker met; guarded by errorMutex
    std::mutex         errorMutex;
    const auto work = [&]() {
        try {
            for (int i = next.fetch_add(1); i < count && !failed.load(std::memory_order_relaxed);
                 i = next.fetch_add(1)) {
                fn(i);
            }
        } catch (...) {
            const std::lock_guard<std::mutex> lock(errorMutex);
            if (!error) {
                error = std::current_exception();
            }
            failed.store(true, std::memory_order_relaxed);
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(static_cast<std::size_t>(workers) - 1);
    try {
        for (int w = 1; w < workers; ++w) {
            pool.emplace_back(work);
        }
    } catch (...) {
        // A thread could not be started: the ones that were, and this one, do all the work.
    }
    work(); // the calling thread is the last worker
    for (std::thread& t : pool) {
        t.join();
    }
    if (error) {
        std::rethrow_exception(error);
    }
}

/// How deep in parallelFor bodies this thread is: 0 outside any, 1 inside a call's fn, 2 inside
/// the fn of a call made from there. (For the trace's count of nested calls: nothing decides by it.)
inline int& bodyDepth() {
    thread_local int depth = 0;
    return depth;
}

/// ONE CALL IN FLIGHT. It lives on its caller's stack — a call allocates nothing — and is on the
/// pool's list from the moment it is posted until its caller has claimed its last index. A worker
/// takes it from that list, under the pool's lock, and says under the same lock when it has let
/// go of it (`attached`); the caller leaves only once nobody is attached, so no worker ever holds
/// a call that is gone.
struct Job {
    int                     count = 0;      ///< fn runs for 0 .. count - 1
    void                  (*call)(void* body, int index) = nullptr;
    void*                   body = nullptr; ///< the caller's callable: valid while the caller is in the call
    std::atomic<int>        next{0};        ///< the next index to claim
    std::atomic<bool>       failed{false};  ///< an fn threw: no further index is begun
    // Under the pool's lock:
    int                     attached = 0;   ///< pool workers on this call (the caller is not counted)
    std::exception_ptr      error;          ///< the first exception an fn threw
    std::condition_variable released;       ///< the caller's wait for attached == 0 (on the pool's mutex)

    /// Whether an index is still to be claimed (a worker is of use here).
    bool open() const {
        return !failed.load(std::memory_order_relaxed) && next.load(std::memory_order_relaxed) < count;
    }
};

/// THE PROCESS'S WORKER THREADS: one fewer than the hardware's, started at the first call that
/// needs them, asleep between calls, never joined (the file comment: SHUTDOWN).
class Pool {
public:
    static Pool& instance() {
        // Never destroyed — on purpose: a call made late in the process's life (from a static's
        // destructor) must still find it, and its threads end with the process, asleep.
        static Pool* const pool = new Pool;
        static const Report report{pool};
        return *pool;
    }

    /// How many worker threads there are (0 on a machine of one core, or where none could be
    /// started: every call then runs on its own thread alone).
    int workers() const { return m_workers; }

    /// Runs @p job to its end on the calling thread and whichever workers join it; returns when
    /// every index has been run (or one failed) and no worker is inside the job any more.
    void run(Job& job) {
        const bool nested = bodyDepth() > 0;
        {
            const std::lock_guard<std::mutex> lock(m_mutex);
            m_jobs.push_back(&job);
            m_epoch.fetch_add(1, std::memory_order_relaxed); // (workers on another call look up from it)
            ++m_calls;
            m_nestedCalls += nested ? 1u : 0u;
            m_nestedOpen += nested ? 1 : 0;
            m_callersMost = std::max(m_callersMost, static_cast<int>(m_jobs.size()) - m_nestedOpen);
        }
        // (Wake no more sleepers than there are indices for them: a loop over three zones must
        // not wake fifteen threads to find nothing.)
        if (job.count - 1 >= m_workers) {
            m_wake.notify_all();
        } else {
            for (int i = 1; i < job.count; ++i) {
                m_wake.notify_one();
            }
        }
        claim(job, nullptr); // the caller is a worker of its own call, to its last index
        std::unique_lock<std::mutex> lock(m_mutex);
        m_jobs.erase(std::find(m_jobs.begin(), m_jobs.end(), &job));
        m_nestedOpen -= nested ? 1 : 0;
        // Every index is claimed by now: wait for the workers that are inside one. (A worker
        // that has not attached yet no longer can: the job is off the list.)
        job.released.wait(lock, [&job]() { return job.attached == 0; });
    }

private:
    /// POSESTUDIO_PARALLEL_TRACE=1: what went over the pool, said when the process ends in the
    /// ordinary way (an exit that runs no destructors — a scripted run's — says nothing).
    struct Report {
        Pool* pool;
        ~Report() {
            if (envSet("POSESTUDIO_PARALLEL_TRACE")) {
                const std::lock_guard<std::mutex> lock(pool->m_mutex);
                std::fprintf(stderr,
                             "[parallelfor] %llu call(s) over the pool's %d worker(s): %llu from inside another call's body, "
                             "at most %d caller(s) at once\n",
                             static_cast<unsigned long long>(pool->m_calls), pool->m_workers,
                             static_cast<unsigned long long>(pool->m_nestedCalls), pool->m_callersMost);
                std::fflush(stderr);
            }
        }
    };

    Pool() {
        const unsigned hw = std::thread::hardware_concurrency();
        const int      wanted = hw > 1 ? static_cast<int>(hw) - 1 : 0;
        m_jobs.reserve(16);
        try {
            for (int i = 0; i < wanted; ++i) {
                std::thread([this]() { workerMain(); }).detach();
                ++m_workers;
            }
        } catch (...) {
            // A thread could not be started: the ones that were, and each call's own thread, do the work.
        }
    }

    /// Claims indices of @p job and runs them until none is left or an fn has thrown. A pool
    /// worker (@p seenEpoch given) also stops, after the index it is on, when a call has been
    /// posted since it chose this one: it goes back to the list, to where a worker is needed
    /// most. The caller (null) never leaves its own call.
    void claim(Job& job, const std::uint64_t* seenEpoch) {
        int& depth = bodyDepth();
        ++depth;
        try {
            for (int i = job.next.fetch_add(1); i < job.count && !job.failed.load(); i = job.next.fetch_add(1)) {
                job.call(job.body, i);
                if (seenEpoch != nullptr && m_epoch.load(std::memory_order_relaxed) != *seenEpoch) {
                    break;
                }
            }
        } catch (...) {
            const std::lock_guard<std::mutex> lock(m_mutex);
            if (!job.error) {
                job.error = std::current_exception();
            }
            job.failed.store(true);
        }
        --depth;
    }

    /// The call a free worker is of most use to: among those with an index still to claim, the
    /// one with the fewest workers on it (the first posted among equals). Null: none. Under the lock.
    Job* neediest() const {
        Job* best = nullptr;
        for (Job* job : m_jobs) {
            if (job->open() && (best == nullptr || job->attached < best->attached)) {
                best = job;
            }
        }
        return best;
    }

    /// A worker thread's whole life: asleep until a call has an index to claim, on it until its
    /// indices run out or another call is posted, and so on, for as long as the process lives.
    void workerMain() {
        std::unique_lock<std::mutex> lock(m_mutex);
        for (;;) {
            Job* job = nullptr;
            m_wake.wait(lock, [this, &job]() {
                job = neediest();
                return job != nullptr;
            });
            ++job->attached;
            const std::uint64_t seen = m_epoch.load(std::memory_order_relaxed);
            lock.unlock();
            claim(*job, &seen);
            lock.lock();
            if (--job->attached == 0) {
                job->released.notify_all(); // (under the lock: its caller cannot have gone yet)
            }
        }
    }

    std::mutex                 m_mutex;    ///< guards the list, each job's `attached` and `error`, the counts below
    std::condition_variable    m_wake;     ///< a call was posted
    std::vector<Job*>          m_jobs;     ///< the calls in flight whose callers are still claiming
    std::atomic<std::uint64_t> m_epoch{0}; ///< ++ per call posted (changed under the lock, read without)
    int                        m_workers = 0;
    // The trace's counts:
    std::uint64_t              m_calls = 0;
    std::uint64_t              m_nestedCalls = 0;
    int                        m_nestedOpen = 0;  ///< calls on the list that were made from inside another's body
    int                        m_callersMost = 0; ///< the most calls on the list at once that were NOT nested: callers side by side
};

} // namespace parallelfor_detail

/// Runs fn(i) for every i in [0, count) across the hardware's threads, the calling thread among
/// them; returns when all have finished. Falls back to a plain inline loop when count is 1 or
/// only one core is available. fn must be safe to call concurrently for distinct indices (each
/// index's work must touch disjoint output). May be called from any thread, from several at
/// once, and from inside another call's fn (the file comment says how the threads are shared).
///
/// An exception thrown by fn is rethrown here, on the calling thread, once every worker has
/// stopped (the first one wins; indices not yet claimed are then left undone) — a failed
/// allocation in a decode or a bake ends in the caller's error handling, not in std::terminate.
template <typename Fn>
void parallelFor(int count, Fn&& fn) {
    if (count <= 0) {
        return;
    }
    if (count == 1) {
        fn(0);
        return;
    }
    if (parallelfor_detail::spawnPerCall()) {
        parallelfor_detail::spawnFor(count, fn);
        return;
    }
    parallelfor_detail::Pool& pool = parallelfor_detail::Pool::instance();
    if (pool.workers() == 0) {
        for (int i = 0; i < count; ++i) {
            fn(i);
        }
        return;
    }
    // (The body as the workers call it: fn by reference behind one function pointer — the pool
    // is no template, and a call allocates nothing.)
    const auto body = [&fn](int index) { fn(index); };
    using Body = decltype(body);
    parallelfor_detail::Job job;
    job.count = count;
    job.body = const_cast<void*>(static_cast<const void*>(&body));
    job.call = [](void* callable, int index) { (*static_cast<const Body*>(callable))(index); };
    pool.run(job);
    if (job.error) {
        std::rethrow_exception(job.error);
    }
}

} // namespace pose

#endif // PARALLELFOR_H
