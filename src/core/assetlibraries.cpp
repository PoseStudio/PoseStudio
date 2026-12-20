// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file assetlibraries.cpp
 * @brief Implementation of the AssetLibraries repository. See assetlibraries.h.
 */

#include "assetlibraries.h"

#include "builtinlibrary.h"
#include "database.h"
#include "librarypaths.h"
#include "pathrules.h"

#include <QDebug>
#include <QDir>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>

#include <algorithm>

namespace AssetLibraries {

QList<Library> enabled() {
    QList<Library> builtIn;
    QList<Library> user;

    QSqlQuery query(appDatabase());
    if (!query.exec(QStringLiteral(
            "SELECT AssetLibraryID, AssetLibraryPath, AssetLibraryIsBuiltIn FROM AssetLibraries "
            "WHERE AssetLibraryEnabled = 1"))) {
        qWarning() << "[!] Failed to load asset libraries:" << query.lastError().text();
        return {};
    }
    // THE BUILT-IN LIBRARY IS WHERE THIS COPY HAS IT (BuiltInLibrary::root), whatever its row
    // says. The row is pointed at the launching copy's folder at every launch
    // (core/database.cpp, syncBuiltInLibraryRow), and the database is one file for every copy on
    // the machine: with two copies running — an installed one and a developer's build — the one
    // started later re-pointed the row under the other, whose next Refresh then listed the other
    // copy's folder as its tree's first root, under that folder's name. So the row says THAT
    // there is a built-in library and gives it its id; its place is asked of this copy. (And a
    // user row that names this copy's built-in folder — registered from the other copy, whose
    // row check could not know it — is that same library, listed once.)
    const QString builtInRoot = BuiltInLibrary::root();
    while (query.next()) {
        Library lib;
        lib.id = query.value(0).toInt();
        lib.builtIn = query.value(2).toBool();
        lib.path = lib.builtIn ? builtInRoot : query.value(1).toString();
        if (!lib.builtIn && PathRules::samePath(lib.path, builtInRoot)) {
            continue;
        }
        (lib.builtIn ? builtIn : user).append(lib);
    }

    // User libraries are alphabetized by folder NAME (see the header for why not full path).
    std::sort(user.begin(), user.end(), [](const Library& a, const Library& b) {
        return QDir(a.path).dirName().compare(QDir(b.path).dirName(), Qt::CaseInsensitive) < 0;
    });
    return builtIn + user;
}

QList<Library> userManaged() {
    QList<Library> libraries;
    QSqlQuery query(appDatabase());
    if (!query.exec(QStringLiteral(
            "SELECT AssetLibraryID, AssetLibraryPath FROM AssetLibraries "
            "WHERE AssetLibraryIsBuiltIn = 0 ORDER BY AssetLibraryPath COLLATE NOCASE"))) {
        // Surface the failure — an empty list from a silent error reads as "my libraries are gone".
        qWarning() << "[!] Failed to load asset libraries:" << query.lastError().text();
        return {};
    }
    while (query.next()) {
        Library lib;
        lib.id = query.value(0).toInt();
        lib.path = query.value(1).toString();
        lib.builtIn = false;
        libraries.append(lib);
    }
    return libraries;
}

QStringList enabledPaths() {
    QStringList paths;
    const QList<Library> libraries = enabled();
    paths.reserve(libraries.size());
    for (const Library& lib : libraries) paths.append(lib.path);
    return paths;
}

AddResult add(const QString& path) {
    // STORED CLEAN (forward slashes, no trailing separator): the table's UNIQUE constraint
    // compares strings, so "D:/Lib" and "D:/Lib/" — or one typed with backslashes — were two
    // libraries of one folder, listed twice.
    const QString folder = PathRules::cleanedPath(path);
    if (folder.isEmpty()) {
        return AddResult::Failed;
    }
    // … and a folder that is registered already under ANOTHER SPELLING (another case, on the
    // file systems that do not tell case apart; a row from before paths were cleaned) is that
    // library, not a new one. The built-in library's folder is among the rows — and is this
    // copy's own whatever its row says (enabled() explains: another running copy may have
    // re-pointed the row).
    if (PathRules::samePath(BuiltInLibrary::root(), folder)) {
        return AddResult::AlreadyRegistered;
    }
    {
        QSqlQuery existing(appDatabase());
        if (existing.exec(QStringLiteral("SELECT AssetLibraryPath FROM AssetLibraries"))) {
            while (existing.next()) {
                if (PathRules::samePath(existing.value(0).toString(), folder)) {
                    return AddResult::AlreadyRegistered;
                }
            }
        }
    }
    QSqlQuery query(appDatabase());
    query.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO AssetLibraries (AssetLibraryPath) VALUES (:path)"));
    query.bindValue(QStringLiteral(":path"), folder);
    if (!query.exec()) {
        qWarning() << "[!] Failed to add asset library:" << query.lastError().text();
        return AddResult::Failed;
    }
    // INSERT OR IGNORE "succeeds" with zero rows on the UNIQUE(AssetLibraryPath) conflict.
    if (query.numRowsAffected() == 0) return AddResult::AlreadyRegistered;
    LibraryPaths::invalidateCache(); // the user-library root may now resolve differently
    return AddResult::Added;
}

bool remove(int id) {
    QSqlQuery query(appDatabase());
    query.prepare(QStringLiteral("DELETE FROM AssetLibraries WHERE AssetLibraryID = :id"));
    query.bindValue(QStringLiteral(":id"), id);
    if (!query.exec()) {
        qWarning() << "[!] Failed to remove asset library:" << query.lastError().text();
        return false;
    }
    LibraryPaths::invalidateCache(); // the removed row may have been the user-library root
    return true;
}

} // namespace AssetLibraries
