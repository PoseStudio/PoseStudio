// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file diagplatform.h
 * @brief WHAT THE DIAGNOSTICS ASK THE OPERATING SYSTEM: the crash handlers, where the standard
 *        error stream goes, the computer's memory and processor.
 *
 * ONE FILE A PLATFORM, CHOSEN BY THE BUILD (CMakeLists.txt lists one of the two — the Monitor's
 * reader is done the same way, so neither holds a platform `#if`):
 *   - diagplatform_win.cpp   — Windows;
 *   - diagplatform_posix.cpp — Linux and macOS (written to the same contract; unbuilt so far, as
 *     the rest of those platforms).
 *
 * std only (and the system's own headers in the two .cpp files): no Qt — a crash handler must not
 * run anything that allocates or takes a lock the crashed thread may hold.
 *
 * THE CRASH FILE a handler writes is plain text, a `key=value` a line, in the folder it was given:
 *
 *     posestudio-crash 1
 *     <the header the caller composed when the handlers were installed: version, session, log>
 *     time=<seconds since 1970, UTC>
 *     kind=exception | terminate | abort | signal | invalid-parameter | pure-call
 *     code=0xC0000005                  (an exception's code, a signal's number)
 *     what=<a C++ exception's what(), a fatal message>
 *     access=read 0x0000000000000010   (an access violation: what was touched, and how)
 *     thread=main | other
 *     during=<an operation that was running: perflog.h's active ones, the outermost first>
 *     fault=PoseStudio.exe+0x1a2b3c    (where it happened)
 *     frame=PoseStudio.exe+0x1a2b00    (the call stack, the innermost first)
 *
 * A frame is a MODULE'S FILE NAME AND AN OFFSET into it, never an address and never a path: the
 * same for every run of one build (so reports of one fault group together), free of the user's
 * folders, and what a symbol file turns back into a function and a line (tools/errors).
 * ErrorReporter reads the file at the next start and makes a report of it.
 */

#ifndef POSESTUDIO_DIAGPLATFORM_H
#define POSESTUDIO_DIAGPLATFORM_H

#include <cstdint>
#include <string>

namespace DiagPlatform {

struct CrashSetup {
    /// The crash file to write (UTF-8, absolute). Its folder must exist.
    std::string crashFile;
    /// A memory dump to write beside it ("" for none): the threads' stacks, for a developer who
    /// asks the user for it. It stays on the user's computer — it is never sent.
    std::string dumpFile;
    /// Lines written at the top of the crash file, each ended by a line break.
    std::string header;
};

/// Installs the process's crash handlers: an unhandled exception, std::terminate, abort and the
/// fatal signals each write CrashSetup's file once and then let the process end as it would
/// have. Call once, from the main thread (which is then "thread=main").
void installCrashHandlers(const CrashSetup& setup);

/// A note the next crash file carries as `what=` when the crash is an abort (a fatal message is
/// logged, then the process is aborted: the message is the reason). Thread-safe; cut to a line.
void setFatalNote(const char* text) noexcept;

/// Whether a debugger is attached to the process (its output window is then where a developer
/// reads the messages: the streams are left as they are).
bool debuggerAttached();

/// Whether the standard error stream leads nowhere: a windowed program started from the desktop
/// has none, and everything printed to it — the engine's own notes, a library's — is lost.
bool stderrLeadsNowhere();

/// Sends the standard error and output streams to @p utf8Path (appended to, unbuffered).
/// Returns false, with the streams as they were, if the file cannot be opened.
bool sendStandardStreamsTo(const std::string& utf8Path);

struct Memory {
    std::uint64_t processBytes = 0;     ///< what this process has in use now (its working set)
    std::uint64_t processPeakBytes = 0; ///< the most it has had in use
    std::uint64_t systemBytes = 0;      ///< the computer's memory
    std::uint64_t systemFreeBytes = 0;  ///< … of which free now
};
/// Zeros for what the platform does not say.
Memory memory();

/// The processor's own name ("Intel(R) Core(TM) i9-9900K CPU @ 3.60GHz"); "" where not said.
std::string processorName();

/// Whether the process with that id is this session's own or another live one (a second copy of
/// the application running beside this one).
bool processAlive(long long processId);
long long currentProcessId();

/// A developer lever's crash, to see the handlers work: 0 reads through a null pointer, 1 throws
/// an exception nothing catches, 2 calls abort(). Does not return.
[[noreturn]] void crashOnPurpose(int how);

} // namespace DiagPlatform

#endif // POSESTUDIO_DIAGPLATFORM_H
