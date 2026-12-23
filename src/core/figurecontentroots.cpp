// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figurecontentroots.cpp
 * @brief Implementation of FigureContentRoots. See figurecontentroots.h.
 */

#include "figurecontentroots.h"

#include "assetlibraries.h"
#include "constants.h" // PREF_FIGURE_CONTENT_ROOTS
#include "preferencesmanager.h"

#include <QDir>
#include <QFileInfo>

#include <algorithm>

namespace FigureContentRoots {

namespace {

// The stored folders as written: one per line, trimmed, the empty lines dropped. Not filtered
// (a folder on a drive that is not plugged in today stays stored) and not de-duplicated.
QStringList storedFolders() {
    const QString stored =
        PreferencesManager::instance().getValue(Constants::PREF_FIGURE_CONTENT_ROOTS).toString();
    QStringList folders;
    for (const QString& line : stored.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty()) {
            folders.append(trimmed);
        }
    }
    return folders;
}

} // namespace

bool sameFolder(const QString& a, const QString& b) {
    return QDir::cleanPath(a).compare(QDir::cleanPath(b), Qt::CaseInsensitive) == 0;
}

QStringList configured() {
    QStringList roots;
    for (const QString& folder : storedFolders()) {
        if (!QDir(folder).exists()) {
            continue;
        }
        bool listed = false;
        for (const QString& root : roots) {
            listed = listed || sameFolder(root, folder);
        }
        if (!listed) {
            roots.append(QDir::cleanPath(folder));
        }
    }
    return roots;
}

bool add(const QString& dir) {
    if (dir.trimmed().isEmpty()) {
        return false;
    }
    const QString cleaned = QDir::cleanPath(dir.trimmed());
    QStringList   folders = storedFolders();
    for (const QString& folder : folders) {
        if (sameFolder(folder, cleaned)) {
            return false; // already present
        }
    }
    folders.append(cleaned);
    PreferencesManager::instance().setValue(Constants::PREF_FIGURE_CONTENT_ROOTS,
                                            folders.join(QLatin1Char('\n')));
    return true;
}

std::vector<std::string> forFile(const QString& path) {
    std::vector<std::string> roots;
    const auto               add = [&roots](const QString& folder) {
        if (folder.trimmed().isEmpty()) {
            return;
        }
        const std::string root = QDir::cleanPath(folder.trimmed()).toStdString();
        if (std::find(roots.begin(), roots.end(), root) == roots.end()) {
            roots.push_back(root);
        }
    };
    QDir dir = QFileInfo(path).absoluteDir();
    for (int level = 0; level < 16; ++level) {
        if (dir.exists(QStringLiteral("Runtime")) || dir.exists(QStringLiteral("runtime")) || dir.exists(QStringLiteral("data"))) {
            add(dir.absolutePath());
            break;
        }
        if (!dir.cdUp()) {
            break;
        }
    }
    for (const QString& root : configured()) {
        add(root);
    }
    for (const QString& root : AssetLibraries::enabledPaths()) {
        add(root);
    }
    return roots;
}

} // namespace FigureContentRoots
