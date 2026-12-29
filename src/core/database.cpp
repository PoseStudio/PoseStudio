// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file database.cpp
 * @brief Opens and (when requested) rebuilds PoseStudio's SQLite database.
 *
 * The database lives in the platform's per-user app-data location as posestudio.db (an
 * installed app's own directory is read-only on macOS/Linux, so writable state can't live
 * there). We keep a single named connection ("db_conn") alive for the app's lifetime and hand
 * that same connection back to every caller, rather than opening a new one per call.
 *
 * An ISOLATED run (RunMode::isolated: a scripted or other probing one) opens that connection on a database in memory,
 * filled with what the user's file holds, and never opens the file itself: loadPrivateCopy.
 */

#include "database.h"
#include "builtinlibrary.h"
#include "constants.h"
#include "runmode.h"
#include <QCoreApplication>
#include <QSqlDatabase>
#include <QSqlError>
#include <QDebug>
#include <QSqlQuery>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QStandardPaths>
#include <QStringList>

#include <algorithm>

namespace {

/// True if `table` already has a column named `column`.
bool tableHasColumn(QSqlDatabase& db, const QString& table, const QString& column) {
    // Identifiers can't be bound as parameters, but `table` is always a hardcoded literal
    // from our own migration calls below — never user input — so interpolation is safe here.
    QSqlQuery pragma(db);
    if (!pragma.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table))) return false;
    while (pragma.next()) {
        if (pragma.value(QStringLiteral("name")).toString() == column) return true;
    }
    return false;
}

/// Adds `column` (with SQL `definition`) to `table` if it's missing — the additive-migration
/// workhorse for existing databases. A no-op once the column is present. If `seedSql` is given,
/// it runs once right after the column is created to backfill existing rows.
void ensureColumn(QSqlDatabase& db, const QString& table, const QString& column,
                  const QString& definition, const QString& seedSql = QString()) {
    if (tableHasColumn(db, table, column)) return;

    QSqlQuery alter(db);
    if (!alter.exec(QStringLiteral("ALTER TABLE %1 ADD COLUMN %2 %3").arg(table, column, definition))) {
        qWarning() << "[!] Failed to add column" << column << "to" << table << ":" << alter.lastError().text();
        return;
    }
    if (!seedSql.isEmpty()) {
        QSqlQuery seed(db);
        if (!seed.exec(seedSql))
            qWarning() << "[!] Failed to seed column" << column << ":" << seed.lastError().text();
    }
}

/// Older builds stored the database next to the executable. Migrate that file once into the
/// new per-user location so existing libraries/collections/favorites survive the upgrade. We
/// MOVE it (copy, then delete the original) rather than copy: a lingering legacy file would
/// get re-migrated after a Factory Reset wipes the new one, resurrecting deleted data. (Only a
/// Normal launch calls this — a reset wants a clean slate, not last session's data migrated
/// back in.)
void migrateLegacyDatabase(const QString& dbPath, const QString& legacyDbPath) {
    if (!QFile::exists(dbPath) && QFile::exists(legacyDbPath)) {
        if (QFile::copy(legacyDbPath, dbPath)) {
            QFile::remove(legacyDbPath);
            qDebug() << "Migrated database from legacy location to:" << dbPath;
        } else {
            qWarning() << "[!] Could not migrate legacy database from:" << legacyDbPath;
        }
    }
}

/// The name SQLite itself gives a database that lives in memory and goes with its connection.
const char kInMemoryDatabase[] = ":memory:";

/**
 * @brief AN ISOLATED RUN (A SCRIPTED OR OTHER PROBING ONE) WORKS ON A PRIVATE COPY OF THE DATABASE, HELD IN MEMORY.
 *        Fills @p db — the run's empty in-memory database — with everything the user's file
 *        holds. True if there was a file and it was loaded.
 *
 * The preferences of such a run were its own already (PreferencesManager::isolatedRun); the
 * rest of the database was not, and two things went wrong on the day several test runs shared
 * one machine: a script that made collections made them in the USER's database, and — since
 * every launch points the built-in library's row at its own build's folder
 * (syncBuiltInLibraryRow) — each run started beside another changed which library the other
 * one's Asset Manager took for the built-in one: a root labelled by its folder's name where
 * the reference pictures read "Built-In". So the run gets the user's asset folders,
 * collections, favorites and content roots as they are, in a database of its own: the schema,
 * the column migrations and the built-in row's sync then run on THAT, and nothing the run does
 * reaches the file — not its content, not its modification time. (With
 * POSESTUDIO_IK_SCRIPT_PREFS=1 a scripted run opens the real file, as any other run does.)
 *
 * IN MEMORY, NOT A FILE OF ITS OWN: a scripted run ends in std::_Exit (the script runner's
 * "diagnostic mode: no teardown"), a hung one is stopped from outside by its runner — there is
 * no moment "when the application exits" at which a private file could be removed, and every
 * run would leave one behind. A database in memory goes with the process however it ends.
 *
 * HOW: the user's file is COPIED (the one time it is touched, and only read — SQLite never
 * opens it, so it can take no lock on it and roll no journal back into it), the copy is
 * attached to the in-memory database and replayed into it — each table as the file defines it
 * (its own CREATE statement: a column a later version added is where the file has it), every
 * row under its own id, the AUTOINCREMENT counters (a collection the script makes gets the id
 * the file would have given it), then the indexes — and the copy is detached and removed
 * before this function returns. Tried on the user's own database before it was written here:
 * every object and row of the clone compared equal.
 *
 * No file to copy (PoseStudio has not run on this machine yet), or one that cannot be copied
 * or read: the run goes on with what was loaded — nothing, mostly — and the schema's run
 * builds the rest as a first launch does; never on the real file. A database still at its
 * legacy place beside the executable is loaded from there, and stays there: moving it is a
 * person's launch's to do. The copy is the file as it lies on disk at that moment: a write
 * another PoseStudio is in the middle of may be half in it (these are single-statement writes
 * a person's click makes; the run is a test's).
 */
bool loadPrivateCopy(QSqlDatabase& db, const QString& userDbPath, const QString& legacyDbPath) {
    QString source;
    if (QFile::exists(userDbPath)) {
        source = userDbPath;
    } else if (QFile::exists(legacyDbPath)) {
        source = legacyDbPath;
    }
    if (source.isEmpty()) {
        return false;
    }

    // 1. The file, copied. (Named by the process: runs started together each have their own.)
    const QString copy = QDir(QDir::tempPath())
                             .filePath(QStringLiteral("PoseStudio-scripted-%1.db").arg(QCoreApplication::applicationPid()));
    QFile::remove(copy); // (what an earlier process of this id could not remove)
    if (!QFile::copy(source, copy)) {
        qWarning() << "[!] Could not copy the database for this scripted run; it starts on an empty one:" << source;
        return false;
    }

    // 2. The copy, replayed into the database in memory.
    const auto run = [&db](const QString& statement) {
        QSqlQuery query(db);
        if (!query.exec(statement)) {
            qWarning() << "[!] The scripted run's copy of the database:" << query.lastError().text() << "-" << statement;
            return false;
        }
        return true;
    };
    const auto quoted = [](QString name) {
        return QLatin1Char('"') + name.replace(QLatin1Char('"'), QLatin1String("\"\"")) + QLatin1Char('"');
    };
    bool attached = false;
    {
        QSqlQuery attach(db);
        attach.prepare(QStringLiteral("ATTACH DATABASE :file AS source"));
        attach.bindValue(QStringLiteral(":file"), QDir::toNativeSeparators(copy));
        attached = attach.exec();
        if (!attached) {
            qWarning() << "[!] The scripted run's copy of the database could not be read:" << attach.lastError().text();
        }
    }
    bool loaded = false;
    if (attached) {
        struct SchemaObject {
            bool table;
            QString name;
            QString sql;
        };
        QList<SchemaObject> objects;
        bool counters = false; // the file has AUTOINCREMENT counters (sqlite_sequence)
        {
            // (Objects SQLite makes by itself — a UNIQUE column's index — have no statement and
            // come with their table; its own tables are the `sqlite_` ones.)
            QSqlQuery list(db);
            if (list.exec(QStringLiteral("SELECT type, name, sql FROM source.sqlite_master ORDER BY rowid"))) {
                loaded = true;
                while (list.next()) {
                    const QString name = list.value(1).toString();
                    if (name == QLatin1String("sqlite_sequence")) {
                        counters = true;
                    }
                    if (list.value(2).isNull() || name.startsWith(QLatin1String("sqlite_"))) {
                        continue;
                    }
                    objects.append(SchemaObject{list.value(0).toString() == QLatin1String("table"), name, list.value(2).toString()});
                }
            } else {
                qWarning() << "[!] The scripted run's copy of the database could not be read:" << list.lastError().text();
            }
        }
        for (const SchemaObject& object : objects) {
            if (object.table && run(object.sql)) {
                run(QStringLiteral("INSERT INTO main.%1 SELECT * FROM source.%1").arg(quoted(object.name)));
            }
        }
        if (counters) {
            run(QStringLiteral("DELETE FROM main.sqlite_sequence"));
            run(QStringLiteral("INSERT INTO main.sqlite_sequence SELECT name, seq FROM source.sqlite_sequence"));
        }
        for (const SchemaObject& object : objects) {
            if (!object.table) {
                run(object.sql); // indexes (triggers, views: the schema has none today)
            }
        }
        run(QStringLiteral("DETACH DATABASE source"));
    }

    // 3. Nothing of the run is left on disk.
    if (!QFile::remove(copy)) {
        qWarning() << "[!] Could not remove the scripted run's copy of the database:" << copy;
    }
    return loaded;
}

/// The fallback wipe for a reset whose file delete failed: drops every user table in place,
/// and the schema's run after it rebuilds them. SQLite permits this even while another process
/// holds the file open — which is exactly the case that made the delete fail.
void dropAllTables(QSqlDatabase& db) {
    QStringList tableNames;
    QSqlQuery tables(db);
    if (tables.exec(QStringLiteral(
            "SELECT name FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%'"))) {
        while (tables.next()) tableNames << tables.value(0).toString();
    }
    for (const QString& name : tableNames) {
        QSqlQuery drop(db);
        // Identifier, not user input — table names come from our own schema.
        if (!drop.exec(QStringLiteral("DROP TABLE IF EXISTS \"%1\"").arg(name))) {
            qWarning() << "[!] In-place wipe failed to drop table" << name << ":"
                       << drop.lastError().text();
        }
    }
}

/// THE SCHEMA, ON EVERY LAUNCH. Each statement of initialize.sql is CREATE … IF NOT EXISTS: on
/// a first-ever launch and after a reset it builds everything (@p buildingSchema); on a
/// complete database it changes nothing (not a byte of the file); and a database that lacks a
/// table — a launch that died between the first statement and the last, a file from before
/// Favorites existed, an install the 0.3.6 splitter regression left without Preferences — is
/// completed. The schema file is the tables' one definition. False only when the schema had to
/// be BUILT and the embedded file is missing: nothing usable came up.
bool runSchema(QSqlDatabase& db, bool buildingSchema) {
    QFile sqlFile(QStringLiteral(":/resources/database/initialize.sql"));
    if (sqlFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        const QString sqlData = sqlFile.readAll();
        sqlFile.close();

        QSqlQuery query(db);
        const QStringList sqlStatements = splitSchemaStatements(sqlData);
        for (const QString& statement : sqlStatements) {
            if (!query.exec(statement)) {
                qWarning() << "SQL Execution failed for statement:" << statement;
                qWarning() << "Error:" << query.lastError().text();
            }
        }
        if (buildingSchema) {
            qDebug() << "Success: Database architecture successfully reconstructed.";
        }
    } else if (buildingSchema) {
        qCritical() << "Fatal Error: Missing initialize.sql blueprint in resources.";
        return false;
    } else {
        qWarning() << "[!] Missing initialize.sql blueprint in resources; using the database as it is.";
    }
    return true;
}

/// One-time default user library: "My PoseStudio Library" in the user's Documents — the
/// writable, user-facing home for personal content, including the HDRIs/ folder the Environment
/// panel reads and the Materials/ folder the Materials Library tab browses (see
/// src/core/librarypaths.h). Runs only on the very first launch (flag row in
/// Preferences) and only if the user doesn't already have a non-built-in library by that name
/// registered — so a later deliberate rename/removal isn't fought on every start (unlike the
/// built-in library's row, which IS re-synced every launch by design: syncBuiltInLibraryRow).
void createDefaultUserLibraryOnce(QSqlDatabase& db) {
    QSqlQuery flagQuery(db);
    bool alreadyDone = false;
    if (flagQuery.exec(QStringLiteral(
            "SELECT 1 FROM Preferences WHERE PreferenceName = 'UserLibraryCreated'"))) {
        alreadyDone = flagQuery.next();
    }
    if (!alreadyDone) {
        bool haveUserLibrary = false;
        QSqlQuery existing(db);
        if (existing.exec(QStringLiteral(
                "SELECT AssetLibraryPath FROM AssetLibraries WHERE AssetLibraryIsBuiltIn = 0"))) {
            while (existing.next()) {
                if (QDir(existing.value(0).toString())
                        .dirName()
                        .compare(QLatin1String(Constants::USER_LIBRARY_DIRNAME),
                                 Qt::CaseInsensitive) == 0) {
                    haveUserLibrary = true;
                    break;
                }
            }
        }
        if (!haveUserLibrary) {
            const QString root =
                QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                    .filePath(QLatin1String(Constants::USER_LIBRARY_DIRNAME));
            // The library's folders (Constants). A folder that is there already under the
            // same name in another case is the one the library keeps, and so is a panorama
            // folder under its earlier name — "hdri" as it was created up to 0.4.4, "HDRI"
            // after it (LibraryPaths::hdriDirectory): no second one is made beside it.
            QDir().mkpath(root);
            const QStringList present = QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            const auto has = [&present](const char* folder) {
                return present.contains(QLatin1String(folder), Qt::CaseInsensitive);
            };
            if (!has(Constants::LIBRARY_HDRI_DIRNAME) && !has(Constants::LIBRARY_HDRI_LEGACY_DIRNAME)) {
                QDir().mkpath(QDir(root).filePath(QLatin1String(Constants::LIBRARY_HDRI_DIRNAME)));
            }
            if (!has(Constants::LIBRARY_MATERIALS_DIRNAME)) {
                QDir().mkpath(QDir(root).filePath(QLatin1String(Constants::LIBRARY_MATERIALS_DIRNAME)));
            }
            if (!has(Constants::LIBRARY_BACKDROPS_DIRNAME)) {
                QDir().mkpath(QDir(root).filePath(QLatin1String(Constants::LIBRARY_BACKDROPS_DIRNAME)));
            }
            if (!has(Constants::LIBRARY_LUTS_DIRNAME)) {
                QDir().mkpath(QDir(root).filePath(QLatin1String(Constants::LIBRARY_LUTS_DIRNAME)));
            }
            QSqlQuery insert(db);
            insert.prepare(QStringLiteral(
                "INSERT OR IGNORE INTO AssetLibraries (AssetLibraryPath, AssetLibraryIsBuiltIn) "
                "VALUES (:path, 0)"));
            insert.bindValue(QStringLiteral(":path"), root);
            if (!insert.exec()) {
                qWarning() << "[!] Failed to create default user library:"
                           << insert.lastError().text();
            }
        }
        QSqlQuery setFlag(db);
        setFlag.exec(QStringLiteral(
            "INSERT OR REPLACE INTO Preferences (PreferenceName, PreferenceValue) "
            "VALUES ('UserLibraryCreated', '1')"));
    }
}

/// Ensures the built-in library ("Built-In", Constants::BUILTIN_LIBRARY_DIRNAME)
/// exists, on disk and in AssetLibraries, every launch — re-synced to where the library is
/// now, in case the app was moved since the row was first created. Where that is, is
/// BuiltInLibrary::root()'s to say (core/builtinlibrary.h): the folder of that name beside
/// the executable for an installed copy, the source tree's resources/assets for a
/// developer's build. mkpath is a safety net for a copy that came without the folder.
///
/// The row is found by its flag, never by its path, so the same statement is what carries a
/// database from before the library's move (a folder "Maquettes", up to 0.4.4) over to the
/// new folder: its built-in row is simply pointed here. The old folder itself is the installer's
/// to clear away (packaging/PoseStudio.iss, [InstallDelete]).
///
/// OR REPLACE, in both statements: AssetLibraryPath is UNIQUE, and a USER row may already hold
/// this very path — a developer who registered the source tree's resources/assets as an asset
/// folder before it became the built-in library of a build. A plain UPDATE then failed on the
/// constraint at every launch (the built-in row left on its stale path) and a plain INSERT OR
/// IGNORE was ignored (no built-in library at all), with the stock folder listed as an ordinary,
/// removable library. With OR REPLACE the user row that is in the way goes and the built-in
/// row takes the path: one folder, one library.
void syncBuiltInLibraryRow(QSqlDatabase& db) {
    const QString builtInPath = BuiltInLibrary::root();
    QDir().mkpath(builtInPath);

    QSqlQuery update(db);
    update.prepare(QStringLiteral("UPDATE OR REPLACE AssetLibraries SET AssetLibraryPath = :path WHERE AssetLibraryIsBuiltIn = 1"));
    update.bindValue(":path", builtInPath);
    if (!update.exec()) {
        qWarning() << "[!] Failed to sync the built-in library's path:" << update.lastError().text();
    } else if (update.numRowsAffected() == 0) {
        QSqlQuery insert(db);
        insert.prepare(QStringLiteral("INSERT OR REPLACE INTO AssetLibraries (AssetLibraryPath, AssetLibraryIsBuiltIn) VALUES (:path, 1)"));
        insert.bindValue(":path", builtInPath);
        if (!insert.exec()) {
            qWarning() << "[!] Failed to create the built-in library:" << insert.lastError().text();
        }
    }
}

} // namespace

QString databaseFilePath() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
        .filePath(QStringLiteral("posestudio.db"));
}

QSqlDatabase appDatabase() {
    return QSqlDatabase::database(QLatin1String(kDatabaseConnectionName));
}

QStringList splitSchemaStatements(const QString& sql) {
    // Statements are split on ';' — a naive split, not a SQL parser, which is sufficient
    // because the schema file keeps semicolons out of string literals and trigger bodies.
    // Whole-line "--" comments are dropped FIRST: a semicolon in the 0.3.6 header comment
    // once became a statement boundary and corrupted CREATE TABLE Preferences on every fresh
    // install (the schema's run on every launch is what repairs those databases). Trailing
    // comments on a statement line are still not supported — keep them on their own lines.
    QStringList sqlLines = sql.split(QLatin1Char('\n'));
    sqlLines.erase(std::remove_if(sqlLines.begin(), sqlLines.end(),
                                  [](const QString& line) {
                                      return line.trimmed().startsWith(QLatin1String("--"));
                                  }),
                   sqlLines.end());
    QStringList statements;
    const QStringList parts = sqlLines.join(QLatin1Char('\n')).split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (const QString& part : parts) {
        const QString statement = part.trimmed();
        if (!statement.isEmpty()) {
            statements << statement;
        }
    }
    return statements;
}

/**
 * @brief The additive COLUMN changes, each a no-op once applied. There is no formal migration
 *        system: a column added to a table after its first schema is added HERE as well as in
 *        initialize.sql, or pre-existing installs miss it and fail at the first query touching
 *        it. (A whole TABLE needs nothing here: initializeDatabase() runs initialize.sql, whose
 *        statements are CREATE … IF NOT EXISTS, on every launch.) Schema only — nothing here
 *        reads or writes the disk beside the database (the data layer's checks call it on an
 *        in-memory database).
 */
void ensureSchemaCurrent(QSqlDatabase& db) {
    // Nested collections: parent pointer (0 = top-level).
    ensureColumn(db, "AssetCollections", "AssetCollectionParentID", "INTEGER NOT NULL DEFAULT 0");

    // User-defined manual drag orders (Favorites pane / within a Collection). Seed existing rows
    // with a stable initial order matching their insertion order (the autoincrement ID).
    ensureColumn(db, "Favorites", "FavoriteSortOrder", "INTEGER NOT NULL DEFAULT 0",
                 "UPDATE Favorites SET FavoriteSortOrder = FavoriteID");
    ensureColumn(db, "AssetCollectionItems", "AssetCollectionItemSortOrder", "INTEGER NOT NULL DEFAULT 0",
                 "UPDATE AssetCollectionItems SET AssetCollectionItemSortOrder = AssetCollectionItemID");

    // Flags the single built-in library's row (synced by initializeDatabase) as shipped-with-the-app
    // rather than user-added, so the UI knows not to offer removing it.
    ensureColumn(db, "AssetLibraries", "AssetLibraryIsBuiltIn", "INTEGER NOT NULL DEFAULT 0");

    // Every library reader filters on AssetLibraryEnabled = 1 (see core/assetlibraries.h). The
    // column has been in initialize.sql since the first schema, so this guard is belt and braces
    // for a database whose table predates it — without it that first query fails and every
    // library silently vanishes from the UI.
    ensureColumn(db, "AssetLibraries", "AssetLibraryEnabled", "INTEGER NOT NULL DEFAULT 1");

    // Which browser a collection belongs to: '' = the Asset Manager, 'materials' = the Materials
    // Library (see assets/assetmanagerscope.h). Every collection made before the column existed
    // is the Asset Manager's, which the default says.
    ensureColumn(db, "AssetCollections", "AssetCollectionScope", "TEXT NOT NULL DEFAULT ''");
}

/**
 * @brief Opens (or rebuilds) the SQLite database; see database.h for the return contract.
 * @param mode Normal opens the existing file (or creates it, on a first launch). FactoryReset
 *             deletes the existing file first. Either way the schema of initialize.sql is then
 *             run — it only creates what is missing — followed by the column migrations.
 */
bool initializeDatabase(DbInitMode mode, QString* error) {
    const QString connectionName = QLatin1String(kDatabaseConnectionName);

    // Writable per-user data belongs in the platform's app-data location, not next to the
    // executable: an installed app's directory is read-only on macOS (.app bundle) and Linux
    // (e.g. /usr/bin), and writing there also breaks code signing. AppDataLocation resolves
    // per-platform (Roaming/<App> on Windows, ~/Library/Application Support/<App> on macOS,
    // ~/.local/share/<App> on Linux) from the APPLICATION name set in main() — and only that:
    // no organization name is ever set, deliberately. Adding setOrganizationName later would
    // insert an <Org>/ segment into this path, move AppDataLocation, and orphan every existing
    // posestudio.db (the legacy-location migration below covers only the next-to-the-exe
    // layout). Create the directory on first use since it may not exist yet.
    //
    // Older builds stored the database next to the executable: moved here once, on a Normal
    // launch (see migrateLegacyDatabase).
    //
    // AN ISOLATED RUN (RunMode::isolated) does none of that, and opens no file: its database is in
    // memory, loaded below with what the user's file holds (loadPrivateCopy) — the user's
    // folder, file and legacy file stay exactly as they are.
    const bool isolated = RunMode::isolated();
    const QString userDbPath = databaseFilePath();
    const QString legacyDbPath = QDir(QCoreApplication::applicationDirPath())
                                     .filePath(QStringLiteral("posestudio.db"));
    if (!isolated) {
        QDir().mkpath(QFileInfo(userDbPath).absolutePath());
        if (mode == DbInitMode::Normal) {
            migrateLegacyDatabase(userDbPath, legacyDbPath);
        }
    }
    const QString dbPath = isolated ? QString(QLatin1String(kInMemoryDatabase)) : userDbPath;

    // A genuinely fresh install (no file yet) needs the schema built just as much as a
    // FactoryReset does — check this before FactoryReset deletes the file out from under us.
    // (An isolated run's answer comes below: whether there was a database to load.)
    bool isFirstLaunch = !isolated && !QFile::exists(dbPath);

    // Whether the FactoryReset file delete failed (e.g. another process holds the file open on
    // Windows) — if so, the reset falls back to dropping every table in place below.
    bool resetNeedsInPlaceWipe = false;

    if (mode == DbInitMode::FactoryReset) {
        // Close any open handle first — SQLite can't delete a file Qt still has locked. (For
        // an isolated run that IS the reset: its in-memory database goes with the connection,
        // and the files below are the user's, not its to delete.)
        if (QSqlDatabase::contains(connectionName)) {
            QSqlDatabase::removeDatabase(connectionName);
        }

        QFile dbFile(userDbPath);
        if (!isolated && dbFile.exists()) {
            if (dbFile.remove()) {
                qDebug() << "Success: Database reset. File removed at:" << dbPath;
            } else {
                qWarning() << "[!] Could not delete database file (held open elsewhere?);"
                           << "falling back to an in-place wipe:" << dbPath;
                resetNeedsInPlaceWipe = true;
            }
        }
        // Clear any leftover legacy file too, so a reset is a true clean slate and a later
        // Normal launch can't migrate stale pre-reset data back in.
        if (!isolated) {
            QFile::remove(legacyDbPath);
        }
    }

    // Reuse the connection if it's already open; otherwise create it
    QSqlDatabase db = QSqlDatabase::contains(connectionName)
                      ? QSqlDatabase::database(connectionName)
                      : QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);

    db.setDatabaseName(dbPath);

    if (!db.open()) {
        qCritical() << "Database Error [initializeDatabase]: Connection failed.";
        qCritical() << "Reason:" << db.lastError().text();
        if (error != nullptr) {
            *error = db.lastError().text();
        }
        return false;
    }

    // A reset whose file could not be deleted wipes the tables in place instead.
    if (resetNeedsInPlaceWipe) {
        dropAllTables(db);
    }

    // An isolated run's database starts as the user's is (a reset's stays empty).
    if (isolated && mode == DbInitMode::Normal) {
        isFirstLaunch = !loadPrivateCopy(db, userDbPath, legacyDbPath);
    }

    // The schema (it only creates what is missing) …
    if (!runSchema(db, mode == DbInitMode::FactoryReset || isFirstLaunch)) {
        if (error != nullptr) {
            *error = QCoreApplication::translate(
                "Database", "The database's schema (initialize.sql) is missing from this build of PoseStudio.");
        }
        return false;
    }

    // … then the columns added to those tables since (see ensureSchemaCurrent).
    ensureSchemaCurrent(db);

    // What the tables must hold: the user's own library, made once, and the built-in library's
    // row, pointed at where that library is now.
    createDefaultUserLibraryOnce(db);
    syncBuiltInLibraryRow(db);

    return true;
}