// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhanceprober.h
 * @brief Asks the AI Enhance helper what model files are: one helper of its own, a `probe` a
 *        file, in the background.
 *
 * The user's model folders can hold anything — checkpoints, LoRAs, text encoders, files of
 * another tool — and only the helper reads them (engines/enhance/modelfile.h and the runtime's
 * own family detection). EnhanceProber starts a helper of its own (never the one a pass runs in:
 * a probe must not unload a model), asks it about each file in turn and reports each answer as
 * it comes (probed). A file the helper is not done with in `fileTimeoutMs`, that the helper
 * dies reading, or whose answer cannot be read is reported as no model, with that reason and
 * marked UNFINISHED (the store does not cache such a reading), and a new helper reads the rest; a
 * helper that cannot be started ends the whole batch (finished, with the problem). When the
 * batch is done the helper is asked to quit.
 *
 * Signals are never emitted from inside a call. QtCore only. GUI thread.
 */

#ifndef POSESTUDIO_ENHANCEPROBER_H
#define POSESTUDIO_ENHANCEPROBER_H

#include "enhancehelperprocess.h"
#include "enhancemodelstore.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

namespace pose {

class EnhanceProber final : public QObject {
    Q_OBJECT

public:
    explicit EnhanceProber(QObject* parent = nullptr);
    ~EnhanceProber() override;

    /// The helper program asked (LocalEnhanceBackend::helperPath() until set).
    void setProgram(const QString& program) { m_program = program; }
    /// How long one file may take (default 60 s: a whole checkpoint is read in well under one).
    void setFileTimeoutMs(int ms);
    /// How long a starting helper may take to say `ready` (default 60 s).
    void setStartTimeoutMs(int ms);

    /// Reads @p files in turn. A batch in flight is dropped (its helper killed).
    void start(const QStringList& files);
    /// Drops the batch in flight: its helper is killed and nothing more is reported.
    void cancel();
    bool busy() const { return m_busy; }
    /// Whether the batch in flight still has every one of @p files to read (asked again, it is
    /// left to go on rather than started over: EnhanceService::refresh).
    bool covers(const QStringList& files) const;

    /// How many helpers have been started (for the tests).
    int helperStarts() const { return m_starts; }

signals:
    /// The helper started listed its devices (at `ready`): the service keeps the newest list.
    void devicesRead(const QVector<pose::EnhanceDevice>& devices);
    /// What @p file is.
    void probed(const QString& file, const pose::EnhanceProbeResult& result);
    /// The batch is over: every file reported, or — @p problem not empty — the helper could not
    /// be started and the files not reported are unread.
    void finished(const QString& problem);

private:
    void launch();
    void next();
    void handleEvent(const nlohmann::json& event); ///< readEvent, with an unreadable answer reported and passed
    void readEvent(const nlohmann::json& event);
    void helperEnded(const QString& why);
    void fileTimedOut();
    void report(const EnhanceProbeResult& result);
    void finish(const QString& problem);

    EnhanceHelperProcess m_helper;
    QString m_program;
    QStringList m_files;
    int m_index = 0;
    int m_batch = 0;         ///< which start() the batch in flight is (a stale step checks it)
    bool m_busy = false;
    bool m_ready = false;
    qint64 m_waitingId = 0;
    qint64 m_nextId = 1;
    int m_failedStarts = 0;  ///< helpers in a row that ended before reading a file
    int m_starts = 0;
    QTimer m_fileTimer;
    QTimer m_startTimer;
};

} // namespace pose

#endif // POSESTUDIO_ENHANCEPROBER_H
