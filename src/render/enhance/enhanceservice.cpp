// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file enhanceservice.cpp
 * @brief The process's AI Enhance service (enhanceservice.h): the store, the shared helper and
 *        whose job it runs, the downloader. applicationFolders() is enhanceservice_app.cpp's.
 */

#include "enhanceservice.h"

#include "enhancedownloader.h"
#include "enhancehelperprocess.h"
#include "enhanceprober.h"
#include "enhanceprotocol.h"
#include "localenhancebackend.h"
#include "pathrules.h"
#include "runmode.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QTimer>

#include <algorithm>

namespace pose {

namespace {

EnhanceService* g_service = nullptr;
bool g_serviceEnded = false; // (after aboutToQuit: no second one is made)
EnhanceService::FoldersProvider g_provider;

} // namespace

EnhanceService* EnhanceService::instance() {
    if (g_service == nullptr && !g_serviceEnded) {
        g_service = new EnhanceService();
        if (QCoreApplication* app = QCoreApplication::instance()) {
            // Destroyed while the event loop still runs: the helper is a QProcess, and the prober's
            // and the downloader's work is signalled through the loop.
            QObject::connect(app, &QCoreApplication::aboutToQuit, app, []() {
                delete g_service;
                g_service = nullptr;
                g_serviceEnded = true;
            });
        }
    }
    return g_service;
}

EnhanceService* EnhanceService::existing() {
    return g_service;
}

bool EnhanceService::helperPresent() {
    return LocalEnhanceBackend::present();
}

void EnhanceService::setFoldersProvider(FoldersProvider provider) {
    g_provider = std::move(provider);
}

EnhanceService::EnhanceService() {
    readStore();
}

EnhanceService::~EnhanceService() {
    if (m_backend != nullptr) {
        m_backend->shutDown();
    }
    if (m_prober != nullptr) {
        m_prober->cancel();
    }
    if (m_downloader != nullptr) {
        m_downloader->cancel();
    }
}

void EnhanceService::readStore() {
    EnhanceModelStore::Folders folders =
        g_provider ? g_provider() : EnhanceModelStore::defaultFolders(QString());
    if (!m_store || m_store->folders().manifests != folders.manifests || m_store->folders().standard != folders.standard ||
        m_store->folders().user != folders.user || m_store->folders().probeCache != folders.probeCache) {
        m_store = std::make_unique<EnhanceModelStore>(std::move(folders));
    }
    m_store->refresh();
    // A standard model downloaded before the folder was laid out as ComfyUI's lies at its top: it
    // is moved into the folders of its parts (never in an isolated run: the store moves nothing).
    QStringList moved;
    QStringList notMoved;
    if (m_store->moveStandardFilesIntoPlace(&moved, &notMoved) > 0) {
        for (const QString& file : moved) {
            qInfo().noquote() << "[enhance] moved into place:" << QDir::toNativeSeparators(file);
        }
        m_store->refresh();
    }
    for (const QString& problem : notMoved) {
        qInfo().noquote() << "[enhance]" << problem;
    }
    for (const QString& problem : m_store->problems()) {
        qInfo().noquote() << "[enhance]" << problem;
    }
    m_choices = m_store->choices();
    m_loras = m_store->loras();
    m_read = true;
}

void EnhanceService::refresh() {
    readStore();
    emit choicesChanged();
    const QStringList unknown = m_store->unprobedFiles();
    if (unknown.isEmpty() || !helperPresent()) {
        return;
    }
    if (m_backend != nullptr && m_backend->busy()) {
        // (A pass is running: no second helper on the card. Read when its job has ended: jobEnded.)
        m_probeHeld = true;
        return;
    }
    if (m_prober == nullptr) {
        m_prober = new EnhanceProber(this);
        connect(m_prober, &EnhanceProber::probed, this,
                [this](const QString& file, const EnhanceProbeResult& result) { m_store->setProbeResult(file, result); });
        connect(m_prober, &EnhanceProber::devicesRead, this, &EnhanceService::takeDevices);
        connect(m_prober, &EnhanceProber::finished, this, [this](const QString& problem) {
            if (!problem.isEmpty()) {
                qInfo().noquote() << "[enhance] reading the model files:" << problem;
            }
            QString error;
            if (!m_store->saveProbeCache(&error) && !error.isEmpty()) {
                qInfo().noquote() << "[enhance] the model list's cache:" << error;
            }
            m_choices = m_store->choices();
            m_loras = m_store->loras();
            emit choicesChanged();
        });
    }
    if (m_prober->covers(unknown)) {
        return; // (asked again while it reads them — the Model picker opened twice: it goes on)
    }
    m_prober->start(unknown);
}

bool EnhanceService::probing() const {
    return m_prober != nullptr && m_prober->busy();
}

const QVector<EnhanceModelChoice>& EnhanceService::choices() {
    if (!m_read) {
        readStore();
    }
    return m_choices;
}

const EnhanceModelChoice* EnhanceService::choice(const QString& key) {
    for (const EnhanceModelChoice& c : choices()) {
        if (c.key == key) {
            return &c;
        }
    }
    return nullptr;
}

QString EnhanceService::pickChoice(const QString& preferred) {
    const QVector<EnhanceModelChoice>& all = choices();
    if (!preferred.isEmpty() && choice(preferred) != nullptr) {
        return preferred;
    }
    const auto first = [&](auto test) -> QString {
        for (const EnhanceModelChoice& c : all) {
            if (test(c)) {
                return c.key;
            }
        }
        return QString();
    };
    QString key = first([](const EnhanceModelChoice& c) { return c.standard && c.ready; });
    if (key.isEmpty()) {
        key = first([](const EnhanceModelChoice& c) { return c.ready; });
    }
    if (key.isEmpty()) {
        key = first([](const EnhanceModelChoice& c) { return c.standard; });
    }
    if (key.isEmpty() && !all.isEmpty()) {
        key = all.front().key;
    }
    return key;
}

const QVector<EnhanceLoraChoice>& EnhanceService::loras() {
    if (!m_read) {
        readStore();
    }
    return m_loras;
}

const EnhanceLoraChoice* EnhanceService::lora(const QString& key) {
    for (const EnhanceLoraChoice& l : loras()) {
        if (PathRules::samePath(l.key, key)) {
            return &l;
        }
    }
    return nullptr;
}

EnhanceLoraFit EnhanceService::loraFit(const QString& loraKey, const QString& modelKey) {
    const EnhanceLoraChoice* l = lora(loraKey);
    const EnhanceModelChoice* model = choice(modelKey);
    if (l == nullptr || model == nullptr) {
        EnhanceLoraFit fit;
        fit.note = l == nullptr ? tr("It is not in the LoRAs folder.") : tr("No model is chosen.");
        if (l == nullptr) {
            fit.verdict = EnhanceLoraFit::Verdict::DoesNotFit;
        }
        return fit;
    }
    return m_store->loraFit(*l, *model);
}

QVector<EnhanceJobLora> EnhanceService::lorasFor(const QString& modelKey, const QVector<QPair<QString, int>>& wanted,
                                                 QStringList* leftOut) {
    QVector<EnhanceJobLora> out;
    for (const QPair<QString, int>& slot : wanted) {
        if (slot.first.isEmpty() || slot.second <= 0) {
            // (An empty slot — or a LoRA at a weight of nothing, which changes no picture: handed
            // over all the same, the runtime loaded its file and built the model's LoRA'd variant
            // for it, seconds of a pass.)
            continue;
        }
        const EnhanceLoraChoice* l = lora(slot.first);
        const EnhanceLoraFit fit = loraFit(slot.first, modelKey);
        if (l == nullptr || !fit.usable()) {
            if (leftOut != nullptr) {
                *leftOut << QStringLiteral("%1: %2").arg(l != nullptr ? l->name : QFileInfo(slot.first).completeBaseName(), fit.note);
            }
            continue;
        }
        const bool twice = std::any_of(out.cbegin(), out.cend(), [&](const EnhanceJobLora& j) { return PathRules::samePath(j.path, l->key); });
        if (twice) {
            continue; // (the same LoRA in two slots is the one LoRA: the first slot's weight)
        }
        out.push_back({l->key, std::clamp(slot.second, 0, kMostLoraWeightPercent) / 100.0});
    }
    return out;
}

LocalEnhanceBackend* EnhanceService::backend() {
    if (m_backend == nullptr) {
        m_backend = new LocalEnhanceBackend(this);
        // Each signal goes to the owner of the job in flight. (A backend emits nothing for a job
        // it was told to cancel, and one job is in flight at a time: the owner read here is the
        // job's.)
        connect(m_backend, &EnhanceBackend::progress, this, [this](const QString& stage, int step, int steps) {
            if (m_owner) {
                emit progress(m_owner.data(), stage, step, steps);
            }
        });
        connect(m_backend, &EnhanceBackend::finished, this,
                [this](const QString& output, int width, int height, double seconds) {
                    QObject* owner = m_owner.data();
                    m_owner = nullptr;
                    if (owner != nullptr) {
                        emit finished(owner, output, width, height, seconds);
                    }
                    jobEnded();
                });
        connect(m_backend, &LocalEnhanceBackend::devicesRead, this, &EnhanceService::takeDevices);
        connect(m_backend, &EnhanceBackend::failed, this, [this](const QString& message) {
            QObject* owner = m_owner.data();
            m_owner = nullptr;
            if (owner != nullptr) {
                emit failed(owner, message);
            }
            jobEnded();
        });
    }
    return m_backend;
}

void EnhanceService::jobEnded() {
    if (m_probeHeld && (m_backend == nullptr || !m_backend->busy())) {
        m_probeHeld = false;
        QTimer::singleShot(0, this, &EnhanceService::refresh); // (the files the batch had not read yet)
    }
}

void EnhanceService::run(QObject* owner, const EnhanceJob& job) {
    // A probe batch reads model files with a helper of its own: two helpers would share the card,
    // so the batch stops (what it has read is kept) and goes on when the job has ended.
    if (m_prober != nullptr && m_prober->busy()) {
        m_prober->cancel();
        m_probeHeld = true;
    }
    LocalEnhanceBackend* b = backend();
    QObject* previous = m_owner.data();
    if (previous != nullptr && previous != owner && b->busy()) {
        b->cancel();
        m_owner = nullptr;
        emit interrupted(previous, tr("Another AI Enhance pass started."));
    }
    m_owner = owner;
    b->start(job); // (cancels this owner's own job in flight, silently)
}

void EnhanceService::cancel(QObject* owner) {
    if (owner == nullptr || m_owner.data() != owner) {
        return;
    }
    m_owner = nullptr;
    if (m_backend != nullptr) {
        m_backend->cancel();
    }
    jobEnded();
}

bool EnhanceService::runningFor(QObject* owner) const {
    return owner != nullptr && m_owner.data() == owner && m_backend != nullptr && m_backend->busy();
}

void EnhanceService::releaseCard(const QString& why) {
    if (m_backend == nullptr) {
        return;
    }
    QObject* owner = m_owner.data();
    m_owner = nullptr;
    const bool hadJob = m_backend->busy();
    m_backend->shutDown(); // (a job in flight is ended first, silently)
    if (owner != nullptr && hadJob) {
        emit interrupted(owner, why);
    }
    jobEnded();
}

bool EnhanceService::makeRoomForRender(const QString& why) {
    if (m_backend == nullptr) {
        return false;
    }
    EnhanceModel loaded;
    if (m_keepLoaded && !m_backend->busy() && m_backend->loadedModel(&loaded)) {
        // What the helper holds: the model's files, or its cap where the load was capped below them.
        const EnhanceMemoryPlan fit = m_backend->lastFit();
        qint64 resident = enhanceModelBytes(loaded);
        if (fit.capGiB > 0.0) {
            resident = std::min<qint64>(resident, static_cast<qint64>(fit.capGiB * 1024.0 * 1024.0 * 1024.0));
        }
        const EnhanceDevice* device = enhanceDeviceFor(m_backend->devices(), loaded.backend);
        if (device != nullptr && enhanceKeepsLoaded(resident, *device)) {
            qInfo().noquote() << QStringLiteral("[enhance] the model stays loaded through the render: %1 of %2's %3")
                                     .arg(enhanceMemoryText(resident))
                                     .arg(device->description.isEmpty() ? device->name : device->description)
                                     .arg(enhanceMemoryText(device->totalBytes));
            return true;
        }
    }
    releaseCard(why);
    return false;
}

bool EnhanceService::modelLoaded(EnhanceModel* model) const {
    return m_backend != nullptr && m_backend->loadedModel(model);
}

qint64 EnhanceService::helperProcessId() const {
    return m_backend != nullptr ? m_backend->helperProcessId() : 0;
}

void EnhanceService::takeDevices(const QVector<EnhanceDevice>& devices) {
    if (devices.isEmpty() || devices == m_devices) {
        return;
    }
    m_devices = devices;
    for (const EnhanceDevice& device : m_devices) {
        qInfo().noquote() << QStringLiteral("[enhance] device %1: %2, %3 of %4 free")
                                 .arg(device.name, device.description, enhanceMemoryText(device.freeBytes),
                                      enhanceMemoryText(device.totalBytes));
    }
    emit devicesChanged();
}

void EnhanceService::readDevices() {
    if (!m_devices.isEmpty() || m_deviceReader || !helperPresent() || (m_backend != nullptr && m_backend->busy())) {
        return;
    }
    // A helper started for its `ready` alone, and asked to quit at once (it loads nothing: a second
    // or two, and the card's memory back as it goes).
    m_deviceReader = std::make_unique<EnhanceHelperProcess>(
        this,
        [this](const nlohmann::json& event) {
            if (!event.is_object() || event.value("event", std::string()) != enhance::kEventReady) {
                return;
            }
            QString problem;
            if (EnhanceHelperProcess::readyIsCompatible(event, LocalEnhanceBackend::helperPath(), &problem)) {
                takeDevices(EnhanceHelperProcess::devicesOf(event));
            }
            m_deviceReader->quitLater();
            QTimer::singleShot(0, this, [this]() { m_deviceReader.reset(); }); // (not from inside its own call)
        },
        [this](const QString& why) {
            qInfo().noquote() << "[enhance] the devices could not be read:" << why;
            QTimer::singleShot(0, this, [this]() { m_deviceReader.reset(); });
        });
    QString error;
    if (!m_deviceReader->launch(LocalEnhanceBackend::helperPath(), &error)) {
        m_deviceReader.reset();
    }
}

EnhanceMemoryPlan EnhanceService::memoryPlan(const EnhanceModel& model, qint64 maxPixels) const {
    EnhanceModel loaded;
    const bool held = modelLoaded(&loaded) && loaded.backend == model.backend;
    return planEnhanceMemory(model, maxPixels, m_devices, held ? enhanceModelBytes(loaded) : 0);
}

EnhanceMemoryPlan EnhanceService::lastFit() const {
    return m_backend != nullptr ? m_backend->lastFit() : EnhanceMemoryPlan();
}

EnhanceDownloader* EnhanceService::downloader() {
    if (m_downloader == nullptr) {
        m_downloader = new EnhanceDownloader(this);
        connect(m_downloader, &EnhanceDownloader::finished, this, [this]() {
            readStore();
            emit choicesChanged();
        });
        connect(m_downloader, &EnhanceDownloader::failed, this, [this](const QString&) {
            readStore(); // (what did arrive is counted: the next download goes on from it)
            emit choicesChanged();
        });
    }
    return m_downloader;
}

void EnhanceService::cancelDownload() {
    if (m_downloader == nullptr || !m_downloader->busy()) {
        return;
    }
    m_downloader->cancel();
    readStore();
    emit choicesChanged();
}

bool EnhanceService::download(const QString& manifestId, QString* error) {
    const auto fail = [&](const QString& why) {
        if (error != nullptr) {
            *error = why;
        }
        return false;
    };
    if (RunMode::isolated()) {
        return fail(tr("Nothing is downloaded in a scripted or probing run."));
    }
    const EnhanceManifest* manifest = m_store->manifest(manifestId);
    if (manifest == nullptr) {
        return fail(tr("There is no AI Enhance model \"%1\".").arg(manifestId));
    }
    EnhanceDownloader* d = downloader();
    if (d->busy()) {
        return fail(tr("A model is already being downloaded."));
    }
    m_store->moveStandardFilesIntoPlace(); // (a file already downloaded to the folder's top is not fetched again)
    d->start(*manifest, m_store->folders().standard);
    return true;
}

} // namespace pose
