// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file applog.cpp
 * @brief The session's log file and crash handlers (see applog.h).
 *
 * TWO WAYS THE FILE IS WRITTEN, chosen once in start():
 *   - Mode::StreamIsFile — the standard streams were sent into the log (they led nowhere).
 *     Everything is written with the C stream: Qt's lines by the handler below, the engine's by
 *     its own fprintf calls. One file, one order.
 *   - Mode::FileBeside — the streams lead somewhere (a terminal, a runner's pipe, a debugger)
 *     and stay as they are: a Qt message goes to the handler that was there before (so a
 *     terminal shows what it always showed, to the letter — test runners read those lines) AND
 *     into the file. The engine's fprintf lines are then on the stream alone.
 */
#include "applog.h"

#include "constants.h"
#include "diagplatform.h"
#include "perflog.h"
#include "runmode.h"
#include "systeminfo.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibraryInfo>
#include <QStandardPaths>
#include <QSysInfo>
#include <QThread>
#include <QTime>

#include <atomic>
#include <cstdio>
#include <mutex>

namespace AppLog {

namespace {

constexpr int    kSessionsKept = 10;                 // session logs kept, this one included
constexpr int    kDumpsKept = 3;                     // crash dumps kept (the largest files here)
constexpr qint64 kLogMostBytes = 32ll * 1024 * 1024; // a log past this is cut (trimIfHuge)
constexpr qint64 kLogKeptBytes = 512ll * 1024;       // … to its last part
constexpr int    kStaleDays = 30;                    // markers nobody read are removed after this

enum class Mode { None, StreamIsFile, FileBeside };

struct State {
    Mode             mode = Mode::None;
    QString          root;
    QString          logDir;
    QString          logPath;
    QString          session;
    QString          markerPath;
    QFile            file; // Mode::FileBeside's own handle
    QtMessageHandler previous = nullptr;
    std::mutex       mutex;
    bool             finished = false;
};
State& state() {
    static State instance;
    return instance;
}
std::atomic<CriticalHook> g_criticalHook{nullptr};

QString rootDirectory() {
    const QString lever = qEnvironmentVariable("POSESTUDIO_DIAG_DIR");
    if (!lever.isEmpty()) {
        return QDir::cleanPath(QDir(lever).absolutePath());
    }
    // LOCAL application data: on Windows %LOCALAPPDATA%\PoseStudio. (The database sits in the
    // roaming folder; a log is one computer's.)
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
}

/// Writes @p bytes (whole lines) to the log. The caller holds no lock.
void writeToLog(const QByteArray& bytes) {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.mode == Mode::StreamIsFile) {
        std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stderr);
    } else if (s.mode == Mode::FileBeside && s.file.isOpen()) {
        s.file.write(bytes);
        s.file.flush();
    }
}

char levelLetter(QtMsgType type) {
    switch (type) {
    case QtDebugMsg: return 'D';
    case QtInfoMsg: return 'I';
    case QtWarningMsg: return 'W';
    case QtCriticalMsg: return 'C';
    case QtFatalMsg: return 'F';
    }
    return '?';
}

/// "[vulkan] the device was lost" → "vulkan"; a message with no tag → its Qt category, or "app".
QString categoryOf(const QMessageLogContext& context, const QString& message) {
    if (message.startsWith(u'[')) {
        const qsizetype end = message.indexOf(u']');
        if (end > 1 && end <= 25) {
            return message.mid(1, end - 1).toLower();
        }
    }
    if (context.category != nullptr && qstrcmp(context.category, "default") != 0) {
        return QString::fromLatin1(context.category);
    }
    return QStringLiteral("app");
}

void messageHandler(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    State& s = state();

    QByteArray line = QDateTime::currentDateTimeUtc().time().toString(QStringLiteral("HH:mm:ss.zzz")).toLatin1();
    line += ' ';
    line += levelLetter(type);
    line += ' ';
    if (context.category != nullptr && qstrcmp(context.category, "default") != 0) {
        line += context.category;
        line += ": ";
    }
    line += message.toUtf8();
    line += '\n';

    if (s.mode == Mode::FileBeside && s.previous != nullptr) {
        s.previous(type, context, message); // the stream, exactly as before
    }
    writeToLog(line);

    if (type == QtFatalMsg) {
        // Qt aborts when this returns: the message is the crash file's reason.
        DiagPlatform::setFatalNote(message.toUtf8().constData());
    } else if (type == QtCriticalMsg) {
        // (Guarded: whatever the hook logs must not come back here as a second report.)
        static thread_local bool inHook = false;
        const CriticalHook       hook = g_criticalHook.load();
        if (hook != nullptr && !inHook) {
            inHook = true;
            hook(categoryOf(context, message), message);
            inHook = false;
        }
    }
}

void perfSink(const char* name, double ms, const char* note) {
    QString text = ms >= 10000.0 ? QStringLiteral("[perf] %1 %2 s").arg(QLatin1String(name)).arg(ms / 1000.0, 0, 'f', 1)
                                 : QStringLiteral("[perf] %1 %2 ms").arg(QLatin1String(name)).arg(ms, 0, 'f', 0);
    if (note != nullptr && note[0] != '\0') {
        text += QStringLiteral(" (%1)").arg(QString::fromUtf8(note));
    }
    line(text);
}

/// Removes what is no longer wanted from the log folder. A session whose marker still lies
/// there (it did not end by itself, and nobody has read it yet) keeps its files.
void prune(const QString& logDir, const QString& ownSession) {
    QDir dir(logDir);
    const QStringList logs = dir.entryList({QStringLiteral("session-*.log")}, QDir::Files, QDir::Name);
    int kept = 1; // this session's, about to be made
    for (qsizetype i = logs.size() - 1; i >= 0; --i) {
        const QString base = QFileInfo(logs.at(i)).completeBaseName(); // session-<id>
        if (base == QStringLiteral("session-") + ownSession) {
            continue;
        }
        if (dir.exists(base + QStringLiteral(".run")) || kept < kSessionsKept) {
            ++kept;
            continue;
        }
        dir.remove(logs.at(i));
        dir.remove(base + QStringLiteral(".crash"));
        dir.remove(base + QStringLiteral(".dmp"));
        dir.remove(base + QStringLiteral(".hang"));
    }
    const QStringList dumps = dir.entryList({QStringLiteral("session-*.dmp")}, QDir::Files, QDir::Name);
    for (qsizetype i = 0; i < dumps.size() - kDumpsKept; ++i) {
        dir.remove(dumps.at(i));
    }
    const QDateTime   stale = QDateTime::currentDateTimeUtc().addDays(-kStaleDays);
    const QStringList marks = dir.entryList(
        {QStringLiteral("session-*.run"), QStringLiteral("session-*.crash"), QStringLiteral("session-*.hang")}, QDir::Files);
    for (const QString& mark : marks) {
        if (QFileInfo(dir.filePath(mark)).lastModified().toUTC() < stale) {
            dir.remove(mark);
        }
    }
}

} // namespace

void start() {
    State& s = state();
    if (s.mode != Mode::None || !qEnvironmentVariableIsEmpty("POSESTUDIO_NO_LOG")) {
        return;
    }
    // A run a script or a probe drives keeps no log among the user's — unless it is given a
    // folder of its own for it.
    if (RunMode::isolated() && qEnvironmentVariableIsEmpty("POSESTUDIO_DIAG_DIR")) {
        return;
    }
    const QString root = rootDirectory();
    const QString logDir = root + QStringLiteral("/logs");
    if (root.isEmpty() || !QDir().mkpath(logDir)) {
        return;
    }
    const long long pid = DiagPlatform::currentProcessId();
    s.session = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss")) + QStringLiteral("-") +
                QString::number(pid);
    s.root = root;
    s.logDir = logDir;
    const QString base = logDir + QStringLiteral("/session-") + s.session;
    s.logPath = base + QStringLiteral(".log");
    s.markerPath = base + QStringLiteral(".run");
    prune(logDir, s.session);

    // Where the streams lead nowhere they are sent into the log; under a debugger they are left
    // (its output window is where the developer reads).
    if (DiagPlatform::stderrLeadsNowhere() && !DiagPlatform::debuggerAttached() &&
        DiagPlatform::sendStandardStreamsTo(QDir::toNativeSeparators(s.logPath).toStdString())) {
        s.mode = Mode::StreamIsFile;
    } else {
        s.file.setFileName(s.logPath);
        if (!s.file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Unbuffered)) {
            s.session.clear();
            return; // no log this session; the application is as it was
        }
        s.mode = Mode::FileBeside;
    }

    const QString            kind = SystemInfo::installKind();
    const DiagPlatform::Memory memory = DiagPlatform::memory();
    QByteArray head;
    head += QStringLiteral("PoseStudio %1 (%2), session %3\n").arg(QLatin1String(Constants::APP_VERSION), kind, s.session).toUtf8();
    head += QStringLiteral("%1 (%2), %3, Qt %4\n")
                .arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture(),
                     QLibraryInfo::version().toString())
                .toUtf8();
    head += QStringLiteral("%1, %2 threads, %3 GiB of memory\n")
                .arg(QString::fromStdString(DiagPlatform::processorName()))
                .arg(QThread::idealThreadCount())
                .arg(static_cast<double>(memory.systemBytes) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 1)
                .toUtf8();
    head += "This file stays on this computer. Help > User Manual > Privacy and Updates says what an error report takes from it.\n";
    head += "Times are UTC.\n";
    writeToLog(head);

    s.previous = qInstallMessageHandler(messageHandler);
    PerfLog::setSink(perfSink);

    DiagPlatform::CrashSetup crash;
    crash.crashFile = QDir::toNativeSeparators(base + QStringLiteral(".crash")).toStdString();
    crash.dumpFile = QDir::toNativeSeparators(base + QStringLiteral(".dmp")).toStdString();
    crash.header = QStringLiteral("version=%1\nsession=%2\ninstallkind=%3\nqt=%4\n")
                       .arg(QLatin1String(Constants::APP_VERSION), s.session, kind, QLibraryInfo::version().toString())
                       .toStdString();
    DiagPlatform::installCrashHandlers(crash);

    // The marker: removed by finish(). Not in an isolated run, which ends by being terminated.
    if (!RunMode::isolated()) {
        QJsonObject marker;
        marker.insert(QStringLiteral("pid"), static_cast<qint64>(pid));
        marker.insert(QStringLiteral("session"), s.session);
        marker.insert(QStringLiteral("version"), QLatin1String(Constants::APP_VERSION));
        marker.insert(QStringLiteral("installkind"), kind);
        marker.insert(QStringLiteral("started"), QDateTime::currentSecsSinceEpoch());
        QFile file(s.markerPath);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            file.write(QJsonDocument(marker).toJson(QJsonDocument::Compact));
        }
    }
}

bool active() {
    return state().mode != Mode::None;
}

QString directory() {
    return state().root;
}

QString logDirectory() {
    const State& s = state();
    return s.logDir.isEmpty() ? rootDirectory() + QStringLiteral("/logs") : s.logDir;
}

QString sessionLogPath() {
    return state().logPath;
}

QString sessionId() {
    return state().session;
}

void line(const QString& text) {
    State&     s = state();
    QByteArray bytes = text.toUtf8();
    bytes += '\n';
    if (s.mode != Mode::StreamIsFile) {
        // The stream, as a line printed there by anybody else.
        std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stderr);
        std::fflush(stderr);
    }
    QByteArray stamped = QDateTime::currentDateTimeUtc().time().toString(QStringLiteral("HH:mm:ss.zzz")).toLatin1();
    stamped += " I ";
    stamped += bytes;
    writeToLog(stamped);
}

QString tailOfFile(const QString& path, int maxLines, int maxBytes) {
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        return QString();
    }
    const qint64 size = file.size();
    const qint64 from = qMax<qint64>(0, size - maxBytes);
    file.seek(from);
    QByteArray bytes = file.readAll();
    if (from > 0) {
        const qsizetype firstBreak = bytes.indexOf('\n');
        bytes = firstBreak >= 0 ? bytes.mid(firstBreak + 1) : QByteArray(); // the cut line is dropped
    }
    QList<QByteArray> lines = bytes.split('\n');
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) {
        lines.removeLast();
    }
    if (lines.size() > maxLines) {
        lines = lines.mid(lines.size() - maxLines);
    }
    return QString::fromUtf8(lines.join('\n'));
}

QString tail(int maxLines, int maxBytes) {
    State& s = state();
    if (s.mode == Mode::None) {
        return QString();
    }
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        std::fflush(stderr);
    }
    return tailOfFile(s.logPath, maxLines, maxBytes);
}

void setCriticalHook(CriticalHook hook) {
    g_criticalHook.store(hook);
}

void trimIfHuge() {
    State& s = state();
    if (s.mode == Mode::None || QFileInfo(s.logPath).size() <= kLogMostBytes) {
        return;
    }
    const QString kept = tailOfFile(s.logPath, 1 << 20, static_cast<int>(kLogKeptBytes));
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.mode == Mode::FileBeside) {
            s.file.resize(0);
            s.file.seek(0);
        } else {
            // (The stream appends: each of its writes goes to the file's end, wherever that is.)
            std::fflush(stderr);
            QFile file(s.logPath);
            if (file.open(QIODevice::ReadWrite)) {
                file.resize(0);
            }
        }
    }
    writeToLog("[log] this log grew past its limit: what follows is its last part\n" + kept.toUtf8() + '\n');
}

void finish() {
    State& s = state();
    if (s.mode == Mode::None || s.finished) {
        return;
    }
    s.finished = true;
    // The session's figures: what took how long, and how the viewport ran.
    for (const PerfLog::Stat& stat : PerfLog::stats()) {
        line(QStringLiteral("[perf] session: %1 x%2, %3 ms in all, %4 ms at most")
                 .arg(QString::fromStdString(stat.name))
                 .arg(stat.count)
                 .arg(stat.totalMs, 0, 'f', 0)
                 .arg(stat.maxMs, 0, 'f', 0));
    }
    const PerfLog::Frames frames = PerfLog::frames();
    if (frames.count > 0) {
        line(QStringLiteral("[perf] session: %1 frames, %2 ms on average, %3 ms at most; %4 over 33 ms, %5 over 100 ms, %6 over 1 s")
                 .arg(frames.count)
                 .arg(frames.totalMs / static_cast<double>(frames.count), 0, 'f', 2)
                 .arg(frames.maxMs, 0, 'f', 0)
                 .arg(frames.over33)
                 .arg(frames.over100)
                 .arg(frames.over1000));
    }
    const DiagPlatform::Memory memory = DiagPlatform::memory();
    line(QStringLiteral("[log] the session ended after %1 s; the most memory in use was %2 MiB")
             .arg(PerfLog::sinceStartMs() / 1000.0, 0, 'f', 0)
             .arg(static_cast<double>(memory.processPeakBytes) / (1024.0 * 1024.0), 0, 'f', 0));
    QFile::remove(s.markerPath);
}

void sessionEndsFromOutside() {
    State& s = state();
    if (s.mode == Mode::None || s.finished) {
        return;
    }
    line(QStringLiteral("[log] the operating system is ending the session (a log-off or a shutdown)"));
    QFile::remove(s.markerPath);
}

QStringList unfinishedSessions() {
    const State& s = state();
    QStringList  found;
    if (s.logDir.isEmpty()) {
        return found;
    }
    const QDir        dir(s.logDir);
    const QStringList markers = dir.entryList({QStringLiteral("session-*.run")}, QDir::Files, QDir::Name);
    for (const QString& marker : markers) {
        const QString path = dir.filePath(marker);
        if (path == s.markerPath) {
            continue;
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
        // A copy of the application that is still running beside this one is no ended session.
        if (DiagPlatform::processAlive(static_cast<long long>(object.value(QStringLiteral("pid")).toDouble()))) {
            continue;
        }
        found << path;
    }
    return found;
}

} // namespace AppLog
