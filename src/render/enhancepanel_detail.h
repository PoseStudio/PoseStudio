// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancepanel_detail.h
 * @brief What the AI Enhance tab's translation units share and nobody else needs: how a list of
 *        files is told in a tooltip, and how a link opens a folder or a web page.
 *
 * PRIVATE to enhancepanel*.cpp (the `_detail.h` convention: never included from another header).
 */

#ifndef ENHANCEPANEL_DETAIL_H
#define ENHANCEPANEL_DETAIL_H

#include "enhancemodelstore.h"
#include "runmode.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVector>

namespace pose::enhancepanel {

/// How many files a tooltip names before it says "… and N more".
inline constexpr int kMostListed = 20;

/// @p lines as a tooltip's text, one a line, cut at kMostListed with "… and N more".
inline QString listed(QStringList lines) {
    const int more = static_cast<int>(lines.size()) - kMostListed;
    if (more > 0) {
        lines = lines.mid(0, kMostListed);
        lines << QCoreApplication::translate("pose::EnhancePanel", "… and %1 more").arg(more);
    }
    return lines.join(QLatin1Char('\n'));
}

/// The files a helper refused, each with its reason ("name: why"), as a tooltip's text.
inline QString listedRefused(const QVector<EnhanceRefusedFile>& refused) {
    QStringList lines;
    for (const EnhanceRefusedFile& file : refused) {
        lines << QStringLiteral("%1: %2").arg(QFileInfo(file.path).fileName(), file.reason);
    }
    return listed(lines);
}

/// The greyed line that says a helper is still reading @p unread new files.
inline QString readingLine(int unread) {
    return unread == 1 ? QCoreApplication::translate("pose::EnhancePanel", "Reading 1 new file…")
                       : QCoreApplication::translate("pose::EnhancePanel", "Reading %1 new files…").arg(unread);
}

/// A LINK TO A FOLDER: @p folder made if it is not there and opened in the file manager. A
/// scripted run opens no window of another program: it says which folder it would open, under
/// @p what ("the models folder").
inline void openFolder(const char* what, const QString& folder) {
    if (RunMode::isolated()) {
        qInfo().noquote() << "[enhance]" << what << QDir::toNativeSeparators(folder);
        return;
    }
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

/// A LINK TO A WEB PAGE: @p url opened in the web browser — in a scripted run, only said.
inline void openPage(const char* what, const QUrl& url) {
    if (RunMode::isolated()) {
        qInfo().noquote() << "[enhance]" << what << url.toString(QUrl::FullyEncoded);
        return;
    }
    QDesktopServices::openUrl(url);
}

} // namespace pose::enhancepanel

#endif // ENHANCEPANEL_DETAIL_H
