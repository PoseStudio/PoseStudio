// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file consoleattach.h
 * @brief Where a windowed program's text output goes on Windows: the terminal it was started from.
 *
 * PoseStudio.exe is a WINDOWED program (the Windows GUI subsystem; WIN32_EXECUTABLE in the root
 * CMakeLists.txt). Until 2026-12-01 it was a console program: started from Explorer, the Start
 * menu or the installer's "Launch PoseStudio" box, Windows opened a console window beside the
 * application for its whole run — and closing that window ended the process at once, without
 * the unsaved-changes prompt.
 *
 * A windowed program has no console, so what it prints — Qt's log, the `[ikscript]` lines of a
 * scripted run, every `fprintf(stderr, …)` of a trace lever — would go nowhere when a developer
 * starts it from a terminal. ConsoleAttach::attach(), the first call of main(), puts that back:
 *
 *  - STARTED FROM A TERMINAL (cmd, PowerShell, Git Bash): the process attaches to that terminal's
 *    console, and stdout / stderr write into it. (The shell does not wait for a windowed program:
 *    its prompt comes back at once and the output appears below it. As for any program of that
 *    console, Ctrl+C there ends the application.)
 *  - OUTPUT REDIRECTED (`PoseStudio.exe > log.txt 2>&1`, a pipe, the scripted runner
 *    tools/ikscripts/run.sh, CTest): a stream that is a file or a pipe is left EXACTLY as it is
 *    — it already goes where the caller wants it. Each of the two streams is judged by itself.
 *    (ONE SHELL DOES NOT COLLECT IT: Windows PowerShell neither waits for a windowed program
 *    that stands last in a pipeline nor reads what it prints, so `PoseStudio.exe > log.txt` typed
 *    there returns at once and leaves an empty file — for any windowed program, whatever it
 *    does. Give it a pipeline to wait for, `PoseStudio.exe 2>&1 | Out-File log.txt`, or use
 *    `Start-Process -Wait -RedirectStandardOutput … -RedirectStandardError …`, or `cmd /c`.
 *    cmd, Git Bash, CTest and a program that starts it with redirected handles are unaffected.)
 *  - STARTED FROM EXPLORER, the Start menu, a shortcut: there is no console to attach to, and
 *    nothing happens. No window opens.
 *  - POSESTUDIO_CONSOLE=1 in the environment: the application opens a console window OF ITS OWN
 *    and writes there — for looking at the log of a copy started by double-click.
 *
 * On every other platform a program's output already goes to the terminal that started it, and
 * the function does nothing.
 *
 * Qt-free and dependency-free on purpose: it runs before QApplication exists.
 */
#pragma once

namespace ConsoleAttach {

/// Gives stdout and stderr a console where the process has one to use and they are not
/// redirected (see the file comment). Call it once, first thing in main().
void attach();

} // namespace ConsoleAttach
