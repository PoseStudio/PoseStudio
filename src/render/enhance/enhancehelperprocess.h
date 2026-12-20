// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancehelperprocess.h
 * @brief One running AI Enhance helper (engines/enhance/), spoken to in the protocol of
 *        enhanceprotocol.h: the process, its lines, its log.
 *
 * What LocalEnhanceBackend (a pass) and EnhanceProber (what a model file is) both need of a
 * helper: start it, send it a command, be handed each event it writes as JSON, keep the last
 * lines of its log (standard error, also passed on to the application's log as `[enhance]`),
 * and be told when it ends on its own — with a reason a person can read ("exit code 3", "it
 * crashed"). kill() and quit() end it without that telling: the one who ends a helper knows why.
 *
 * Not a QObject: the owner hands it two functions. The process is a child of @p owner, so its
 * signals are handled on the owner's thread. QtCore only.
 */

#ifndef POSESTUDIO_ENHANCEHELPERPROCESS_H
#define POSESTUDIO_ENHANCEHELPERPROCESS_H

#include "enhancebackend.h"

#include <nlohmann/json.hpp>

#include <QByteArray>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <functional>

namespace pose {

class EnhanceHelperProcess {
public:
    /// Called with each event the helper writes, in order.
    using EventHandler = std::function<void(const nlohmann::json& event)>;
    /// Called once when the helper ends ON ITS OWN (not after kill() or quit()), with why.
    using EndHandler = std::function<void(const QString& why)>;

    EnhanceHelperProcess(QObject* owner, EventHandler onEvent, EndHandler onEnd);
    ~EnhanceHelperProcess();
    EnhanceHelperProcess(const EnhanceHelperProcess&) = delete;
    EnhanceHelperProcess& operator=(const EnhanceHelperProcess&) = delete;

    /// Starts @p program. False, with @p error, when there is no such file; a program that is
    /// there and will not run ends at once, through the end handler.
    bool launch(const QString& program, QString* error);
    /// Sends one command line.
    void send(const nlohmann::json& command);
    /// Ends the helper at once (the end handler is not called).
    void kill();
    /// Asks the helper to quit and waits up to @p waitMs for it, then kills it (the end handler
    /// is not called).
    void quit(int waitMs = 3000);
    /// Asks the helper to quit and returns AT ONCE (the end handler is not called): it goes in
    /// its own time — a fifth of a second with a model on the card, which quit() spends waiting on
    /// the caller's thread — and is killed if it has not gone after @p killAfterMs. For a helper
    /// nothing waits to see gone; one whose card memory the next thing needs is quit().
    void quitLater(int killAfterMs = 5000);

    bool running() const { return m_process != nullptr; }
    qint64 processId() const { return m_process != nullptr ? m_process->processId() : 0; }
    /// @p message with the helper's last few log lines after it, for a failure's message.
    QString withLog(const QString& message) const;

    /// Whether a `ready` event is from a helper that speaks this application's protocol. When
    /// not, @p problem says so for a person (the helper's folder and both versions).
    static bool readyIsCompatible(const nlohmann::json& ready, const QString& program, QString* problem);
    /// The devices a `ready` event lists (enhanceprotocol.h); an entry that is not an object with
    /// a name is passed over, a missing memory reads 0.
    static QVector<EnhanceDevice> devicesOf(const nlohmann::json& ready);

private:
    void readEvents();
    void readLog();
    void ended(const QString& why);
    void release();

    QObject* m_owner = nullptr;
    EventHandler m_onEvent;
    EndHandler m_onEnd;
    QProcess* m_process = nullptr;
    int m_launches = 0; ///< counts launch(): what a queued call of an earlier launch is told by
    QByteArray m_outBuffer;
    QByteArray m_errBuffer;
    QStringList m_logTail;
};

} // namespace pose

#endif // POSESTUDIO_ENHANCEHELPERPROCESS_H
