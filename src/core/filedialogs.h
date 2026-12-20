// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file filedialogs.h
 * @brief THE FILE MENU'S TWO DIALOGS: "ask for a file to open" and "ask for a file to save",
 *        each with the rules every such dialog of the application follows.
 *
 * The rules, said once:
 *
 *   - THE DIALOG STARTS WHERE THE USER WAS LAST TIME for that kind of file: the folder
 *     remembered under a preference key (Constants::PREF_LAST_…_DIR), or Documents until one is
 *     remembered or when the remembered folder has gone (PreferencesManager::rememberedDirectory).
 *   - THE CHOSEN FILE'S FOLDER IS REMEMBERED under the same key as soon as a file is chosen.
 *   - A SAVED FILE HAS ITS EXTENSION, AND NOTHING IS REPLACED WITHOUT A QUESTION. Whether the
 *     platform's dialog adds the filter's extension to a name typed without one differs: the
 *     Windows and macOS dialogs do, and ask about the name that will be written; Qt's own dialog
 *     and the GTK one return the name as typed. So saveFileName() adds the extension where it is
 *     missing — and, having changed the name the dialog asked about, asks ITSELF before a file of
 *     the new name is replaced. (Without that, typing "walk" in a folder that held "walk.pose"
 *     wrote over the pose in silence wherever the dialog does not add the extension.)
 *
 * Qt GUI thread only: both show a modal dialog and read / write PreferencesManager. For the
 * dialogs of other parts of the application — a render's Save Image, a material's Save, a
 * package's export — the same two calls serve.
 */

#ifndef FILEDIALOGS_H
#define FILEDIALOGS_H

#include <QString>

class QWidget;

namespace FileDialogs {

/// Asks for an existing file to open. @p prefKey names the remembered folder the dialog starts
/// in and the chosen file's folder is stored under; @p filter is a QFileDialog name filter
/// ("Pose Files (*.pose)"). Returns the chosen file's path, "" if the user cancelled.
QString openFileName(QWidget* parent, const QString& title, const char* prefKey, const QString& filter);

/// Asks for a file to save to. As openFileName(), and the returned name always ends in
/// ".@p suffix" (given without its dot: "pose"): where the dialog returned a name without it,
/// the extension is added and — if a file of that name is already there — the user is asked
/// whether to replace it. Returns "" if the user cancelled the dialog or declined to replace.
QString saveFileName(QWidget* parent, const QString& title, const char* prefKey, const QString& filter,
                     const QString& suffix);

} // namespace FileDialogs

#endif // FILEDIALOGS_H
