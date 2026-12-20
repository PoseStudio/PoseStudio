// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file recentprojects.cpp
 * @brief File → Open Recent's list (see recentprojects.h).
 */

#include "recentprojects.h"

#include "constants.h"
#include "pathrules.h"
#include "preferencesmanager.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

namespace RecentProjects {

namespace {

void store(const QStringList& paths) {
    QJsonArray array;
    for (const QString& path : paths) {
        array.append(path);
    }
    PreferencesManager::instance().setValue(Constants::PREF_RECENT_PROJECTS,
                                            QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
}

} // namespace

QStringList list() {
    const QString stored = PreferencesManager::instance().getValue(Constants::PREF_RECENT_PROJECTS).toString();
    QStringList paths;
    // (A stored value that is no JSON array — or none — is an empty list.)
    const QJsonArray array = QJsonDocument::fromJson(stored.toUtf8()).array();
    for (const QJsonValue& value : array) {
        const QString path = value.toString();
        if (!path.isEmpty()) {
            paths << path;
        }
    }
    return withAtTop(paths, QString()); // (as the rule keeps it: each once, at most kMost)
}

QStringList withAtTop(const QStringList& list, const QString& path, int most) {
    QStringList out;
    if (!path.isEmpty()) {
        out << PathRules::cleanedPath(path);
    }
    for (const QString& entry : list) {
        if (out.size() >= most) {
            break;
        }
        bool there = false;
        for (const QString& kept : out) {
            there = there || PathRules::samePath(kept, entry);
        }
        if (!there && !entry.isEmpty()) {
            out << PathRules::cleanedPath(entry);
        }
    }
    return out;
}

void add(const QString& path) {
    if (path.isEmpty()) {
        return;
    }
    const QStringList before = list();
    const QStringList after = withAtTop(before, QFileInfo(path).absoluteFilePath());
    if (after != before) {
        store(after);
    }
}

void remove(const QString& path) {
    QStringList paths = list();
    QStringList kept;
    for (const QString& entry : paths) {
        if (!PathRules::samePath(entry, path)) {
            kept << entry;
        }
    }
    if (kept.size() != paths.size()) {
        store(kept);
    }
}

void clear() {
    if (!list().isEmpty()) {
        store(QStringList());
    }
}

} // namespace RecentProjects
