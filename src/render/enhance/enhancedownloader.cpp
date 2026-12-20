// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancedownloader.cpp
 * @brief Downloading a standard AI Enhance model (enhancedownloader.h).
 *
 * ONE FILE, from start to name:
 *
 *   nextFile   the partial file's size: whole -> verify; else request()
 *   request    GET, `Range: bytes=<size>-` when there is a partial file
 *   readHeader 206 from <size>: append    200: start the file over    else: write nothing
 *              (a size or a range other than the manifest's: fail at once, before gigabytes)
 *   replyFinished
 *              all the bytes -> verify     416 (nothing after <size>) -> verify if whole, else
 *              start over once     4xx -> fail     anything else -> retryOrFail (from <size>)
 *   verify     SHA-256 on a worker thread -> the manifest's: rename, nextFile; else delete, fail
 */

#include "enhancedownloader.h"

#include "runmode.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStorageInfo>
#include <QTimer>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>
#include <QtDebug>

namespace pose {

namespace {

// Room to spare on the drive beyond the bytes still to come.
constexpr qint64 kRoomToSpare = 64ll * 1024 * 1024;
constexpr qint64 kHashChunk = 4ll * 1024 * 1024;
constexpr int kProgressMs = 100;
// Times one file may be started over because the host would not continue it.
constexpr int kMostRestarts = 2;

/// The file's SHA-256 in lower-case hex; empty when it could not be read or @p stop was set.
QByteArray hashFile(const QString& path, const std::atomic<bool>& stop)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray chunk;
    while (!file.atEnd()) {
        if (stop.load())
            return QByteArray();
        chunk = file.read(kHashChunk);
        if (chunk.isEmpty() && file.error() != QFileDevice::NoError)
            return QByteArray();
        hash.addData(chunk);
    }
    return hash.result().toHex();
}

/// The first byte and the whole size of a Content-Range ("bytes 100-999/1000"); -1 where not said.
void parseContentRange(const QByteArray& header, qint64& from, qint64& total)
{
    from = -1;
    total = -1;
    QByteArray text = header.trimmed();
    if (!text.startsWith("bytes "))
        return;
    text = text.mid(6);
    const int dash = text.indexOf('-');
    const int slash = text.indexOf('/');
    bool ok = false;
    if (dash > 0) {
        const qint64 value = text.left(dash).toLongLong(&ok);
        if (ok)
            from = value;
    }
    if (slash > 0) {
        const qint64 value = text.mid(slash + 1).toLongLong(&ok);
        if (ok)
            total = value;
    }
}

} // namespace

EnhanceDownloader::EnhanceDownloader(QObject* parent)
    : QObject(parent), m_network(new QNetworkAccessManager(this))
{
}

EnhanceDownloader::~EnhanceDownloader()
{
    cancel();
}

QString EnhanceDownloader::partialName(const QString& name)
{
    return name + QStringLiteral(".partial");
}

void EnhanceDownloader::setRetries(int retries, int delayMs)
{
    m_retries = qMax(0, retries);
    m_retryDelayMs = qMax(0, delayMs);
}

QString EnhanceDownloader::partialPath() const
{
    const QString done = enhanceDownloadPath(m_folder, m_items.at(m_index).file);
    return QDir(QFileInfo(done).path()).filePath(partialName(m_items.at(m_index).file.name));
}

QString EnhanceDownloader::finalPath() const
{
    return enhanceDownloadPath(m_folder, m_items.at(m_index).file);
}

void EnhanceDownloader::start(const EnhanceManifest& manifest, const QString& folder)
{
    cancel();
    const int job = ++m_job;
    m_folder = folder;
    m_items.clear();
    m_index = 0;
    m_completed = 0;
    m_total = 0;
    m_busy = true;

    if (RunMode::isolated()) {
        fail(tr("Nothing is downloaded in a scripted or test run."));
        return;
    }
    // (Each file goes into the models folder's folder of its role: enhancemodels.h's layout.)
    for (const EnhanceModelFile& file : manifest.files) {
        const QString into = QFileInfo(enhanceDownloadPath(folder, file)).path();
        if (!QDir().mkpath(into)) {
            fail(tr("The folder %1 could not be made.").arg(QDir::toNativeSeparators(into)));
            return;
        }
    }
    qint64 have = 0;
    for (const EnhanceModelFile& file : manifest.files) {
        const QString path = enhanceDownloadPath(folder, file);
        // THERE ALREADY — at its size, in ANY of the places the store reads a standard file from
        // (EnhanceModelStore::standardFileCandidates: the folders of its role, ComfyUI's earlier
        // names among them, and the top): the store counts such a file as installed, and a
        // downloader that looked in the one download place alone fetched it again — gigabytes, a
        // second copy — for a user whose models folder is ComfyUI's own.
        bool there = false;
        QStringList places;
        for (const QString& roleFolder : enhanceRoleFolders(file.role))
            places << QDir(QDir(folder).filePath(roleFolder)).filePath(file.name);
        places << QDir(folder).filePath(file.name);
        for (const QString& place : std::as_const(places)) {
            const QFileInfo done(place);
            there = there || (done.isFile() && done.size() == file.bytes);
        }
        if (there)
            continue;
        Item item;
        item.file = file;
        const QFileInfo part(QDir(QFileInfo(path).path()).filePath(partialName(file.name)));
        if (part.isFile() && part.size() <= file.bytes)
            item.partialAtStart = part.size();
        m_total += file.bytes;
        have += item.partialAtStart;
        m_items.push_back(item);
    }
    const qint64 needed = m_total - have;
    const QStorageInfo storage(folder);
    if (needed > 0 && storage.isValid() && storage.bytesAvailable() >= 0
        && storage.bytesAvailable() < needed + kRoomToSpare) {
        fail(tr("There is not enough room on %1 for the AI Enhance model: it needs %2 and %3 is free.")
                 .arg(QDir::toNativeSeparators(storage.rootPath()), enhanceSizeText(needed + kRoomToSpare),
                      enhanceSizeText(storage.bytesAvailable())));
        return;
    }
    QMetaObject::invokeMethod(this, [this, job]() {
        if (m_job == job && m_busy)
            nextFile();
    }, Qt::QueuedConnection);
}

void EnhanceDownloader::cancel()
{
    ++m_job;  // anything still queued for the download in flight is dropped
    m_busy = false;
    closeReply();
    if (m_file.isOpen())
        m_file.close();
    if (m_stopHash)
        m_stopHash->store(true);
}

void EnhanceDownloader::closeReply()
{
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
    }
    m_reply = nullptr;
}

void EnhanceDownloader::nextFile()
{
    if (!m_busy)
        return;
    if (m_index >= m_items.size()) {
        succeed();
        return;
    }
    m_attempts = 0;
    m_restarts = 0;
    const qint64 bytes = m_items.at(m_index).file.bytes;
    QFileInfo part(partialPath());
    if (part.isFile() && part.size() > bytes)
        QFile::remove(partialPath());
    part.refresh();
    m_written = part.isFile() ? part.size() : 0;
    if (m_written == bytes) {
        verify();
        return;
    }
    request();
}

void EnhanceDownloader::request()
{
    closeReply();
    const EnhanceModelFile& file = m_items.at(m_index).file;
    if (m_file.isOpen())
        m_file.close();
    m_file.setFileName(partialPath());
    if (!m_file.open(QIODevice::ReadWrite)) {
        fail(tr("%1 could not be written: %2").arg(QDir::toNativeSeparators(partialPath()), m_file.errorString()));
        return;
    }
    m_written = m_file.size();
    m_file.seek(m_written);

    QNetworkRequest request{QUrl(file.url)};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(m_transferTimeoutMs);
    const QString version = QCoreApplication::applicationVersion();
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      version.isEmpty() ? QStringLiteral("PoseStudio") : QStringLiteral("PoseStudio/") + version);
    // The bytes as stored: a compressed body would not be counted against the file's size.
    request.setRawHeader("Accept-Encoding", "identity");
    if (m_written > 0)
        request.setRawHeader("Range", "bytes=" + QByteArray::number(m_written) + "-");

    m_headerRead = false;
    m_writing = false;
    m_gained = false;
    ++m_requests;
    m_reply = m_network->get(request);
    connect(m_reply, &QNetworkReply::readyRead, this, &EnhanceDownloader::readBody);
    connect(m_reply, &QNetworkReply::finished, this, &EnhanceDownloader::replyFinished);
    emitProgress(true);
}

void EnhanceDownloader::readHeader()
{
    m_headerRead = true;
    const EnhanceModelFile& file = m_items.at(m_index).file;
    const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 206) {
        qint64 from = -1;
        qint64 total = -1;
        parseContentRange(m_reply->rawHeader("Content-Range"), from, total);
        if (total >= 0 && total != file.bytes) {
            fail(tr("The model host has a file of %1 bytes for %2, where %3 were expected.")
                     .arg(total).arg(file.name).arg(file.bytes));
            return;
        }
        if (from == m_written) {
            m_writing = true;
        } else {
            // Not the bytes asked for: the file is started over, with no range.
            m_file.resize(0);
            m_file.seek(0);
            m_written = 0;
        }
        return;
    }
    if (status == 200) {
        const QVariant length = m_reply->header(QNetworkRequest::ContentLengthHeader);
        if (length.isValid() && length.toLongLong() != file.bytes) {
            fail(tr("The model host has a file of %1 bytes for %2, where %3 were expected.")
                     .arg(length.toLongLong()).arg(file.name).arg(file.bytes));
            return;
        }
        if (m_written > 0) {
            // The host sends the whole file, not the rest of it: start over.
            m_file.resize(0);
            m_file.seek(0);
            m_written = 0;
        }
        m_writing = true;
    }
}

void EnhanceDownloader::readBody()
{
    if (!m_reply)
        return;
    if (!m_headerRead) {
        readHeader();
        if (!m_reply)
            return;  // failed
    }
    const QByteArray data = m_reply->readAll();
    if (!m_writing || data.isEmpty())
        return;
    const EnhanceModelFile& file = m_items.at(m_index).file;
    if (m_written + data.size() > file.bytes) {
        fail(tr("The model host sent more than the %1 bytes of %2.").arg(file.bytes).arg(file.name));
        return;
    }
    if (m_file.write(data) != data.size()) {
        fail(tr("%1 could not be written: %2").arg(QDir::toNativeSeparators(partialPath()), m_file.errorString()));
        return;
    }
    m_written += data.size();
    m_gained = true;
    emitProgress(false);
}

void EnhanceDownloader::replyFinished()
{
    if (!m_reply)
        return;
    readBody();  // what is left
    if (!m_reply)
        return;  // failed
    const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QNetworkReply::NetworkError error = m_reply->error();
    const QString errorText = m_reply->errorString();
    m_reply->disconnect(this);
    m_reply->deleteLater();
    m_reply = nullptr;
    // (What was written is on the disk before it is counted: a drive that filled up says so at the
    // flush — and unasked, the checksum then read a short file, called the HOST's file wrong and
    // deleted the gigabytes that had arrived.)
    const bool flushed = m_file.flush();
    const QString flushError = m_file.errorString();
    m_file.close();
    if (!flushed) {
        fail(tr("%1 could not be written: %2").arg(QDir::toNativeSeparators(partialPath()), flushError));
        return;
    }

    const EnhanceModelFile& file = m_items.at(m_index).file;
    if (m_writing && m_written == file.bytes) {
        verify();
        return;
    }
    if (status == 416) {
        // Nothing after the partial file's end: whole, or the host will not continue it.
        if (m_written == file.bytes) {
            verify();
        } else if (m_restarts++ < kMostRestarts) {
            QFile::remove(partialPath());
            m_written = 0;
            request();
        } else {
            fail(tr("The model host would not send %1.").arg(file.name));
        }
        return;
    }
    if (status == 408 || status == 429) {
        // (The host's own "not now, ask again": too many requests, or it gave up waiting. Tried
        // again like a dropped connection, where every other 4xx is an answer that will not change.)
        retryOrFail(tr("the model host answered %1 (try again later)").arg(status));
        return;
    }
    if (status >= 400 && status < 500) {
        fail(tr("The model host answered %1 for %2 (%3).").arg(status).arg(file.name, file.url));
        return;
    }
    if (error == QNetworkReply::NoError && (status == 206 || status == 200) && !m_writing) {
        // A range other than the one asked for: started over.
        if (m_restarts++ < kMostRestarts) {
            request();
            return;
        }
        fail(tr("The model host would not send %1 from where it stopped.").arg(file.name));
        return;
    }
    if (error == QNetworkReply::OperationCanceledError || error == QNetworkReply::TimeoutError) {
        retryOrFail(tr("the connection gave no data for %1 seconds").arg(m_transferTimeoutMs / 1000.0, 0, 'g', 3));
        return;
    }
    retryOrFail(error == QNetworkReply::NoError ? tr("the connection ended early") : errorText);
}

void EnhanceDownloader::retryOrFail(const QString& why)
{
    const EnhanceModelFile& file = m_items.at(m_index).file;
    if (m_gained)
        m_attempts = 0;  // it was getting somewhere
    if (m_attempts < m_retries) {
        ++m_attempts;
        qInfo().noquote() << "[enhance] download of" << file.name << "stopped (" << why << "); trying again";
        const int job = m_job;
        QTimer::singleShot(m_retryDelayMs, this, [this, job]() {
            if (m_job == job && m_busy)
                request();
        });
        return;
    }
    fail(tr("The download of %1 stopped: %2. What was downloaded is kept: start it again to go on from there.")
             .arg(file.name, why));
}

void EnhanceDownloader::verify()
{
    if (m_file.isOpen())
        m_file.close();
    const EnhanceModelFile& file = m_items.at(m_index).file;
    emitProgress(true);
    emit verifying(file.name);
    m_stopHash = std::make_shared<std::atomic<bool>>(false);
    const std::shared_ptr<std::atomic<bool>> stop = m_stopHash;
    const QString path = partialPath();
    const int job = m_job;
    auto* watcher = new QFutureWatcher<QByteArray>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, job]() {
        const QByteArray hash = watcher->result();
        watcher->deleteLater();
        verified(hash, job);
    });
    watcher->setFuture(QtConcurrent::run([path, stop]() { return hashFile(path, *stop); }));
}

void EnhanceDownloader::verified(const QByteArray& hash, int job)
{
    if (job != m_job || !m_busy)
        return;
    const EnhanceModelFile& file = m_items.at(m_index).file;
    if (hash.isEmpty()) {
        fail(tr("%1 could not be read to check it.").arg(QDir::toNativeSeparators(partialPath())));
        return;
    }
    if (hash != file.sha256.toLatin1()) {
        QFile::remove(partialPath());
        fail(tr("The downloaded %1 is not the file it should be (its checksum differs), and was deleted. "
                "Try again; if it happens again, the model host may have changed the file.")
                 .arg(file.name));
        return;
    }
    if (QFileInfo::exists(finalPath()) && !QFile::remove(finalPath())) {
        fail(tr("%1 could not be replaced.").arg(QDir::toNativeSeparators(finalPath())));
        return;
    }
    if (!QFile::rename(partialPath(), finalPath())) {
        fail(tr("%1 could not be renamed to %2.").arg(QDir::toNativeSeparators(partialPath()), file.name));
        return;
    }
    qInfo().noquote() << "[enhance] downloaded and checked" << file.name;
    m_completed += file.bytes;
    m_written = 0;
    ++m_index;
    emitProgress(true);
    nextFile();
}

void EnhanceDownloader::emitProgress(bool force)
{
    if (!force && m_progressClock.isValid() && m_progressClock.elapsed() < kProgressMs)
        return;
    m_progressClock.start();
    qint64 done = m_completed + m_written;
    for (int i = m_index + 1; i < m_items.size(); ++i)
        done += m_items.at(i).partialAtStart;
    const QString name = m_index < m_items.size() ? m_items.at(m_index).file.name : QString();
    emit progress(done, m_total, name);
}

void EnhanceDownloader::fail(const QString& message)
{
    m_busy = false;
    closeReply();
    if (m_file.isOpen())
        m_file.close();
    if (m_stopHash)
        m_stopHash->store(true);
    qWarning().noquote() << "[enhance]" << message;
    const int job = m_job;
    QMetaObject::invokeMethod(this, [this, job, message]() {
        if (m_job == job)
            emit failed(message);
    }, Qt::QueuedConnection);
}

void EnhanceDownloader::succeed()
{
    m_busy = false;
    const int job = m_job;
    QMetaObject::invokeMethod(this, [this, job]() {
        if (m_job == job)
            emit finished();
    }, Qt::QueuedConnection);
}

} // namespace pose
