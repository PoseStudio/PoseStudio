// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file enhancedownloaddialog.cpp
 * @brief The first-use download of an AI Enhance model (enhancedownloaddialog.h).
 */

#include "enhancedownloaddialog.h"

#include "constants.h"
#include "enhancedownloader.h"
#include "enhanceservice.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QSet>
#include <QUrl>
#include <QVBoxLayout>

namespace pose {

namespace {

/// A link in the accent color (QSS reaches no `<a>` inside a QLabel: the color is said inline).
QString link(const QString& url, const QString& text) {
    return QStringLiteral("<a href=\"%1\" style=\"color:%2;\">%3</a>")
        .arg(url.toHtmlEscaped(), QLatin1String(Constants::COLOR_ACCENT), text.toHtmlEscaped());
}

} // namespace

bool EnhanceDownloadDialog::offer(QWidget* parent, const QString& manifestId) {
    EnhanceService* service = EnhanceService::instance();
    if (service == nullptr || service->store().manifest(manifestId) == nullptr) {
        return false;
    }
    EnhanceDownloadDialog dialog(parent, manifestId);
    dialog.exec();
    const EnhanceManifest* manifest = service->store().manifest(manifestId);
    return manifest != nullptr && service->store().installed(*manifest);
}

EnhanceDownloadDialog::EnhanceDownloadDialog(QWidget* parent, const QString& manifestId)
    : QDialog(parent), m_manifestId(manifestId) {
    setObjectName(QStringLiteral("EnhanceDownloadDialog"));
    setWindowTitle(tr("Download AI Enhance Model"));
    EnhanceService* service = EnhanceService::instance();
    const EnhanceManifest& manifest = *service->store().manifest(manifestId);

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(10);
    auto* heading = new QLabel(tr("<b>AI Enhance needs a model: %1</b>").arg(manifest.name.toHtmlEscaped()), this);
    heading->setObjectName(QStringLiteral("EnhanceDownloadHeading"));
    layout->addWidget(heading);

    const qint64 missing = service->store().missingBytes(manifest);
    auto* about = new QLabel(this);
    about->setWordWrap(true);
    about->setText(tr("It is downloaded once (%1) and kept on this computer. AI Enhance then runs entirely here: "
                      "nothing of your scene or your pictures is sent anywhere.")
                       .arg(enhanceSizeText(missing)));
    layout->addWidget(about);

    // What the files are: each with its size and its license, and where they come from.
    QStringList rows;
    QSet<QString> hosts;
    for (const EnhanceModelFile& file : manifest.files) {
        rows << tr("%1 — %2, %3").arg(link(file.source.isEmpty() ? file.url : file.source, file.name),
                                     enhanceSizeText(file.bytes), file.license.toHtmlEscaped());
        hosts.insert(QUrl(file.url).host());
    }
    QStringList hostList(hosts.cbegin(), hosts.cend());
    hostList.sort();
    auto* files = new QLabel(this);
    files->setTextFormat(Qt::RichText);
    files->setOpenExternalLinks(true);
    files->setWordWrap(true);
    files->setText(rows.join(QStringLiteral("<br>")) + QStringLiteral("<br><br>")
                   + tr("From: %1<br>Into the folders of their parts (diffusion_models, text_encoders, vae) in: %2")
                         .arg(hostList.join(QStringLiteral(", ")).toHtmlEscaped(),
                              QDir::toNativeSeparators(service->store().folders().standard).toHtmlEscaped()));
    layout->addWidget(files);

    m_progress = new QProgressBar(this);
    m_progress->setObjectName(QStringLiteral("RenderProgress")); // (the Render window's bar)
    m_progress->setFixedHeight(8);
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);
    m_progress->setVisible(false);
    layout->addWidget(m_progress);
    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_status->setVisible(false);
    layout->addWidget(m_status);

    auto* buttons = new QDialogButtonBox(this);
    m_download = buttons->addButton(tr("Download"), QDialogButtonBox::AcceptRole);
    m_download->setProperty("testId", QStringLiteral("enhance.download"));
    buttons->addButton(QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(m_download, &QPushButton::clicked, this, &EnhanceDownloadDialog::startDownload);
    connect(buttons, &QDialogButtonBox::rejected, this, &EnhanceDownloadDialog::reject);

    EnhanceDownloader* downloader = service->downloader();
    connect(downloader, &EnhanceDownloader::progress, this, [this](qint64 done, qint64 total, const QString& file) {
        if (!m_running) {
            return;
        }
        if (m_progress->maximum() == 0) {
            m_progress->setRange(0, 1000); // (back from a file's check: verifying, below)
        }
        m_progress->setValue(total > 0 ? static_cast<int>(1000.0 * static_cast<double>(done) / static_cast<double>(total)) : 0);
        m_status->setText(tr("Downloading %1: %2 of %3").arg(file, enhanceSizeText(done), enhanceSizeText(total)));
    });
    connect(downloader, &EnhanceDownloader::verifying, this, [this](const QString& file) {
        if (m_running) {
            // (A file of gigabytes takes a while to check, with nothing to count: the bar says
            // "at work" where it stood still at the download's last value.)
            m_progress->setRange(0, 0);
            m_status->setText(tr("Checking %1…").arg(file));
        }
    });
    connect(downloader, &EnhanceDownloader::finished, this, [this]() {
        if (m_running) {
            m_running = false;
            accept();
        }
    });
    connect(downloader, &EnhanceDownloader::failed, this, [this](const QString& message) {
        if (!m_running) {
            return;
        }
        m_running = false;
        m_progress->setRange(0, 1000);
        // (The downloader's own words: it says what was kept and what was not — a file that failed
        // its check was deleted, and "what arrived is kept" under that was a contradiction.)
        m_status->setText(message);
        m_download->setText(tr("Try Again"));
        m_download->setEnabled(true);
    });
    setMinimumWidth(520);
}

void EnhanceDownloadDialog::startDownload() {
    QString error;
    m_progress->setVisible(true);
    m_status->setVisible(true);
    m_status->setText(tr("Starting the download…"));
    m_download->setEnabled(false);
    m_running = true;
    if (!EnhanceService::instance()->download(m_manifestId, &error)) {
        m_running = false;
        m_status->setText(error);
        m_download->setEnabled(true);
    }
}

void EnhanceDownloadDialog::reject() {
    if (m_running) {
        // (What has arrived is kept as a partial file: the next download goes on from it.)
        m_running = false;
        if (EnhanceService* service = EnhanceService::existing()) {
            service->cancelDownload();
        }
    }
    QDialog::reject();
}

} // namespace pose
