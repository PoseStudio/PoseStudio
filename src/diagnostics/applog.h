// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file applog.h
 * @brief THE SESSION'S LOG FILE, and the crash handlers that go with it.
 *
 * WHY: PoseStudio says what it does and what goes wrong on its standard error stream — Qt's
 * messages (qInfo / qWarning / qCritical) and the engine's own `fprintf(stderr, …)` lines (the
 * Qt-free core has several hundred) — and a windowed program started from the desktop HAS no
 * standard error stream: until this file existed, everything a user's copy said was lost, and a
 * crash left nothing at all.
 *
 * WHAT start() DOES, once, right after the application object has its name:
 *   - makes this session's log, `<diagnostics>/logs/session-<when>-<pid>.log`, under the
 *     per-user LOCAL application data folder (on Windows `%LOCALAPPDATA%\PoseStudio`: a log is
 *     this computer's, never roamed or synced), and keeps the last ten sessions';
 *   - WHERE THE STREAM LEADS NOWHERE (the usual launch) it sends the standard error and output
 *     streams INTO that file, so Qt's lines and the engine's land in one file in the order they
 *     were printed; WHERE IT LEADS SOMEWHERE (a terminal, a redirect, a debugger) the streams
 *     are left alone and Qt's lines are also written to the file;
 *   - installs a Qt message handler: every message is written with its time and level; a
 *     CRITICAL one is handed to the error hook (ErrorReporter makes a report of it); a FATAL
 *     one is noted for the crash file before Qt aborts;
 *   - sends the performance log's lines there (perflog.h's sink);
 *   - installs the crash handlers (diagplatform.h) with this session's crash file;
 *   - leaves a MARKER, `session-<…>.run`, which finish() removes: a marker found at the next
 *     start with no process behind it is a session that did not end by itself.
 *
 * A SCRIPTED OR PROBING RUN (core/runmode.h: isolated) starts none of it — its output is read by
 * its runner and nothing of it belongs among the user's logs — unless POSESTUDIO_DIAG_DIR names
 * a folder for the run's diagnostics (how the logging itself is tested).
 *
 * Levers: POSESTUDIO_DIAG_DIR=<folder> (the diagnostics folder for this run),
 * POSESTUDIO_NO_LOG=1 (no log, no handlers: the application as it was before).
 *
 * Thread-safe where it says so; start() and finish() are the main thread's.
 */

#ifndef POSESTUDIO_APPLOG_H
#define POSESTUDIO_APPLOG_H

#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace AppLog {

/// Starts the session's log (see the file comment). After the QApplication exists and has its
/// name; before anything worth logging.
void start();

/// Whether this session writes a log (false in an isolated run and under POSESTUDIO_NO_LOG).
bool active();

/// The diagnostics folder (it holds `logs` and ErrorReporter's `reports`); "" while not active.
QString directory();
/// Where the logs are, whether or not this session writes one: what "Open Log Folder" opens.
QString logDirectory();
QString sessionLogPath();
/// This session's name: `<UTC date>-<UTC time>-<process id>`.
QString sessionId();

/// One line into the log as it is (and onto the stream, where that leads somewhere).
/// Thread-safe.
void line(const QString& text);

/// The end of this session's log: at most @p maxLines lines and @p maxBytes bytes. Thread-safe.
QString tail(int maxLines = 150, int maxBytes = 24000);
/// The same of another session's log file.
QString tailOfFile(const QString& path, int maxLines = 150, int maxBytes = 24000);

/// Called for every CRITICAL message, from the thread that logged it: @p category is the
/// message's own bracketed tag (`[vulkan] …` → "vulkan") or its Qt category.
using CriticalHook = void (*)(const QString& category, const QString& message);
void setCriticalHook(CriticalHook hook);

/// A log that has grown past its limit (a message repeated without end) is cut down to its last
/// part. Called now and then by ErrorReporter's timer.
void trimIfHuge();

/// The session's end, said by the application itself: the performance figures are written and
/// the session's marker is removed. Anything else — a crash, a kill, a power cut — leaves it.
void finish();

/// The operating system is ending the session (log-off, shutdown) and may not let the
/// application reach finish(): the marker is removed now, so that the next start does not read a
/// session the user's own shutdown ended as one that failed.
void sessionEndsFromOutside();

/// The files of the sessions before this one that did not end by themselves: each a marker's
/// path (`…/session-<id>.run`). ErrorReporter reads them and removes them.
QStringList unfinishedSessions();

} // namespace AppLog

#endif // POSESTUDIO_APPLOG_H
