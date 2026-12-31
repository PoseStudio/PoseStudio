// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file errorreporter.cpp
 * @brief Error reports: made, queued, asked about and sent (see errorreporter.h).
 *
 * THE WAY OF ONE REPORT: report() (any thread) → handle() on the GUI thread: its texts are
 * scrubbed, its fingerprint decides whether this session has said it already, and — where this
 * build can send and the user has not said no — its JSON is written to the queue folder
 * (queue). flush(), a few seconds later, asks the user once if they were never asked
 * (maybePrompt) or sends what the queue holds, one report at a time (sendNext); a report the
 * server took is removed from the queue.
 *
 * THE HANG WATCHDOG is one more thread: the GUI thread notes the time twice a second
 * (m_beat), the watchdog looks once a second at how old that note is. Five seconds old: a
 * line in the log and a stamp file (so that a session ended from outside while it hung says
 * so at the next start). Answering again after fifteen or more: a Slow report, with the
 * operations that were running (perflog.h). A gap in the watchdog's OWN sleep — the computer
 * slept, a debugger held the process — is nobody's hang and is skipped.
 */
#include "errorreporter.h"

#include "applog.h"
#include "constants.h"
#include "diagplatform.h"
#include "installping.h"
#include "perflog.h"
#include "preferencesmanager.h"
#include "reportscrub.h"
#include "runmode.h"
#include "systeminfo.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMessageAuthenticationCode>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QWidget>

#include <chrono>

// From CMake: the key is the install ping's (compiled into tagged release builds only).
#ifndef POSESTUDIO_REPORT_KEY
#define POSESTUDIO_REPORT_KEY ""
#endif
#ifndef POSESTUDIO_REPORT_URL
#define POSESTUDIO_REPORT_URL "https://www.posestudio.io/report"
#endif

namespace {

constexpr int  kSchema = 1;
// What a build with no key signs with — for a LOCAL endpoint only (tools/errors/mock_server.py).
constexpr char kTestKey[] = "posestudio-test-key";

constexpr int kStartDelayMs = 2500;       // the earlier sessions are read this long after start()
constexpr int kFlushDelayMs = 3000;       // a report waits this long: a burst is queued together
constexpr int kTransferTimeoutMs = 15000;
constexpr int kMostPending = 20;          // reports kept in the queue folder
constexpr int kPendingDays = 14;          // … and for how long
constexpr int kMostPerSession = 12;       // reports sent in one session
constexpr int kMostPerDay = 40;           // … and in one day
constexpr int kMostBodyBytes = 60000;     // one report's size (the server refuses above 64 KiB)
constexpr int kMostMessage = 500;
constexpr int kMostDetail = 4000;
constexpr int kMostFrames = 48;
constexpr int kHangNoteSeconds = 5;       // the interface silent this long: a line in the log
constexpr int kHangReportSeconds = 15;    // … this long, and answering again: a report
constexpr int kMostHangReports = 3;       // in one session
constexpr int kLogTrimMs = 60000;

std::atomic<ErrorReporter*> g_instance{nullptr};
std::mutex                  g_stashMutex;

long long steadyMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

QUrl endpoint() {
    const QString lever = qEnvironmentVariable("POSESTUDIO_REPORT_URL");
    return QUrl(lever.isEmpty() ? QStringLiteral(POSESTUDIO_REPORT_URL) : lever);
}

bool isLocal(const QUrl& url) {
    const QString host = url.host().toLower();
    return host == QLatin1String("127.0.0.1") || host == QLatin1String("localhost") || host == QLatin1String("::1");
}

/// The key a report to @p url is signed with; empty where this build may not send there.
QByteArray keyFor(const QUrl& url) {
    const QByteArray compiled = QByteArrayLiteral(POSESTUDIO_REPORT_KEY);
    if (!url.isValid() || (url.scheme() != QLatin1String("https") && !isLocal(url))) {
        return QByteArray(); // a report travels encrypted, or not at all
    }
    if (!compiled.isEmpty()) {
        return compiled;
    }
    return isLocal(url) && !qEnvironmentVariableIsEmpty("POSESTUDIO_REPORT_URL") ? QByteArray(kTestKey) : QByteArray();
}

QString kindName(ErrorReporter::Kind kind) {
    switch (kind) {
    case ErrorReporter::Kind::Crash: return QStringLiteral("crash");
    case ErrorReporter::Kind::Error: return QStringLiteral("error");
    case ErrorReporter::Kind::Failure: return QStringLiteral("failure");
    case ErrorReporter::Kind::Slow: return QStringLiteral("slow");
    case ErrorReporter::Kind::Unclean: return QStringLiteral("unclean");
    }
    return QStringLiteral("error");
}

const ReportScrub::Rules& scrubRules() {
    static const ReportScrub::Rules rules = ReportScrub::systemRules();
    return rules;
}

QString scrubbed(const QString& text, int most) {
    return ReportScrub::scrub(text, scrubRules()).left(most);
}

void onCritical(const QString& category, const QString& message) {
    // The message's own tag is its category; the tag is not said twice.
    QString text = message;
    if (text.startsWith(u'[')) {
        const qsizetype end = text.indexOf(u']');
        if (end > 0 && end <= 25) {
            text = text.mid(end + 1).trimmed();
        }
    }
    ErrorReporter::report(ErrorReporter::Kind::Error, category, text);
}

/// A category as the server files one: letters, digits and . _ : - only, lower case, sixty-four
/// at most (a file's suffix and a message's tag are whatever their authors typed).
QString categoryOf(const QString& text) {
    QString out;
    out.reserve(text.size());
    for (const QChar c : text.left(64)) {
        const bool plain = (c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9') || c == u'.' || c == u'_' || c == u':' || c == u'-';
        out += plain ? c : ((c >= u'A' && c <= u'Z') ? c.toLower() : QChar(u'_'));
    }
    return out.isEmpty() ? QStringLiteral("general") : out;
}

/// A crash's first line, from its code: what kind of fault it was.
QString exceptionName(const QString& code) {
    const quint32 value = code.toUInt(nullptr, 16);
    switch (value) {
    case 0xC0000005u: return QStringLiteral("Access violation");
    case 0xC0000006u: return QStringLiteral("In-page error");
    case 0xC00000FDu: return QStringLiteral("Stack overflow");
    case 0xC0000094u: return QStringLiteral("Integer division by zero");
    case 0xC000001Du: return QStringLiteral("Illegal instruction");
    case 0xC0000409u: return QStringLiteral("Fail-fast (a corrupted stack, or a checked failure)");
    case 0xC0000374u: return QStringLiteral("Heap corruption");
    case 0xC0000135u: return QStringLiteral("A library could not be loaded");
    case 0xE06D7363u: return QStringLiteral("Unhandled C++ exception");
    default: return QStringLiteral("Exception %1").arg(code);
    }
}

} // namespace

// ---------------------------------------------------------------------------------------------
// The static side: what may be called at any time, from any thread.
// ---------------------------------------------------------------------------------------------

std::vector<ErrorReporter::Event>& ErrorReporter::stash() {
    static std::vector<Event> events;
    return events;
}

void ErrorReporter::attachToLog() {
    AppLog::setCriticalHook(onCritical);
}

bool ErrorReporter::canSend() {
    return !keyFor(endpoint()).isEmpty();
}

bool ErrorReporter::enabled() {
    if (!qEnvironmentVariableIsEmpty("POSESTUDIO_NO_REPORTS") || !AppLog::active() || !canSend()) {
        return false;
    }
    // A run a script or a probe drives is nobody's session: it reports only where it was given
    // an endpoint of its own.
    return !RunMode::probing() || !qEnvironmentVariableIsEmpty("POSESTUDIO_REPORT_URL");
}

ErrorReporter::Consent ErrorReporter::consent() {
    const QString lever = qEnvironmentVariable("POSESTUDIO_REPORT_CONSENT");
    const QString stored =
        lever.isEmpty() ? PreferencesManager::instance().getValue(Constants::PREF_ERROR_REPORTS).toString() : lever;
    if (stored == QLatin1String("1")) {
        return Consent::Granted;
    }
    return stored == QLatin1String("0") ? Consent::Declined : Consent::Unasked;
}

void ErrorReporter::setConsent(bool granted) {
    PreferencesManager::instance().setValue(Constants::PREF_ERROR_REPORTS, granted ? QStringLiteral("1") : QStringLiteral("0"));
    AppLog::line(granted ? QStringLiteral("[report] error reports are switched on") : QStringLiteral("[report] error reports are switched off"));
    if (ErrorReporter* self = g_instance.load()) {
        if (granted) {
            self->flush();
        } else {
            self->dropPending(); // a no also un-queues what was waiting for the answer
        }
    }
}

void ErrorReporter::report(Kind kind, const QString& category, const QString& message, const QString& detail) {
    Event event;
    event.kind = kind;
    event.category = categoryOf(category);
    event.message = message;
    event.detail = detail;
    event.when = QDateTime::currentSecsSinceEpoch();
    const char* operations[16];
    const int   count = PerfLog::activeOps(operations, 16);
    for (int i = 0; i < count; ++i) {
        event.during << QString::fromLatin1(operations[i]);
    }
    // The log says it either way: a build that sends nothing still has the line.
    AppLog::line(QStringLiteral("[report] %1 (%2): %3").arg(kindName(kind), event.category, message));

    if (ErrorReporter* self = g_instance.load()) {
        QMetaObject::invokeMethod(self, [self, event]() { self->handle(event); }, Qt::QueuedConnection);
        return;
    }
    std::lock_guard<std::mutex> lock(g_stashMutex);
    if (stash().size() < 32) {
        stash().push_back(event);
    }
}

void ErrorReporter::saveEarly() {
    std::vector<Event> events;
    {
        std::lock_guard<std::mutex> lock(g_stashMutex);
        events.swap(stash());
    }
    if (!enabled()) {
        return;
    }
    for (Event& event : events) {
        const QString fingerprint = fingerprintOf(event);
        queue(payloadOf(event, fingerprint), fingerprint);
    }
}

void ErrorReporter::start(QWidget* mainWindow) {
    if (g_instance.load() != nullptr) {
        return;
    }
    auto* self = new ErrorReporter(mainWindow);
    g_instance.store(self);
    std::vector<Event> events;
    {
        std::lock_guard<std::mutex> lock(g_stashMutex);
        events.swap(stash());
    }
    for (const Event& event : events) {
        QMetaObject::invokeMethod(self, [self, event]() { self->handle(event); }, Qt::QueuedConnection);
    }
}

void ErrorReporter::allowPrompt() {
    if (ErrorReporter* self = g_instance.load()) {
        self->m_promptAllowed = true;
        if (!pendingFiles().isEmpty()) {
            self->m_flushTimer->start(kFlushDelayMs);
        }
    }
}

void ErrorReporter::shutdown() {
    if (ErrorReporter* self = g_instance.load()) {
        self->stopWatchdog();
        if (self->m_repeats > 0) {
            AppLog::line(QStringLiteral("[report] %1 repeats of errors already reported this session were left out").arg(self->m_repeats));
        }
    }
}

QString ErrorReporter::reportDirectory() {
    return AppLog::directory() + QStringLiteral("/reports");
}

QStringList ErrorReporter::pendingFiles() {
    if (!AppLog::active()) {
        return QStringList();
    }
    const QDir  dir(reportDirectory());
    QStringList paths;
    for (const QString& name : dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name)) {
        paths << dir.filePath(name);
    }
    return paths;
}

QString ErrorReporter::fingerprintOf(Event& event) {
    event.message = scrubbed(event.message, kMostMessage);
    event.detail = scrubbed(event.detail, kMostDetail);
    // A crash is the same crash only in the same version: its stack's offsets are that build's.
    const QString category = event.kind == Kind::Crash ? event.category + QLatin1Char('|') + event.version : event.category;
    return ReportScrub::fingerprint(kindName(event.kind), category, event.message, event.stack);
}

QJsonObject ErrorReporter::payloadOf(const Event& event, const QString& fingerprint) {
    QJsonObject out;
    out.insert(QStringLiteral("schema"), kSchema);
    out.insert(QStringLiteral("kind"), kindName(event.kind));
    out.insert(QStringLiteral("category"), event.category.left(64));
    out.insert(QStringLiteral("message"), event.message.isEmpty() ? QStringLiteral("(no message)") : event.message);
    if (!event.detail.isEmpty()) {
        out.insert(QStringLiteral("detail"), event.detail);
    }
    out.insert(QStringLiteral("fingerprint"), fingerprint);
    out.insert(QStringLiteral("ts"), event.when);
    out.insert(QStringLiteral("session"), event.earlier ? event.session : AppLog::sessionId());
    if (!event.stack.isEmpty()) {
        out.insert(QStringLiteral("stack"), QJsonArray::fromStringList(event.stack.mid(0, kMostFrames)));
    }
    if (!event.during.isEmpty()) {
        out.insert(QStringLiteral("during"), QJsonArray::fromStringList(event.during));
    }

    const bool  haveApp = qobject_cast<QApplication*>(QCoreApplication::instance()) != nullptr;
    QJsonObject app = SystemInfo::app();
    if (event.earlier) {
        // The session that failed, not the one that reports it.
        app.insert(QStringLiteral("reported_by"), app.value(QStringLiteral("version")));
        if (!event.version.isEmpty()) {
            app.insert(QStringLiteral("version"), event.version);
        }
        if (!event.installKind.isEmpty()) {
            app.insert(QStringLiteral("kind"), event.installKind);
        }
        app.remove(QStringLiteral("uptime_s"));
    }
    out.insert(QStringLiteral("app"), app);
    out.insert(QStringLiteral("system"), SystemInfo::system());
    if (!event.earlier && haveApp) {
        out.insert(QStringLiteral("memory"), SystemInfo::memory());
        out.insert(QStringLiteral("performance"), SystemInfo::performance());
        const QJsonObject scene = SystemInfo::scene();
        if (!scene.isEmpty()) {
            out.insert(QStringLiteral("scene"), scene);
        }
    }
    const QString log = event.earlier ? event.logTail : AppLog::tail();
    if (!log.isEmpty()) {
        out.insert(QStringLiteral("log"), ReportScrub::scrub(log, scrubRules()));
    }
    return out;
}

void ErrorReporter::queue(const QJsonObject& payload, const QString& fingerprint) {
    const QString directory = reportDirectory();
    if (!QDir().mkpath(directory)) {
        return;
    }
    const QString name =
        QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz")) + QLatin1Char('-') + fingerprint + QStringLiteral(".json");
    QFile file(directory + QLatin1Char('/') + name);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(QJsonDocument(payload).toJson(QJsonDocument::Compact));
    }
    // The oldest go when the folder is full: a computer that is never online keeps no pile.
    QStringList pending = pendingFiles();
    while (pending.size() > kMostPending) {
        QFile::remove(pending.takeFirst());
    }
}

ErrorReporter::Event ErrorReporter::crashEventOf(const QString& crashPath) {
    Event event;
    event.kind = Kind::Crash;
    event.earlier = true;
    event.when = QFileInfo(crashPath).lastModified().toSecsSinceEpoch();

    QString kind, code, what, access, fault;
    bool    workerThread = false;
    QFile   file(crashPath);
    if (file.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> lines = file.read(256 * 1024).split('\n');
        for (const QByteArray& raw : lines) {
            const qsizetype equals = raw.indexOf('=');
            if (equals <= 0) {
                continue;
            }
            const QByteArray key = raw.left(equals);
            const QString    value = QString::fromUtf8(raw.mid(equals + 1)).trimmed();
            if (key == "version") {
                event.version = value;
            } else if (key == "session") {
                event.session = value;
            } else if (key == "installkind") {
                event.installKind = value;
            } else if (key == "time") {
                event.when = value.toLongLong();
            } else if (key == "kind") {
                kind = value;
            } else if (key == "code") {
                code = value;
            } else if (key == "what") {
                what = value;
            } else if (key == "access") {
                access = value;
            } else if (key == "thread") {
                workerThread = value == QLatin1String("other");
            } else if (key == "during") {
                event.during << value;
            } else if (key == "fault") {
                fault = value;
            } else if (key == "frame" && event.stack.size() < kMostFrames) {
                event.stack << value;
            }
        }
    }

    QString text;
    if (kind == QLatin1String("exception")) {
        text = exceptionName(code);
        if (!access.isEmpty()) {
            // "read 0x0000000000000010": how, and whether it was a null pointer (the address
            // itself is one run's and says nothing more).
            const QStringList parts = access.split(u' ');
            const bool        nearNull = parts.size() > 1 && parts.at(1).toULongLong(nullptr, 16) < 0x10000ull;
            text += QStringLiteral(" (%1%2)").arg(parts.value(0), nearNull ? QStringLiteral(", a null pointer") : QString());
        }
    } else if (kind == QLatin1String("terminate")) {
        text = what.isEmpty() ? QStringLiteral("Uncaught exception") : QStringLiteral("Uncaught exception: ") + what;
    } else if (kind == QLatin1String("abort")) {
        text = what.isEmpty() ? QStringLiteral("abort()") : QStringLiteral("Fatal: ") + what;
    } else if (kind == QLatin1String("signal")) {
        text = QStringLiteral("Signal %1").arg(code);
    } else {
        text = kind.isEmpty() ? QStringLiteral("A crash that left an unreadable record") : kind;
    }
    const QString where = !fault.isEmpty() ? fault : event.stack.value(0);
    if (!where.isEmpty()) {
        text += QStringLiteral(" at ") + where;
    }
    if (workerThread) {
        text += QStringLiteral(", on a worker thread");
    }
    event.category = QStringLiteral("crash.") + (kind.isEmpty() ? QStringLiteral("unknown") : kind);
    event.message = text;
    QStringList detail;
    if (!code.isEmpty()) {
        detail << QStringLiteral("code=") + code;
    }
    if (!access.isEmpty()) {
        detail << QStringLiteral("access=") + access;
    }
    if (!what.isEmpty()) {
        detail << QStringLiteral("what=") + what;
    }
    event.detail = detail.join(u'\n');

    QString base = crashPath;
    base.chop(QStringLiteral(".crash").size());
    event.logTail = AppLog::tailOfFile(base + QStringLiteral(".log"));
    return event;
}

// ---------------------------------------------------------------------------------------------
// The instance: the GUI thread's.
// ---------------------------------------------------------------------------------------------

ErrorReporter::ErrorReporter(QWidget* mainWindow) : QObject(mainWindow), m_window(mainWindow) {
    m_flushTimer = new QTimer(this);
    m_flushTimer->setSingleShot(true);
    connect(m_flushTimer, &QTimer::timeout, this, &ErrorReporter::flush);

    auto* trim = new QTimer(this);
    connect(trim, &QTimer::timeout, this, []() { AppLog::trimIfHuge(); });
    trim->start(kLogTrimMs);

    // A probing run has no splash to wait for (and raises no prompt unless told to).
    m_promptAllowed = RunMode::probing();

    // Reports nobody could deliver in two weeks are let go.
    const QDateTime old = QDateTime::currentDateTimeUtc().addDays(-kPendingDays);
    for (const QString& path : pendingFiles()) {
        if (QFileInfo(path).lastModified().toUTC() < old) {
            QFile::remove(path);
        }
    }

    QTimer::singleShot(kStartDelayMs, this, [this]() {
        readEarlierSessions();
        if (!pendingFiles().isEmpty()) {
            m_flushTimer->start(kFlushDelayMs);
        }
        runTestLever();
    });
    startWatchdog();
}

ErrorReporter::~ErrorReporter() {
    stopWatchdog();
    g_instance.store(nullptr);
}

void ErrorReporter::handle(const Event& incoming) {
    Event         event = incoming;
    const QString fingerprint = fingerprintOf(event);
    if (m_seen.contains(fingerprint)) {
        ++m_repeats; // said once a session: the log has every occurrence
        return;
    }
    m_seen.insert(fingerprint);
    if (!enabled() || consent() == Consent::Declined || m_seen.size() > kMostPerSession * 2) {
        return;
    }
    queue(payloadOf(event, fingerprint), fingerprint);
    if (!m_flushTimer->isActive()) {
        m_flushTimer->start(kFlushDelayMs);
    }
}

void ErrorReporter::readEarlierSessions() {
    if (!AppLog::active()) {
        return;
    }
    QDir          dir(AppLog::logDirectory());
    const QString own = QStringLiteral("session-") + AppLog::sessionId();

    // The sessions that crashed: each left a crash file.
    for (const QString& name : dir.entryList({QStringLiteral("session-*.crash")}, QDir::Files, QDir::Name)) {
        const QString base = QFileInfo(name).completeBaseName();
        if (base == own) {
            continue;
        }
        Event event = crashEventOf(dir.filePath(name));
        AppLog::line(QStringLiteral("[report] an earlier session (%1) ended in a crash: %2")
                         .arg(event.session, ReportScrub::scrub(event.message, scrubRules())));
        handle(event);
        dir.remove(name);
        dir.remove(base + QStringLiteral(".run"));
        dir.remove(base + QStringLiteral(".hang"));
    }

    // The sessions that neither closed nor crashed.
    for (const QString& markerPath : AppLog::unfinishedSessions()) {
        QString base = markerPath;
        base.chop(QStringLiteral(".run").size());
        QJsonObject marker;
        QFile       markerFile(markerPath);
        if (markerFile.open(QIODevice::ReadOnly)) {
            marker = QJsonDocument::fromJson(markerFile.readAll()).object();
            markerFile.close();
        }
        Event event;
        event.kind = Kind::Unclean;
        event.earlier = true;
        event.session = marker.value(QStringLiteral("session")).toString();
        event.version = marker.value(QStringLiteral("version")).toString();
        event.installKind = marker.value(QStringLiteral("installkind")).toString();
        event.when = QFileInfo(base + QStringLiteral(".log")).lastModified().toSecsSinceEpoch();
        event.logTail = AppLog::tailOfFile(base + QStringLiteral(".log"));
        QFile hang(base + QStringLiteral(".hang"));
        if (hang.open(QIODevice::ReadOnly)) {
            const QString during = QString::fromUtf8(hang.readAll()).trimmed();
            hang.close();
            event.category = QStringLiteral("exit.hang");
            event.message = QStringLiteral("The session was ended from outside while the interface was not answering");
            if (!during.isEmpty()) {
                event.during = during.split(u',', Qt::SkipEmptyParts);
                event.message += QStringLiteral(" (during %1)").arg(event.during.value(0));
            }
        } else {
            event.category = QStringLiteral("exit");
            event.message = QStringLiteral("The session ended without closing: it was ended from outside, or crashed without a record");
        }
        AppLog::line(QStringLiteral("[report] an earlier session (%1) did not end by itself").arg(event.session));
        handle(event);
        QFile::remove(markerPath);
        QFile::remove(base + QStringLiteral(".hang"));
    }
}

void ErrorReporter::dropPending() {
    for (const QString& path : pendingFiles()) {
        QFile::remove(path);
    }
}

void ErrorReporter::flush() {
    if (!enabled() || pendingFiles().isEmpty()) {
        return;
    }
    switch (consent()) {
    case Consent::Declined: dropPending(); break;
    case Consent::Unasked: maybePrompt(); break;
    case Consent::Granted: sendNext(); break;
    }
}

bool ErrorReporter::dayAllowsOneMore() {
    const QString today = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd"));
    const QStringList stored =
        PreferencesManager::instance().getValue(Constants::PREF_ERROR_REPORTS_DAY).toString().split(u':');
    int count = stored.size() == 2 && stored.at(0) == today ? stored.at(1).toInt() : 0;
    if (count >= kMostPerDay) {
        return false;
    }
    PreferencesManager::instance().setValue(Constants::PREF_ERROR_REPORTS_DAY, today + QLatin1Char(':') + QString::number(count + 1));
    return true;
}

void ErrorReporter::sendNext() {
    if (m_sending || m_sent >= kMostPerSession || m_failures >= 2 || consent() != Consent::Granted) {
        return;
    }
    const QStringList pending = pendingFiles();
    if (pending.isEmpty()) {
        return;
    }
    const QUrl       url = endpoint();
    const QByteArray key = keyFor(url);
    if (key.isEmpty() || !dayAllowsOneMore()) {
        return;
    }
    const QString path = pending.first();
    QFile         file(path);
    QJsonObject   payload;
    if (file.open(QIODevice::ReadOnly)) {
        payload = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
    }
    if (payload.isEmpty()) {
        QFile::remove(path); // not a report (a file cut short): gone, and on to the next
        QTimer::singleShot(0, this, &ErrorReporter::sendNext);
        return;
    }
    // Which copy of PoseStudio says so: the install ping's random ID (no name, no hardware).
    payload.insert(QStringLiteral("install"), InstallPing::installId());
    payload.insert(QStringLiteral("sent"), QDateTime::currentSecsSinceEpoch());
    QByteArray body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    if (body.size() > kMostBodyBytes) {
        // The log is what is long: its end is kept, as far as the report has room.
        const QString log = payload.value(QStringLiteral("log")).toString();
        const qsizetype room = qMax<qsizetype>(0, log.size() - (body.size() - kMostBodyBytes) - 2000);
        payload.insert(QStringLiteral("log"), log.right(room));
        body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
        if (body.size() > kMostBodyBytes) {
            payload.remove(QStringLiteral("log"));
            body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
        }
    }
    const QByteArray signature = QMessageAuthenticationCode::hash(body, key, QCryptographicHash::Sha256).toHex();

    if (m_network == nullptr) {
        QNetworkProxyFactory::setUseSystemConfiguration(true); // as the install ping does
        m_network = new QNetworkAccessManager(this);
    }
    QNetworkRequest request{url};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("PoseStudio/%1").arg(QLatin1String(Constants::APP_VERSION)).toUtf8());
    request.setRawHeader(QByteArrayLiteral("X-PoseStudio-Signature"), signature);
    request.setTransferTimeout(kTransferTimeoutMs);

    m_sending = true;
    QNetworkReply* reply = m_network->post(request, body);
    connect(reply, &QNetworkReply::finished, this, [this, reply, path]() { onReplyFinished(reply, path); });
}

void ErrorReporter::onReplyFinished(QNetworkReply* reply, const QString& path) {
    m_sending = false;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() == QNetworkReply::NoError && status >= 200 && status < 300) {
        QFile::remove(path);
        ++m_sent;
        m_failures = 0;
        AppLog::line(QStringLiteral("[report] a report was delivered (HTTP %1)").arg(status));
    } else if (status >= 400 && status < 500) {
        // The server will never take this one: it is not tried again.
        QFile::remove(path);
        AppLog::line(QStringLiteral("[report] a report was refused (HTTP %1) and dropped").arg(status));
    } else {
        // Not now (no network, the server down): it stays queued for a later start.
        ++m_failures;
        AppLog::line(QStringLiteral("[report] a report was not delivered (%1); it stays queued").arg(reply->errorString()));
    }
    reply->deleteLater();
    QTimer::singleShot(500, this, &ErrorReporter::sendNext);
}

void ErrorReporter::maybePrompt() {
    if (m_promptOpen || m_askedThisSession || m_window.isNull()) {
        return;
    }
    if (RunMode::probing() && qEnvironmentVariableIsEmpty("POSESTUDIO_REPORT_PROMPT")) {
        return; // nothing comes up over a run that reads its frames
    }
    // Not over the boot splash, and not over another question: a moment later.
    if (!m_promptAllowed || QApplication::activeModalWidget() != nullptr) {
        m_flushTimer->start(kFlushDelayMs);
        return;
    }
    const QStringList pending = pendingFiles();
    if (pending.isEmpty()) {
        return;
    }
    // What would be sent, shown as it is: the first report waiting.
    QJsonObject first;
    QFile       file(pending.first());
    if (file.open(QIODevice::ReadOnly)) {
        first = QJsonDocument::fromJson(file.readAll()).object();
    }
    const QString kind = first.value(QStringLiteral("kind")).toString();
    const bool    earlier = kind == QLatin1String("crash") || kind == QLatin1String("unclean");

    auto* box = new QMessageBox(m_window);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setIcon(QMessageBox::Question);
    box->setWindowTitle(tr("Send Error Reports?"));
    box->setText(earlier ? tr("PoseStudio did not close properly the last time it ran.") : tr("PoseStudio ran into a problem."));
    box->setInformativeText(
        tr("May PoseStudio send an error report to its developers when something goes wrong? It helps them find "
           "and fix the fault.\n\n"
           "A report says what failed, which version of PoseStudio and of your operating system you use, what your "
           "processor, memory and graphics card are, and the last lines of PoseStudio's log. File and folder "
           "names, your name and your computer's are taken out, and nothing of your scene's content is sent. "
           "Show Details shows the report that is waiting.\n\n"
           "You can change your answer at any time in Preferences > General."));
    QString details = QString::fromUtf8(QJsonDocument(first).toJson(QJsonDocument::Indented));
    if (pending.size() > 1) {
        details += tr("\n(and %n more report(s) like it)", nullptr, static_cast<int>(pending.size() - 1));
    }
    box->setDetailedText(details);
    QPushButton* send = box->addButton(tr("Send Reports"), QMessageBox::YesRole);
    QPushButton* decline = box->addButton(tr("Don't Send"), QMessageBox::NoRole);
    QPushButton* later = box->addButton(tr("Not Now"), QMessageBox::RejectRole);
    send->setProperty("testId", QStringLiteral("report.send"));
    decline->setProperty("testId", QStringLiteral("report.decline"));
    later->setProperty("testId", QStringLiteral("report.later"));
    box->setDefaultButton(send);
    box->setEscapeButton(later);

    connect(box, &QMessageBox::finished, this, [this, box, send, decline]() {
        m_promptOpen = false;
        const QAbstractButton* clicked = box->clickedButton();
        if (clicked == send) {
            setConsent(true);
        } else if (clicked == decline) {
            setConsent(false);
        } // Not Now: the reports wait, and the question comes again another session.
    });
    m_promptOpen = true;
    m_askedThisSession = true;
    box->open(); // never exec(): this runs from a timer, and nothing may block there
}

QString ErrorReporter::exampleReport() {
    Event event;
    event.kind = Kind::Error;
    event.category = QStringLiteral("example");
    event.message = QStringLiteral("(what went wrong is said here)");
    event.when = QDateTime::currentSecsSinceEpoch();
    const QString fingerprint = fingerprintOf(event);
    QJsonObject   payload = payloadOf(event, fingerprint);
    const QString install = InstallPing::existingInstallId();
    payload.insert(QStringLiteral("install"), install.isEmpty() ? QStringLiteral("(a random ID, made when the first report is sent)") : install);
    return QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Indented));
}

bool ErrorReporter::openLogFolder() {
    const QString folder = AppLog::logDirectory();
    if (folder.isEmpty() || !QDir(folder).exists()) {
        return false;
    }
    if (RunMode::probing()) {
        qInfo("[log] the log folder: %s", qUtf8Printable(QDir::toNativeSeparators(folder)));
        return true; // nothing is opened over a run that reads its frames
    }
    return QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

void ErrorReporter::runTestLever() {
    const QString test = qEnvironmentVariable("POSESTUDIO_REPORT_TEST");
    if (test.isEmpty()) {
        return;
    }
    QTimer::singleShot(1500, this, [test]() {
        if (test == QLatin1String("error")) {
            report(Kind::Error, QStringLiteral("test"), QStringLiteral("A test error asked for by POSESTUDIO_REPORT_TEST"));
        } else if (test == QLatin1String("failure")) {
            // With a path of the user's in it, to see it taken out.
            report(Kind::Failure, QStringLiteral("test.import"),
                   QStringLiteral("A test failure: %1 could not be read")
                       .arg(QDir::toNativeSeparators(QDir::homePath() + QStringLiteral("/Documents/A Private Project/figure one.fbx"))));
        } else if (test == QLatin1String("critical")) {
            qCritical("[test] a critical message asked for by POSESTUDIO_REPORT_TEST");
        } else if (test == QLatin1String("hang")) {
            PerfLog::Scope scope("test.hang");
            QThread::sleep(static_cast<unsigned long>(kHangReportSeconds + 2));
        } else if (test == QLatin1String("crash") || test == QLatin1String("throw") || test == QLatin1String("abort")) {
            PerfLog::Scope scope("test.crash");
            DiagPlatform::crashOnPurpose(test == QLatin1String("crash") ? 0 : (test == QLatin1String("throw") ? 1 : 2));
        }
    });
}

// ---------------------------------------------------------------------------------------------
// The hang watchdog.
// ---------------------------------------------------------------------------------------------

void ErrorReporter::startWatchdog() {
    // Not in a run a script drives: it stalls the interface on purpose (a picture read back, a
    // render waited for) and nobody sits in front of it.
    if (!AppLog::active() || (RunMode::isolated() && qEnvironmentVariable("POSESTUDIO_REPORT_TEST") != QLatin1String("hang"))) {
        return;
    }
    m_hangStamp = AppLog::logDirectory() + QStringLiteral("/session-") + AppLog::sessionId() + QStringLiteral(".hang");
    m_beat.store(steadyMs());
    m_beatTimer = new QTimer(this);
    connect(m_beatTimer, &QTimer::timeout, this, [this]() { m_beat.store(steadyMs()); });
    m_beatTimer->start(500);
    m_watchThread = std::thread([this]() { watch(); });
}

void ErrorReporter::stopWatchdog() {
    {
        std::lock_guard<std::mutex> lock(m_watchMutex);
        m_watchStop = true;
    }
    m_watchWake.notify_all();
    if (m_watchThread.joinable()) {
        m_watchThread.join();
    }
}

void ErrorReporter::watch() {
    long long   lastLook = steadyMs();
    bool        silent = false;
    long long   silentSince = 0;
    int         reports = 0;
    QStringList during;

    std::unique_lock<std::mutex> lock(m_watchMutex);
    while (!m_watchStop) {
        m_watchWake.wait_for(lock, std::chrono::seconds(1));
        if (m_watchStop) {
            break;
        }
        const long long now = steadyMs();
        const long long slept = now - lastLook;
        lastLook = now;
        if (slept > 4000) {
            // This thread itself did not run: the computer slept, or a debugger held the
            // process. Nobody's hang — the count begins again.
            m_beat.store(now);
            silent = false;
            continue;
        }
        const long long beat = m_beat.load();
        const long long gap = now - beat;
        if (!silent && gap >= kHangNoteSeconds * 1000LL) {
            silent = true;
            silentSince = beat;
            during.clear();
            const char* operations[16];
            const int   count = PerfLog::activeOps(operations, 16);
            for (int i = 0; i < count; ++i) {
                during << QString::fromLatin1(operations[i]);
            }
            lock.unlock();
            AppLog::line(QStringLiteral("[hang] the interface has not answered for %1 s%2")
                             .arg(kHangNoteSeconds)
                             .arg(during.isEmpty() ? QString() : QStringLiteral(" (during %1)").arg(during.join(QStringLiteral(", ")))));
            QFile stamp(m_hangStamp);
            if (stamp.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                stamp.write(during.join(u',').toUtf8());
            }
            lock.lock();
        } else if (silent && gap < 2000) {
            silent = false;
            const long long seconds = (beat - silentSince) / 1000;
            lock.unlock();
            AppLog::line(QStringLiteral("[hang] the interface answered again after %1 s").arg(seconds));
            QFile::remove(m_hangStamp);
            if (seconds >= kHangReportSeconds && reports < kMostHangReports) {
                ++reports;
                // Which operation it was is the report's category: two hangs in two different
                // operations are two different problems.
                const QString category = during.isEmpty() ? QStringLiteral("hang") : QStringLiteral("hang.") + during.last();
                report(Kind::Slow, category, QStringLiteral("The interface did not answer for %1 s").arg(seconds),
                       during.isEmpty() ? QString() : QStringLiteral("during: ") + during.join(QStringLiteral(", ")));
            }
            lock.lock();
        }
    }
}
