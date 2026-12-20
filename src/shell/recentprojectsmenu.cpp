// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file recentprojectsmenu.cpp
 * @brief File → Open Recent (see recentprojectsmenu.h).
 */

#include "recentprojectsmenu.h"

#include "recentprojects.h"
#include "runmode.h"

#include <QAction>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>

RecentProjectsMenu::RecentProjectsMenu(const QString& title, QWidget* parent) : QMenu(title, parent) {
    setProperty("testId", QStringLiteral("file.recent"));
    setProperty("uishot", QStringLiteral("recentmenu")); // (a script's uishot draws it, filled as opening it fills it)
    setToolTipsVisible(true); // (an entry's tooltip is its full path)
    connect(this, &QMenu::aboutToShow, this, &RecentProjectsMenu::rebuild);
}

void RecentProjectsMenu::rebuild() {
    clear();
    const QStringList paths = RecentProjects::list();
    if (paths.isEmpty()) {
        addAction(tr("No Recent Projects"))->setEnabled(false);
    }
    for (int i = 0; i < paths.size(); ++i) {
        const QFileInfo info(paths[i]);
        QString name = info.fileName();
        // Two entries of one file name: the folder's name tells them apart.
        int sameName = 0;
        for (const QString& other : paths) {
            sameName += QFileInfo(other).fileName().compare(name, Qt::CaseInsensitive) == 0 ? 1 : 0;
        }
        if (sameName > 1) {
            name = tr("%1  (%2)").arg(name, info.dir().dirName());
        }
        name.replace(QLatin1Char('&'), QStringLiteral("&&")); // (an & in a name is no mnemonic)
        const QString label = i < 9 ? QStringLiteral("&%1  %2").arg(i + 1).arg(name) : name;
        QAction* entry = addAction(label);
        entry->setToolTip(QDir::toNativeSeparators(paths[i]));
        connect(entry, &QAction::triggered, this, [this, i] { openEntry(i); });
    }
    addSeparator();
    QAction* clearAction = addAction(tr("Clear Recent Projects"));
    clearAction->setEnabled(!paths.isEmpty());
    connect(clearAction, &QAction::triggered, this, &RecentProjectsMenu::clearList);
}

void RecentProjectsMenu::openEntry(int index) {
    const QStringList paths = RecentProjects::list();
    if (index < 0 || index >= paths.size()) {
        return;
    }
    const QString path = paths[index];
    if (!QFileInfo(path).isFile()) {
        // Moved, renamed or deleted since: off the list, and the user told why nothing opened.
        RecentProjects::remove(path);
        if (RunMode::probing()) {
            qInfo().noquote() << "[project] no longer there, taken off Open Recent:" << path;
        } else {
            QMessageBox::information(parentWidget(), tr("Open Recent"),
                                     tr("This project is no longer there:\n%1\n\nIt has been taken off the Open Recent "
                                        "list.")
                                         .arg(QDir::toNativeSeparators(path)));
        }
        return;
    }
    emit openRequested(path);
}

void RecentProjectsMenu::clearList() {
    RecentProjects::clear();
}
