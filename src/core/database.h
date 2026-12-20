// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file database.h
 * @brief The application's SQLite database: bootstrap, migrations, and the shared connection.
 *
 * One named connection is opened once at startup (see initializeDatabase) and handed to every
 * caller through appDatabase() — never open a second connection per call. The schema lives in
 * resources/database/initialize.sql, whose statements only create what is missing and are run on
 * every launch; the columns added to existing tables since are ensureSchemaCurrent(), which
 * initializeDatabase() runs after it.
 *
 * WHICH DATABASE: the user's file (databaseFilePath) — except in an isolated run (a scripted
 * or other probing one: RunMode::isolated, core/runmode.h), whose connection is a private copy of it held in memory.
 * Such a run reads the user's asset folders, collections and favorites as they are and cannot
 * write to the user's file; see initializeDatabase.
 */

#ifndef DATABASE_H
#define DATABASE_H

#include <QSqlDatabase>
#include <QString>
#include <QStringList>

/// The name of the single process-wide QSqlDatabase connection. Only database.cpp should ever
/// need it directly; everything else goes through appDatabase().
inline constexpr const char* kDatabaseConnectionName = "db_conn";

/// The shared, already-open application database connection. Valid after initializeDatabase()
/// has run (main.cpp calls it before any widget is constructed). GUI thread only.
QSqlDatabase appDatabase();

enum class DbInitMode {
    Normal,       ///< Open the existing database, creating it if it doesn't exist yet.
    FactoryReset  ///< Delete the existing database file and rebuild the schema from scratch.
};

/**
 * @brief Opens (or rebuilds) the application's SQLite database; the connection is then
 *        available through appDatabase().
 *
 *        In an ISOLATED run (RunMode::isolated: a scripted or other probing one) the database that is opened — and,
 *        for a FactoryReset, wiped — is the run's own, in memory: filled, on a Normal call,
 *        with a copy of everything the user's file holds (an empty one where the user has
 *        none yet), and gone with the process however it ends. Everything below runs on that
 *        copy; the user's file is read once, to be copied, and never opened as a database.
 * @param mode Normal to just connect, FactoryReset to wipe and rebuild the schema.
 * @param error If given, receives the reason when the function returns false (the database
 *        driver's own words, or that the schema is missing) — main() shows it to the user.
 * @return false when nothing usable came up: the connection could not be opened, or the schema
 *         had to be built and the embedded initialize.sql is missing. main() treats that as
 *         fatal. Individual schema statements that fail are logged but do NOT fail the launch —
 *         the next launch runs the schema again (that is what rebuilds the Preferences table
 *         for an install the 0.3.6 schema regression broke), and a degraded launch beats
 *         locking the user out.
 */
bool initializeDatabase(DbInitMode mode, QString* error = nullptr);

/// Where the USER's database file is: posestudio.db in the platform's per-user application-data
/// folder (QStandardPaths::AppDataLocation, from the application name main() sets — so only
/// valid after that). A path, native separators not applied; the file may not exist yet. (An
/// isolated scripted run works on a copy of this file's content, not on it: initializeDatabase.)
QString databaseFilePath();

/// Brings the tables of an open database up to date: every COLUMN added to one since it was
/// first created, each step a no-op once applied. (Whole tables are initialize.sql's, which
/// initializeDatabase() runs first.) initializeDatabase() runs it on the application's
/// database; exposed so a check can run the same steps on a database of its own.
void ensureSchemaCurrent(QSqlDatabase& db);

/// The statements of a schema file's text (resources/database/initialize.sql), in order, each
/// trimmed: whole-line `--` comments are dropped, then the text is split on ';'.
/// initializeDatabase() runs the schema through it; exposed so a check splits the file with the
/// application's own splitter and not a copy of it.
QStringList splitSchemaStatements(const QString& sql);

#endif // DATABASE_H