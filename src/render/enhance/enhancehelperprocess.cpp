// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancehelperprocess.cpp
 * @brief One running AI Enhance helper (enhancehelperprocess.h).
 *
 * A handler may end the helper (kill(), quit()) from inside itself; the reading loops check
 * after every handler whether the process is still there. A handler must not destroy this
 * object: its owner keeps it, and ends the process instead.
 *
 * WHAT A HELPER WRITES IS NOT TRUSTED TO BE WELL FORMED (2026-12-13). It is a separate program —
 * the one beside the application, or whatever POSESTUDIO_ENHANCE_HELPER names — and one that is
 * damaged, of another build, or out of memory half way through a line must cost a pass, never the
 * application: an event whose fields are of the wrong kind is passed over (the handlers read
 * fields with nlohmann's value(), which THROWS on a field of another type, and an exception that
 * leaves a slot ends the process), and a line that never ends is cut off at kMostLineBytes.
 *
 * AND THE PROCESS OBJECT IS NEVER DELETED INSIDE ITS OWN SIGNAL: kill() and quit() are reached
 * from the event handlers, which run inside readyReadStandardOutput — they end the process, wait
 * for it, and leave the object to the event loop (deleteLater; it is the owner's child, so an
 * owner that goes first takes it along).
 */

#include "enhancehelperprocess.h"

#include "enhanceprotocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QTimer>
#include <QtDebug>

#include <string>

namespace pose {

namespace {

constexpr int kLogTailKept = 24;
constexpr int kLogTailQuoted = 6;
/// The most bytes of one line that are kept (an event is a few hundred; a log line likewise).
constexpr qsizetype kMostLineBytes = 1 << 20;

QString tr(const char* text) {
    return QCoreApplication::translate("EnhanceHelperProcess", text);
}

} // namespace

EnhanceHelperProcess::EnhanceHelperProcess(QObject* owner, EventHandler onEvent, EndHandler onEnd)
    : m_owner(owner), m_onEvent(std::move(onEvent)), m_onEnd(std::move(onEnd)) {}

EnhanceHelperProcess::~EnhanceHelperProcess() {
    kill();
}

bool EnhanceHelperProcess::launch(const QString& program, QString* error) {
    kill();
    if (!QFileInfo(program).isFile()) {
        if (error != nullptr) {
            *error = tr("This copy of PoseStudio has no AI Enhance engine.");
        }
        return false;
    }
    m_outBuffer.clear();
    m_errBuffer.clear();
    m_logTail.clear();
    const int serial = ++m_launches;
    m_process = new QProcess(m_owner);
    m_process->setProgram(program);
    m_process->setWorkingDirectory(QFileInfo(program).absolutePath());
    m_process->setProcessChannelMode(QProcess::SeparateChannels);
    QObject::connect(m_process, &QProcess::readyReadStandardOutput, m_owner, [this]() { readEvents(); });
    QObject::connect(m_process, &QProcess::readyReadStandardError, m_owner, [this]() { readLog(); });
    QObject::connect(m_process, &QProcess::finished, m_owner, [this](int exitCode, QProcess::ExitStatus status) {
        ended(status == QProcess::CrashExit ? tr("it crashed") : tr("exit code %1").arg(exitCode));
    });
    // (QUEUED: a program that will not start says so from INSIDE start() on Windows — the end
    // handler would then run before launch() has returned, and its caller, told "started", would
    // go on to wait for a helper it had already been told was gone. From the event loop, and only
    // if this launch's process is still the one: a queued call outlives a disconnect.)
    QObject::connect(
        m_process, &QProcess::errorOccurred, m_owner,
        [this, serial](QProcess::ProcessError error) {
            // (A process that ran and ended also reports finished(), which says the rest.)
            if (error == QProcess::FailedToStart && m_process != nullptr && serial == m_launches) {
                ended(tr("it could not be started: %1").arg(m_process->errorString()));
            }
        },
        Qt::QueuedConnection);
    m_process->start();
    return true;
}

void EnhanceHelperProcess::send(const nlohmann::json& command) {
    if (m_process != nullptr) {
        m_process->write(QByteArray::fromStdString(enhance::toLine(command)));
    }
}

void EnhanceHelperProcess::kill() {
    if (m_process == nullptr) {
        return;
    }
    QProcess* process = m_process;
    m_process = nullptr;
    process->disconnect(m_owner);
    process->kill();
    process->waitForFinished(3000);
    process->deleteLater(); // (never deleted here: see the file comment)
}

void EnhanceHelperProcess::quit(int waitMs) {
    if (m_process == nullptr) {
        return;
    }
    QProcess* process = m_process;
    m_process = nullptr;
    process->disconnect(m_owner);
    process->write(QByteArray::fromStdString(enhance::toLine({{"cmd", enhance::kCmdQuit}})));
    process->closeWriteChannel();
    if (!process->waitForFinished(waitMs)) {
        process->kill();
        process->waitForFinished(3000);
    }
    process->deleteLater();
}

void EnhanceHelperProcess::quitLater(int killAfterMs) {
    if (m_process == nullptr) {
        return;
    }
    QProcess* process = m_process;
    m_process = nullptr;
    process->disconnect(m_owner);
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    process->write(QByteArray::fromStdString(enhance::toLine({{"cmd", enhance::kCmdQuit}})));
    process->closeWriteChannel();
    // It goes by itself — a fifth of a second with a model on the card — and the object with it;
    // one that does not is killed. (Its owner going first kills and waits, as QProcess does.)
    QObject::connect(process, &QProcess::finished, process, &QObject::deleteLater);
    QTimer::singleShot(killAfterMs, process, [process]() { process->kill(); });
}

QString EnhanceHelperProcess::withLog(const QString& message) const {
    if (m_logTail.isEmpty()) {
        return message;
    }
    const QStringList last = m_logTail.mid(qMax<qsizetype>(0, m_logTail.size() - kLogTailQuoted));
    return message + QLatin1Char('\n') + tr("Its last log lines:") + QLatin1Char('\n') + last.join(QLatin1Char('\n'));
}

bool EnhanceHelperProcess::readyIsCompatible(const nlohmann::json& ready, const QString& program, QString* problem) {
    // (Read by its kind: a `protocol` that is no whole number is a helper of another protocol, not
    // an exception out of the caller's slot.)
    const auto field = ready.is_object() ? ready.find("protocol") : ready.end();
    const int  protocol = (ready.is_object() && field != ready.end() && field->is_number_integer()) ? field->get<int>() : 0;
    if (protocol == enhance::kProtocolVersion) {
        return true;
    }
    if (problem != nullptr) {
        *problem = tr("The AI Enhance engine in %1 speaks another version of its protocol "
                      "(%2; this copy of PoseStudio needs %3): it is from another build.")
                       .arg(QDir::toNativeSeparators(QFileInfo(program).absolutePath()))
                       .arg(protocol)
                       .arg(enhance::kProtocolVersion);
    }
    return false;
}

QVector<EnhanceDevice> EnhanceHelperProcess::devicesOf(const nlohmann::json& ready) {
    QVector<EnhanceDevice> devices;
    const auto list = ready.is_object() ? ready.find("devices") : ready.end();
    if (!ready.is_object() || list == ready.end() || !list->is_array()) {
        return devices;
    }
    // (Each field read by its kind: a helper of this protocol writes them so, and a field of
    // another kind must not throw out of the caller's slot.)
    const auto text = [](const nlohmann::json& entry, const char* key) {
        const auto field = entry.find(key);
        return field != entry.end() && field->is_string() ? QString::fromStdString(field->get<std::string>()) : QString();
    };
    const auto bytes = [](const nlohmann::json& entry, const char* key) {
        const auto field = entry.find(key);
        return field != entry.end() && field->is_number() ? static_cast<qint64>(field->get<double>()) : qint64(0);
    };
    for (const nlohmann::json& entry : *list) {
        if (!entry.is_object()) {
            continue;
        }
        EnhanceDevice device;
        device.name = text(entry, "name");
        if (device.name.isEmpty()) {
            continue;
        }
        device.description = text(entry, "description");
        device.totalBytes = bytes(entry, "totalBytes");
        device.freeBytes = bytes(entry, "freeBytes");
        devices.push_back(device);
    }
    return devices;
}

void EnhanceHelperProcess::readEvents() {
    if (m_process == nullptr) {
        return;
    }
    m_outBuffer += m_process->readAllStandardOutput();
    if (m_outBuffer.size() > kMostLineBytes && m_outBuffer.indexOf('\n') < 0) {
        qWarning().noquote() << "[enhance] a line of" << m_outBuffer.size() << "bytes with no end: dropped";
        m_outBuffer.clear();
        return;
    }
    qsizetype end = 0;
    while (m_process != nullptr && (end = m_outBuffer.indexOf('\n')) >= 0) {
        QByteArray line = m_outBuffer.left(end);
        m_outBuffer.remove(0, end + 1);
        if (line.endsWith('\r')) {
            line.chop(1);
        }
        if (line.trimmed().isEmpty()) {
            continue;
        }
        const nlohmann::json event = nlohmann::json::parse(line.constData(), line.constData() + line.size(), nullptr, false);
        if (event.is_discarded() || !event.is_object() || !event.contains("event") || !event["event"].is_string()) {
            qWarning().noquote() << "[enhance] not an event:" << QString::fromUtf8(line.left(200));
            continue;
        }
        try {
            m_onEvent(event);
        } catch (const nlohmann::json::exception& problem) {
            // (A field of the wrong kind that the reader did not expect: this event is passed
            // over. The two readers catch their own — LocalEnhanceBackend and EnhanceProber end
            // what waited for the answer — so this is the net under them.)
            qWarning().noquote() << "[enhance] an event with a field of the wrong kind (" << problem.what()
                                 << "):" << QString::fromUtf8(line.left(200));
        }
    }
}

void EnhanceHelperProcess::readLog() {
    if (m_process == nullptr) {
        return;
    }
    m_errBuffer += m_process->readAllStandardError();
    if (m_errBuffer.size() > kMostLineBytes && m_errBuffer.indexOf('\n') < 0) {
        m_errBuffer.clear(); // (a log line with no end: dropped)
        return;
    }
    qsizetype end = 0;
    while ((end = m_errBuffer.indexOf('\n')) >= 0) {
        const QString line = QString::fromUtf8(m_errBuffer.left(end)).trimmed();
        m_errBuffer.remove(0, end + 1);
        if (line.isEmpty()) {
            continue;
        }
        qInfo().noquote() << "[enhance]" << line;
        m_logTail.append(line);
        while (m_logTail.size() > kLogTailKept) {
            m_logTail.removeFirst();
        }
    }
}

void EnhanceHelperProcess::ended(const QString& why) {
    if (m_process == nullptr) {
        return;
    }
    // (What it said last: the reason it gives may be in it — also a last line with no line break
    // after it, which is how a program that aborts leaves its last words.)
    readEvents();
    readLog();
    if (m_process == nullptr) {
        return; // (an event ended it)
    }
    const QString lastWords = QString::fromUtf8(m_errBuffer).trimmed();
    m_errBuffer.clear();
    if (!lastWords.isEmpty()) {
        qInfo().noquote() << "[enhance]" << lastWords;
        m_logTail.append(lastWords);
        while (m_logTail.size() > kLogTailKept) {
            m_logTail.removeFirst();
        }
    }
    release();
    m_onEnd(why);
}

void EnhanceHelperProcess::release() {
    QProcess* process = m_process;
    m_process = nullptr;
    process->disconnect(m_owner);
    process->deleteLater();
}

} // namespace pose
