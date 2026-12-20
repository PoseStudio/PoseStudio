// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancedownloader.h
 * @brief Downloads a standard AI Enhance model's files: resumable, and checked against the
 *        manifest's SHA-256 before a file takes its name.
 *
 * start(manifest, folder) fetches every file of the manifest the models folder does not have at
 * its size, one after the other, from the manifest's URL (pinned to a commit of its repository,
 * so the bytes cannot change under the checksum), each into the folder of its role
 * (enhanceDownloadPath(): `diffusion_models`, `text_encoders`, `vae` — enhancemodels.h's layout):
 *
 *  - A file is written as `<name>.partial`. A partial file left by a download that stopped —
 *    a lost connection, cancel(), the application closed — is CONTINUED: the request asks for
 *    the bytes from its end (`Range`), and a server that answers with the whole file instead
 *    (200 rather than 206) starts it over. A connection that drops is tried again from where
 *    it stopped, a few times, before the download fails; a failed download keeps its partial
 *    file for the next start.
 *  - A file that has all its bytes is hashed (SHA-256, on a worker thread: gigabytes) and
 *    takes its name only if the hash is the manifest's. A file that is not the file it should
 *    be is deleted, and the download fails saying so.
 *  - There must be room: a start is refused when the folder's drive has less free than the
 *    bytes still to come.
 *  - NOTHING IS DOWNLOADED IN AN ISOLATED RUN (a script, a probe — core/runmode.h): start()
 *    fails at once there.
 *
 * Nothing is downloaded without the person's click: the caller (the Render window's download
 * dialog, enhancedownloaddialog.h) starts a download; nothing here starts one by itself. A file
 * that is already whole in any of the places a standard file is looked for is not fetched again.
 *
 * Signals are never emitted from inside a call, and cancel() emits nothing: the one who
 * cancels knows. QtCore and QtNetwork. GUI thread.
 */

#ifndef POSESTUDIO_ENHANCEDOWNLOADER_H
#define POSESTUDIO_ENHANCEDOWNLOADER_H

#include "enhancemodels.h"

#include <QElapsedTimer>
#include <QFile>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>

#include <atomic>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace pose {

class EnhanceDownloader final : public QObject {
    Q_OBJECT

public:
    explicit EnhanceDownloader(QObject* parent = nullptr);
    ~EnhanceDownloader() override;

    /// Downloads the files of @p manifest that @p folder does not have. A download in flight is
    /// dropped first.
    void start(const EnhanceManifest& manifest, const QString& folder);
    /// Stops the download in flight. What was downloaded is kept for the next start.
    void cancel();
    bool busy() const { return m_busy; }

    /// How long the connection may give no data before it is given up (default 60 s).
    void setTransferTimeoutMs(int ms) { m_transferTimeoutMs = ms; }
    /// How many times a dropped connection is tried again (default 5), and after how long
    /// (default 2 s).
    void setRetries(int retries, int delayMs);

    /// The requests made since construction (for the tests).
    int requests() const { return m_requests; }

    /// The partial file a download of @p name writes to.
    static QString partialName(const QString& name);

signals:
    /// @p done of @p total bytes (of the files still to fetch when the download started);
    /// @p file is the one being fetched.
    void progress(qint64 done, qint64 total, const QString& file);
    /// @p file has all its bytes and is being checked.
    void verifying(const QString& file);
    /// Every file is there, checked.
    void finished();
    /// The download stopped, with why for a person; what was downloaded is kept.
    void failed(const QString& message);

private:
    struct Item {
        EnhanceModelFile file;
        qint64 partialAtStart = 0;
    };

    void nextFile();
    void request();
    void readHeader();
    void readBody();
    void replyFinished();
    void retryOrFail(const QString& why);
    void verify();
    void verified(const QByteArray& hash, int job);
    void fail(const QString& message);
    void succeed();
    void emitProgress(bool force);
    QString partialPath() const;
    QString finalPath() const;
    void closeReply();

    QNetworkAccessManager* m_network = nullptr;
    QPointer<QNetworkReply> m_reply;
    QFile m_file;
    QString m_folder;
    QVector<Item> m_items;
    int m_index = 0;
    bool m_busy = false;
    int m_job = 0;              ///< which start() (a late reply or hash checks it)
    bool m_headerRead = false;
    bool m_writing = false;     ///< the reply's body is the file's (200 or 206)
    qint64 m_written = 0;       ///< the current partial file's size
    qint64 m_completed = 0;     ///< bytes of the files done in this download
    qint64 m_total = 0;
    int m_attempts = 0;         ///< retries of the current file since it last gained bytes
    bool m_gained = false;      ///< the current request brought bytes
    int m_restarts = 0;         ///< times the current file was started over (a refused range)
    int m_requests = 0;
    int m_transferTimeoutMs = 60 * 1000;
    int m_retries = 5;
    int m_retryDelayMs = 2000;
    QElapsedTimer m_progressClock;
    std::shared_ptr<std::atomic<bool>> m_stopHash;
};

} // namespace pose

#endif // POSESTUDIO_ENHANCEDOWNLOADER_H
