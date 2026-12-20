// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file resourcecounters.h
 * @brief What the Monitor's readers do with the TEXT an operating system hands them — std only,
 *        so that the rules are the same on every platform and the check tool can hold them.
 *
 * TWO KINDS OF TEXT:
 *
 *   - WINDOWS' GRAPHICS COUNTERS (the ones its Task Manager reads) come as instances NAMED after
 *     what they count: `pid_1234_luid_0x00000000_0x0000D3A2_phys_0_eng_3_engtype_3D` is how busy
 *     engine 3 of the card with that id is for process 1234; `luid_0x…_0x…_phys_0` is a card's
 *     memory; `pid_1234_luid_0x…_0x…_phys_0` a process's memory on it. parseGpuCounterInstance
 *     reads a name; gpuBusyPercent and gpuMemoryBytes put the instances of one card (and one
 *     process) together.
 *
 *     HOW BUSY A CARD IS: a card has several ENGINES (3D, copy, video, compute …) that work side
 *     by side. Each engine's use is the sum over the processes on it; the card is as busy as its
 *     BUSIEST engine. A process is as busy as its busiest engine. (The Task Manager's rule: summed
 *     over the engines, a card decoding video while it renders would read 150 %.)
 *
 *   - WINDOWS' POWER AND DISK COUNTERS: the processor's power is its package's meter and not
 *     the meters of the package's parts added on top; the disks are as busy as the busiest.
 *
 *   - LINUX'S /proc FILES: the processor's tick counts (/proc/stat), the memory (/proc/meminfo),
 *     a process's ticks (/proc/<pid>/stat) and its memory (/proc/<pid>/status).
 */

#ifndef POSESTUDIO_RESOURCECOUNTERS_H
#define POSESTUDIO_RESOURCECOUNTERS_H

#include <cstdint>
#include <string>
#include <vector>

namespace pose::resourcecounters {

/// What a graphics counter's instance name says it counts.
struct GpuInstance {
    bool          valid = false;  ///< it names a card (a luid)
    bool          hasPid = false; ///< … and a process
    std::uint32_t pid = 0;
    std::uint32_t luidHigh = 0;   ///< the card's id, as the system gives it (two halves)
    std::uint32_t luidLow = 0;
    int           engine = -1;    ///< the engine's number (-1: a memory counter, which has none)
};
GpuInstance parseGpuCounterInstance(const std::string& name);

/// One instance of a counter with its value.
struct GpuValue {
    std::string instance;
    double      value = 0;
};

/// Passed as a process id: every process.
constexpr long long kEveryProcess = -1;

/// HOW BUSY the card (@p luidHigh, @p luidLow) is, 0..100, by @p values — the instances of the
/// engines' "Utilization Percentage": for @p pid, or the whole card (kEveryProcess). See the file
/// comment for the rule.
float gpuBusyPercent(const std::vector<GpuValue>& values, std::uint32_t luidHigh, std::uint32_t luidLow, long long pid);

/// THE MEMORY @p values count on that card, in bytes: a process's (the instances that name
/// @p pid) or, with kEveryProcess, the card's own instances (those that name NO process — the
/// adapter's counter; a process counter's instances are not summed into it).
std::uint64_t gpuMemoryBytes(const std::vector<GpuValue>& values, std::uint32_t luidHigh, std::uint32_t luidLow,
                             long long pid);

/// THE PROCESSOR'S POWER in watts, by @p values — the instances of Windows' "Energy Meter"
/// counter's "Power", MILLIWATTS each: the processor PACKAGES' own meters, the instances whose
/// name ends in "_PKG" ("RAPL_Package0_PKG"; a second processor has a second), added up. A
/// package's parts (its cores "_PP0", its graphics "_PP1") are inside the package's figure and
/// the memory's ("_DRAM") is not the processor's: none of them is added. False when no instance
/// names a package (a computer without such a meter).
bool cpuPackageWatts(const std::vector<GpuValue>& values, float& watts);

/// HOW BUSY THE DISKS ARE, 0..100: the BUSIEST disk's active time, by @p idle — the instances of
/// "PhysicalDisk"'s "% Idle Time". The "_Total" instance, the disks' mean, is passed over: one
/// disk flat out beside an idle one is a busy disk, not a half-busy one (the card's rule). False
/// with no disk among the instances.
bool busiestDiskPercent(const std::vector<GpuValue>& idle, float& percent);

/// A per-disk rate over EVERY disk: the "_Total" instance where there is one, else the disks'
/// added up. Never negative.
double diskTotal(const std::vector<GpuValue>& values);

/// A processor's tick counts (/proc/stat's first line).
struct CpuTicks {
    bool          valid = false;
    std::uint64_t total = 0;
    std::uint64_t idle = 0; ///< idle and waiting for a disk
};
CpuTicks parseProcStat(const std::string& text);

/// How busy the processor was between two readings of its ticks, 0..100 (0 when no tick passed).
float busyPercent(const CpuTicks& before, const CpuTicks& now);

/// The computer's memory (/proc/meminfo): all of it, and what is free to use.
struct MemoryInfo {
    bool          valid = false;
    std::uint64_t totalBytes = 0;
    std::uint64_t availableBytes = 0;
};
MemoryInfo parseMeminfo(const std::string& text);

/// A process's ticks so far (/proc/<pid>/stat: its user and system time). False for a text that
/// is not one. (The process's name, in brackets, may hold spaces and brackets: read past its last.)
bool parseProcessTicks(const std::string& text, std::uint64_t& ticks);

/// A process's memory in use (/proc/<pid>/status: VmRSS). False when the text has none.
bool parseProcessMemory(const std::string& text, std::uint64_t& bytes);

} // namespace pose::resourcecounters

#endif // POSESTUDIO_RESOURCECOUNTERS_H
