// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file errorreporter.h
 * @brief ERROR REPORTS: what went wrong on a user's computer, sent to the project's server so
 *        that it can be fixed — with the user's leave, and with nothing of theirs in it.
 *
 * WHAT IS REPORTED (ErrorReporter::Kind):
 *   - Crash   — the session before this one ended in a crash (the crash file diagplatform.h's
 *               handlers wrote is read at the next start: a crashing process sends nothing);
 *   - Error   — something the application itself calls critical: a qCritical message (AppLog's
 *               hook), the graphics device lost, a render engine that failed;
 *   - Failure — something the user asked for did not work: a file that would not import, a
 *               project that would not open or save;
 *   - Slow    — the interface stopped answering for a quarter of a minute and came back (the
 *               hang watchdog);
 *   - Unclean — the session before this one neither closed nor crashed: it was ended from
 *               outside (the task manager, a power cut), perhaps while it hung.
 * Call ErrorReporter::report from ANY thread, at any time — before start() too (what comes
 * before is kept and handled when it starts).
 *
 * WHAT A REPORT HOLDS is decided in two places and nowhere else: systeminfo.h (the computer and
 * the session, as facts and numbers) and reportscrub.h (what is taken OUT of every text: paths,
 * the account's and the computer's names, e-mail addresses). The end of the session's log goes
 * with it, scrubbed. A report holds no file names, nothing of the scene, no memory dump.
 *
 * THE USER'S LEAVE (Consent): nothing is sent until the user has said yes — asked ONCE, the
 * first time there is something to send, in a prompt that shows the very report; the answer is
 * Preferences → General's "Send error reports" from then on. Until then, and after a no,
 * errors are written to the log and go nowhere. (Storing or reading information on a user's
 * device beyond what a service they asked for needs is a matter of consent in the EU and
 * elsewhere — a maintainer's reading, not legal advice; asking is right either way.)
 *
 * HOW IT IS SENT: one signed JSON POST a report to POSESTUDIO_REPORT_URL
 * (https://www.posestudio.io/report), HMAC-SHA256 in X-PoseStudio-Signature under the key the
 * install ping uses (POSESTUDIO_PING_KEY: compiled into tagged release builds only — a build
 * without it can send nothing and says so). A report is first written to
 * `<diagnostics>/reports` and removed when the server has taken it; one that could not be
 * delivered is tried again at a later start, for two weeks. One report an error a session
 * (ReportScrub::fingerprint), a dozen a session, forty a day.
 *
 * Levers: POSESTUDIO_NO_REPORTS=1 (nothing is queued or sent); POSESTUDIO_REPORT_URL=<url>
 * (another endpoint; in a build with no key a LOCAL one — http://127.0.0.1:… — is signed with
 * the test key, which is how tools/errors/mock_server.py tests the whole path);
 * POSESTUDIO_REPORT_CONSENT=1|0 (the answer, for a run that reads no stored preference);
 * POSESTUDIO_REPORT_TEST=error|failure|critical|crash|throw|abort|hang (makes one, a few
 * seconds after the start). A scripted or probing run reports only where POSESTUDIO_REPORT_URL
 * is set for it.
 *
 * The server's half is server/errors/ (report.php receives, errors.php shows); the developer's
 * reader is tools/errors/errors.py.
 */

#ifndef POSESTUDIO_ERRORREPORTER_H
#define POSESTUDIO_ERRORREPORTER_H

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;
class QWidget;

class ErrorReporter : public QObject {
    Q_OBJECT

public:
    enum class Kind { Crash, Error, Failure, Slow, Unclean };
    enum class Consent { Unasked, Granted, Declined };

    /// Makes every CRITICAL message of the log a report (AppLog's hook). Right after
    /// AppLog::start(): what is reported before start() is kept for it.
    static void attachToLog();

    /// The application gives up before its window exists (the database would not open): what
    /// was reported so far is written to the queue as it is, for a later start to send.
    static void saveEarly();

    /// Starts the reporter, owned by @p mainWindow (which also parents the prompt). After the
    /// window is shown. Reads what the sessions before left behind a moment later.
    static void start(QWidget* mainWindow);

    /// Reports something that went wrong. Thread-safe; cheap. @p category: a short word for the
    /// part of the application ("import.fbx", "vulkan", "project.open"); @p message: what
    /// happened, WITHOUT any file's name; @p detail: more of the same, a few lines at most.
    static void report(Kind kind, const QString& category, const QString& message, const QString& detail = QString());

    /// The boot splash is gone (or there was none): a prompt may be raised from now on.
    static void allowPrompt();

    /// Whether this build can send at all (it carries the key, or a test endpoint is named).
    static bool canSend();
    static Consent consent();
    static void setConsent(bool granted);

    /// A report as it would be sent now, for the preferences page's "what is sent": the
    /// computer and the session as they are, with a sample message.
    static QString exampleReport();

    /// Opens the folder the session logs are in, in the system's file manager (Help → Open
    /// Log Folder, Preferences → General). False where there is none (POSESTUDIO_NO_LOG) or it
    /// could not be opened; a probing run only logs the folder.
    static bool openLogFolder();

    /// Ends the hang watchdog's thread. Before the application object goes.
    static void shutdown();

    ~ErrorReporter() override;

private:
    struct Event {
        Kind        kind = Kind::Error;
        QString     category;
        QString     message;
        QString     detail;
        QStringList during;      ///< the operations that were running
        qint64      when = 0;    ///< seconds since 1970
        // A report of an EARLIER session carries these of that session:
        QString     session;
        QString     version;
        QString     installKind;
        QStringList stack;
        QString     logTail;
        bool        earlier = false;
    };

    explicit ErrorReporter(QWidget* mainWindow);

    void handle(const Event& event);
    void readEarlierSessions();
    static QJsonObject payloadOf(const Event& event, const QString& fingerprint);
    static QString fingerprintOf(Event& event);
    static Event crashEventOf(const QString& crashPath);
    static void queue(const QJsonObject& payload, const QString& fingerprint);
    static QString reportDirectory();
    static std::vector<Event>& stash();
    void flush();
    void sendNext();
    void onReplyFinished(QNetworkReply* reply, const QString& path);
    void maybePrompt();
    static QStringList pendingFiles();
    void dropPending();
    bool dayAllowsOneMore();
    void runTestLever();

    // The hang watchdog (its own thread; see the .cpp).
    void startWatchdog();
    void stopWatchdog();
    void watch();

    static bool enabled();

    QPointer<QWidget>      m_window;
    QNetworkAccessManager* m_network = nullptr;
    QTimer*                m_flushTimer = nullptr;
    QTimer*                m_beatTimer = nullptr;
    QSet<QString>          m_seen;       ///< the fingerprints reported this session
    int                    m_repeats = 0; ///< reports left out as repeats
    int                    m_sent = 0;
    int                    m_failures = 0; ///< deliveries that failed in a row
    bool                   m_sending = false;
    bool                   m_promptAllowed = false;
    bool                   m_promptOpen = false;
    bool                   m_askedThisSession = false;

    std::thread              m_watchThread;
    std::mutex               m_watchMutex;
    std::condition_variable  m_watchWake;
    bool                     m_watchStop = false;
    std::atomic<long long>   m_beat{0}; ///< when the GUI thread last answered (steady ms)
    QString                  m_hangStamp;
};

#endif // POSESTUDIO_ERRORREPORTER_H
