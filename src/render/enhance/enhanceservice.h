// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file enhanceservice.h
 * @brief The AI Enhance pass as the application has it: ONE model store, ONE helper, ONE
 *        downloader for the process, shared by every render session that enhances.
 *
 * WHAT IT HOLDS (each made on first use):
 *  - the MODEL STORE (enhancemodelstore.h) over the folders the provider names — the shipped
 *    descriptions, the standard folder, the user's folders — and the CHOICES it gives, read again
 *    by refresh(): a background pass whose unprobed user files are read by a prober of their own
 *    (enhanceprober.h; never the pass's helper: a probe must not unload a model), the results
 *    cached (the store writes nothing in an isolated run);
 *  - the PASS'S BACKEND (LocalEnhanceBackend): one helper process, which keeps its model between
 *    jobs. One job at a time, and every job has an OWNER — the stage that asked (enhancestage.h).
 *    A job started for another owner ends the one in flight, whose owner is told
 *    (interrupted()); the backend's own signals are passed on to the owner of the job in flight
 *    and to nobody else;
 *  - the DOWNLOADER (enhancedownloader.h) of a standard model's files, started only when the user
 *    asks (the Render window's first-use dialog) and never in an isolated run.
 *
 * THE CARD. A Cycles render and the pass share the graphics card, and each wants most of it
 * (the standard model holds 5 GB over its idle helper). releaseCard() — called whenever a final
 * render starts (RenderSession::start) — ends the job in flight (its owner told) and asks the
 * helper to quit, which frees everything the helper held; the next job starts a helper again
 * and loads the model again (7-8 s on the development machine). Only on a call: an application
 * that never enhances never starts a helper.
 *
 * WHERE THE FOLDERS COME FROM. The application's provider (setFoldersProvider, main.cpp: the
 * models folder Preferences > Assets names, or the default) or, unset — the check tools — the
 * defaults. A scripted run reads the models folder POSESTUDIO_ENHANCE_MODELS_DIR names (else the
 * default) and the folders POSESTUDIO_ENHANCE_USER_DIRS adds (separated by ';'), never the
 * preference: what a test reads must not depend on how the machine is set up.
 *
 * GUI thread only. QtCore and Qt Network.
 */

#ifndef POSESTUDIO_ENHANCESERVICE_H
#define POSESTUDIO_ENHANCESERVICE_H

#include "enhancebackend.h"
#include "enhancemodelstore.h"

#include <QObject>
#include <QPair>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <memory>

namespace pose {

class EnhanceDownloader;
class EnhanceProber;
class LocalEnhanceBackend;

class EnhanceService final : public QObject {
    Q_OBJECT

public:
    /// The process's service, made on first use (and destroyed at the application's
    /// aboutToQuit, with its helper: a QProcess must not outlive the event loop).
    static EnhanceService* instance();
    /// The service if it has been made, else null — for the callers that must not make one (a
    /// render that starts in an application that never enhanced).
    static EnhanceService* existing();

    /// Whether this copy of PoseStudio has the enhance helper (LocalEnhanceBackend::present()).
    static bool helperPresent();

    using FoldersProvider = std::function<EnhanceModelStore::Folders()>;
    /// What folders the store reads (see the file comment). Read at the next refresh().
    static void setFoldersProvider(FoldersProvider provider);
    /// The application's folders: the store's defaults over THE MODELS FOLDER Preferences names
    /// (configuredModelsFolder(); none = the default); in an isolated run the levers' folders
    /// alone. Also makes the models folder if it is not there (not in an isolated run).
    static EnhanceModelStore::Folders applicationFolders();
    /// The models folder Preferences > Assets names ("" = the default).
    static QString configuredModelsFolder();
    /// The models folder the store reads now (the model list's "Open Folder"): the store's
    /// Folders::standard.
    QString modelsFolder() const { return m_store->folders().standard; }
    /// The LoRAs folder the store reads now (the LoRA group's "Open LoRAs Folder").
    QString lorasFolder() const { return m_store->folders().loras; }

    // ---- the models -----------------------------------------------------------------------

    /// Reads the folders again and starts probing the files the cache does not know.
    /// choicesChanged() is emitted now (the store as read) and again when the probing ends.
    void refresh();
    /// Whether a refresh's probing is still in flight.
    bool probing() const;
    /// Whether the store has been read at least once.
    bool read() const { return m_read; }
    const EnhanceModelStore& store() const { return *m_store; }
    /// The models the picker lists (the last refresh's; the first call reads the store).
    const QVector<EnhanceModelChoice>& choices();
    /// The choice of that key, or null.
    const EnhanceModelChoice* choice(const QString& key);
    /// @p preferred if it is listed, else the first standard model that can run, else the first
    /// model that can run, else the first standard model, else "" (nothing listed).
    QString pickChoice(const QString& preferred);

    // ---- the LoRAs ------------------------------------------------------------------------

    /// The LoRAs the pickers list (the last refresh's: enhancemodelstore.h's THE LORAS).
    const QVector<EnhanceLoraChoice>& loras();
    /// The LoRA of that key (its file's clean path), or null.
    const EnhanceLoraChoice* lora(const QString& key);
    /// Whether the LoRA @p loraKey fits the model @p modelKey (an unknown LoRA or model: Unknown,
    /// with the reason).
    EnhanceLoraFit loraFit(const QString& loraKey, const QString& modelKey);
    /// What a run with the model @p modelKey applies of the LoRAs @p wanted (each a key and a weight
    /// in percent; an empty key is an empty slot): every LoRA that is there and does not fit
    /// another model, at its weight / 100. The others go to @p leftOut, each "<name>: <why>".
    QVector<EnhanceJobLora> lorasFor(const QString& modelKey, const QVector<QPair<QString, int>>& wanted,
                                     QStringList* leftOut = nullptr);

    // ---- the pass -------------------------------------------------------------------------

    /// Starts @p job for @p owner. A job in flight for another owner is ended first and its owner
    /// told (interrupted()).
    void run(QObject* owner, const EnhanceJob& job);
    /// Ends @p owner's job, if it has one in flight. Nothing is emitted for it.
    void cancel(QObject* owner);
    /// Whether @p owner's job is in flight.
    bool runningFor(QObject* owner) const;
    /// See THE CARD in the file comment: the job in flight ended (its owner told) and the
    /// helper asked to quit.
    void releaseCard(const QString& why);

    // ---- the standard models' files ------------------------------------------------------

    /// Downloads @p manifestId's missing files into the standard folder. False (and @p error)
    /// when it cannot start: an isolated run, an unknown model, a download already running.
    bool download(const QString& manifestId, QString* error = nullptr);
    /// Stops the download in flight; what has arrived is kept (the next one goes on from it).
    void cancelDownload();
    /// The downloader (made on first use): its progress(), verifying(), finished() and failed().
    EnhanceDownloader* downloader();
    /// The model the download in flight is of ("" = none).
    QString downloading() const { return m_downloading; }

signals:
    /// The choices may have changed (a refresh, a probe, a download).
    void choicesChanged();
    /// The job of @p owner: how far it is.
    void progress(QObject* owner, const QString& stage, int step, int steps);
    void finished(QObject* owner, const QString& output, int width, int height, double seconds);
    void failed(QObject* owner, const QString& message);
    /// @p owner's job was ended by something else: another owner's job, a final render.
    void interrupted(QObject* owner, const QString& why);

private:
    EnhanceService();
    ~EnhanceService() override;

    LocalEnhanceBackend* backend();
    void readStore();
    /// A job has ended: a probe batch stopped for it goes on (refresh()).
    void jobEnded();

    std::unique_ptr<EnhanceModelStore> m_store;
    QVector<EnhanceModelChoice> m_choices;
    QVector<EnhanceLoraChoice> m_loras;
    bool m_read = false;
    LocalEnhanceBackend* m_backend = nullptr; // (children: destroyed with the service)
    EnhanceProber* m_prober = nullptr;
    EnhanceDownloader* m_downloader = nullptr;
    QPointer<QObject> m_owner; // whose job is in flight (null: none)
    bool m_probeHeld = false;  // a probe batch was stopped for a job: it goes on when the job ends
    QString m_downloading;
};

} // namespace pose

#endif // POSESTUDIO_ENHANCESERVICE_H
