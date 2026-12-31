// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file diagplatform_win.cpp
 * @brief The diagnostics' platform half on WINDOWS (see diagplatform.h for the contract).
 *
 * THE CRASH HANDLERS. Four ways a process dies without being asked to, each caught where Windows
 * and the C runtime let it be:
 *   - an unhandled STRUCTURED EXCEPTION (an access violation, a division by zero, a C++ exception
 *     nothing caught on a thread with no terminate handler of ours): SetUnhandledExceptionFilter;
 *   - std::terminate (a C++ exception nothing caught, a throwing destructor): set_terminate —
 *     per THREAD in this runtime, so the main thread's; another thread's ends in abort();
 *   - abort() (qFatal, an assert, the default terminate): the SIGABRT handler;
 *   - the runtime's own fail-fast paths (an invalid parameter, a pure virtual call), which
 *     bypass the exception filter: their handlers.
 * Whichever comes first writes the file; the others, should the dying process reach them too,
 * find it written and do nothing.
 *
 * WHAT A HANDLER MAY DO: the process is broken in an unknown way. It allocates nothing (static
 * buffers), takes no lock of the application's, and calls the system directly (CreateFileW /
 * WriteFile). Two calls do take the loader's lock (which module an address is in): a crash
 * inside a DLL's own loading would hang there — rare, and the alternative is a stack of bare
 * addresses that mean nothing on another run.
 *
 * THE STACK is CaptureStackBackTrace's, on the crashed thread (an unhandled exception's filter
 * runs on the thread that faulted, above the faulting frames, and the x64 unwinder walks down
 * through the exception dispatcher to them); the frames above the fault — the dispatcher, the
 * filter, this file — are dropped by looking for the fault's own address among them.
 */
#include "diagplatform.h"
#include "perflog.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <psapi.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <intrin.h>
#include <io.h>
#include <stdexcept>
#include <string>

namespace DiagPlatform {

namespace {

// ---- What the handlers need, laid down when they are installed (nothing is looked up later) ----
wchar_t           g_crashFile[1024] = {};
wchar_t           g_dumpFile[1024] = {};
char              g_header[4096] = {};
DWORD             g_headerLength = 0;
DWORD             g_mainThread = 0;
char              g_fatalNote[1024] = {};
std::atomic<bool> g_written{false};

// dbghelp.dll's MiniDumpWriteDump, found at install time: loading a library is nothing a crash
// handler should begin with. (Declared by hand: dbghelp.h is not needed for one function.)
using MiniDumpWriteDumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, int, void*, void*, void*);
MiniDumpWriteDumpFn g_writeDump = nullptr;
struct DumpExceptionInfo { // MINIDUMP_EXCEPTION_INFORMATION (packed to 4 in dbghelp.h)
    DWORD               threadId;
    EXCEPTION_POINTERS* exceptionPointers;
    BOOL                clientPointers;
};

std::wstring wide(const std::string& utf8) {
    if (utf8.empty()) {
        return std::wstring();
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(length > 0 ? length : 0), L'\0');
    if (length > 0) {
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), length);
    }
    return out;
}

void put(HANDLE file, const char* text, size_t length) {
    DWORD written = 0;
    WriteFile(file, text, static_cast<DWORD>(length), &written, nullptr);
}
void put(HANDLE file, const char* text) {
    put(file, text, std::strlen(text));
}

/// "Qt6Core.dll+0x1a2b3c" for an address inside a loaded module, "0x…" for one in none (code
/// made at run time, or a wild jump). Into @p out; returns its length.
int describeAddress(const void* address, char* out, int size) {
    HMODULE module = nullptr;
    if (address != nullptr &&
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCWSTR>(address), &module) &&
        module != nullptr) {
        static wchar_t path[1024]; // (static: a handler's stack may be nearly gone; one handler runs)
        const DWORD length = GetModuleFileNameW(module, path, 1024);
        const wchar_t* name = path;
        for (DWORD i = 0; i < length; ++i) {
            if (path[i] == L'\\' || path[i] == L'/') {
                name = path + i + 1; // the file's name alone: its folder is the user's business
            }
        }
        char narrow[256] = {};
        WideCharToMultiByte(CP_UTF8, 0, name, -1, narrow, sizeof(narrow) - 1, nullptr, nullptr);
        const auto offset = static_cast<unsigned long long>(reinterpret_cast<const char*>(address) -
                                                            reinterpret_cast<const char*>(module));
        return std::snprintf(out, static_cast<size_t>(size), "%s+0x%llx", narrow, offset);
    }
    return std::snprintf(out, static_cast<size_t>(size), "0x%llx",
                         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(address)));
}

/// Writes the crash file (and the dump). @p info: an exception's record, or null. @p what: a
/// reason in words, or null. @p skip: this file's own frames above the caller of interest.
__declspec(noinline) void writeCrash(const char* kind, EXCEPTION_POINTERS* info, const char* what, DWORD skip) {
    if (g_written.exchange(true)) {
        return; // a second handler reached by the same dying process
    }
    if (g_crashFile[0] == L'\0') {
        return;
    }
    const HANDLE file = CreateFileW(g_crashFile, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    static char line[1400];
    put(file, "posestudio-crash 1\n");
    put(file, g_header, g_headerLength);

    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    const unsigned long long ticks = (static_cast<unsigned long long>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    put(file, line, static_cast<size_t>(std::snprintf(line, sizeof(line), "time=%llu\n",
                                                      (ticks - 116444736000000000ULL) / 10000000ULL)));
    put(file, line, static_cast<size_t>(std::snprintf(line, sizeof(line), "kind=%s\n", kind)));

    const EXCEPTION_RECORD* record = info != nullptr ? info->ExceptionRecord : nullptr;
    if (record != nullptr) {
        put(file, line, static_cast<size_t>(std::snprintf(line, sizeof(line), "code=0x%08lX\n", record->ExceptionCode)));
        if ((record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || record->ExceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
            record->NumberParameters >= 2) {
            const ULONG_PTR how = record->ExceptionInformation[0];
            put(file, line,
                static_cast<size_t>(std::snprintf(line, sizeof(line), "access=%s 0x%016llx\n",
                                                  how == 0 ? "read" : (how == 1 ? "write" : "execute"),
                                                  static_cast<unsigned long long>(record->ExceptionInformation[1]))));
        }
    }
    const char* reason = what != nullptr ? what : (g_fatalNote[0] != '\0' ? g_fatalNote : nullptr);
    if (reason != nullptr) {
        // One line: a what() with line breaks would read as further keys.
        int length = std::snprintf(line, sizeof(line), "what=%.1200s", reason);
        for (int i = 5; i < length; ++i) {
            if (line[i] == '\n' || line[i] == '\r') {
                line[i] = ' ';
            }
        }
        put(file, line, static_cast<size_t>(length));
        put(file, "\n");
    }
    put(file, GetCurrentThreadId() == g_mainThread ? "thread=main\n" : "thread=other\n");

    const char* ops[16];
    const int   opCount = PerfLog::activeOps(ops, 16);
    for (int i = 0; i < opCount; ++i) {
        put(file, line, static_cast<size_t>(std::snprintf(line, sizeof(line), "during=%.200s\n", ops[i])));
    }

    static void* frames[62];
    const USHORT captured = CaptureStackBackTrace(skip, 62, frames, nullptr);
    USHORT       first = 0;
    if (record != nullptr && record->ExceptionAddress != nullptr) {
        static char where[400];
        describeAddress(record->ExceptionAddress, where, sizeof(where));
        put(file, line, static_cast<size_t>(std::snprintf(line, sizeof(line), "fault=%s\n", where)));
        // Everything above the faulting frame is the exception's own delivery.
        for (USHORT i = 0; i < captured; ++i) {
            if (frames[i] == record->ExceptionAddress) {
                first = i;
                break;
            }
        }
    }
    for (USHORT i = first; i < captured; ++i) {
        static char where[400];
        describeAddress(frames[i], where, sizeof(where));
        put(file, line, static_cast<size_t>(std::snprintf(line, sizeof(line), "frame=%s\n", where)));
    }
    FlushFileBuffers(file);
    CloseHandle(file);

    // The dump last: the text above is what a report is made of, and it is on disk by now.
    if (g_writeDump != nullptr && g_dumpFile[0] != L'\0') {
        const HANDLE dump = CreateFileW(g_dumpFile, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (dump != INVALID_HANDLE_VALUE) {
            DumpExceptionInfo exception{GetCurrentThreadId(), info, FALSE};
            g_writeDump(GetCurrentProcess(), GetCurrentProcessId(), dump, 0 /* MiniDumpNormal */,
                        info != nullptr ? &exception : nullptr, nullptr, nullptr);
            CloseHandle(dump);
        }
    }
}

LONG WINAPI onUnhandledException(EXCEPTION_POINTERS* info) {
    writeCrash("exception", info, nullptr, 0);
    // The search goes on: Windows ends the process as it would have, and its own error reporting
    // (the event log, a debugger that is attached) sees the fault too.
    return EXCEPTION_CONTINUE_SEARCH;
}

__declspec(noinline) void onTerminate() {
    // What was thrown, if it was a standard exception: its what() is the best line of the report.
    static char what[1024];
    what[0] = '\0';
    if (const std::exception_ptr thrown = std::current_exception()) {
        try {
            std::rethrow_exception(thrown);
        } catch (const std::exception& e) {
            std::snprintf(what, sizeof(what), "%.1000s", e.what());
        } catch (...) {
            std::snprintf(what, sizeof(what), "an exception that is no std::exception");
        }
    }
    writeCrash("terminate", nullptr, what[0] != '\0' ? what : nullptr, 2);
    std::abort();
}

__declspec(noinline) void onAbort(int) {
    writeCrash("abort", nullptr, nullptr, 2);
    // (Back to the runtime, which ends the process: the handler has been reset to the default.)
}

__declspec(noinline) void onInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t) {
    writeCrash("invalid-parameter", nullptr, nullptr, 2);
    std::abort();
}

__declspec(noinline) void onPureCall() {
    writeCrash("pure-call", nullptr, nullptr, 2);
    std::abort();
}

} // namespace

void installCrashHandlers(const CrashSetup& setup) {
    const std::wstring crashFile = wide(setup.crashFile);
    const std::wstring dumpFile = wide(setup.dumpFile);
    if (crashFile.size() >= 1024 || dumpFile.size() >= 1024) {
        return; // a path longer than the handlers' buffers: no handler rather than a cut path
    }
    std::memcpy(g_crashFile, crashFile.c_str(), (crashFile.size() + 1) * sizeof(wchar_t));
    std::memcpy(g_dumpFile, dumpFile.c_str(), (dumpFile.size() + 1) * sizeof(wchar_t));
    g_headerLength = static_cast<DWORD>(setup.header.size() < sizeof(g_header) ? setup.header.size() : sizeof(g_header) - 1);
    std::memcpy(g_header, setup.header.data(), g_headerLength);
    g_mainThread = GetCurrentThreadId();

    if (!dumpFile.empty()) {
        // From the system's folder by its full name: never a dbghelp.dll that happens to lie in
        // the working directory.
        wchar_t system[MAX_PATH] = {};
        const UINT length = GetSystemDirectoryW(system, MAX_PATH);
        if (length > 0 && length < MAX_PATH - 16) {
            const std::wstring library = std::wstring(system, length) + L"\\dbghelp.dll";
            if (const HMODULE module = LoadLibraryW(library.c_str())) {
                g_writeDump = reinterpret_cast<MiniDumpWriteDumpFn>(
                    reinterpret_cast<void*>(GetProcAddress(module, "MiniDumpWriteDump")));
            }
        }
    }

    SetUnhandledExceptionFilter(onUnhandledException);
    std::set_terminate(onTerminate);
    // abort(): no message box, no fail-fast of its own before our handler has run.
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    std::signal(SIGABRT, onAbort);
    _set_invalid_parameter_handler(onInvalidParameter);
    _set_purecall_handler(onPureCall);
}

void setFatalNote(const char* text) noexcept {
    if (text == nullptr) {
        return;
    }
    std::snprintf(g_fatalNote, sizeof(g_fatalNote), "%.1000s", text);
}

bool debuggerAttached() {
    return IsDebuggerPresent() != FALSE;
}

bool stderrLeadsNowhere() {
    const HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        return true;
    }
    return GetFileType(handle) == FILE_TYPE_UNKNOWN;
}

bool sendStandardStreamsTo(const std::string& utf8Path) {
    const std::wstring path = wide(utf8Path);
    // "a": every write goes to the file's end, so the two streams (two handles on one file) and
    // a reader with its own handle on it never overwrite each other. _wfreopen, not its _s twin:
    // the secure one opens the file for this handle alone (no other writer), and the second
    // stream, and the log's own trimming, are other writers.
    if (_wfreopen(path.c_str(), L"a", stderr) == nullptr) {
        return false;
    }
    std::setvbuf(stderr, nullptr, _IONBF, 0); // a line is in the file when it is printed: also before a crash
    intptr_t handle = _get_osfhandle(_fileno(stderr));
    if (handle != -1 && handle != -2) {
        SetStdHandle(STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(handle));
    }
    if (_wfreopen(path.c_str(), L"a", stdout) != nullptr) {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        handle = _get_osfhandle(_fileno(stdout));
        if (handle != -1 && handle != -2) {
            SetStdHandle(STD_OUTPUT_HANDLE, reinterpret_cast<HANDLE>(handle));
        }
    }
    return true;
}

Memory memory() {
    Memory m;
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) {
        m.processBytes = counters.WorkingSetSize;
        m.processPeakBytes = counters.PeakWorkingSetSize;
    }
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) {
        m.systemBytes = status.ullTotalPhys;
        m.systemFreeBytes = status.ullAvailPhys;
    }
    return m;
}

std::string processorName() {
    // The processor's brand string, from the processor itself (three CPUID leaves of 16 bytes).
    int regs[4] = {};
    __cpuid(regs, static_cast<int>(0x80000000u));
    if (static_cast<unsigned>(regs[0]) < 0x80000004u) {
        return std::string();
    }
    char brand[49] = {};
    for (int leaf = 0; leaf < 3; ++leaf) {
        __cpuid(regs, static_cast<int>(0x80000002u) + leaf);
        std::memcpy(brand + leaf * 16, regs, 16);
    }
    std::string name(brand);
    const size_t first = name.find_first_not_of(' ');
    const size_t last = name.find_last_not_of(' ');
    return first == std::string::npos ? std::string() : name.substr(first, last - first + 1);
}

long long currentProcessId() {
    return static_cast<long long>(GetCurrentProcessId());
}

bool processAlive(long long processId) {
    if (processId <= 0) {
        return false;
    }
    if (static_cast<DWORD>(processId) == GetCurrentProcessId()) {
        return true;
    }
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(processId));
    if (process == nullptr) {
        return false;
    }
    DWORD exitCode = 0;
    bool  alive = GetExitCodeProcess(process, &exitCode) && exitCode == STILL_ACTIVE;
    if (alive) {
        // The id may have been handed to another program since: alive only if it runs the same
        // executable as this process.
        wchar_t theirs[1024] = {};
        wchar_t ours[1024] = {};
        DWORD   theirLength = 1024;
        if (QueryFullProcessImageNameW(process, 0, theirs, &theirLength) && GetModuleFileNameW(nullptr, ours, 1024) > 0) {
            alive = _wcsicmp(theirs, ours) == 0;
        }
    }
    CloseHandle(process);
    return alive;
}

void crashOnPurpose(int how) {
    if (how == 1) {
        throw std::runtime_error("a crash asked for by POSESTUDIO_CRASH_TEST");
    }
    if (how == 2) {
        std::abort();
    }
    volatile int* nowhere = nullptr;
    *nowhere = 1; // an access violation
    std::abort(); // (not reached: for the compiler, which was promised no return)
}

} // namespace DiagPlatform
