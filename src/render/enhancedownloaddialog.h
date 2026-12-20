// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file enhancedownloaddialog.h
 * @brief The AI Enhance pass's first use: a standard model's files are downloaded only when the
 *        user says so, in this dialog — what they are, how big, under which licenses, from where
 *        and to where — and with their progress (EnhanceService::download, enhancedownloader.h).
 *
 * A download stopped (Cancel, a closed dialog, a dropped connection given up on) keeps what has
 * arrived: the next one goes on from there. Nothing is downloaded in a scripted run.
 */

#ifndef POSESTUDIO_ENHANCEDOWNLOADDIALOG_H
#define POSESTUDIO_ENHANCEDOWNLOADDIALOG_H

#include <QDialog>
#include <QString>

class QLabel;
class QProgressBar;
class QPushButton;

namespace pose {

class EnhanceDownloadDialog final : public QDialog {
    Q_OBJECT

public:
    /// Offers @p manifestId's download and runs it; true once its files are all here.
    static bool offer(QWidget* parent, const QString& manifestId);

protected:
    void reject() override;

private:
    EnhanceDownloadDialog(QWidget* parent, const QString& manifestId);

    void startDownload();

    QString m_manifestId;
    QLabel* m_status = nullptr;
    QProgressBar* m_progress = nullptr;
    QPushButton* m_download = nullptr;
    bool m_running = false;
};

} // namespace pose

#endif // POSESTUDIO_ENHANCEDOWNLOADDIALOG_H
