// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhanceprober.cpp
 * @brief What the AI Enhance helper reads model files as (enhanceprober.h).
 */

#include "enhanceprober.h"

#include "enhanceprotocol.h"
#include "localenhancebackend.h"

#include <QFileInfo>
#include <QtDebug>

#include <algorithm>
#include <string>

namespace pose {

namespace {

constexpr int kFileTimeoutMs = 60 * 1000;
constexpr int kStartTimeoutMs = 60 * 1000;
// Helpers in a row that may end before reading anything before the batch is given up.
constexpr int kMostFailedStarts = 2;

QString fromUtf8(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

} // namespace

EnhanceProber::EnhanceProber(QObject* parent)
    : QObject(parent),
      m_helper(this, [this](const nlohmann::json& event) { handleEvent(event); },
               [this](const QString& why) { helperEnded(why); })
{
    m_fileTimer.setSingleShot(true);
    m_fileTimer.setInterval(kFileTimeoutMs);
    connect(&m_fileTimer, &QTimer::timeout, this, [this]() { fileTimedOut(); });
    m_startTimer.setSingleShot(true);
    m_startTimer.setInterval(kStartTimeoutMs);
    connect(&m_startTimer, &QTimer::timeout, this, [this]() {
        if (!m_busy || m_ready)
            return;
        const QString problem = m_helper.withLog(
            tr("The AI Enhance engine did not start within %1 seconds.").arg(m_startTimer.interval() / 1000.0, 0, 'g', 3));
        m_helper.kill();
        finish(problem);
    });
}

EnhanceProber::~EnhanceProber()
{
    m_helper.kill();
}

void EnhanceProber::setFileTimeoutMs(int ms)
{
    m_fileTimer.setInterval(ms);
}

void EnhanceProber::setStartTimeoutMs(int ms)
{
    m_startTimer.setInterval(ms);
}

void EnhanceProber::start(const QStringList& files)
{
    cancel();
    m_files = files;
    m_index = 0;
    m_busy = true;
    m_failedStarts = 0;
    const int batch = ++m_batch;
    // Never from inside the call: the first step is taken from the event loop.
    QMetaObject::invokeMethod(this, [this, batch]() {
        if (m_busy && m_batch == batch && m_index == 0 && !m_helper.running())
            next();
    }, Qt::QueuedConnection);
}

bool EnhanceProber::covers(const QStringList& files) const
{
    if (!m_busy)
        return false;
    const QStringList left = m_files.mid(m_index);
    for (const QString& file : files) {
        if (!left.contains(file))
            return false;
    }
    return true;
}

void EnhanceProber::cancel()
{
    m_busy = false;
    m_ready = false;
    m_waitingId = 0;
    m_fileTimer.stop();
    m_startTimer.stop();
    m_helper.kill();
}

void EnhanceProber::launch()
{
    const QString program = m_program.isEmpty() ? LocalEnhanceBackend::helperPath() : m_program;
    QString error;
    m_ready = false;
    if (!m_helper.launch(program, &error)) {
        finish(error);
        return;
    }
    ++m_starts;
    m_startTimer.start();
}

void EnhanceProber::next()
{
    if (!m_busy)
        return;
    if (m_index >= m_files.size()) {
        // (Asked to quit and left to: nothing waits to see it gone, and a wait here — up to a
        // second — was a wait of the GUI thread, inside the helper's own readyRead slot.)
        m_helper.quitLater();
        finish(QString());
        return;
    }
    if (!m_helper.running()) {
        launch();
        return;  // the file is asked about once the helper is ready
    }
    if (!m_ready)
        return;
    m_waitingId = m_nextId++;
    m_helper.send({{"cmd", enhance::kCmdProbe}, {"id", m_waitingId},
                   {"file", m_files.at(m_index).toUtf8().toStdString()}});
    m_fileTimer.start();
}

void EnhanceProber::handleEvent(const nlohmann::json& event)
{
    // AN ANSWER WITH A FIELD OF THE WRONG KIND must not leave the batch waiting for it: the file it
    // answered for is reported as not read through (unfinished: asked again another time, never
    // cached), and the batch goes on. Left to wait, the batch stayed "busy" for the session — the
    // Model list said "Reading N new files…" for good, and no refresh could start another.
    const qint64 waiting = m_waitingId;
    try {
        readEvent(event);
    } catch (const nlohmann::json::exception& problem) {
        qWarning().noquote() << "[enhance] an answer with a field of the wrong kind (" << problem.what() << ")";
        if (!m_busy) {
            return;
        }
        if (!m_ready) {
            m_startTimer.stop();
            m_helper.kill();
            finish(tr("The AI Enhance engine's first answer could not be read."));
            return;
        }
        const auto id = event.find("id");
        if (waiting != 0 && id != event.end() && id->is_number_integer() && id->get<qint64>() == waiting) {
            m_fileTimer.stop();
            m_waitingId = 0;
            EnhanceProbeResult result;
            result.unfinished = true;
            result.error = tr("The AI Enhance engine's answer about this file could not be read.");
            report(result);
        }
    }
}

void EnhanceProber::readEvent(const nlohmann::json& event)
{
    if (!m_busy)
        return;
    const std::string name = event.value("event", std::string());
    if (name == enhance::kEventReady) {
        m_startTimer.stop();
        QString problem;
        const QString program = m_program.isEmpty() ? LocalEnhanceBackend::helperPath() : m_program;
        if (!EnhanceHelperProcess::readyIsCompatible(event, program, &problem)) {
            m_helper.kill();
            finish(problem);
            return;
        }
        m_ready = true;
        emit devicesRead(EnhanceHelperProcess::devicesOf(event));
        next();
        return;
    }

    const nlohmann::json id = event.value("id", nlohmann::json());
    if (!id.is_number_integer() || id.get<qint64>() != m_waitingId)
        return;  // from before a restart
    if (name != enhance::kEventProbed && name != enhance::kEventError)
        return;  // (not the answer: the file is still being read, under its timer)
    m_fileTimer.stop();
    m_waitingId = 0;
    m_failedStarts = 0;

    EnhanceProbeResult result;
    if (name == enhance::kEventProbed) {
        // (The layers' shapes: what a LoRA is matched to a model by. A pair of whole numbers each;
        // anything else in the list is passed over.)
        const nlohmann::json shapes = event.value("shapes", nlohmann::json::array());
        if (shapes.is_array()) {
            for (const nlohmann::json& shape : shapes) {
                if (shape.is_array() && shape.size() == 2 && shape[0].is_number_unsigned() && shape[1].is_number_unsigned()) {
                    result.shapes.push_back({shape[0].get<qint64>(), shape[1].get<qint64>()});
                }
            }
            // (Sorted and without repeats, as the store's fit test reads them, whatever the helper sent.)
            std::sort(result.shapes.begin(), result.shapes.end());
            result.shapes.erase(std::unique(result.shapes.begin(), result.shapes.end()), result.shapes.end());
        }
        if (event.value("kind", std::string()) == enhance::kKindLora) {
            result.lora = true; // (no model: ok stays false; the LoRA pickers list it)
            report(result);
            return;
        }
        result.ok = true;
        result.family = fromUtf8(event.value("family", std::string()));
        result.complete = event.value("complete", false);
        const nlohmann::json parts = event.value("parts", nlohmann::json::object());
        if (parts.is_object()) {
            result.diffusion = parts.value("diffusion", false);
            result.textEncoder = parts.value("textEncoder", false);
            result.vae = parts.value("vae", false);
        }
        if (result.family.isEmpty()) {
            result.ok = false;
            result.error = tr("The AI Enhance engine could not tell which kind of model it is.");
        }
    } else if (name == enhance::kEventError) {
        result.error = fromUtf8(event.value("message", std::string()));
    } else {
        return;
    }
    report(result);
}

void EnhanceProber::report(const EnhanceProbeResult& result)
{
    const QString file = m_files.at(m_index);
    ++m_index;
    if (!result.ok && !result.lora)
        qInfo().noquote() << "[enhance] not a model:" << QFileInfo(file).fileName() << "-" << result.error;
    const int batch = m_batch;
    emit probed(file, result);
    // A slot may have dropped the batch, or started another.
    if (m_busy && m_batch == batch)
        next();
}

void EnhanceProber::helperEnded(const QString& why)
{
    m_ready = false;
    m_startTimer.stop();
    if (!m_busy)
        return;
    if (m_waitingId == 0) {
        // It ended before it was asked anything.
        if (++m_failedStarts >= kMostFailedStarts) {
            finish(m_helper.withLog(tr("The AI Enhance engine stopped before it could read the model files (%1).").arg(why)));
            return;
        }
        next();
        return;
    }
    m_fileTimer.stop();
    m_waitingId = 0;
    EnhanceProbeResult result;
    result.error = tr("The AI Enhance engine stopped while reading it (%1).").arg(why);
    result.unfinished = true;
    report(result);
}

void EnhanceProber::fileTimedOut()
{
    if (!m_busy || m_waitingId == 0)
        return;
    m_helper.kill();
    m_ready = false;
    m_waitingId = 0;
    EnhanceProbeResult result;
    result.error = tr("Reading it took longer than %1 seconds.").arg(m_fileTimer.interval() / 1000.0, 0, 'g', 3);
    result.unfinished = true;
    report(result);
}

void EnhanceProber::finish(const QString& problem)
{
    m_busy = false;
    m_ready = false;
    m_waitingId = 0;
    m_fileTimer.stop();
    m_startTimer.stop();
    if (!problem.isEmpty())
        qWarning().noquote() << "[enhance]" << problem;
    // Emitted from the event loop (finish() is reached from inside a step), and only if no other
    // batch was started meanwhile.
    const int batch = m_batch;
    QMetaObject::invokeMethod(this, [this, problem, batch]() {
        if (m_batch == batch && !m_busy)
            emit finished(problem);
    }, Qt::QueuedConnection);
}

} // namespace pose
