// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file supportdialog.cpp
 * @brief Implements the Help → Support dialog.
 */

#include "supportdialog.h"

#include "constants.h"
#include "helpwindow.h"

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QLabel>
#include <QUrl>
#include <QVBoxLayout>

namespace {

QString link(const QString &target, const QString &text) {
    // Set the anchor color inline so the rich-text label uses the theme accent.
    return QStringLiteral("<a href=\"%1\" style=\"color:%2;\">%3</a>")
        .arg(target, QString::fromLatin1(Constants::COLOR_ACCENT), text.toHtmlEscaped());
}

} // namespace

SupportDialog::SupportDialog(QWidget *owner)
    : QDialog(owner) {
    setWindowTitle(tr("Support"));
    setAttribute(Qt::WA_DeleteOnClose);

    const QString troubleshooting = QStringLiteral("troubleshooting");
    const QString email = QStringLiteral("community@posestudio.org");
    auto *links = new QLabel(this);
    links->setTextFormat(Qt::RichText);
    links->setTextInteractionFlags(Qt::TextBrowserInteraction);
    links->setText(QStringLiteral("%1<br>%2<br>%3<br>%4<br>%5")
        .arg(link(QStringLiteral("https://discord.gg/SaKvt9aYCM"), tr("Discord")),
             link(QStringLiteral("https://github.com/PoseStudio/PoseStudio/discussions"),
                  tr("GitHub Discussions")),
             // (The bug report FORM, which asks for the steps, the version and the system: the
             // bare issues/new address opens a blank issue.)
             link(QStringLiteral("https://github.com/PoseStudio/PoseStudio/issues/new?template=bug_report.yml"),
                  tr("Report a Bug")),
             link(troubleshooting, tr("Troubleshooting")),
             link(QStringLiteral("mailto:%1").arg(email), tr("Email %1").arg(email))));
    connect(links, &QLabel::linkActivated, this, [this, owner, troubleshooting](const QString &target) {
        if (target == troubleshooting) {
            // Release the modal dialog so the user can use the manual right away.
            close();
            HelpWindow::open(owner, troubleshooting);
        } else {
            QDesktopServices::openUrl(QUrl(target));
        }
    });

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(links);
    layout->addWidget(buttons);
}
