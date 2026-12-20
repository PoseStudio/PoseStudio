// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file localenhancebackend.cpp
 * @brief The AI Enhance pass made by the helper process (localenhancebackend.h).
 *
 * THE STATES, and what moves between them:
 *
 *   Stopped  -- start(job): launch the helper ------------------------> Starting
 *   Starting -- `ready` (this protocol) --> Idle, then proceed()       (another protocol, or no
 *               `ready` in time: the job fails, the helper is killed)
 *   Idle     -- proceed(): the job's model is not the one loaded ------> Loading  (`load`)
 *            -- proceed(): it is ------------------------------------> Running  (`run`)
 *   Loading  -- `loaded` -------------------------------------------> Running  (`run`)
 *   Running  -- `done` --> Idle: finished()     -- `error` --> Idle: failed()
 *   any      -- the helper ends: a job in flight fails ------------> Stopped
 *            -- cancel(), shutDown(): killed / asked to quit -------> Stopped
 *
 * A job is in flight (busy()) from start() until finished(), failed() or cancel(). An event
 * whose `id` is not the command the backend waits for is from before a cancel or a restart and
 * is passed over. The process itself — its lines, its log, its end — is EnhanceHelperProcess's.
 */

#include "localenhancebackend.h"

#include "enhanceprotocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QtDebug>

#include <string>

namespace pose {

namespace {

constexpr int kIdleQuitMs = 5 * 60 * 1000;
constexpr int kStartTimeoutMs = 60 * 1000;

std::string utf8(const QString& text) {
    return text.toUtf8().toStdString();
}

QString fromUtf8(const std::string& text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

} // namespace

LocalEnhanceBackend::LocalEnhanceBackend(QObject* parent)
    : EnhanceBackend(parent),
      m_helper(this, [this](const nlohmann::json& event) { handleEvent(event); },
               [this](const QString& why) { helperEnded(why); }) {
    m_idleTimer.setSingleShot(true);
    m_idleTimer.setInterval(kIdleQuitMs);
    connect(&m_idleTimer, &QTimer::timeout, this, [this]() {
        if (!busy()) {
            shutDown(false); // (nothing waits for an idle helper to be gone: the GUI thread does not either)
        }
    });
    m_startTimer.setSingleShot(true);
    m_startTimer.setInterval(kStartTimeoutMs);
    connect(&m_startTimer, &QTimer::timeout, this, [this]() {
        if (m_state != State::Starting) {
            return;
        }
        const QString message = m_helper.withLog(tr("The AI Enhance engine did not start within %1 seconds.")
                                                     .arg(m_startTimer.interval() / 1000.0, 0, 'g', 3));
        killHelper();
        fail(message);
    });
}

LocalEnhanceBackend::~LocalEnhanceBackend() {
    shutDown();
}

QString LocalEnhanceBackend::helperPath() {
    const QString lever = qEnvironmentVariable("POSESTUDIO_ENHANCE_HELPER");
    if (!lever.isEmpty()) {
        return lever;
    }
    const QString folder = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("engines/enhance"));
    // (findExecutable adds the platform's suffix — .exe on Windows — and checks it can be run.)
    const QString found = QStandardPaths::findExecutable(QStringLiteral("PoseStudioEnhance"), {folder});
    return found.isEmpty() ? QDir(folder).filePath(QStringLiteral("PoseStudioEnhance")) : found;
}

bool LocalEnhanceBackend::present() {
    return QFileInfo(helperPath()).isFile();
}

void LocalEnhanceBackend::setIdleQuitMs(int ms) {
    m_idleTimer.setInterval(ms);
}

void LocalEnhanceBackend::setStartTimeoutMs(int ms) {
    m_startTimer.setInterval(ms);
}

qint64 LocalEnhanceBackend::helperProcessId() const {
    return m_helper.processId();
}

bool LocalEnhanceBackend::loadedModel(EnhanceModel* model) const {
    const bool loaded = m_helper.running() && m_modelLoaded && !m_hasJob && m_state == State::Idle;
    if (loaded && model != nullptr) {
        *model = m_loaded;
    }
    return loaded;
}

bool LocalEnhanceBackend::busy() const {
    return m_hasJob;
}

void LocalEnhanceBackend::start(const EnhanceJob& job) {
    if (busy()) {
        cancel();
    }
    m_job = job;
    m_hasJob = true;
    m_idleTimer.stop();
    if (!m_helper.running()) {
        launch();
    } else if (m_state == State::Idle) {
        proceed();
    }
    // (Starting: proceed() runs at `ready`.)
}

void LocalEnhanceBackend::cancel() {
    if (!busy()) {
        return;
    }
    m_hasJob = false;
    killHelper();
}

void LocalEnhanceBackend::shutDown(bool wait) {
    m_idleTimer.stop();
    m_startTimer.stop();
    if (!m_helper.running()) {
        return;
    }
    if (busy()) {
        cancel();
        return;
    }
    if (wait) {
        m_helper.quit();
    } else {
        m_helper.quitLater();
    }
    m_modelLoaded = false;
    m_state = State::Stopped;
}

void LocalEnhanceBackend::launch() {
    QString error;
    m_modelLoaded = false;
    if (!m_helper.launch(helperPath(), &error)) {
        failLater(error);
        return;
    }
    m_state = State::Starting;
    ++m_starts;
    m_startTimer.start();
}

void LocalEnhanceBackend::proceed() {
    if (!m_hasJob) {
        return;
    }
    if (!m_modelLoaded || m_loaded != m_job.model) {
        sendLoad();
    } else {
        sendRun();
    }
}

void LocalEnhanceBackend::sendLoad() {
    enhance::LoadRequest request;
    request.diffusion = utf8(m_job.model.diffusion);
    request.textEncoder = utf8(m_job.model.textEncoder);
    request.vae = utf8(m_job.model.vae);
    request.backend = utf8(m_job.model.backend);
    request.flashAttention = m_job.model.flashAttention;
    request.maxVramGiB = m_job.model.maxVramGiB;
    // THE CARD: what the helper holds on its device now (a model the load replaces) counts as free.
    const qint64 held = m_modelLoaded ? enhanceModelBytes(m_loaded) : 0;
    m_lastFit = planEnhanceMemory(m_job.model, m_job.maxPixels, m_devices,
                                  m_modelLoaded && m_loaded.backend == m_job.model.backend ? held : 0);
    if (m_job.model.maxVramGiB <= 0.0 && m_fitToCard
        && (m_lastFit.fit == EnhanceMemoryPlan::Fit::Fitted || m_lastFit.fit == EnhanceMemoryPlan::Fit::Short)) {
        request.maxVramGiB = m_lastFit.capGiB;
        qInfo().noquote() << QStringLiteral("[enhance] the model fitted to %1 GiB of %2 (%3 free, %4 needed uncapped)%5")
                                 .arg(m_lastFit.capGiB, 0, 'f', 1)
                                 .arg(m_lastFit.device.description.isEmpty() ? m_lastFit.device.name : m_lastFit.device.description)
                                 .arg(enhanceMemoryText(m_lastFit.device.freeBytes))
                                 .arg(enhanceMemoryText(m_lastFit.needBytes))
                                 .arg(m_lastFit.fit == EnhanceMemoryPlan::Fit::Short ? QStringLiteral(": SHORT, it may not fit") : QString());
    } else {
        m_lastFit.capGiB = m_job.model.maxVramGiB;
    }
    nlohmann::json command = enhance::toJson(request);
    m_waitingId = m_nextId++;
    command["cmd"] = enhance::kCmdLoad;
    command["id"] = m_waitingId;
    m_modelLoaded = false;
    m_state = State::Loading;
    m_helper.send(command);
}

void LocalEnhanceBackend::sendRun() {
    enhance::RunRequest request;
    request.input = utf8(m_job.input);
    request.output = utf8(m_job.output);
    request.recipe = utf8(m_job.recipe);
    request.prompt = utf8(m_job.prompt);
    request.negative = utf8(m_job.negative);
    request.denoise = m_job.denoise;
    request.steps = m_job.steps;
    request.cfg = m_job.cfg;
    request.sampler = utf8(m_job.sampler);
    request.seed = m_job.seed;
    request.maxPixels = m_job.maxPixels;
    for (const EnhanceJobLora& lora : m_job.loras) {
        request.loras.push_back({utf8(lora.path), lora.weight});
    }
    nlohmann::json command = enhance::toJson(request);
    m_waitingId = m_nextId++;
    command["cmd"] = enhance::kCmdRun;
    command["id"] = m_waitingId;
    m_state = State::Running;
    m_helper.send(command);
}

void LocalEnhanceBackend::handleEvent(const nlohmann::json& event) {
    // AN ANSWER WITH A FIELD OF THE WRONG KIND (nlohmann's value() throws on one) must not leave the
    // job waiting for good: a pass has no timeout of its own, and its `done` passed over was a pass
    // that never ended — the Render window "running" until the application closed. The helper's
    // state is then unknown: it is ended, and the job fails saying so.
    try {
        readEvent(event);
    } catch (const nlohmann::json::exception& problem) {
        qWarning().noquote() << "[enhance] an answer with a field of the wrong kind (" << problem.what() << ")";
        const bool waiting = m_hasJob;
        killHelper();
        if (waiting) {
            fail(tr("The AI Enhance engine gave an answer that could not be read. It was stopped: Render AI starts it again."));
        }
    }
}

void LocalEnhanceBackend::readEvent(const nlohmann::json& event) {
    const std::string name = event["event"].get<std::string>();

    if (name == enhance::kEventReady) {
        if (m_state != State::Starting) {
            return;
        }
        // (Everything is READ before anything changes: a field of the wrong kind then leaves the
        // state as it was for the catch above.)
        QString       problem;
        const bool    compatible = EnhanceHelperProcess::readyIsCompatible(event, helperPath(), &problem);
        const QString helper = fromUtf8(event.value("helper", std::string()));
        m_startTimer.stop();
        if (!compatible) {
            killHelper();
            fail(problem);
            return;
        }
        qInfo().noquote() << "[enhance] helper ready:" << helper;
        m_devices = EnhanceHelperProcess::devicesOf(event);
        emit devicesRead(m_devices);
        m_state = State::Idle;
        proceed();
        return;
    }

    // Everything else answers a command: only the one waited for counts.
    if (!event.contains("id") || !event["id"].is_number_integer() || event["id"].get<qint64>() != m_waitingId) {
        if (name == enhance::kEventError) {
            qWarning().noquote() << "[enhance] error:" << fromUtf8(event.value("message", std::string()));
        }
        return;
    }
    if (name == enhance::kEventProgress) {
        if (m_hasJob) {
            emit progress(fromUtf8(event.value("stage", std::string())), event.value("step", 0), event.value("steps", 0));
        }
    } else if (name == enhance::kEventLoaded) {
        if (m_state != State::Loading) {
            return;
        }
        m_modelLoaded = true;
        m_loaded = m_job.model;
        ++m_loads;
        sendRun();
    } else if (name == enhance::kEventDone) {
        if (m_state != State::Running) {
            return;
        }
        const QString output = fromUtf8(event.value("output", std::string()));
        const int     width = event.value("width", 0);
        const int     height = event.value("height", 0);
        const double  seconds = event.value("seconds", 0.0);
        m_state = State::Idle;
        m_hasJob = false;
        m_idleTimer.start();
        emit finished(output, width, height, seconds);
    } else if (name == enhance::kEventError) {
        QString message = fromUtf8(event.value("message", std::string()));
        if (m_state == State::Loading) {
            m_modelLoaded = false;
        }
        m_state = State::Idle;
        // (The runtime's own words for a card that cannot hold the pass — "device memory precheck",
        // an allocation that failed — said for a person first.)
        if (message.contains(QLatin1String("memory"), Qt::CaseInsensitive)
            || message.contains(QLatin1String("alloc"), Qt::CaseInsensitive)) {
            message = tr("There is not enough memory on the graphics card for this AI model. Choose another device "
                         "in the AI Enhance tab's Device list (the processor works, but slowly), or close other "
                         "programs that use the card. (%1)")
                          .arg(message);
        }
        fail(message);
    }
}

void LocalEnhanceBackend::helperEnded(const QString& why) {
    m_startTimer.stop();
    m_idleTimer.stop();
    const bool inFlight = m_hasJob;
    const bool starting = m_state == State::Starting;
    m_modelLoaded = false;
    m_state = State::Stopped;
    if (inFlight) {
        // (One that ended before it said `ready` never reached the pass: it did not start.)
        fail(m_helper.withLog(starting ? tr("The AI Enhance engine did not start (%1).").arg(why)
                                       : tr("The AI Enhance engine stopped in the middle of the pass (%1).").arg(why)));
    }
}

void LocalEnhanceBackend::fail(const QString& message) {
    m_hasJob = false;
    if (m_helper.running() && m_state == State::Idle) {
        m_idleTimer.start();
    }
    emit failed(message);
}

void LocalEnhanceBackend::failLater(const QString& message) {
    m_hasJob = false;
    QTimer::singleShot(0, this, [this, message]() { emit failed(message); });
}

void LocalEnhanceBackend::killHelper() {
    m_startTimer.stop();
    m_idleTimer.stop();
    m_helper.kill();
    m_modelLoaded = false;
    m_state = State::Stopped;
}

} // namespace pose
