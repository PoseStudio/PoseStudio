// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file filedialogs.cpp
 * @brief Implementation of FileDialogs: the open and the save dialog with the application's
 *        rules (see filedialogs.h).
 */

#include "filedialogs.h"

#include "preferencesmanager.h"

#include <QCoreApplication> // translate(): a namespace has no tr()
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

namespace {

/// The folder a dialog for @p prefKey starts in (Documents until one is remembered).
QString startFolder(const char* prefKey) {
    return PreferencesManager::instance().rememberedDirectoryOrDocuments(QLatin1String(prefKey));
}

/// Remembers the folder of the file just chosen, for the next dialog of its kind.
void rememberFolderOf(const char* prefKey, const QString& file) {
    PreferencesManager::instance().setValue(QLatin1String(prefKey), QFileInfo(file).absolutePath());
}

} // namespace

QString FileDialogs::openFileName(QWidget* parent, const QString& title, const char* prefKey, const QString& filter) {
    const QString path = QFileDialog::getOpenFileName(parent, title, startFolder(prefKey), filter);
    if (!path.isEmpty()) {
        rememberFolderOf(prefKey, path);
    }
    return path;
}

QString FileDialogs::saveFileName(QWidget* parent, const QString& title, const char* prefKey, const QString& filter,
                                  const QString& suffix) {
    QString path = QFileDialog::getSaveFileName(parent, title, startFolder(prefKey), filter);
    if (path.isEmpty()) {
        return {}; // the user cancelled
    }
    const QString extension = QLatin1Char('.') + suffix;
    if (!path.endsWith(extension, Qt::CaseInsensitive)) {
        // The dialog returned the name as typed (see the header for which dialogs do): the file
        // that will be written is another one than the dialog asked about, so the question is
        // asked here.
        path += extension;
        if (QFileInfo::exists(path)) {
            const QMessageBox::StandardButton answer = QMessageBox::question(
                parent, title,
                QCoreApplication::translate("FileDialogs", "A file named \"%1\" is already in this folder:\n%2\n\nReplace it?")
                    .arg(QFileInfo(path).fileName(), QDir::toNativeSeparators(QFileInfo(path).absolutePath())),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (answer != QMessageBox::Yes) {
                return {};
            }
        }
    }
    rememberFolderOf(prefKey, path);
    return path;
}
