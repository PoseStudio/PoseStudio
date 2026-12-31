// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file diagplatform_posix.cpp
 * @brief The diagnostics' platform half on LINUX AND MACOS (see diagplatform.h for the contract).
 *
 * WRITTEN TO THE CONTRACT AND UNBUILT, as the rest of those platforms: read it as a first cut
 * to be tried on real hardware.
 *
 * The fatal signals (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT) are caught on an ALTERNATE STACK
 * (a stack overflow leaves none to run a handler on), the file is written with open / write
 * alone, the stack is backtrace()'s (its first call is made at install time: glibc loads its
 * unwinder lazily, and a handler must not), each frame named by dladdr as the module's file
 * name and an offset. No memory dump is written: the system's own core dump, where the user
 * has them on, is the equivalent.
 */
#include "diagplatform.h"
#include "perflog.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <stdexcept>

#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

namespace DiagPlatform {

namespace {

char                  g_crashFile[1024] = {};
char                  g_header[4096] = {};
size_t                g_headerLength = 0;
pthread_t             g_mainThread;
char                  g_fatalNote[1024] = {};
volatile sig_atomic_t g_written = 0;
char                  g_altStack[64 * 1024];

void put(int file, const char* text, size_t length) {
    while (length > 0) {
        const ssize_t written = ::write(file, text, length);
        if (written <= 0) {
            return;
        }
        text += written;
        length -= static_cast<size_t>(written);
    }
}
void put(int file, const char* text) {
    put(file, text, std::strlen(text));
}

int describeAddress(const void* address, char* out, int size) {
    Dl_info info{};
    if (address != nullptr && dladdr(address, &info) != 0 && info.dli_fname != nullptr) {
        const char* name = info.dli_fname;
        for (const char* p = info.dli_fname; *p != '\0'; ++p) {
            if (*p == '/') {
                name = p + 1; // the file's name alone
            }
        }
        const auto offset = static_cast<unsigned long long>(static_cast<const char*>(address) -
                                                            static_cast<const char*>(info.dli_fbase));
        return std::snprintf(out, static_cast<size_t>(size), "%s+0x%llx", name, offset);
    }
    return std::snprintf(out, static_cast<size_t>(size), "0x%llx",
                         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(address)));
}

void writeCrash(const char* kind, int signalNumber, const void* faultAddress, const void* touched, const char* what) {
    if (g_written != 0) {
        return;
    }
    g_written = 1;
    if (g_crashFile[0] == '\0') {
        return;
    }
    const int file = ::open(g_crashFile, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (file < 0) {
        return;
    }
    static char line[1400];
    put(file, "posestudio-crash 1\n");
    put(file, g_header, g_headerLength);
    put(file, line, static_cast<size_t>(std::snprintf(line, sizeof(line), "time=%lld\n",
                                                      static_cast<long long>(::time(nullptr)))));
    put(file, line, static_cast<size_t>(std::snprintf(line, sizeof(line), "kind=%s\n", kind)));
    if (signalNumber != 0) {
        put(file, line, static_cast<size_t>(std::snprintf(line, sizeof(line), "code=%d\n", signalNumber)));
    }
    if (touched != nullptr || signalNumber == SIGSEGV || signalNumber == SIGBUS) {
        put(file, line,
            static_cast<size_t>(std::snprintf(line, sizeof(line), "access=touch 0x%016llx\n",
                                              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(touched)))));
    }
    const char* reason = what != nullptr ? what : (g_fatalNote[0] != '\0' ? g_fatalNote : nullptr);
    if (reason != nullptr) {
        const int length = std::snprintf(line, sizeof(line), "what=%.1200s", reason);
        for (int i = 5; i < length; ++i) {
            if (line[i] == '\n' || line[i] == '\r') {
                line[i] = ' ';
            }
        }
        put(file, line, static_cast<size_t>(length));
        put(file, "\n");
    }
    put(file, pthread_equal(pthread_self(), g_mainThread) != 0 ? "thread=main\n" : "thread=other\n");

    const char* ops[16];
    const int   opCount = PerfLog::activeOps(ops, 16);
    for (int i = 0; i < opCount; ++i) {
        put(file, line, static_cast<size_t>(std::snprintf(line, sizeof(line), "during=%.200s\n", ops[i])));
    }

    static char where[400];
    if (faultAddress != nullptr) {
        describeAddress(faultAddress, where, sizeof(where));
        put(file, line, static_cast<size_t>(std::snprintf(line, sizeof(line), "fault=%s\n", where)));
    }
    static void* frames[62];
    const int    captured = backtrace(frames, 62);
    for (int i = 2; i < captured; ++i) { // (past this function and the handler that called it)
        describeAddress(frames[i], where, sizeof(where));
        put(file, line, static_cast<size_t>(std::snprintf(line, sizeof(line), "frame=%s\n", where)));
    }
    ::fsync(file);
    ::close(file);
}

void onSignal(int number, siginfo_t* info, void*) {
    const bool memoryFault = number == SIGSEGV || number == SIGBUS;
    writeCrash(number == SIGABRT ? "abort" : "signal", number, nullptr,
               memoryFault && info != nullptr ? info->si_addr : nullptr, nullptr);
    // The default action, by the signal raised again: the process ends as it would have (and
    // leaves a core dump where the system keeps them).
    ::signal(number, SIG_DFL);
    ::raise(number);
}

void onTerminate() {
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
    writeCrash("terminate", 0, nullptr, nullptr, what[0] != '\0' ? what : nullptr);
    std::abort();
}

} // namespace

void installCrashHandlers(const CrashSetup& setup) {
    if (setup.crashFile.size() >= sizeof(g_crashFile)) {
        return;
    }
    std::memcpy(g_crashFile, setup.crashFile.c_str(), setup.crashFile.size() + 1);
    g_headerLength = setup.header.size() < sizeof(g_header) ? setup.header.size() : sizeof(g_header) - 1;
    std::memcpy(g_header, setup.header.data(), g_headerLength);
    g_mainThread = pthread_self();

    void* warm[4];
    backtrace(warm, 4); // loads the unwinder now

    stack_t stack{};
    stack.ss_sp = g_altStack;
    stack.ss_size = sizeof(g_altStack);
    sigaltstack(&stack, nullptr);

    struct sigaction action {};
    action.sa_sigaction = onSignal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (const int number : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) {
        sigaction(number, &action, nullptr);
    }
    std::set_terminate(onTerminate);
}

void setFatalNote(const char* text) noexcept {
    if (text != nullptr) {
        std::snprintf(g_fatalNote, sizeof(g_fatalNote), "%.1000s", text);
    }
}

bool debuggerAttached() {
    return false;
}

bool stderrLeadsNowhere() {
    // A terminal, a pipe or a file leads somewhere; a desktop launch hands the process /dev/null
    // (or a closed descriptor).
    struct stat status {};
    if (::fstat(STDERR_FILENO, &status) != 0) {
        return true;
    }
    struct stat null {};
    return ::stat("/dev/null", &null) == 0 && status.st_rdev == null.st_rdev && S_ISCHR(status.st_mode);
}

bool sendStandardStreamsTo(const std::string& utf8Path) {
    const int file = ::open(utf8Path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (file < 0) {
        return false;
    }
    std::fflush(stderr);
    std::fflush(stdout);
    ::dup2(file, STDERR_FILENO);
    ::dup2(file, STDOUT_FILENO);
    ::close(file);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    return true;
}

Memory memory() {
    Memory m;
    const long pages = ::sysconf(_SC_PHYS_PAGES);
    const long pageSize = ::sysconf(_SC_PAGESIZE);
    if (pages > 0 && pageSize > 0) {
        m.systemBytes = static_cast<std::uint64_t>(pages) * static_cast<std::uint64_t>(pageSize);
    }
    // Linux says the rest in /proc; where there is no /proc (macOS) the zeros stand.
    if (FILE* status = std::fopen("/proc/self/status", "r")) {
        char line[256];
        while (std::fgets(line, sizeof(line), status) != nullptr) {
            unsigned long long kilobytes = 0;
            if (std::sscanf(line, "VmRSS: %llu", &kilobytes) == 1) {
                m.processBytes = kilobytes * 1024ULL;
            } else if (std::sscanf(line, "VmHWM: %llu", &kilobytes) == 1) {
                m.processPeakBytes = kilobytes * 1024ULL;
            }
        }
        std::fclose(status);
    }
    if (FILE* info = std::fopen("/proc/meminfo", "r")) {
        char line[256];
        while (std::fgets(line, sizeof(line), info) != nullptr) {
            unsigned long long kilobytes = 0;
            if (std::sscanf(line, "MemAvailable: %llu", &kilobytes) == 1) {
                m.systemFreeBytes = kilobytes * 1024ULL;
            }
        }
        std::fclose(info);
    }
    return m;
}

std::string processorName() {
    std::string name;
    if (FILE* info = std::fopen("/proc/cpuinfo", "r")) {
        char line[512];
        while (std::fgets(line, sizeof(line), info) != nullptr) {
            if (std::strncmp(line, "model name", 10) == 0) {
                if (const char* colon = std::strchr(line, ':')) {
                    name = colon + 1;
                    while (!name.empty() && (name.back() == '\n' || name.back() == ' ')) {
                        name.pop_back();
                    }
                    while (!name.empty() && name.front() == ' ') {
                        name.erase(name.begin());
                    }
                }
                break;
            }
        }
        std::fclose(info);
    }
    return name;
}

long long currentProcessId() {
    return static_cast<long long>(::getpid());
}

bool processAlive(long long processId) {
    if (processId <= 0) {
        return false;
    }
    return ::kill(static_cast<pid_t>(processId), 0) == 0;
}

void crashOnPurpose(int how) {
    if (how == 1) {
        throw std::runtime_error("a crash asked for by POSESTUDIO_CRASH_TEST");
    }
    if (how == 2) {
        std::abort();
    }
    volatile int* nowhere = nullptr;
    *nowhere = 1;
    std::abort();
}

} // namespace DiagPlatform
