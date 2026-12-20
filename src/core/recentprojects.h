// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file recentprojects.h
 * @brief File → Open Recent's list: the projects (.pss) that were last the scene's document — the
 *        one reader and the one writer of that preference.
 *
 * A project joins the list when it BECOMES THE DOCUMENT — opened (File → Open, Open Recent, a
 * library tab, the command line) or saved (Save, Save As) — moving to the top if it was there
 * already (DocumentActions notes it from the document's own change: shell/documentactions.h).
 * The list is MOST RECENT FIRST, each project once (PathRules::samePath: any case, either
 * separator), at most kMost long; a path is stored in its clean form
 * (Constants::PREF_RECENT_PROJECTS, a JSON array of strings). A project that is no longer on disk
 * stays listed until it is chosen — then it is taken off with a word to the user — or the list is
 * cleared.
 *
 * QtCore only; the preference goes through PreferencesManager (GUI thread, like every use of it),
 * so in an ISOLATED run (core/runmode.h) the list lives for the run and is never written.
 */

#ifndef RECENTPROJECTS_H
#define RECENTPROJECTS_H

#include <QString>
#include <QStringList>

namespace RecentProjects {

/// How many projects the list keeps.
inline constexpr int kMost = 10;

/// The list as stored, most recent first (paths that are no longer there included).
QStringList list();
/// @p path at the top of the list: made absolute and clean, an earlier entry of it taken out, the
/// list cut to kMost. An empty path changes nothing.
void add(const QString& path);
/// @p path taken off the list (nothing if it is not on it).
void remove(const QString& path);
/// The list emptied.
void clear();

/// The pure rule add() keeps: @p list with @p path at its top, each path once, at most @p most.
QStringList withAtTop(const QStringList& list, const QString& path, int most = kMost);

} // namespace RecentProjects

#endif // RECENTPROJECTS_H
