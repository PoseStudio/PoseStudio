// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file localenhancebackend.h
 * @brief The AI Enhance pass made on this machine, by the helper process PoseStudioEnhance.
 *
 * The helper (engines/enhance/) is started on the first job and KEPT between jobs, so that its
 * model stays loaded: a second pass with the same model only runs. It speaks the protocol of
 * enhanceprotocol.h over its standard input and output; its standard error is log text, of which
 * the last lines are kept for a failure's message and passed on to the application's log
 * (`[enhance]`).
 *
 * WHAT ENDS IT: cancel() kills it (the runtime has no cancel the helper could act on between two
 * of a model's operations, and a killed process gives its graphics memory back at once); so does
 * a job started while one runs. shutDown() asks it to quit — the application does that when a
 * Cycles render starts (Milestone 3), at exit, and by itself after `idleQuitMs` with nothing to
 * do. A helper that dies on its own — a crash, an abort in the runtime — fails the job in flight
 * with a message that says so and quotes its last log lines; the next job starts a new one.
 *
 * THE CARD (enhancememory.h): at `ready` the helper lists its devices (devices(), devicesRead());
 * a `load` of a model whose whole peak does not fit its device's free memory is CAPPED to what
 * it has (`maxVramGiB`: the same picture, a little slower) unless the job names a cap of its own
 * or setFitToCard(false); lastFit() says what the last load was given. A runtime that refuses
 * for want of memory fails the job with a message that says so and what to do.
 *
 * WHICH HELPER: POSESTUDIO_ENHANCE_HELPER names a program to run instead (the tests' stand-in,
 * tools/enhance/fakehelper.cpp; a developer's own build); else
 * `<application folder>/engines/enhance/PoseStudioEnhance[.exe]`. Absent — a build made without
 * the engine — a job fails with "This copy of PoseStudio has no AI Enhance engine."
 *
 * QtCore only. GUI thread.
 */

#ifndef POSESTUDIO_LOCALENHANCEBACKEND_H
#define POSESTUDIO_LOCALENHANCEBACKEND_H

#include "enhancebackend.h"
#include "enhancehelperprocess.h"
#include "enhancememory.h"

#include <QString>
#include <QStringList>
#include <QTimer>

namespace pose {

class LocalEnhanceBackend final : public EnhanceBackend {
    Q_OBJECT

public:
    explicit LocalEnhanceBackend(QObject* parent = nullptr);
    ~LocalEnhanceBackend() override;

    void start(const EnhanceJob& job) override;
    void cancel() override;
    bool busy() const override;

    /// The helper program jobs are run by (see the file comment).
    static QString helperPath();
    /// Whether the helper program is there.
    static bool present();

    /// Asks an idle helper to quit, and waits a moment for it — its card memory is free when this
    /// returns — unless @p wait is false (the idle timer's: nothing needs it gone at once); a
    /// busy one is killed (its job says nothing more). The next job starts a new one.
    void shutDown(bool wait = true);

    /// How long an idle helper is kept before it is asked to quit (default five minutes).
    void setIdleQuitMs(int ms);
    /// How long a starting helper may take to say `ready` before it is given up (default 60 s).
    void setStartTimeoutMs(int ms);
    /// Whether a load is fitted to its device's free memory (THE CARD; default on).
    void setFitToCard(bool on) { m_fitToCard = on; }

    /// The devices the running (or last) helper listed at `ready`; empty before any.
    const QVector<EnhanceDevice>& devices() const { return m_devices; }
    /// Whether a model is loaded — an idle helper holding it — and which (its job's model, as asked).
    bool loadedModel(EnhanceModel* model = nullptr) const;
    /// How the last load was fitted to its device (THE CARD): its plan, cap included.
    const EnhanceMemoryPlan& lastFit() const { return m_lastFit; }

signals:
    /// A starting helper listed its devices (at `ready`).
    void devicesRead(const QVector<EnhanceDevice>& devices);

public:

    // What the tests read.
    /// How many helper processes have been started.
    int helperStarts() const { return m_starts; }
    /// How many models have been loaded (a job with the model already loaded loads none).
    int modelLoads() const { return m_loads; }
    /// The running helper's process id, 0 when none runs.
    qint64 helperProcessId() const;

private:
    enum class State { Stopped, Starting, Idle, Loading, Running };

    void launch();
    void proceed();
    void sendLoad();
    void sendRun();
    void handleEvent(const nlohmann::json& event); ///< readEvent, with an unreadable answer ending the job
    void readEvent(const nlohmann::json& event);
    void helperEnded(const QString& why);
    void fail(const QString& message);
    void failLater(const QString& message);
    void killHelper();

    EnhanceHelperProcess m_helper;
    State m_state = State::Stopped;
    bool m_hasJob = false;
    EnhanceJob m_job;
    bool m_modelLoaded = false;
    EnhanceModel m_loaded;
    qint64 m_waitingId = 0;
    qint64 m_nextId = 1;
    QTimer m_idleTimer;
    QTimer m_startTimer;
    int m_starts = 0;
    int m_loads = 0;
    bool m_fitToCard = true;
    QVector<EnhanceDevice> m_devices;
    EnhanceMemoryPlan m_lastFit;
};

} // namespace pose

#endif // POSESTUDIO_LOCALENHANCEBACKEND_H
