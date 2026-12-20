// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file recentprojectsmenu.h
 * @brief File → Open Recent: the projects that were last the scene's document
 *        (core/recentprojects.h), as a submenu that lists them afresh each time it opens.
 *
 * An entry is the project's file name — with its folder's name beside it where two entries share
 * a file name — numbered 1 to 9 for the keyboard, the full path in its tooltip; choosing it asks
 * for the project to be opened (openRequested: DocumentActions::openProjectFile, with its
 * unsaved-changes prompt). A project that is no longer there is taken off the list, with a word
 * to the user. Under the entries: Clear Recent Projects. With no projects, one greyed line says so.
 *
 * openEntry and clearList are slots so the scripted test can drive the menu without opening it
 * (`ui call file.recent 0 openEntry <n>`; the menu carries the testId "file.recent").
 */

#ifndef RECENTPROJECTSMENU_H
#define RECENTPROJECTSMENU_H

#include <QMenu>

class RecentProjectsMenu : public QMenu {
    Q_OBJECT

public:
    explicit RecentProjectsMenu(const QString& title, QWidget* parent = nullptr);

signals:
    /// A project chosen: open it (the project at @p path is there, as far as a look at the disk says).
    void openRequested(const QString& path);

public slots:
    /// The entries made again from the list as it stands (on every opening of the menu).
    void rebuild();
    /// Entry @p index (0 = the most recent) chosen, as a click on it does.
    void openEntry(int index);
    /// Clear Recent Projects.
    void clearList();
};

#endif // RECENTPROJECTSMENU_H
