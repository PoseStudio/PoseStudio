// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file checktool.h
 * @brief What every check tool under tools/ shares: the PASS / FAIL count and its lines, the
 *        exit code, the arguments, and a folder of the run's own for the files a check writes.
 *
 * A check tool (tools/README.md) is a small program CTest runs: it makes its own inputs, hands
 * them to a part of the engine, prints one line a check and exits non-zero when one failed. This
 * header is the part of that which is the same in all of them, so that a tool's file holds its
 * checks and nothing else — and so that the rules below hold in every tool by construction:
 *
 *  - a check prints ONE line, `PASS <name>` or `FAIL <name>` (with what was measured after it
 *    where the check says), and is counted;
 *  - the exit code is the number of failed checks, never more than 255 (an exit status is one
 *    byte on POSIX: 256 failures must not read as none) — and 1 for a run in which NO check
 *    ran: a tool that checked nothing has not passed;
 *  - an argument the tool does not know is an error — the usage text and exit code 2 — never a
 *    silent run of the checks (a mistyped `--report` would otherwise "pass");
 *  - the files a check writes go into a folder of this RUN's own under the OS temp directory,
 *    removed when the run ends: two runs at once (two build trees' suites) never read each
 *    other's files, and no check passes on a file an earlier run left behind;
 *  - a file the tool could not write is a FAILED CHECK that names the file: every check that
 *    then reads it would fail too, and none of them would say why.
 *
 * Header-only, std only (C++17): no GLM, no Qt — a tool includes it whatever it links
 * (cmake/Tools.cmake puts tools/common on every tool's include path). Two add-ons beside it,
 * for the tools that link the library in question anyway: checktool_qt.h (names and details as
 * QString, files through QFile) and checktool_gzip.h (a gzip stream, through miniz).
 *
 * One thread, unless the tool says otherwise: check() and the counters are not synchronised. A
 * tool whose groups of checks are independent and slow hands them to sideBySide(), which runs a
 * few at a time on threads of their own and still prints and counts them in the one order of
 * its list.
 *
 * NOT here, on purpose: the mesh and image makers. A sphere for the displacement check carries
 * positions, normals and UVs as that function takes them, the smoothing check's shapes are the
 * importer's vertices, the fold check's limb is two spindles with weights — each exists for the
 * layout and the conventions of the one thing it tests, and a shared one would be a second
 * thing to understand. Nor a tool's `about()` / `approx()` with its DEFAULT tolerance: how near
 * is near enough is a statement about the tool's subject (a color's 8 bits, a codec's nine
 * digits) and stays beside its checks; nearly() below is the comparison itself.
 *
 * The IK harness (tools/ikharness) does not use this: its gates carry values, limits and
 * information rows (report.h), and its output is compared byte for byte between builds.
 */

#ifndef POSESTUDIO_CHECKTOOL_H
#define POSESTUDIO_CHECKTOOL_H

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

namespace checktool {

namespace detail {

/// The run's count. One per process (an inline function's static).
struct Tally {
    int checks = 0;
    int failures = 0;
};

inline Tally& tally() {
    static Tally t;
    return t;
}

/// What a group of checks (sideBySide) has said and counted so far. On a thread of its own its
/// lines are kept until it is the group's turn to be printed; run in turn (`live`) they are
/// printed as they come, and only the count is the group's own until it ends.
struct Capture {
    std::string out;
    Tally       count;
    bool        live = false;
};

/// The capture of the group this thread runs, null outside a group.
inline Capture*& capture() {
    thread_local Capture* current = nullptr;
    return current;
}

/// The count a check on this thread goes into.
inline Tally& counting() {
    Capture* group = capture();
    return group != nullptr ? group->count : tally();
}

/// Prints @p text — or keeps it, on a group's thread. Flushed: a tool that crashes in its next
/// check has said which one was its last.
inline void say(std::string_view text) {
    if (Capture* group = capture(); group != nullptr && !group->live) {
        group->out.append(text);
        return;
    }
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}

} // namespace detail

// ---- the count ----------------------------------------------------------------------------------

/// One check: prints `PASS <name>` or `FAIL <name>` — with `  — <detail>` after it where @p detail
/// is not empty: what was measured, so that a gate which fails on another machine says by how
/// much — counts it, and returns @p ok (so: `if (!check(...)) { return; }` where what follows
/// would only fail for the same reason).
inline bool check(bool ok, std::string_view name, std::string_view detail = {}) {
    detail::Tally& t = detail::counting();
    ++t.checks;
    if (!ok) {
        ++t.failures;
    }
    std::string line;
    line.reserve(name.size() + detail.size() + 12);
    line.append(ok ? "PASS " : "FAIL ").append(name);
    if (!detail.empty()) {
        line.append("  \xE2\x80\x94 ").append(detail);
    }
    line.push_back('\n');
    detail::say(line);
    return ok;
}

/// (A string literal is a name, exactly: with checktool_qt.h included a literal would otherwise
/// convert to a std::string_view and to a QString equally well.)
inline bool check(bool ok, const char* name) {
    return check(ok, std::string_view(name));
}

/// How many checks ran so far, and how many of them failed. (Inside a group of sideBySide: the
/// group's own so far.)
inline int checks() {
    return detail::counting().checks;
}
inline int failures() {
    return detail::counting().failures;
}

/// A heading over the checks that follow: `-- <title>`.
inline void section(std::string_view title) {
    detail::say(std::string("-- ").append(title).append("\n"));
}

/// A line for the reader, indented under the check it belongs to — a number that was measured,
/// what a failed comparison found. printf's format, without the line break. Never a result: a
/// note is not counted and decides nothing.
inline void note(const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    va_list measure;
    va_copy(measure, arguments);
    const int length = std::vsnprintf(nullptr, 0, format, measure);
    va_end(measure);
    std::string line(5, ' ');
    if (length > 0) {
        line.resize(5 + static_cast<std::size_t>(length) + 1);
        std::vsnprintf(line.data() + 5, static_cast<std::size_t>(length) + 1, format, arguments);
        line.resize(5 + static_cast<std::size_t>(length));
    }
    va_end(arguments);
    line.push_back('\n');
    detail::say(line);
}

/// Runs @p groups — each a function that makes its checks — SIDE BY SIDE, @p atOnce of them at a
/// time on threads of their own, and returns when all have ended. What they say is printed, and
/// their checks are counted, in the order of the list, each group whole: the lines and the count
/// are the ones a run of them one after the other gives, whichever group ends first. For a tool
/// whose groups are slow and share nothing (each makes its own inputs; what they call must be
/// safe to call from several threads at once).
///
/// @p atOnce 0 (the default) is a quarter of the machine's cores, eight at most, and one — the
/// groups in turn — on a machine of fewer than eight: the groups this was made for use every
/// core themselves (the engine's parallel loops, util/parallelfor.h: one pool of threads, which
/// the lanes' calls share), so a few at a time overlap what each does on its own thread
/// between those loops, and more than a few only crowd each other out. (It was made when those
/// loops started their threads per call and each waited for the scheduler on a busy machine:
/// POSESTUDIO_PARALLEL_SPAWN=1 is that again.)
///
/// A group's lines are kept until all have ended, so a CRASH inside one loses the lines that say
/// where: run the tool again with POSESTUDIO_CHECK_SERIAL=1 in the environment, which runs the
/// groups in turn on the calling thread and prints as it goes. An exception a group throws is
/// thrown again here, after the lines of the groups before it and its own.
inline void sideBySide(const std::vector<std::function<void()>>& groups, unsigned atOnce = 0) {
    if (detail::capture() != nullptr) {
        for (const std::function<void()>& group : groups) {
            group(); // (already inside a group: these are part of it)
        }
        return;
    }
    if (atOnce == 0) {
        atOnce = std::clamp(std::thread::hardware_concurrency() / 4u, 1u, 8u);
    }
    const char* serial = std::getenv("POSESTUDIO_CHECK_SERIAL");
    if (serial != nullptr && serial[0] != '\0' && serial[0] != '0') {
        atOnce = 1;
    }
    atOnce = static_cast<unsigned>(std::min<std::size_t>(atOnce, groups.size()));
    if (atOnce < 2) {
        // In turn, on this thread: the lines are printed as they come, the count is each group's.
        for (const std::function<void()>& group : groups) {
            detail::Capture own;
            own.live = true;
            detail::capture() = &own;
            const auto counted = [&own]() {
                detail::capture() = nullptr;
                detail::tally().checks += own.count.checks;
                detail::tally().failures += own.count.failures;
            };
            try {
                group();
            } catch (...) {
                counted();
                throw;
            }
            counted();
        }
        return;
    }
    struct Run {
        detail::Capture    said;
        std::exception_ptr thrown;
    };
    std::vector<Run>         runs(groups.size());
    std::atomic<std::size_t> next{0};
    const auto               lane = [&runs, &groups, &next]() {
        for (std::size_t i = next.fetch_add(1); i < groups.size(); i = next.fetch_add(1)) {
            detail::capture() = &runs[i].said;
            try {
                groups[i]();
            } catch (...) {
                runs[i].thrown = std::current_exception();
            }
            detail::capture() = nullptr;
        }
    };
    std::vector<std::thread> lanes;
    lanes.reserve(atOnce - 1);
    for (unsigned l = 1; l < atOnce; ++l) {
        lanes.emplace_back(lane);
    }
    lane(); // (the calling thread is the last lane)
    for (std::thread& thread : lanes) {
        thread.join();
    }
    for (Run& run : runs) {
        detail::say(run.said.out);
        detail::tally().checks += run.said.count.checks;
        detail::tally().failures += run.said.count.failures;
        if (run.thrown) {
            std::rethrow_exception(run.thrown); // (the run ends there, as it would in turn)
        }
    }
}

/// The process's exit code for a run of the checks: the number that failed, 255 at most, and 1
/// when none ran at all.
inline int exitCode() {
    const detail::Tally& t = detail::tally();
    return t.checks == 0 ? 1 : std::min(t.failures, 255);
}

/// The last line of a run of the checks, `<n> checks, <m> failed`, and its exit code:
/// `return checktool::finish();` ends a tool's main().
inline int finish() {
    const detail::Tally& t = detail::tally();
    if (t.checks == 0) {
        detail::say("FAIL no check ran\n");
    }
    detail::say(std::to_string(t.checks) + " checks, " + std::to_string(t.failures) + " failed\n");
    return exitCode();
}

// ---- comparisons ----------------------------------------------------------------------------------

/// Whether @p a is within @p tolerance of @p b. False for a value that is no number.
template <typename T>
bool nearly(T a, T b, T tolerance) {
    return std::abs(a - b) <= tolerance;
}

// ---- arguments ------------------------------------------------------------------------------------

/// A mode a tool can be started in besides "run the checks": its name as the first argument
/// (`--report`) and how many arguments must follow it at least.
struct Mode {
    const char* name;
    int         operands;
};

/// What main() asks first. -1 when the arguments are in order — none (the checks), or one of
/// @p modes with its operands — and the tool goes on; otherwise the code to exit with at once:
/// 0 after `--help` / `-h` (the usage on stdout), 2 for an argument the tool does not know or a
/// mode without its operands (a line saying which, and the usage, on stderr).
///
///     if (const int code = checktool::argumentsExit(argc, argv, {{"--report", 1}}, kUsage); code >= 0) {
///         return code;
///     }
inline int argumentsExit(int argc, char** argv, std::initializer_list<Mode> modes, const char* usage) {
    if (argc <= 1) {
        return -1;
    }
    const std::string_view first = argv[1];
    if (first == "--help" || first == "-h") {
        std::fputs(usage, stdout);
        return 0;
    }
    for (const Mode& mode : modes) {
        if (first == mode.name) {
            if (argc - 2 >= mode.operands) {
                return -1;
            }
            std::fprintf(stderr, "%s needs %d argument%s after it\n", mode.name, mode.operands, mode.operands == 1 ? "" : "s");
            std::fputs(usage, stderr);
            return 2;
        }
    }
    std::fprintf(stderr, "unknown argument: %s\n", argv[1]);
    std::fputs(usage, stderr);
    return 2;
}

/// Takes a variable out of this process's environment: a lever of the application's
/// (POSESTUDIO_...) that a developer's shell may carry and the checks must not inherit.
inline void unsetEnvironment(const char* name) {
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

// ---- files ----------------------------------------------------------------------------------------

/// A path as UTF-8 text: what the engine's codecs take (std::string paths, UTF-8 whatever the
/// system's code page — util/textfile.h). (u8string() is a std::string in C++17 and a
/// std::u8string from C++20: this reads the same under both.)
inline std::string utf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

/// Writes @p bytes as @p file, byte for byte, making its folders. Where it cannot, false WITH a
/// FAIL line printed and counted: a setup that failed is a failed run, never a silent one.
inline bool writeFile(const std::filesystem::path& file, std::string_view bytes) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!bytes.empty()) {
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    out.flush();
    if (!out) {
        check(false, "the check's own file could be written: " + utf8(file));
        return false;
    }
    return true;
}

/// Reads @p file whole into @p bytes. False — silently: whether a file is there is often the
/// question a check asks — where it cannot be opened.
inline bool readFile(const std::filesystem::path& file, std::string& bytes) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return false;
    }
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

/// The folder a run writes its files into: `<OS temp>/posestudio-<name>-<random>`, made by the
/// constructor — made, not found: a folder of that name that is already there is another run's,
/// and another name is tried — and removed with everything in it when the object goes. Where
/// none can be made, one FAIL line is printed and counted and valid() is false.
///
/// With a folder to KEEP the files in (a tool's `--keep <folder>`, for looking at what its
/// writers write) that folder is used, made if it is not there, and left as it is.
class TempDir {
public:
    explicit TempDir(std::string_view name, const char* keepIn = nullptr) {
        std::error_code ec;
        if (keepIn != nullptr) {
            m_path = std::filesystem::path(keepIn);
            std::filesystem::create_directories(m_path, ec);
            m_valid = std::filesystem::is_directory(m_path, ec);
            if (!m_valid) {
                check(false, std::string("the folder to keep the files in can be made: ") + keepIn);
            }
            return;
        }
        const std::filesystem::path temp = std::filesystem::temp_directory_path(ec);
        if (ec) {
            check(false, "the OS names a temp directory: " + ec.message());
            return;
        }
        std::random_device random;
        for (int attempt = 0; attempt < 16 && !m_valid; ++attempt) {
            char suffix[24];
            std::snprintf(suffix, sizeof(suffix), "%08x%08x", static_cast<unsigned>(random()), static_cast<unsigned>(random()));
            m_path = temp / ("posestudio-" + std::string(name) + "-" + suffix);
            m_valid = std::filesystem::create_directory(m_path, ec) && !ec; // (false for a folder that was there)
        }
        m_remove = m_valid;
        if (!m_valid) {
            check(false, "a folder of this run's own can be made under the temp directory");
        }
    }
    ~TempDir() {
        if (m_remove) {
            std::error_code ec;
            std::filesystem::remove_all(m_path, ec);
        }
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    bool valid() const { return m_valid; }
    const std::filesystem::path& path() const { return m_path; }
    /// A file (or folder) of the run's, by its path under the run's folder.
    std::filesystem::path file(std::string_view relative) const { return m_path / std::filesystem::path(relative); }
    /// Leaves the folder and its files where they are after all (a tool's "keep" lever).
    void keep() { m_remove = false; }

private:
    std::filesystem::path m_path;
    bool                  m_valid = false;
    bool                  m_remove = false;
};

} // namespace checktool

#endif // POSESTUDIO_CHECKTOOL_H
