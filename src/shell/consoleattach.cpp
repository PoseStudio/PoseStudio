// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file consoleattach.cpp
 * @brief ConsoleAttach::attach(): a windowed program's stdout / stderr on Windows (see the header).
 */
#include "consoleattach.h"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#include <io.h>

namespace {

/// What a standard handle is to this process.
enum class StreamKind {
    Redirected, ///< a file or a pipe: the caller's choice of where the output goes — never touched
    Device,     ///< a character device that is no console (NUL): the caller's choice too
    Console,    ///< the console's own handle
    None,       ///< no handle, or one that leads nowhere
};

StreamKind kindOf(DWORD which) {
    const HANDLE handle = GetStdHandle(which);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        return StreamKind::None;
    }
    const DWORD type = GetFileType(handle) & ~static_cast<DWORD>(FILE_TYPE_REMOTE);
    if (type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE) {
        return StreamKind::Redirected;
    }
    if (type == FILE_TYPE_CHAR) {
        // A console's handle answers for its mode; NUL and other devices do not. (Asked once the
        // process HAS a console: before that no handle is a console's to it.)
        DWORD mode = 0;
        return GetConsoleMode(handle, &mode) ? StreamKind::Console : StreamKind::Device;
    }
    return StreamKind::None;
}

/// Opens a C stream on the process's console and makes it the standard handle too (for code
/// that asks the system for it rather than the C library, and for a library with a C runtime of
/// its own that is loaded later).
void openOnConsole(FILE* stream, DWORD which) {
    FILE* reopened = nullptr;
    if (freopen_s(&reopened, "CONOUT$", "w", stream) != 0) {
        return;
    }
    // Unbuffered: a line is on the screen when it is printed, also when the application is then
    // ended from outside (a console's Ctrl+C) or crashes.
    setvbuf(stream, nullptr, _IONBF, 0);
    const intptr_t handle = _get_osfhandle(_fileno(stream));
    if (handle != -1 && handle != -2) {
        SetStdHandle(which, reinterpret_cast<HANDLE>(handle));
    }
}

/// POSESTUDIO_CONSOLE set to anything but nothing or "0".
bool ownConsoleAsked() {
    wchar_t value[8] = {};
    const DWORD length = GetEnvironmentVariableW(L"POSESTUDIO_CONSOLE", value, 8);
    if (length == 0) {
        return false; // not set (or set to nothing)
    }
    return !(length == 1 && value[0] == L'0');
}

} // namespace

void ConsoleAttach::attach() {
    // What the caller has redirected is read FIRST, before the process has a console: gaining
    // one fills in the standard handles the caller left empty, and those must not then be taken
    // for the caller's.
    const bool outRedirected = kindOf(STD_OUTPUT_HANDLE) == StreamKind::Redirected;
    const bool errRedirected = kindOf(STD_ERROR_HANDLE) == StreamKind::Redirected;

    if (ownConsoleAsked() && AllocConsole()) {
        // Our own window: its title and its encoding are ours to set (Qt and the trace levers
        // print UTF-8). Closing it ends the application, as closing any program's console does —
        // which is why it opens only when asked for.
        SetConsoleTitleW(L"PoseStudio - log (closing this window ends PoseStudio)");
        SetConsoleOutputCP(CP_UTF8);
    } else if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
        // No parent console: started from Explorer, the Start menu, a shortcut, or by a program
        // that has none. Nothing to write to — and nothing redirected is disturbed.
        return;
    }
    // (A console attached to is the SHELL's: its code page and title are left as they are.)

    // Each stream by itself: `PoseStudio.exe > out.txt` keeps stdout in the file and still shows
    // stderr in the terminal. A stream on NUL (`> NUL`) stays on NUL.
    if (!outRedirected && kindOf(STD_OUTPUT_HANDLE) != StreamKind::Device) {
        openOnConsole(stdout, STD_OUTPUT_HANDLE);
    }
    if (!errRedirected && kindOf(STD_ERROR_HANDLE) != StreamKind::Device) {
        openOnConsole(stderr, STD_ERROR_HANDLE);
    }
}

#else // every other platform: a program's output already goes to the terminal that started it

void ConsoleAttach::attach() {}

#endif
