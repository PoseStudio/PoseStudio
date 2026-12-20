// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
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
 * THE CARD. A Cycles render and the pass share the graphics card (the standard model holds 5 GB
 * over its idle helper, and a pass 2.5 GB more at its peak: enhancememory.h). makeRoomForRender()
 * — called whenever a final render starts (RenderSession::start, a Cartoon render) — ends the job
 * in flight (its owner told) and, unless the idle helper's model may stay (setKeepLoaded, and it
 * takes no more than kKeepShare of its card), asks the helper to quit, which frees everything it
 * held; the next job then starts a helper and loads the model again (3-8 s). releaseCard() always
 * frees it (the tests' way to start a fresh helper). Only on a call: an application that never
 * enhances never starts a helper.
 *
 * THE DEVICES (enhancememory.h): every helper lists them when it starts — the pass's, the
 * prober's, or one readDevices() starts for no other reason (the Render window's Device list,
 * before any pass) — and the newest list is kept (devices(), devicesChanged()). memoryPlan()
 * says how a model fits its device; the pass's backend fits a load to the card by itself.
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
#include "enhancememory.h"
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
class EnhanceHelperProcess;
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
    /// See THE CARD: a final render is starting. The job in flight is ended (its owner told); an
    /// idle helper keeps its model where setKeepLoaded allows and it takes no more than kKeepShare
    /// of its device, else it is asked to quit. Returns whether a model was kept loaded.
    bool makeRoomForRender(const QString& why);
    /// Whether an idle helper's model stays loaded through a render where it fits (default on).
    void setKeepLoaded(bool keep) { m_keepLoaded = keep; }
    bool keepsLoaded() const { return m_keepLoaded; }
    /// Whether the pass's helper holds a model now (idle), and which.
    bool modelLoaded(EnhanceModel* model = nullptr) const;
    /// The pass's helper's process id, 0 while none runs (the Performance tab reads the process by it).
    qint64 helperProcessId() const;

    // ---- the devices (enhancememory.h) --------------------------------------------------------

    /// The newest list of devices a helper gave (see THE DEVICES); empty until one has.
    const QVector<EnhanceDevice>& devices() const { return m_devices; }
    /// Starts a helper only to read the devices, when no helper has listed them yet: it says
    /// `ready` and is asked to quit. Nothing when the list is known, one is being read, a pass
    /// runs, or there is no helper.
    void readDevices();
    /// How a pass of @p model at @p maxPixels fits its device among devices() — the model the
    /// pass's helper holds there counted as free (a load replaces it).
    EnhanceMemoryPlan memoryPlan(const EnhanceModel& model, qint64 maxPixels) const;
    /// How the pass's last load was fitted to its device (Unknown before any).
    EnhanceMemoryPlan lastFit() const;

    // ---- the standard models' files ------------------------------------------------------

    /// Downloads @p manifestId's missing files into the standard folder. False (and @p error)
    /// when it cannot start: an isolated run, an unknown model, a download already running.
    bool download(const QString& manifestId, QString* error = nullptr);
    /// Stops the download in flight; what has arrived is kept (the next one goes on from it).
    void cancelDownload();
    /// The downloader (made on first use): its progress(), verifying(), finished() and failed().
    EnhanceDownloader* downloader();

signals:
    /// The choices may have changed (a refresh, a probe, a download).
    void choicesChanged();
    /// The job of @p owner: how far it is.
    void progress(QObject* owner, const QString& stage, int step, int steps);
    void finished(QObject* owner, const QString& output, int width, int height, double seconds);
    void failed(QObject* owner, const QString& message);
    /// @p owner's job was ended by something else: another owner's job, a final render.
    void interrupted(QObject* owner, const QString& why);
    /// devices() changed (a helper listed them).
    void devicesChanged();

private:
    EnhanceService();
    ~EnhanceService() override;

    LocalEnhanceBackend* backend();
    void readStore();
    /// A job has ended: a probe batch stopped for it goes on (refresh()).
    void jobEnded();
    /// A helper listed its devices: kept, and said when they differ.
    void takeDevices(const QVector<EnhanceDevice>& devices);

    std::unique_ptr<EnhanceModelStore> m_store;
    QVector<EnhanceModelChoice> m_choices;
    QVector<EnhanceLoraChoice> m_loras;
    bool m_read = false;
    LocalEnhanceBackend* m_backend = nullptr; // (children: destroyed with the service)
    EnhanceProber* m_prober = nullptr;
    EnhanceDownloader* m_downloader = nullptr;
    QPointer<QObject> m_owner; // whose job is in flight (null: none)
    bool m_probeHeld = false;  // a probe batch was stopped for a job: it goes on when the job ends
    QVector<EnhanceDevice> m_devices;
    std::unique_ptr<EnhanceHelperProcess> m_deviceReader; // (readDevices: a helper only to list them)
    bool m_keepLoaded = true;
};

} // namespace pose

#endif // POSESTUDIO_ENHANCESERVICE_H
