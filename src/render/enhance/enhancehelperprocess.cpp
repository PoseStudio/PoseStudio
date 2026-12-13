// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancehelperprocess.cpp
 * @brief One running AI Enhance helper (enhancehelperprocess.h).
 *
 * A handler may end the helper (kill(), quit()) from inside itself; the reading loops check
 * after every handler whether the process is still there. A handler must not destroy this
 * object: its owner keeps it, and ends the process instead.
 */

#include "enhancehelperprocess.h"

#include "enhanceprotocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QtDebug>

#include <string>

namespace pose {

namespace {

constexpr int kLogTailKept = 24;
constexpr int kLogTailQuoted = 6;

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
    m_process = new QProcess(m_owner);
    m_process->setProgram(program);
    m_process->setWorkingDirectory(QFileInfo(program).absolutePath());
    m_process->setProcessChannelMode(QProcess::SeparateChannels);
    QObject::connect(m_process, &QProcess::readyReadStandardOutput, m_owner, [this]() { readEvents(); });
    QObject::connect(m_process, &QProcess::readyReadStandardError, m_owner, [this]() { readLog(); });
    QObject::connect(m_process, &QProcess::finished, m_owner, [this](int exitCode, QProcess::ExitStatus status) {
        ended(status == QProcess::CrashExit ? tr("it crashed") : tr("exit code %1").arg(exitCode));
    });
    QObject::connect(m_process, &QProcess::errorOccurred, m_owner, [this](QProcess::ProcessError error) {
        // (A process that ran and ended also reports finished(), which says the rest.)
        if (error == QProcess::FailedToStart && m_process != nullptr) {
            ended(tr("it could not be started: %1").arg(m_process->errorString()));
        }
    });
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
    delete process;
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
    delete process;
}

QString EnhanceHelperProcess::withLog(const QString& message) const {
    if (m_logTail.isEmpty()) {
        return message;
    }
    const QStringList last = m_logTail.mid(qMax<qsizetype>(0, m_logTail.size() - kLogTailQuoted));
    return message + QLatin1Char('\n') + tr("Its last log lines:") + QLatin1Char('\n') + last.join(QLatin1Char('\n'));
}

bool EnhanceHelperProcess::readyIsCompatible(const nlohmann::json& ready, const QString& program, QString* problem) {
    const int protocol = ready.is_object() ? ready.value("protocol", 0) : 0;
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

void EnhanceHelperProcess::readEvents() {
    if (m_process == nullptr) {
        return;
    }
    m_outBuffer += m_process->readAllStandardOutput();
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
        m_onEvent(event);
    }
}

void EnhanceHelperProcess::readLog() {
    if (m_process == nullptr) {
        return;
    }
    m_errBuffer += m_process->readAllStandardError();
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
    // (What it said last: the reason it gives may be in it.)
    readEvents();
    readLog();
    if (m_process == nullptr) {
        return; // (an event ended it)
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
