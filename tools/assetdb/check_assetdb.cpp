// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_assetdb.cpp
 * @brief The library browsers' data layer on a database of its own (CTest `asset-db-check`).
 *
 * The Asset Manager and the Materials Library are one widget class built twice over one
 * database (assets/assetmanagerscope.h). What keeps the two apart, and what they share, is in
 * the data layer, and that is what is checked here — on an in-memory SQLite database opened
 * under the application's connection name, so the real AssetDb statements run and nothing of
 * the user's is touched:
 *
 * - THE MIGRATION: a database made before collections had a scope gets the column from
 *   ensureSchemaCurrent() (the steps initializeDatabase runs), its collections become the
 *   Asset Manager's, and running the steps again changes nothing.
 * - A FRESH INSTALL: the schema file (resources/database/initialize.sql) creates the same
 *   column, so the two ways a database comes to be cannot drift apart.
 * - COLLECTIONS BELONG TO ONE BROWSER: each lists only its own, at every depth; a new one is
 *   named against its own siblings (a "New Collection" in each, not "New Collection (2)").
 * - FAVORITES ARE SHARED: one list, of which a scoped browser shows the part under its roots
 *   (AssetScan::pathsWithin) — and reordering that part leaves every other favorite in its
 *   place, where numbering the part alone would have shuffled it in among the others.
 * - favoritesRevision() counts the changes a browser on display has to catch up with.
 * - HIDDEN NAMES (core/hiddennames.h), on folders made in the OS temp directory: a file or a
 *   folder whose name begins with a dot is in no listing the browsers are built from — not a
 *   folder of the tree, not an asset, not a thumbnail, not a reason to call its parent a hit —
 *   and a folder named `textures` is an ordinary folder.
 * - THE THUMBNAIL RULE (assets/assetscan.h): which picture an asset wears. The three ways content
 *   names a thumbnail — `Name.png`, `Name.duf.png`, and a larger `Name.tip.png` — each still
 *   pair with `Name.duf`; two assets whose names differ only after a dot (`Material.001`,
 *   `Material.002`) each wear their own picture; and one with no picture of its own is an asset
 *   still, as it was when the first dot alone decided.
 * - THE BUILT-IN LIBRARY AND THE USER'S (core/builtinlibrary.h, core/librarypaths.h): where the
 *   built-in library is found for an installed copy, a developer's build and under the lever,
 *   and which of them is read-only; the HDRI menu's list over both libraries — one category
 *   where both have it, a copy listed once, a file that only shares a name listed twice — and
 *   the Materials Library's roots and what they are called.
 * - A COUNT THAT CANNOT BE READ: a collection's item and sub-collection counts answer -1, and the
 *   collection is then not "empty" (the menu's Delete Collection must stay off).
 * - THE PATH RULES (core/pathrules.h) and what follows from them: an asset folder is registered
 *   once whatever spelling it is given in; nothing is made at startup for a user library that is
 *   not there; the Materials folder is the one the library has, in its own case.
 * - A SETTING SET TO NOTHING IS STORED AS NOTHING (core/preferencesmanager.cpp): a value of
 *   QString() — the Render window's prompt put back to the model's own — is written as an empty
 *   text, where Qt binds it as SQL NULL, which the NOT NULL column refused: the write failed and
 *   the old value came back at the next start.
 * - AN ISOLATED SCRIPTED RUN (core/database.cpp, RunMode::isolated): the application's own
 *   initializeDatabase() on a "user database" file the check writes into a test folder of its
 *   own — the run's database is a copy in memory, row for row, and the file is not touched.
 *
 * Exit code = number of failed checks (0 = green).
 */

#include "assetdb.h"
#include "assetlibraries.h"
#include "assetscan.h"
#include "builtinlibrary.h"
#include "constants.h"
#include "database.h"
#include "librarypaths.h"
#include "pathrules.h"
#include "preferencesmanager.h"
#include "runmode.h"

#include "checktool.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>

#include <cstdio>

namespace {

using checktool::check;

bool run(const QString& sql) {
    QSqlQuery q(appDatabase());
    if (!q.exec(sql)) {
        std::printf("     sql failed: %s\n     %s\n", qPrintable(sql), qPrintable(q.lastError().text()));
        return false;
    }
    return true;
}

/// A new, empty in-memory database under the application's connection name (replacing the one
/// before it): appDatabase() then hands it to every AssetDb call.
bool openFreshDatabase() {
    const QString name = QLatin1String(kDatabaseConnectionName);
    if (QSqlDatabase::contains(name)) {
        QSqlDatabase::database(name).close();
        QSqlDatabase::removeDatabase(name);
    }
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    db.setDatabaseName(QStringLiteral(":memory:"));
    return db.open();
}

bool hasColumn(const QString& table, const QString& column) {
    QSqlQuery q(appDatabase());
    if (!q.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table))) return false;
    while (q.next()) {
        if (q.value(QStringLiteral("name")).toString() == column) return true;
    }
    return false;
}

QStringList names(const QList<AssetDb::CollectionRow>& rows) {
    QStringList out;
    for (const AssetDb::CollectionRow& row : rows) out << row.name;
    return out;
}

/// The schema file's statements, split by the application's own splitter (database.h) — so the
/// check runs exactly what a fresh install runs, never a copy of the rule.
QStringList schemaStatements(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    return splitSchemaStatements(QString::fromUtf8(file.readAll()));
}

const QString kMaterials = QStringLiteral("materials");

/// The schema file as this build embeds it — where the application reads it from (database.cpp).
constexpr const char* kSchemaResource = ":/resources/database/initialize.sql";

void checkMigration() {
    checktool::section("a database from before collections had a scope");
    check(openFreshDatabase(), "an in-memory database opens under the application's connection name");

    // The tables as releases through 0.4.4 created them.
    run(QStringLiteral("CREATE TABLE Favorites(FavoriteID INTEGER PRIMARY KEY AUTOINCREMENT, "
                       "FavoritePath TEXT NOT NULL UNIQUE, FavoriteSortOrder INTEGER NOT NULL DEFAULT 0)"));
    run(QStringLiteral("CREATE TABLE AssetCollections(AssetCollectionID INTEGER PRIMARY KEY AUTOINCREMENT, "
                       "AssetCollectionName TEXT NOT NULL, AssetCollectionParentID INTEGER NOT NULL DEFAULT 0)"));
    run(QStringLiteral("CREATE TABLE AssetCollectionItems(AssetCollectionItemID INTEGER PRIMARY KEY AUTOINCREMENT, "
                       "AssetCollectionItemPath TEXT NOT NULL, AssetCollectionItemCol INTEGER NOT NULL DEFAULT 0, "
                       "AssetCollectionItemSortOrder INTEGER NOT NULL DEFAULT 0, "
                       "UNIQUE(AssetCollectionItemPath, AssetCollectionItemCol) ON CONFLICT IGNORE)"));
    run(QStringLiteral("CREATE TABLE AssetLibraries(AssetLibraryID INTEGER PRIMARY KEY AUTOINCREMENT, "
                       "AssetLibraryPath TEXT NOT NULL UNIQUE, AssetLibraryEnabled INTEGER DEFAULT 1, "
                       "AssetLibraryIsBuiltIn INTEGER NOT NULL DEFAULT 0)"));
    run(QStringLiteral("INSERT INTO AssetCollections (AssetCollectionName, AssetCollectionParentID) VALUES ('Characters', 0)"));
    run(QStringLiteral("INSERT INTO AssetCollections (AssetCollectionName, AssetCollectionParentID) VALUES ('Elves', 1)"));
    run(QStringLiteral("INSERT INTO AssetCollectionItems (AssetCollectionItemPath, AssetCollectionItemCol) "
                       "VALUES ('D:/Content/People/Elena.duf', 1)"));
    check(!hasColumn(QStringLiteral("AssetCollections"), QStringLiteral("AssetCollectionScope")),
          "the old table has no scope column");

    QSqlDatabase db = appDatabase();
    ensureSchemaCurrent(db);
    check(hasColumn(QStringLiteral("AssetCollections"), QStringLiteral("AssetCollectionScope")),
          "the schema steps add the scope column");
    check(names(AssetDb::allCollections()) == QStringList({QStringLiteral("Characters"), QStringLiteral("Elves")}),
          "the collections that were there are the Asset Manager's");
    check(AssetDb::allCollections(kMaterials).isEmpty(), "and none of them is the Materials Library's");
    check(AssetDb::collectionItemPaths(1) == QStringList{QStringLiteral("D:/Content/People/Elena.duf")},
          "their items are untouched");

    ensureSchemaCurrent(db);
    check(names(AssetDb::allCollections()).size() == 2 && AssetDb::allCollections(kMaterials).isEmpty(),
          "running the schema steps again changes nothing");
}

void checkFreshSchema(const QString& schemaPath) {
    checktool::section("a fresh install's schema (initialize.sql)");
    const QStringList statements = schemaStatements(schemaPath);
    check(!statements.isEmpty(), "the schema file is read");
    check(openFreshDatabase(), "a second empty database opens");
    bool allRan = true;
    for (const QString& statement : statements) allRan = run(statement) && allRan;
    check(allRan, "every statement of the schema file runs");
    check(hasColumn(QStringLiteral("AssetCollections"), QStringLiteral("AssetCollectionScope")),
          "the schema file creates the scope column itself");

    QSqlDatabase db = appDatabase();
    ensureSchemaCurrent(db);
    check(AssetDb::createCollection(QStringLiteral("Props"), 0) > 0
              && names(AssetDb::allCollections()) == QStringList{QStringLiteral("Props")},
          "a collection is created and listed on it after the schema steps");
}

/// The Preferences row stored under `key`, read off the database itself (not the cache).
/// `*exists` says whether there is a row; a SQL NULL reads as a null QString.
QString storedPreference(const QString& key, bool* exists) {
    QSqlQuery q(appDatabase());
    q.prepare(QStringLiteral("SELECT PreferenceValue FROM Preferences WHERE PreferenceName = :key"));
    q.bindValue(QStringLiteral(":key"), key);
    *exists = q.exec() && q.next();
    return *exists ? q.value(0).toString() : QString();
}

void checkPreferenceWrites() {
    checktool::section("a setting set to nothing is stored as nothing (the fresh database's Preferences)");
    PreferencesManager& prefs = PreferencesManager::instance();
    const QString prompt = QStringLiteral("CheckPrompt");
    bool exists = false;
    prefs.setValue(prompt, QStringLiteral("an edited prompt"));
    check(storedPreference(prompt, &exists) == QStringLiteral("an edited prompt") && exists,
          "a text is written to the database");
    // The Render window's prompt put back to the model's own is QString(): null as well as empty.
    prefs.setValue(prompt, QString());
    const QString after = storedPreference(prompt, &exists);
    check(exists && after.isEmpty(), "QString() replaces it with an empty text: the edited value is gone");
    check(prefs.getValue(prompt).toString().isEmpty(), "and the cache says the same");
    const QString negative = QStringLiteral("CheckNegative");
    prefs.setValue(negative, QString());
    storedPreference(negative, &exists);
    check(exists, "a setting first written as QString() gets its row (an empty one)");
    prefs.setValue(prompt, QStringLiteral("edited again"));
    prefs.setValue(prompt, QVariant());
    check(storedPreference(prompt, &exists).isEmpty() && exists, "an invalid QVariant is stored as an empty text too");
    // What the next start reads: the table loaded into the cache afresh.
    prefs.setValue(prompt, QStringLiteral("edited a third time"));
    prefs.setValue(prompt, QString());
    prefs.loadFromDatabase();
    check(prefs.getValue(prompt, QStringLiteral("absent")).toString().isEmpty(),
          "loaded again, as at the next start, the setting is empty: the edited value is not back");
}

void checkCollections() {
    checktool::section("collections belong to one browser");
    // (On the fresh database: the Asset Manager has "Props".)
    const int skin = AssetDb::createCollection(QStringLiteral("Skin"), 0, kMaterials);
    const int metals = AssetDb::createCollection(QStringLiteral("Metals"), 0, kMaterials);
    check(skin > 0 && metals > 0, "the Materials Library creates collections of its own");
    check(names(AssetDb::allCollections(kMaterials)) == QStringList({QStringLiteral("Metals"), QStringLiteral("Skin")}),
          "it lists them, by name");
    check(names(AssetDb::allCollections()) == QStringList{QStringLiteral("Props")},
          "the Asset Manager does not see them");

    const int freckled = AssetDb::createCollection(QStringLiteral("Freckled"), skin, kMaterials);
    QList<AssetDb::CollectionRow> rows = AssetDb::allCollections(kMaterials);
    bool nested = false;
    for (const AssetDb::CollectionRow& row : rows) nested = nested || (row.id == freckled && row.parentId == skin);
    check(nested && rows.size() == 3, "a sub-collection is listed with its parent, in its browser alone");

    // Naming: each browser against its own siblings.
    check(AssetDb::createCollection(QStringLiteral("New Collection"), 0) > 0, "the Asset Manager makes a 'New Collection'");
    check(AssetDb::uniqueCollectionName(QStringLiteral("New Collection"), 0, kMaterials) == QStringLiteral("New Collection"),
          "the Materials Library's first is still plain 'New Collection'");
    check(AssetDb::uniqueCollectionName(QStringLiteral("New Collection"), 0) == QStringLiteral("New Collection (2)"),
          "the Asset Manager's second is 'New Collection (2)'");
    AssetDb::createCollection(QStringLiteral("New Collection"), 0, kMaterials);
    check(AssetDb::uniqueCollectionName(QStringLiteral("New Collection"), 0, kMaterials) == QStringLiteral("New Collection (2)"),
          "and the Materials Library's second likewise");
    check(AssetDb::uniqueCollectionName(QStringLiteral("Freckled"), skin, kMaterials) == QStringLiteral("Freckled (2)"),
          "a sub-collection is named against its siblings");

    // Items, rename, re-parent and delete go by id, whoever owns the collection.
    check(AssetDb::addCollectionItem(QStringLiteral("D:/Lib/Materials/Skin/pale.psm"), skin)
              && AssetDb::addCollectionItem(QStringLiteral("D:/Lib/Materials/Skin/tan.psm"), skin)
              && AssetDb::collectionItemPaths(skin).size() == 2,
          "items are filed into a Materials Library collection");
    check(AssetDb::setCollectionOrder(skin, {QStringLiteral("D:/Lib/Materials/Skin/tan.psm"),
                                             QStringLiteral("D:/Lib/Materials/Skin/pale.psm")})
              && AssetDb::collectionItemPaths(skin).first().endsWith(QStringLiteral("tan.psm")),
          "and keep their manual order");
    check(AssetDb::renameCollection(metals, QStringLiteral("Metal"))
              && names(AssetDb::allCollections(kMaterials)).contains(QStringLiteral("Metal")),
          "a rename stays in its browser");
    check(AssetDb::reparentCollection(freckled, metals) && AssetDb::collectionIsEmpty(freckled)
              && !AssetDb::collectionIsEmpty(metals),
          "a collection moved under another is that one's content");
    check(AssetDb::collectionItemCount(skin) == 2 && AssetDb::subCollectionCount(skin) == 0 && AssetDb::subCollectionCount(metals) == 1 &&
              AssetDb::collectionItemCount(freckled) == 0,
          "a collection's items and sub-collections are counted apart");
    check(AssetDb::deleteCollection(freckled) && AssetDb::allCollections(kMaterials).size() == 3,
          "a delete removes it from its browser");
    {
        // A collection whose files have all gone still has its ROWS: deleting it takes them along.
        const int gone = AssetDb::createCollection(QStringLiteral("Gone"), 0, kMaterials);
        AssetDb::addCollectionItem(QStringLiteral("Z:/no/such/file.psm"), gone);
        check(AssetDb::collectionItemCount(gone) == 1 && !AssetDb::collectionIsEmpty(gone) && AssetDb::deleteCollection(gone) &&
                  AssetDb::collectionItemCount(gone) == 0 && AssetDb::allCollections(kMaterials).size() == 3,
              "a collection is deleted with the rows of files that are no longer there");
    }
    {
        // SEVERAL ITEMS AT ONCE (a folder made into a collection: the one caller files them into a
        // collection it has just created), and an item taken out of ONE of the two collections
        // it is filed in.
        const QString c = QStringLiteral("D:/Lib/Materials/Wood/oak.psm");
        const QString a = QStringLiteral("D:/Lib/Materials/Wood/ash.psm");
        const QString b = QStringLiteral("D:/Lib/Materials/Wood/birch.psm");
        const int     wood = AssetDb::createCollection(QStringLiteral("Wood"), 0, kMaterials);
        const int     pale = AssetDb::createCollection(QStringLiteral("Pale Woods"), 0, kMaterials);
        check(wood > 0 && pale > 0 && AssetDb::addCollectionItem(c, wood) && AssetDb::addCollectionItems(wood, {a, b, a}) &&
                  AssetDb::collectionItemPaths(wood) == QStringList({c, a, b}),
              "several items filed at once come after what is there, in the order given, each once");
        check(AssetDb::addCollectionItem(a, pale) && AssetDb::removeCollectionItem(a, wood) && AssetDb::collectionItemPaths(wood) == QStringList({c, b}) &&
                  AssetDb::collectionItemPaths(pale) == QStringList{a},
              "an item taken out of one collection stays in the other it is filed in");
        check(AssetDb::removeCollectionItem(QStringLiteral("D:/never/filed.psm"), wood) && AssetDb::collectionItemCount(wood) == 2,
              "taking out an item that is not in the collection changes nothing");
        // (Onto a collection that holds SEVERAL items, each filed one by one and so with a place
        // of its own, a batch comes after ALL of them — not among them.)
        const QString d = QStringLiteral("D:/Lib/Materials/Wood/elm.psm");
        const int     ordered = AssetDb::createCollection(QStringLiteral("Ordered"), 0, kMaterials);
        const QString e = QStringLiteral("D:/Lib/Materials/Wood/fir.psm");
        const bool    filed = ordered > 0 && AssetDb::addCollectionItem(c, ordered) && AssetDb::addCollectionItem(a, ordered) &&
                              AssetDb::addCollectionItems(ordered, {b, d, b}) && AssetDb::addCollectionItem(e, ordered);
        const QStringList inOrder = AssetDb::collectionItemPaths(ordered);
        check(filed && inOrder == QStringList({c, a, b, d, e}),
              "several items filed at once come after EVERY item that is there, and one filed after them comes last", inOrder.join(QStringLiteral(" | ")).toStdString());
        AssetDb::deleteCollection(ordered);
        check(AssetDb::deleteCollection(wood) && AssetDb::deleteCollection(pale) && AssetDb::allCollections(kMaterials).size() == 3,
              "(the two collections are deleted again)");
    }
    check(AssetDb::allCollections().size() == 2, "and through all of it the Asset Manager's are as they were");
}

/// A COUNT THAT CANNOT BE READ IS NOT "NONE": with the tables gone, nothing reads as empty (the
/// menu's Delete Collection stays off). Run LAST: it takes the database's tables away.
void checkCountsFailClosed() {
    checktool::section("a count that cannot be read is not 'none'");
    const bool dropped = run(QStringLiteral("DROP TABLE AssetCollectionItems")) && run(QStringLiteral("DROP TABLE AssetCollections"));
    check(dropped && AssetDb::collectionItemCount(1) == -1 && AssetDb::subCollectionCount(1) == -1 && !AssetDb::collectionIsEmpty(1),
          "with no table to ask, a collection is not reported empty");
}

void checkFavorites() {
    checktool::section("favorites are one list, shown in part");
    const QString root = QStringLiteral("D:/Lib/My PoseStudio Library/Materials");
    const QString a = QStringLiteral("D:/Content/People/Elena.duf");
    const QString m1 = root + QStringLiteral("/Skin/pale.psm");
    const QString b = QStringLiteral("D:/Content/Props/chair.obj");
    const QString m2 = root + QStringLiteral("/Metals/gold.psm");
    const QString m3 = root + QStringLiteral("/glass.psm");
    // Beside the root, with its name as a prefix: not inside it.
    const QString near = QStringLiteral("D:/Lib/My PoseStudio Library/Materials Old/rust.psm");

    const int before = AssetDb::favoritesRevision();
    bool added = true;
    for (const QString& path : {a, m1, b, m2, m3, near}) added = AssetDb::addFavorite(path) && added;
    check(added && AssetDb::favoritePaths() == QStringList({a, m1, b, m2, m3, near}),
          "favorites are listed in the order they were added");
    check(AssetDb::favoritesRevision() > before, "adding counts as a change");

    const QStringList roots{root};
    check(AssetScan::pathsWithin(AssetDb::favoritePaths(), roots) == QStringList({m1, m2, m3}),
          "the Materials Library's part: the favorites under its folder, in order");
    check(AssetScan::pathsWithin({QStringLiteral("d:\\lib\\my posestudio library\\materials\\x.psm")}, roots).size() == 1,
          "a path spelled with another case and separators is still under the folder");
    check(AssetScan::pathsWithin({near, a}, roots).isEmpty(),
          "a folder beside it with its name as a prefix is not");
    check(AssetScan::pathsWithin({m1}, {}).isEmpty() && AssetScan::pathsWithin({}, roots).isEmpty(),
          "no roots, or no paths: nothing");

    // The Materials Library reorders ITS three; the others keep their places.
    int revision = AssetDb::favoritesRevision();
    check(AssetDb::setFavoriteOrder({m3, m1, m2}), "the part is reordered");
    check(AssetDb::favoritePaths() == QStringList({a, m3, b, m1, m2, near}),
          "its members trade places among themselves; every other favorite stays where it was");
    check(AssetDb::favoritesRevision() > revision, "reordering counts as a change");
    check(AssetScan::pathsWithin(AssetDb::favoritePaths(), roots) == QStringList({m3, m1, m2}),
          "and the part reads back in the order it was given");

    // The Asset Manager reorders the whole list: exactly that order.
    check(AssetDb::setFavoriteOrder({near, m2, m1, b, m3, a})
              && AssetDb::favoritePaths() == QStringList({near, m2, m1, b, m3, a}),
          "the whole list reordered is exactly the order given");
    // A grid that left out a favorite whose file is gone (here: b) orders the rest.
    check(AssetDb::setFavoriteOrder({a, m3, m1, m2, near})
              && AssetDb::favoritePaths() == QStringList({a, m3, m1, b, m2, near}),
          "a list that leaves one favorite out keeps that one in its place");
    check(AssetDb::setFavoriteOrder({QStringLiteral("D:/not/a/favorite.obj"), m2, m2, a})
              && AssetDb::favoritePaths() == QStringList({m2, m3, m1, b, a, near}),
          "a path that is no favorite, or named twice, is ignored");

    revision = AssetDb::favoritesRevision();
    check(AssetDb::removeFavorite(m3) && AssetDb::favoritePaths() == QStringList({m2, m1, b, a, near})
              && AssetDb::favoritesRevision() > revision,
          "removing one leaves the rest in order, and counts as a change");

    // A move between a favorite and a collection is one transaction and counts too.
    revision = AssetDb::favoritesRevision();
    AssetDb::Filing from;
    from.favorites = true;
    AssetDb::Filing to;
    to.collectionId = AssetDb::createCollection(QStringLiteral("Gold"), 0, kMaterials);
    check(AssetDb::moveItem(m2, from, to) && !AssetDb::favoritePaths().contains(m2)
              && AssetDb::collectionItemPaths(to.collectionId) == QStringList{m2}
              && AssetDb::favoritesRevision() > revision,
          "a favorite moved into a collection leaves the list and lands in the collection");

    // AN ASSET RENAMED, MOVED OR DELETED ON DISK (the library's file operations, assetstore.h):
    // what is filed under its path follows it, or goes with it.
    checktool::section("filings follow a renamed asset, and go with a deleted one");
    const QString renamed = root + QStringLiteral("/Skin/porcelain.psm");
    const QStringList favoritesBefore = AssetDb::favoritePaths();
    const int         place = static_cast<int>(favoritesBefore.indexOf(m1));
    AssetDb::addCollectionItem(m1, to.collectionId);
    revision = AssetDb::favoritesRevision();
    check(place >= 0 && AssetDb::repathItem(m1, renamed) && AssetDb::favoritePaths().indexOf(renamed) == place &&
              !AssetDb::favoritePaths().contains(m1) && AssetDb::favoritePaths().size() == favoritesBefore.size() &&
              AssetDb::collectionItemPaths(to.collectionId) == QStringList({m2, renamed}) && AssetDb::favoritesRevision() > revision,
          "a renamed asset keeps its place among the favorites and in its collection");
    // Onto a path that is filed already: one filing remains, not two and not none.
    check(favoritesBefore.contains(near) && AssetDb::repathItem(near, renamed) && AssetDb::favoritePaths().count(renamed) == 1 &&
              !AssetDb::favoritePaths().contains(near) && AssetDb::favoritePaths().size() == favoritesBefore.size() - 1,
          "… onto a path that is a favorite already: the two become one");
    check(AssetDb::forgetItem(renamed) && !AssetDb::favoritePaths().contains(renamed) &&
              AssetDb::collectionItemPaths(to.collectionId) == QStringList{m2} && AssetDb::favoritePaths().contains(a),
          "a deleted asset leaves the favorites and its collections; the others stay");
    check(AssetDb::forgetItem(QStringLiteral("D:/never/filed.psm")) && AssetDb::repathItem(QStringLiteral("D:/never/filed.psm"), QStringLiteral("D:/x.psm")),
          "an asset that is filed nowhere is followed and forgotten without complaint");
}

bool touch(const QString& path) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile out(path);
    return out.open(QIODevice::WriteOnly) && out.write("x") == 1;
}

QStringList namesOf(const QFileInfoList& entries) {
    QStringList names;
    for (const QFileInfo& entry : entries) names.append(entry.fileName());
    return names;
}

/// THE HIDDEN-NAME RULE in the scans every browser is built from (assetscan.h).
void checkHiddenNames() {
    checktool::section("a name that begins with a dot is hidden from the library browsers");
    QTemporaryDir temp;
    if (!temp.isValid()) {
        check(false, "a temporary folder for the hidden-name checks");
        return;
    }
    // (The library's own folder has a dot name: a root is shown whatever it is called.)
    const QString lib = temp.path() + QStringLiteral("/.lib");
    bool          made = true;
    for (const char* file : {"Visible/a.psm", "Visible/a.png",
                             "textures/t.psm", "textures/t.png",                 // an ordinary folder now
                             ".hidden/h.psm", ".hidden/h.png",                   // a hidden folder with an asset in it
                             "Visible/.textures/Denim/color.png",                // an asset's texture store
                             "OnlyHidden/.inner/i.psm", "OnlyHidden/.inner/i.png",
                             "Mixed/shown.psm", "Mixed/shown.png", "Mixed/.shown.jpg",
                             "Mixed/.secret.psm", "Mixed/.secret.png",           // a hidden asset with its hidden icon
                             "Mixed/.lonely.psm", "Mixed/lonely.png",
                             "Secret/.only.psm", "Secret/.only.png"}) {
        made = touch(lib + QLatin1Char('/') + QLatin1String(file)) && made;
    }
    check(made, "the test library is written");

    check(HiddenNames::isHidden(QStringLiteral(".textures")) && HiddenNames::isHidden(QStringLiteral(".a.psm")) &&
              !HiddenNames::isHidden(QStringLiteral("textures")) && !HiddenNames::isHidden(QStringLiteral("a.b.psm")) &&
              !HiddenNames::isHidden(QStringLiteral(".")) && !HiddenNames::isHidden(QStringLiteral("..")) && !HiddenNames::isHidden(QString()),
          "a name is hidden when it begins with a dot (\".\" and \"..\" are no names)");
    check(HiddenNames::inHiddenPath(lib + QStringLiteral("/.hidden/h.psm"), lib) && HiddenNames::inHiddenPath(lib + QStringLiteral("/.hidden"), lib) &&
              HiddenNames::inHiddenPath(lib + QStringLiteral("/Visible/.textures/Denim/color.png"), lib) &&
              HiddenNames::inHiddenPath(lib + QStringLiteral("/Mixed/.secret.psm"), lib),
          "a path is hidden when any of its segments below the library's root is");
    check(!HiddenNames::inHiddenPath(lib + QStringLiteral("/Visible/a.psm"), lib) && !HiddenNames::inHiddenPath(lib, lib) &&
              !HiddenNames::inHiddenPath(lib + QStringLiteral("/textures/t.psm"), lib),
          "… and the root's own dot name hides nothing in it");

    check(namesOf(AssetScan::listSubdirectories(lib)) ==
              QStringList({QStringLiteral("Mixed"), QStringLiteral("OnlyHidden"), QStringLiteral("Secret"), QStringLiteral("textures"), QStringLiteral("Visible")}),
          "the folders listed: every one but the hidden one — `textures` among them");
    check(namesOf(AssetScan::listSubdirectories(lib + QStringLiteral("/Visible"))).isEmpty() && !AssetScan::hasSubdirectories(lib + QStringLiteral("/Visible")),
          "a folder whose only subfolder is its texture store lists none, and is not expandable");
    check(!AssetScan::hasSubdirectories(lib + QStringLiteral("/OnlyHidden")) && AssetScan::hasSubdirectories(lib),
          "… nor is one whose only subfolder is hidden");

    const QList<AssetScan::AssetHit> mixed = AssetScan::scanFolderAssets(lib + QStringLiteral("/Mixed"));
    check(mixed.size() == 1 && mixed.first().assetFileName == QLatin1String("shown.psm") && mixed.first().bestImage == QLatin1String("shown.png"),
          "a folder's assets: the hidden asset is not one, and a hidden picture is nobody's thumbnail");
    using AssetScan::HitState;
    const auto holdsAssets = [](const QString& folder) { return AssetScan::classifyFolder(folder, {}).value(folder) == HitState::DirectHit; };
    check(AssetScan::scanFolderAssets(lib + QStringLiteral("/Secret")).isEmpty() && !holdsAssets(lib + QStringLiteral("/Secret")) &&
              holdsAssets(lib + QStringLiteral("/Mixed")) && holdsAssets(lib + QStringLiteral("/textures")),
          "a folder that holds only hidden assets holds none; one named `textures` holds its own");

    const QHash<QString, HitState> states = AssetScan::classifyFolder(lib, {});
    bool                            walkedHidden = false;
    for (auto it = states.cbegin(); it != states.cend(); ++it) walkedHidden = walkedHidden || HiddenNames::inHiddenPath(it.key(), lib);
    check(states.value(lib) == HitState::IndirectHit && !walkedHidden, "classifying the library never walks into a hidden folder");
    check(AssetScan::classifyFolder(lib + QStringLiteral("/OnlyHidden"), {}).value(lib + QStringLiteral("/OnlyHidden")) == HitState::NoHit &&
              AssetScan::classifyFolder(lib + QStringLiteral("/Secret"), {}).value(lib + QStringLiteral("/Secret")) == HitState::NoHit,
          "a folder whose assets are all hidden, or all in a hidden folder, is no hit (greyed in the tree)");
    check(AssetScan::classifyFolder(lib + QStringLiteral("/Visible"), {}).value(lib + QStringLiteral("/Visible")) == HitState::DirectHit &&
              AssetScan::classifyFolder(lib + QStringLiteral("/textures"), {}).value(lib + QStringLiteral("/textures")) == HitState::DirectHit,
          "a folder with an asset is a hit, its hidden texture store beside the point — and so is one named `textures`");
}

/// A file of @p bytes bytes (a thumbnail's SIZE decides between two that qualify).
bool sized(const QString& path, int bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile out(path);
    return out.open(QIODevice::WriteOnly) && out.write(QByteArray(bytes, 'x')) == bytes;
}

/// "asset=picture" for every asset of @p folder, by asset name: what the grid would show.
QStringList pairsOf(const QString& folder) {
    QStringList pairs;
    for (const AssetScan::AssetHit& hit : AssetScan::scanFolderAssets(folder)) pairs << hit.assetFileName + QLatin1Char('=') + hit.bestImage;
    pairs.sort();
    return pairs;
}

/// The same pairs as Favorites and collections resolve them (resolveAssetHits), for @p assets of @p folder.
QStringList resolvedPairsOf(const QString& folder, const QStringList& assets) {
    QStringList paths;
    for (const QString& asset : assets) paths << folder + QLatin1Char('/') + asset;
    QStringList pairs;
    for (const AssetScan::AssetHit& hit : AssetScan::resolveAssetHits(paths)) pairs << hit.assetFileName + QLatin1Char('=') + hit.bestImage;
    pairs.sort();
    return pairs;
}

/// THE THUMBNAIL RULE (assetscan.h): which picture an asset wears.
void checkThumbnails() {
    checktool::section("an asset wears the picture named after it");
    QTemporaryDir temp;
    if (!temp.isValid()) {
        check(false, "a temporary folder for the thumbnail checks");
        return;
    }
    const QString lib = temp.path();
    bool          made = true;
    // The three ways content names a thumbnail.
    made = sized(lib + "/Plain/Name.duf", 10) && sized(lib + "/Plain/Name.png", 40) && made;
    made = sized(lib + "/Whole/Name.duf", 10) && sized(lib + "/Whole/Name.duf.png", 40) && made;
    made = sized(lib + "/Tip/Name.duf", 10) && sized(lib + "/Tip/Name.png", 40) && sized(lib + "/Tip/Name.tip.png", 400) && made;
    made = sized(lib + "/TipOnly/Name.duf", 10) && sized(lib + "/TipOnly/Name.tip.png", 400) && made;
    made = sized(lib + "/WholeTip/Name.duf", 10) && sized(lib + "/WholeTip/Name.DUF.png", 40) && sized(lib + "/WholeTip/Name.duf.Tip.png", 400) && made;
    // Names that differ only after a dot.
    made = sized(lib + "/Dotted/Material.001.psm", 10) && sized(lib + "/Dotted/Material.001.png", 40) && made;
    made = sized(lib + "/Dotted/Material.002.psm", 10) && sized(lib + "/Dotted/Material.002.png", 400) && made;
    made = sized(lib + "/Dotted/Material.003.psm", 10) && made; // (no picture of its own)
    made = sized(lib + "/Previews/Char 8.1 A.duf", 10) && sized(lib + "/Previews/Char 8.1 A.png", 40) && sized(lib + "/Previews/Char 8.1 A.tip.png", 90) && made;
    made = sized(lib + "/Previews/Char 8.1 B.duf", 10) && sized(lib + "/Previews/Char 8.1 B.png", 40) && sized(lib + "/Previews/Char 8.1 B.tip.png", 400) && made;
    // A picture that is named after no asset of its group.
    made = sized(lib + "/Borrowed/Set.A.duf", 10) && sized(lib + "/Borrowed/Set.B.duf", 10) && sized(lib + "/Borrowed/Set.png", 40) && made;
    // An asset and its picture spelled in different case (content from a case-insensitive file system).
    made = sized(lib + "/Case/Pose 01.duf", 10) && sized(lib + "/Case/pose 01.png", 40) && made;
    check(made, "the test folders are written");

    check(pairsOf(lib + "/Plain") == QStringList{"Name.duf=Name.png"}, "`Name.png` beside `Name.duf`: an asset, wearing it");
    check(pairsOf(lib + "/Whole") == QStringList{"Name.duf=Name.duf.png"}, "`Name.duf.png` (the whole file name): an asset, wearing it");
    check(pairsOf(lib + "/Tip") == QStringList{"Name.duf=Name.tip.png"},
          "`Name.png` and a larger `Name.tip.png`: ONE asset (the preview is none of its own), wearing the larger");
    check(pairsOf(lib + "/TipOnly") == QStringList{"Name.duf=Name.tip.png"}, "`Name.tip.png` alone: an asset still");
    check(pairsOf(lib + "/WholeTip") == QStringList{"Name.duf=Name.duf.Tip.png"},
          "the whole file name with `.tip`, in any case: the larger of the asset's own again");
    check(pairsOf(lib + "/Dotted") ==
              QStringList({"Material.001.psm=Material.001.png", "Material.002.psm=Material.002.png", "Material.003.psm=Material.002.png"}),
          "`Material.001` and `Material.002` each wear their own picture; `Material.003`, with none of its own, is an asset still");
    check(pairsOf(lib + "/Previews") == QStringList({"Char 8.1 A.duf=Char 8.1 A.tip.png", "Char 8.1 B.duf=Char 8.1 B.tip.png"}),
          "a dotted name keeps to its own preview, though its neighbour's is larger");
    check(pairsOf(lib + "/Borrowed") == QStringList({"Set.A.duf=Set.png", "Set.B.duf=Set.png"}),
          "a picture named after neither still makes both assets (the first-dot rule, kept)");

    check(resolvedPairsOf(lib + "/Dotted", {"Material.001.psm", "Material.002.psm", "Material.003.psm"}) == pairsOf(lib + "/Dotted") &&
              resolvedPairsOf(lib + "/Tip", {"Name.duf"}) == pairsOf(lib + "/Tip") &&
              resolvedPairsOf(lib + "/Whole", {"Name.duf"}) == pairsOf(lib + "/Whole") &&
              resolvedPairsOf(lib + "/Previews", {"Char 8.1 A.duf", "Char 8.1 B.duf"}) == pairsOf(lib + "/Previews"),
          "Favorites and collections pair an asset with the same picture its folder does");

    check(pairsOf(lib + "/Case") == QStringList{"Pose 01.duf=pose 01.png"} &&
              resolvedPairsOf(lib + "/Case", {"Pose 01.duf"}) == pairsOf(lib + "/Case"),
          "`Pose 01.duf` beside `pose 01.png`: an asset in its folder as it is in Favorites, whatever the case of the two names");

    // A row is found without case, and comes back under the spelling it was STORED with — which
    // is what every statement about the row must use (the disk's spelling names no row).
    {
        const QString stored = lib + QStringLiteral("/Plain/NAME.DUF");
        const QList<AssetScan::AssetHit> hits = AssetScan::resolveAssetHits({stored});
        check(hits.size() == 1 && hits.first().assetFileName == QLatin1String("Name.duf") && hits.first().sourcePath == stored &&
                  AssetScan::scanFolderAssets(lib + QStringLiteral("/Plain")).first().sourcePath.isEmpty(),
              "a filed path found in another case names the file as the disk does, and carries the stored spelling for its row");
    }

    using AssetScan::HitState;
    bool allHits = true;
    for (const char* folder : {"Plain", "Whole", "Tip", "TipOnly", "WholeTip", "Dotted", "Previews", "Borrowed", "Case"}) {
        const QString path = lib + QLatin1Char('/') + QLatin1String(folder);
        allHits = allHits && AssetScan::classifyFolder(path, {}).value(path) == HitState::DirectHit;
    }
    check(allHits, "every one of those folders is a folder with assets");
}

/// A text file with exactly @p text in it.
bool written(const QString& path, const QByteArray& text) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile out(path);
    return out.open(QIODevice::WriteOnly) && out.write(text) == text.size();
}

/// "category|name|S" (in the folder @p stock) or "...|U" for every entry, in the list's order.
QStringList listed(const QList<LibraryPaths::HdriEntry>& entries, const QString& stock) {
    QStringList rows;
    for (const LibraryPaths::HdriEntry& entry : entries) {
        const bool inStock = entry.path.startsWith(stock + QLatin1Char('/'), Qt::CaseInsensitive);
        rows.append(entry.category + QLatin1Char('|') + entry.name + QLatin1Char('|') + QLatin1String(inStock ? "S" : "U"));
    }
    return rows;
}

/// THE TWO LIBRARIES, part one: the names the built-in library goes by, and where it is found —
/// for an installed copy, a developer's build and under the lever. Pure functions of folders made
/// under @p base: no database, no environment.
void checkBuiltInLocation(const QString& base) {
    // The names the application itself uses: the folder the library is installed as, the
    // folders in it. (In the source tree the library is resources/assets: a developer's name.)
    const QString folderName = QLatin1String(Constants::BUILTIN_LIBRARY_DIRNAME);
    const QString hdriName = QLatin1String(Constants::LIBRARY_HDRI_DIRNAME);
    const QString materialsName = QLatin1String(Constants::LIBRARY_MATERIALS_DIRNAME);
    check(folderName == "Built-In" && hdriName == "HDRIs" && materialsName == "Materials",
          "the built-in library is installed as `Built-In`, with `HDRIs` and `Materials` in it (the build and the workflow say the same)");

    // --- Where the built-in library is --------------------------------------------------------
    const QString installed = base + "/installed";  // an installed copy: the folder beside the exe
    const QString developer = base + "/build";      // a developer's build: a location file
    const QString source = base + "/source tree/resources/assets";
    const QString moved = base + "/copied build";   // a build folder copied away from its source
    const QString locationFile = "/" + folderName + ".location";
    QDir().mkpath(installed + "/" + folderName);
    QDir().mkpath(source);
    bool made = written(developer + locationFile, (QDir::toNativeSeparators(source) + "\r\n(a note for whoever opens the file)\r\n").toUtf8());
    made = written(moved + locationFile, (base + "/no such folder\n").toUtf8()) && made;
    made = written(base + "/blank" + locationFile, "\n") && made;
    check(made, "the test's location files could be written");

    using BuiltInLibrary::locate;
    check(locate(installed, {}).folder == installed + "/" + folderName && !locate(installed, {}).editable,
          "an installed copy's built-in library is the `Built-In` folder beside the executable, and is not the application's to change");
    check(locate(developer, {}).folder == source && locate(developer, {}).editable,
          "a build's location file names the source tree's folder (native separators, a note after the path), which is editable");
    check(locate(moved, {}).folder == moved + "/" + folderName && !locate(moved, {}).editable,
          "a location file whose folder is not there is passed over: the folder beside the executable again");
    check(locate(base + "/blank", {}).folder == base + "/blank/" + folderName && !locate(base + "/blank", {}).editable,
          "as is an empty one");
    check(locate(developer, QDir::toNativeSeparators(base + "/lever/")).folder == base + "/lever" && locate(developer, base + "/lever").editable,
          "the lever wins over both, and its folder is editable");

}

/// Part two: the HDRI menu's list over two folders — the built-in library's panoramas (@p stock)
/// and a user's library made by an earlier version (@p user), written here. A function of the
/// folders it is handed: no database, no environment.
void checkHdriLists(const QString& base, const QString& stock, const QString& user) {
    // --- The HDRI menu's list over two folders --------------------------------------------------
    bool made = true;
    // (The stock panoramas lie under where they come from: HDRIs/<Source>/<Category>/.)
    made = sized(stock + "/HDRIs/Root.hdr", 3) && made;
    made = sized(stock + "/HDRIs/Poly Haven/Studios/A.hdr", 10) && made;
    made = sized(stock + "/HDRIs/Poly Haven/Studios/A.jpg", 4) && made; // (a preview is no panorama)
    made = sized(stock + "/HDRIs/Poly Haven/Studios/B.hdr", 10) && made;
    made = sized(stock + "/HDRIs/Poly Haven/Nature/N.exr", 5) && made;
    made = sized(stock + "/HDRIs/Poly Haven/Poly Haven.html", 5) && made; // (a link is no panorama)
    made = sized(stock + "/HDRIs/.drafts/Hidden.hdr", 5) && made;
    // (The user's library is one made by an earlier version: its folder is "hdri", lower case,
    // and the copies an installer of then put there lie WITHOUT the source's folder.)
    made = sized(user + "/hdri/Root.hdr", 3) && made;              // a copy of the stock one
    made = sized(user + "/hdri/Studios/A.hdr", 10) && made;        // a copy, one level up
    made = sized(user + "/hdri/Studios/b.HDR", 12) && made;        // the same name, another file
    made = sized(user + "/hdri/Studios/Mine.hdr", 7) && made;
    made = sized(user + "/hdri/Nature/N.exr", 6) && made;          // the same name, another file
    made = sized(user + "/hdri/Outdoor/O.hdr", 8) && made;
    check(made, "the test's panoramas could be written");

    using LibraryPaths::hdriEntriesIn;
    check(listed(hdriEntriesIn({stock + "/HDRIs", user + "/hdri"}), stock) ==
              QStringList({"|Root|S", "Nature|N|U", "Outdoor|O|U", "Poly Haven/Nature|N|S", "Poly Haven/Studios|A|S", "Poly Haven/Studios|B|S",
                           "Studios|b|U", "Studios|Mine|U"}),
          "both libraries list as one: the stock panoramas under where they come from, a copy (same place, same size) once — "
          "also the copy an earlier installer made, which lies without the source's folder — and a file that only shares a name twice");
    check(listed(hdriEntriesIn({user + "/hdri", stock + "/HDRIs"}), stock).size() == 9,
          "(a copy is the LATER folder's file at the earlier one's place: read the other way round, the root file is still one, "
          "and the stock files under their source are at no place of the user's library)");
    check(listed(hdriEntriesIn({user + "/hdri"}), stock) ==
              QStringList({"|Root|U", "Nature|N|U", "Outdoor|O|U", "Studios|A|U", "Studios|b|U", "Studios|Mine|U"}),
          "the user's library alone lists everything it has (a copy is a copy only beside the stock one)");
    check(hdriEntriesIn({stock + "/HDRIs", stock + "/HDRIs/", QDir::toNativeSeparators(stock + "/HDRIs")}).size() == 4,
          "a folder named more than once is read once, and never hides its own files as copies");
    check(listed(hdriEntriesIn({base + "/not there", QString(), user + "/hdri"}), stock).size() == 6,
          "a folder that is not there, or not named, is passed over");

}

/// Part three: the same through the application's own two libraries — the built-in one under its
/// lever, the user's as a folder registered in the in-memory database — and the Materials
/// Library's roots. The one part that needs the database and the environment.
void checkTwoLibraries(const QString& base, const QString& stock, const QString& user) {
    // --- The same through the application's own two libraries ---------------------------------
    // (The lever has to be in place before BuiltInLibrary answers for the first time in the run.)
    qputenv("POSESTUDIO_BUILTIN_LIBRARY_DIR", QDir::toNativeSeparators(stock).toUtf8());
    // NOTHING BELOW MAY RUN WITHOUT THIS. Where no registered folder is called "My PoseStudio
    // Library", LibraryPaths falls back to the one in the user's real Documents folder — and the
    // checks below list it and make folders in it. So each registration is checked, and a
    // failed one ends the section.
    if (!check(AssetLibraries::add(user) == AssetLibraries::AddResult::Added && LibraryPaths::userLibraryRoot() == user,
               "the user's library is registered (in the in-memory database)")) {
        return;
    }
    check(BuiltInLibrary::root() == stock && BuiltInLibrary::editable(), "the built-in library is the lever's folder for this run");
    check(BuiltInLibrary::hdriDirectory() == stock + "/HDRIs" && BuiltInLibrary::materialsDirectory() == stock + "/Materials",
          "its panoramas are in its HDRIs folder and its materials in its Materials folder");
    check(BuiltInLibrary::isRoot(QDir::toNativeSeparators(stock.toUpper())) && !BuiltInLibrary::isRoot(stock + "/Materials")
              && !BuiltInLibrary::isRoot({}) && BuiltInLibrary::displayName() == "Built-In",
          "it is called \"Built-In\" whatever folder it is read from (here one named `assets`), and only that folder is its root");
    check(BuiltInLibrary::contains(stock) && BuiltInLibrary::contains(stock + "/Materials/Metal/Gold.psm")
              && BuiltInLibrary::contains(QDir::toNativeSeparators(stock.toUpper() + "/hdri"))
              && !BuiltInLibrary::contains(stock + " Extras/x.psm") && !BuiltInLibrary::contains(user) && !BuiltInLibrary::contains({}),
          "a path is in the built-in library when it is the folder or under it — not beside it under a longer name");
    check(!BuiltInLibrary::readOnly(stock + "/Materials/Metal/Gold.psm"), "and an editable library is not read-only");
    check(LibraryPaths::userLibraryRoot() == user, "the user's library is the registered folder of that name");
    check(LibraryPaths::hdriDirectory() == user + "/hdri" && LibraryPaths::hdriDirectories() == QStringList{user + "/hdri"},
          "a user's library keeps the panorama folder it has under the earlier name, whatever its case (`hdri`, as versions up to 0.4.4 made it)");

    check(listed(LibraryPaths::hdriEntries(), stock).size() == 8 && LibraryPaths::hdriEntries().first().path == stock + "/HDRIs/Root.hdr",
          "the HDRI menu is the list over the built-in library's panoramas and the user's");
    check(LibraryPaths::hdriNamed("a.HDR") == stock + "/HDRIs/Poly Haven/Studios/A.hdr" && LibraryPaths::hdriNamed("Mine.hdr") == user + "/hdri/Studios/Mine.hdr"
              && LibraryPaths::hdriNamed("Elsewhere.hdr").isEmpty() && LibraryPaths::hdriNamed({}).isEmpty(),
          "a panorama is found again by its file name, the stock one before a user's of the same name");

    // --- THE BACKDROPS: the built-in library's and the user's pictures, one list -------------------
    bool pictures = true;
    pictures = sized(stock + "/Backdrops/Wikimedia Commons/Rooms/Room 001.jpg", 10) && pictures;
    pictures = sized(stock + "/Backdrops/Wikimedia Commons/Rooms/Room 002.png", 11) && pictures;
    pictures = sized(stock + "/Backdrops/Wikimedia Commons/Wikimedia Commons.png", 4) && pictures;  // a link's picture …
    pictures = sized(stock + "/Backdrops/Wikimedia Commons/Wikimedia Commons.html", 5) && pictures; // … beside its link: no backdrop
    pictures = sized(stock + "/Backdrops/Wikimedia Commons/.drafts/Hidden.jpg", 5) && pictures;
    pictures = sized(stock + "/Backdrops/Wikimedia Commons/Rooms/notes.txt", 3) && pictures; // (no picture at all)
    pictures = sized(stock + "/Backdrops/Wikimedia Commons/license.txt", 9) && pictures;     // (a source's license: no picture either)
    pictures = sized(user + "/Backdrops/Studio/Mine.jpg", 7) && pictures;
    pictures = sized(stock + "/Pictures/Lone.jpg", 6) && pictures; // a lone picture outside a Backdrops folder
    check(pictures, "the test's backdrop pictures could be written");
    check(BuiltInLibrary::backdropDirectory() == stock + "/Backdrops" && LibraryPaths::backdropDirectory() == user + "/Backdrops",
          "the backdrop pictures are in each library's Backdrops folder");
    check(listed(LibraryPaths::backdropEntries(), stock) ==
              QStringList({"Studio|Mine|U", "Wikimedia Commons/Rooms|Room 001|S", "Wikimedia Commons/Rooms|Room 002|S"}),
          "the backdrop pictures are both libraries' by category, the categories in one alphabet — never a link's "
          "picture, a hidden one or a file that is no picture (a source's license.txt)");
    check(LibraryPaths::backdropNamed("room 002.PNG") == stock + "/Backdrops/Wikimedia Commons/Rooms/Room 002.png" &&
              LibraryPaths::backdropNamed("Mine.jpg") == user + "/Backdrops/Studio/Mine.jpg" &&
              LibraryPaths::backdropNamed("Elsewhere.jpg").isEmpty(),
          "a project's backdrop picture is found again by its file name");
    // … and in the library browsers a picture in a Backdrops folder is an asset of its own, wearing
    // itself (AssetScan::inBackdropsFolder) — and only there.
    check(AssetScan::inBackdropsFolder(stock + "/Backdrops/Wikimedia Commons/Rooms") && AssetScan::inBackdropsFolder(QDir::toNativeSeparators(user + "/BACKDROPS")) &&
              !AssetScan::inBackdropsFolder(stock + "/Pictures") && !AssetScan::inBackdropsFolder(stock + "/Backdrops Old"),
          "a folder in or under one named Backdrops (any case) is a backdrop folder; one beside it under a longer name is not");
    {
        const QList<AssetScan::AssetHit> rooms = AssetScan::scanFolderAssets(stock + "/Backdrops/Wikimedia Commons/Rooms");
        QStringList                      names;
        for (const AssetScan::AssetHit& hit : rooms) {
            names << hit.assetFileName + "=" + hit.bestImage;
        }
        names.sort();
        check(names == QStringList({"Room 001.jpg=Room 001.jpg", "Room 002.png=Room 002.png"}),
              "in a Backdrops folder each lone picture is an asset that wears itself");
        const QList<AssetScan::AssetHit> commons = AssetScan::scanFolderAssets(stock + "/Backdrops/Wikimedia Commons");
        check(commons.size() == 1 && commons.first().assetFileName == "Wikimedia Commons.html" && commons.first().bestImage == "Wikimedia Commons.png",
              "… and a picture beside a file of its name is still that file's thumbnail (the link)");
        check(AssetScan::scanFolderAssets(stock + "/Pictures").isEmpty(),
              "outside a Backdrops folder a lone picture is no asset, as ever");
        check(AssetScan::classifyFolder(stock + "/Backdrops/Wikimedia Commons/Rooms", {}).value(stock + "/Backdrops/Wikimedia Commons/Rooms") ==
                      AssetScan::HitState::DirectHit &&
                  AssetScan::classifyFolder(stock + "/Pictures", {}).value(stock + "/Pictures") == AssetScan::HitState::NoHit,
              "the tree marks a Backdrops folder of pictures as holding assets, and a folder of pictures elsewhere as not");
        const QList<AssetScan::AssetHit> filed = AssetScan::resolveAssetHits({stock + "/Backdrops/Wikimedia Commons/Rooms/Room 001.jpg"});
        check(filed.size() == 1 && filed.first().bestImage == "Room 001.jpg",
              "a backdrop filed in Favorites or a collection is listed, wearing itself");
    }

    check(LibraryPaths::materialsLibraryRoots() == QStringList{user + "/Materials"} && QDir(user + "/Materials").exists(),
          "without stock materials the Materials Library has the user's folder alone, created if missing");
    QDir().mkpath(stock + "/Materials/Metal");
    check(LibraryPaths::materialsLibraryRoots() == QStringList({stock + "/Materials", user + "/Materials"}),
          "with them it has two roots: the stock materials first, then the user's");
    check(LibraryPaths::materialsRootLabel(stock + "/Materials") == "Built-In"
              && LibraryPaths::materialsRootLabel(QDir::toNativeSeparators(user + "/Materials")) == "My PoseStudio Library",
          "each root goes by its library's name, since both folders are called Materials");

    // A library made by THIS version: no panorama folder yet, so it is the one named "HDRIs".
    const QString fresh = base + "/fresh/My PoseStudio Library";
    QDir().mkpath(fresh);
    if (!check(AssetLibraries::remove(AssetLibraries::userManaged().first().id) && AssetLibraries::add(fresh) == AssetLibraries::AddResult::Added
              && LibraryPaths::userLibraryRoot() == fresh && LibraryPaths::ensureHdriDirectory() == fresh + "/HDRIs"
              && QDir(fresh).entryList(QDir::Dirs | QDir::NoDotAndDotDot) == QStringList{"HDRIs"},
          "a new user library's panorama folder is `HDRIs`")) {
        return; // (see above: never on to the real Documents folder)
    }
    // One with the folder as the builds after 0.4.4 made it ("HDRI"): kept, and no second one made.
    const QString upper = base + "/upper/My PoseStudio Library";
    bool          made = sized(upper + "/HDRI/Mine.hdr", 7);
    if (!check(made && AssetLibraries::remove(AssetLibraries::userManaged().first().id) && AssetLibraries::add(upper) == AssetLibraries::AddResult::Added
              && LibraryPaths::userLibraryRoot() == upper && LibraryPaths::ensureHdriDirectory() == upper + "/HDRI"
              && QDir(upper).entryList(QDir::Dirs | QDir::NoDotAndDotDot) == QStringList{"HDRI"},
          "a library whose panorama folder is `HDRI` keeps it: nothing is renamed and no `HDRIs` is made beside it")) {
        return; // (see above: never on to the real Documents folder)
    }
    // One with BOTH (the user made "HDRIs" beside the old folder): the new one is the folder,
    // and the menu still reads the old one after it.
    const QString both = base + "/both/My PoseStudio Library";
    made = sized(both + "/hdri/Old.hdr", 7);
    made = sized(both + "/hdris/New.hdr", 9) && made; // (in a case of its own)
    if (!check(made && AssetLibraries::remove(AssetLibraries::userManaged().first().id) && AssetLibraries::add(both) == AssetLibraries::AddResult::Added
              && LibraryPaths::userLibraryRoot() == both && LibraryPaths::hdriDirectory() == both + "/hdris"
              && LibraryPaths::hdriDirectories() == QStringList({both + "/hdris", both + "/hdri"})
              && LibraryPaths::hdriNamed("Old.hdr") == both + "/hdri/Old.hdr" && LibraryPaths::hdriNamed("New.hdr") == both + "/hdris/New.hdr",
          "a library with both folders uses `HDRIs` (spelled as it is on disk), and the menu lists the older folder's panoramas too")) {
        return; // (see above: never on to the real Documents folder)
    }
    if (!check(AssetLibraries::remove(AssetLibraries::userManaged().first().id) && AssetLibraries::add(user) == AssetLibraries::AddResult::Added
              && LibraryPaths::userLibraryRoot() == user,
          "(the first library is registered again for what follows)")) {
        return; // (see above: never on to the real Documents folder)
    }

    // --- The built-in library's ROW, re-pointed by another running copy --------------------------
    // (The database is one file for every copy on the machine, and each launch points the row at
    // its own folder: AssetLibraries answers the row with where THIS copy has the library.)
    const auto row = [](const char* sql, const QString& path) {
        QSqlQuery q(appDatabase());
        q.prepare(QLatin1String(sql));
        q.bindValue(QStringLiteral(":path"), path);
        return q.exec();
    };
    const QString other = base + "/another copy/Built-In";
    check(run(QStringLiteral("DELETE FROM AssetLibraries WHERE AssetLibraryIsBuiltIn = 1"))
              && row("INSERT INTO AssetLibraries (AssetLibraryPath, AssetLibraryIsBuiltIn) VALUES (:path, 1)", other)
              && AssetLibraries::enabled().size() == 2 && AssetLibraries::enabled().first().builtIn
              && AssetLibraries::enabled().first().path == stock && !AssetLibraries::enabledPaths().contains(other),
          "the built-in row re-pointed by another running copy: the library is still where THIS copy has it");
    check(AssetLibraries::add(QDir::toNativeSeparators(stock)) == AssetLibraries::AddResult::AlreadyRegistered
              && AssetLibraries::userManaged().size() == 1,
          "and this copy's built-in folder is not added as a user library, though no row names it");
    check(row("INSERT INTO AssetLibraries (AssetLibraryPath, AssetLibraryIsBuiltIn) VALUES (:path, 0)", stock)
              && AssetLibraries::enabled().size() == 2 && AssetLibraries::enabledPaths().count(stock) == 1
              && row("DELETE FROM AssetLibraries WHERE AssetLibraryIsBuiltIn = 0 AND AssetLibraryPath = :path", stock),
          "a user row that names it (registered from the other copy) is that same library, listed once");

    const QString lever = base + "/test materials";
    qputenv("POSESTUDIO_MATERIALS_DIR", QDir::toNativeSeparators(lever).toUtf8());
    check(LibraryPaths::materialsLibraryRoots() == QStringList{lever} && LibraryPaths::materialsRootLabel(lever) == "test materials",
          "under the materials lever the tab has that one folder, by its own name");
    qunsetenv("POSESTUDIO_MATERIALS_DIR");
    check(LibraryPaths::materialsLibraryRoots().size() == 2, "and both roots again without it");

    // THE PANORAMA EVERY USER STARTS IN (LibraryPaths::defaultHdri): the stock one by its name,
    // wherever it lies and whatever else is listed; without it, the first of the list. (A file
    // named environment.hdr / .exr beside the executable wins over both — a developer's lever,
    // which is then what this build's own folder holds: said, not checked.)
    const QString toolFolder = QCoreApplication::applicationDirPath();
    if (QFileInfo::exists(toolFolder + "/environment.hdr") || QFileInfo::exists(toolFolder + "/environment.exr")) {
        checktool::note("(an environment override lies beside this tool: the default panorama is not checked)");
    } else {
        check(!LibraryPaths::hdriEntries().isEmpty() && LibraryPaths::defaultHdri() == LibraryPaths::hdriEntries().first().path,
              "without the stock panorama the default environment is the first of the list");
        const QString stockDefault = stock + "/HDRIs/Poly Haven/Studios/Studio Small 09.exr";
        check(sized(stockDefault, 9) && LibraryPaths::defaultHdri() == stockDefault && LibraryPaths::hdriEntries().first().path != stockDefault,
              "with it, the default environment is the stock panorama by its name, wherever it lies in the list");
    }
}

/// The sub-folders of @p path, by name.
QStringList foldersOf(const QString& path) {
    return QDir(path).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
}

/// Takes every registered library out of the in-memory database (the built-in row with them).
void clearLibraries() {
    QSqlQuery(appDatabase()).exec(QStringLiteral("DELETE FROM AssetLibraries"));
    LibraryPaths::invalidateCache();
}

/// THE PATH RULES (core/pathrules.h): the one clean form a folder is stored and compared in.
void checkPathRules() {
    checktool::section("a path's clean form, and what is the same place");
    using namespace PathRules;
    check(cleanedPath("D:\\a\\b\\") == "D:/a/b" && cleanedPath("D:/a/./b/../b") == "D:/a/b" && cleanedPath("").isEmpty(),
          "a path's clean form: forward slashes, no dot segments, no trailing separator");
    check(samePath("D:/Lib", "d:\\lib\\") && !samePath("D:/Lib", "D:/Lib2") && samePath("", ""),
          "the same path in any spelling and case; a longer name is another path");
    check(isOrUnder("D:/Lib", "D:/Lib") && isOrUnder("d:\\lib\\x\\y.psm", "D:/Lib/") && !isOrUnder("D:/Lib2/x", "D:/Lib")
              && !isOrUnder("D:/", "D:/Lib") && !isOrUnder("", "D:/Lib") && !isOrUnder("D:/Lib", ""),
          "is-or-under: the root itself, anything below it, not a neighbour under a longer name, not its parent, not empty");
    check(isOrUnder("D:/anything/at/all", "D:/") && isOrUnder("D:/", "D:/"), "a drive's root holds what is on the drive");
}

/// AN ASSET FOLDER IS REGISTERED ONCE, by its clean path, whatever spelling it is given in — and
/// the built-in library's folder is not added as a user library. (On the in-memory database; the
/// built-in library is @p stock, by the lever checkTwoLibraries set.)
void checkLibraryRegistration(const QString& base, const QString& stock) {
    checktool::section("an asset folder is registered once, whatever its spelling");
    clearLibraries();
    const QString first = base + "/libs/First";
    QDir().mkpath(first);
    check(AssetLibraries::add(QDir::toNativeSeparators(first) + QDir::separator()) == AssetLibraries::AddResult::Added,
          "a folder given with native separators and a trailing one is added");
    check(AssetLibraries::userManaged().size() == 1 && AssetLibraries::userManaged().first().path == first,
          "... and stored in its clean form");
    check(AssetLibraries::add(first) == AssetLibraries::AddResult::AlreadyRegistered
              && AssetLibraries::add(first + "/") == AssetLibraries::AddResult::AlreadyRegistered
              && AssetLibraries::add(QDir::toNativeSeparators(first.toUpper())) == AssetLibraries::AddResult::AlreadyRegistered
              && AssetLibraries::userManaged().size() == 1,
          "the same folder again — as it is, with a trailing separator, in another case — is already registered: one row");
    check(AssetLibraries::add(QString()) == AssetLibraries::AddResult::Failed && AssetLibraries::userManaged().size() == 1,
          "an empty path is refused");
    {
        QSqlQuery insert(appDatabase());
        insert.prepare(QStringLiteral("INSERT INTO AssetLibraries (AssetLibraryPath, AssetLibraryIsBuiltIn) VALUES (:path, 1)"));
        insert.bindValue(QStringLiteral(":path"), BuiltInLibrary::root());
        check(insert.exec(), "(the built-in library's row, as the bootstrap makes it)");
    }
    check(AssetLibraries::add(QDir::toNativeSeparators(stock.toUpper())) == AssetLibraries::AddResult::AlreadyRegistered
              && AssetLibraries::userManaged().size() == 1,
          "the built-in library's folder is not added as a user library, in whatever spelling");
    check(AssetLibraries::add(first + " Two") == AssetLibraries::AddResult::Added && AssetLibraries::userManaged().size() == 2,
          "a folder beside it under a longer name is another library");
}

/// WHAT IS MADE IN A USER'S LIBRARY, AND WHEN: nothing at startup for a library that is not
/// there (its drive is away; it was deleted by hand), its folders when the user asks for them,
/// and the Materials folder in the case the library already has it. Every library here is a
/// folder under @p base registered in the in-memory database — and each registration is checked
/// before anything asks for "the user's library" (which is otherwise the real Documents folder).
void checkLibraryFolders(const QString& base, const QString& stock) {
    checktool::section("a user library's folders: none made for a library that is not there, the case it has kept");
    // A user library that is REGISTERED but not there.
    clearLibraries();
    const QString gone = base + "/gone/My PoseStudio Library";
    if (!check(AssetLibraries::add(gone) == AssetLibraries::AddResult::Added && LibraryPaths::userLibraryRoot() == gone && !QDir(gone).exists(),
               "(a user library whose folder is not there)")) {
        return;
    }
    const QStringList roots = LibraryPaths::materialsLibraryRoots();
    check(roots == QStringList{stock + "/Materials"} && !QDir(gone).exists(),
          "the Materials Library's roots are the stock materials alone, and nothing of the library is made at startup");
    check(LibraryPaths::ensureHdriDirectory(LibraryPaths::Create::IfLibraryExists) == gone + "/HDRIs" && !QDir(gone).exists(),
          "the startup form of ensureHdriDirectory names the folder and makes nothing");
    check(LibraryPaths::ensureMaterialsDirectory(LibraryPaths::Create::IfLibraryExists) == gone + "/Materials" && !QDir(gone).exists(),
          "... and so does ensureMaterialsDirectory's");
    check(LibraryPaths::ensureMaterialsDirectory() == gone + "/Materials" && QDir(gone + "/Materials").exists(),
          "asked for by the user (Save Material) the folder is made, the library with it");
    check(LibraryPaths::materialsLibraryRoots() == QStringList({stock + "/Materials", gone + "/Materials"}),
          "... and from then on it is one of the tab's roots");
    check(LibraryPaths::ensureHdriDirectory() == gone + "/HDRIs" && QDir(gone + "/HDRIs").exists(),
          "Open HDRI Folder makes the panorama folder");

    // A library that IS there and has no Materials folder yet (an install that predates it).
    clearLibraries();
    const QString older = base + "/older/My PoseStudio Library";
    QDir().mkpath(older + "/hdri");
    if (!check(AssetLibraries::add(older) == AssetLibraries::AddResult::Added && LibraryPaths::userLibraryRoot() == older,
               "(a user library from before it had a Materials folder)")) {
        return;
    }
    check(LibraryPaths::materialsLibraryRoots() == QStringList({stock + "/Materials", older + "/Materials"})
              && foldersOf(older) == QStringList({"hdri", "Materials"}),
          "a library that is there gets its Materials folder the first time the roots are asked for");

    // The folder the library HAS, in the case it has it.
    clearLibraries();
    const QString lower = base + "/lower/My PoseStudio Library";
    QDir().mkpath(lower + "/materials/Metal");
    if (!check(AssetLibraries::add(lower) == AssetLibraries::AddResult::Added && LibraryPaths::userLibraryRoot() == lower,
               "(a user library whose folder is `materials`, lower case)")) {
        return;
    }
    check(LibraryPaths::materialsDirectory() == lower + "/materials", "it is read from that folder, spelled as it is on disk");
    check(LibraryPaths::ensureMaterialsDirectory() == lower + "/materials" && foldersOf(lower) == QStringList{"materials"},
          "... and no `Materials` is made beside it");
    check(LibraryPaths::materialsLibraryRoots() == QStringList({stock + "/Materials", lower + "/materials"})
              && LibraryPaths::materialsRootLabel(lower + "/materials") == "My PoseStudio Library",
          "... it is the tab's second root, called by its library's name");
    check(LibraryPaths::libraryRootOf(lower + "/materials/Metal") == lower && LibraryPaths::libraryRootOf(base + "/elsewhere").isEmpty(),
          "a folder's library is the registered one above it; a folder outside every library has none");
}

/// A file's bytes as a digest ("unreadable" where it cannot be opened).
QByteArray digestOf(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha1).toHex() : QByteArray("unreadable");
}

/// Every row of @p table in @p db, as text, in row-id order.
QStringList rowsOf(QSqlDatabase db, const QString& table) {
    QStringList rows;
    QSqlQuery   query(db);
    if (!query.exec(QStringLiteral("SELECT rowid, * FROM \"%1\" ORDER BY rowid").arg(table))) {
        return {QStringLiteral("<%1>").arg(query.lastError().text())};
    }
    const int columns = query.record().count();
    while (query.next()) {
        QStringList cells;
        for (int c = 0; c < columns; ++c) cells << query.value(c).toString();
        rows << cells.join(QLatin1Char('|'));
    }
    return rows;
}

/// The path of the built-in library's row in @p db ("" where there is none).
QString builtInPathIn(QSqlDatabase db) {
    QSqlQuery query(db);
    query.exec(QStringLiteral("SELECT AssetLibraryPath FROM AssetLibraries WHERE AssetLibraryIsBuiltIn = 1"));
    return query.next() ? query.value(0).toString() : QString();
}

/// The checks of checkIsolatedRun, on the "user database" file @p userFile it has written.
void isolatedRunChecks(const QString& userFile, const QString& stock, const QString& base) {
    // What the file holds, read through a connection of this check's own (read-only).
    QStringList                tables;
    QMap<QString, QStringList> fileRows;
    QString                    fileBuiltIn;
    int                        fileCollectionSeq = -1;
    {
        QSqlDatabase file = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("file-reader"));
        file.setDatabaseName(userFile);
        file.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        const bool opened = file.open();
        QSqlQuery  list(file);
        list.exec(QStringLiteral("SELECT name FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%' ORDER BY name"));
        while (list.next()) tables << list.value(0).toString();
        for (const QString& table : tables) fileRows.insert(table, rowsOf(file, table));
        fileBuiltIn = builtInPathIn(file);
        QSqlQuery seq(file);
        seq.exec(QStringLiteral("SELECT seq FROM sqlite_sequence WHERE name = 'AssetCollections'"));
        if (seq.next()) fileCollectionSeq = seq.value(0).toInt();
        file.close();
        check(opened && tables.size() >= 5 && fileCollectionSeq == 2 && fileRows.value(QStringLiteral("AssetCollections")).size() == 1,
              "(the file is read back: its tables, one collection left of two made)");
    }
    QSqlDatabase::removeDatabase(QStringLiteral("file-reader"));

    const QByteArray digestBefore = digestOf(userFile);
    const QDateTime  stampBefore = QFileInfo(userFile).lastModified();
    QThread::msleep(1100); // (so that a write would move the file's time, whatever its resolution)

    // ---- AN ISOLATED SCRIPTED RUN ----
    qputenv("POSESTUDIO_IK_SCRIPT", "a-script.txt");
    qunsetenv("POSESTUDIO_IK_SCRIPT_PREFS");
    check(RunMode::isolated(), "POSESTUDIO_IK_SCRIPT set, POSESTUDIO_IK_SCRIPT_PREFS not: an isolated run");
    QString error;
    check(initializeDatabase(DbInitMode::Normal, &error), "initializeDatabase succeeds in an isolated run");
    check(appDatabase().isOpen() && appDatabase().databaseName() == QLatin1String(":memory:"), "its connection is a database in memory, not the file");

    // It reads the user's tables as they are ...
    bool sameRows = true;
    for (const QString& table : tables) {
        if (table == QLatin1String("AssetLibraries")) continue; // (the built-in row is re-pointed: below)
        const QStringList mine = rowsOf(appDatabase(), table);
        if (mine != fileRows.value(table)) {
            sameRows = false;
            checktool::note("differs: %s (%d rows against %d)", qPrintable(table), int(mine.size()), int(fileRows.value(table).size()));
        }
    }
    check(sameRows, "every table of the file is in the run's database, row for row under the same ids");
    {
        const auto withoutBuiltIn = [](const QStringList& rows) {
            QStringList kept;
            for (const QString& row : rows) {
                if (!row.endsWith(QLatin1String("|1"))) kept << row; // (the last column: AssetLibraryIsBuiltIn)
            }
            return kept;
        };
        const QStringList mine = rowsOf(appDatabase(), QStringLiteral("AssetLibraries"));
        const QStringList theirs = fileRows.value(QStringLiteral("AssetLibraries"));
        check(mine.size() == theirs.size() && withoutBuiltIn(mine) == withoutBuiltIn(theirs) && withoutBuiltIn(mine).size() == 1,
              "the user's asset folders are the run's, the same rows");
    }
    // ... and what every launch does to the database was done to the COPY.
    check(builtInPathIn(appDatabase()) == stock && fileBuiltIn != stock && !fileBuiltIn.isEmpty(),
          "the built-in library's row points at this run's own library — in the run's database");

    // The run writes: an asset folder, a collection.
    const QString added = base + "/an added folder";
    QDir().mkpath(added);
    check(AssetLibraries::add(added) == AssetLibraries::AddResult::Added, "the run registers an asset folder");
    {
        QSqlQuery insert(appDatabase());
        check(insert.exec(QStringLiteral("INSERT INTO AssetCollections (AssetCollectionName) VALUES ('made by a script')")), "the run makes a collection");
        check(insert.lastInsertId().toInt() == fileCollectionSeq + 1,
              "... which gets the id the file would have given it (the AUTOINCREMENT counter came along, past a deleted row)");
    }
    check(rowsOf(appDatabase(), QStringLiteral("AssetCollections")).size() == fileRows.value(QStringLiteral("AssetCollections")).size() + 1,
          "the run sees its own collection");

    // THE FILE: not a byte, not its time, nothing beside it, nothing left in the temporary folder.
    check(digestOf(userFile) == digestBefore, "the user's file is byte for byte what it was");
    check(QFileInfo(userFile).lastModified() == stampBefore, "its modification time has not moved");
    check(QDir(QFileInfo(userFile).absolutePath()).entryList(QDir::Files) == QStringList{QStringLiteral("posestudio.db")}, "no journal or other file was made beside it");
    check(QDir(QDir::tempPath()).entryList({QStringLiteral("PoseStudio-scripted-%1.db*").arg(QCoreApplication::applicationPid())}, QDir::Files).isEmpty(),
          "the copy the run was loaded from is gone from the temporary folder");

    // ---- POSESTUDIO_IK_SCRIPT_PREFS=1 ----
    // The same process with the opt-out set: the file is opened and written, as in any other run
    // (which is also what says the checks above could have failed). Only on the file this check
    // wrote: where it is not there a launch would MOVE a database lying beside the executable.
    QSqlDatabase::database(QLatin1String(kDatabaseConnectionName)).close();
    QSqlDatabase::removeDatabase(QLatin1String(kDatabaseConnectionName));
    if (!QFile::exists(userFile)) {
        check(false, "(the check's 'user database' file is still there)");
        return;
    }
    qputenv("POSESTUDIO_IK_SCRIPT_PREFS", "1");
    check(!RunMode::isolated(), "with POSESTUDIO_IK_SCRIPT_PREFS=1 the run is not isolated");
    check(initializeDatabase(DbInitMode::Normal, &error), "initializeDatabase succeeds");
    check(QDir::fromNativeSeparators(appDatabase().databaseName()) == QDir::fromNativeSeparators(userFile), "its connection is the user's file");
    check(rowsOf(appDatabase(), QStringLiteral("AssetCollections")) == fileRows.value(QStringLiteral("AssetCollections")),
          "the collection the isolated run made is not in it");
    check(builtInPathIn(appDatabase()) == stock, "the built-in row is re-pointed in the file, as every launch does");
    QSqlDatabase::database(QLatin1String(kDatabaseConnectionName)).close();
    QSqlDatabase::removeDatabase(QLatin1String(kDatabaseConnectionName));
    check(digestOf(userFile) != digestBefore, "... and the file has changed");
}

/// AN ISOLATED SCRIPTED RUN WORKS ON A PRIVATE COPY of the settings database, in memory
/// (core/database.cpp; RunMode::isolated): the scripted in-app tests read the user's asset
/// folders, collections and favorites as they are and may write what they like — and the user's
/// file is not touched, not even by what every launch writes (the built-in library's row).
///
/// The application's own initializeDatabase() runs here. Its "user database" is a file this
/// check WRITES — the schema, the first-launch flag (so that no library is made in Documents), a
/// few rows — where QStandardPaths' test mode and an application name of this process's own
/// (main) put it: a folder no program and no other run uses, removed when the check is done.
/// The built-in library is @p stock (the lever of checkTwoLibraries; its folder must be there:
/// a launch makes it). Leaves the in-memory database of the other checks in place again.
void checkIsolatedRun(const QString& base, const QString& stock) {
    checktool::section("an isolated scripted run works on a private copy of the settings database");
    const QString userFile = databaseFilePath();
    const QString folder = QFileInfo(userFile).absolutePath();
    // THE FOLDER IS REMOVED BELOW: it must be this process's own test folder and nothing else.
    const bool ownFolder = QStandardPaths::isTestModeEnabled() &&
                           QCoreApplication::applicationName() == QStringLiteral("PoseStudioAssetDbCheck-%1").arg(QCoreApplication::applicationPid()) &&
                           QDir(folder).dirName() == QCoreApplication::applicationName();
    if (!check(ownFolder, "(the check's 'user database' lies in a test folder of this process's own)")) {
        return;
    }
    QSqlDatabase::database(QLatin1String(kDatabaseConnectionName)).close();
    QSqlDatabase::removeDatabase(QLatin1String(kDatabaseConnectionName));
    QDir(folder).removeRecursively();
    QDir().mkpath(folder);

    // The user's database as earlier launches left it.
    bool made = false;
    {
        QSqlDatabase file = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("user-file"));
        file.setDatabaseName(userFile);
        made = file.open();
        const QStringList schema = schemaStatements(QLatin1String(kSchemaResource));
        made = made && !schema.isEmpty();
        for (const QString& statement : schema) made = QSqlQuery(file).exec(statement) && made;
        ensureSchemaCurrent(file);
        for (const char* statement :
             {"INSERT INTO Preferences (PreferenceName, PreferenceValue) VALUES ('UserLibraryCreated', '1')",
              "INSERT INTO Preferences (PreferenceName, PreferenceValue) VALUES ('ACheckPreference', 'as the user set it')",
              "INSERT INTO AssetLibraries (AssetLibraryPath, AssetLibraryIsBuiltIn) VALUES ('D:/Content/My Things', 0)",
              "INSERT INTO AssetLibraries (AssetLibraryPath, AssetLibraryIsBuiltIn) VALUES ('D:/an earlier install/Built-In', 1)",
              "INSERT INTO AssetCollections (AssetCollectionName) VALUES ('Kept')",
              "INSERT INTO AssetCollections (AssetCollectionName) VALUES ('Deleted since')",
              "DELETE FROM AssetCollections WHERE AssetCollectionName = 'Deleted since'",
              "INSERT INTO Favorites (FavoritePath) VALUES ('D:/Content/My Things/chair.obj')"}) {
            made = QSqlQuery(file).exec(QLatin1String(statement)) && made;
        }
        file.close();
    }
    QSqlDatabase::removeDatabase(QStringLiteral("user-file"));
    if (check(made && QFile::exists(userFile), "(the check's own 'user database' file is written: the schema, the first-launch flag, a few rows)")) {
        isolatedRunChecks(userFile, stock, base);
    }

    // As it was for the other checks: no lever of a scripted run, no file, the in-memory database.
    qunsetenv("POSESTUDIO_IK_SCRIPT");
    qunsetenv("POSESTUDIO_IK_SCRIPT_PREFS");
    if (QSqlDatabase::contains(QLatin1String(kDatabaseConnectionName))) {
        QSqlDatabase::database(QLatin1String(kDatabaseConnectionName)).close();
        QSqlDatabase::removeDatabase(QLatin1String(kDatabaseConnectionName));
    }
    QDir(folder).removeRecursively();
    QDir().rmdir(QFileInfo(folder).absolutePath()); // (the test location itself, if this left it empty)
    bool reopened = openFreshDatabase();
    for (const QString& statement : schemaStatements(QLatin1String(kSchemaResource))) reopened = run(statement) && reopened;
    QSqlDatabase db = appDatabase();
    ensureSchemaCurrent(db);
    check(reopened && !QDir(folder).exists(), "(the check's folder is gone, and the in-memory database stands again)");
}

/// THE TWO LIBRARIES: where the built-in one is, and the lists that read it with the user's.
/// Everything on folders of its own in the OS temp directory; the "user's library" is a folder
/// registered in the in-memory database, so nothing in the real Documents folder is touched.
void checkStockLibrary() {
    checktool::section("the built-in library (the stock content) and the user's, read together");
    QTemporaryDir temp;
    if (!temp.isValid()) {
        check(false, "a temporary folder could be made");
        return;
    }
    const QString base = QDir::cleanPath(temp.path());
    const QString stock = base + "/source tree 2/resources/assets"; // (read from a folder of another name, as a build does)
    const QString user = base + "/docs/My PoseStudio Library";
    checkBuiltInLocation(base);
    checkHdriLists(base, stock, user);
    checkTwoLibraries(base, stock, user);
    // (These two need the built-in library where checkTwoLibraries' lever put it — its folder is
    // resolved once in a process — and so run while this section's temporary folder stands.)
    checkLibraryRegistration(base, stock);
    checkLibraryFolders(base, stock);
    checkIsolatedRun(base, stock);
}

/// What the tool says of itself: for --help, and for an argument it does not know.
const char* const kUsage =
    "usage: PoseStudioAssetDbCheck    the checks of the library browsers' data layer (CTest asset-db-check); it takes no arguments\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {}, kUsage); code >= 0) {
        return code;
    }
    QCoreApplication app(argc, argv);
    // The Materials Library's lever is read live, and a developer's shell may carry it (the
    // scripted library runs are started under it): the checks that say what the tab's roots are
    // WITHOUT the lever must not inherit it. (The built-in library's lever is the tool's own to
    // set: checkTwoLibraries.)
    qunsetenv("POSESTUDIO_MATERIALS_DIR");
    // One check runs the application's own database bootstrap (checkIsolatedRun) and so needs a
    // "user's database file" of its own: QStandardPaths' test mode and an application name with
    // this PROCESS's id in it put that file — nothing else here asks for an application data
    // folder — where no program and no other run of the tool has anything.
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setApplicationName(QStringLiteral("PoseStudioAssetDbCheck-%1").arg(QCoreApplication::applicationPid()));
    if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
        std::printf("FAIL the SQLite driver is not available\n");
        return 1;
    }

    checkMigration();
    checkFreshSchema(QLatin1String(kSchemaResource));
    checkPreferenceWrites();
    checkCollections();
    checkFavorites();
    checkHiddenNames();
    checkThumbnails();
    checkPathRules();
    checkStockLibrary();
    checkCountsFailClosed(); // (last: it drops tables)

    // The connection must be gone before the application object is.
    QSqlDatabase::database(QLatin1String(kDatabaseConnectionName)).close();
    QSqlDatabase::removeDatabase(QLatin1String(kDatabaseConnectionName));

    return checktool::finish();
}
