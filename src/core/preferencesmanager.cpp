// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file preferencesmanager.cpp
 * @brief Implementation of the PreferencesManager singleton.
 */

#include "preferencesmanager.h"
#include "constants.h"
#include "database.h"
#include "runmode.h"
#include <QDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QStandardPaths>
#include <QVariant>
#include <QDebug>

namespace {

/**
 * @brief What an ISOLATED run (PreferencesManager::isolatedRun) still reads of the stored
 *        preferences: the rows without which the run could not do its work at all.
 *
 * Everything else reads "absent = the default" there, by this one rule. Before it, an isolated
 * run only kept its WRITES to itself and still read whatever the user had stored — and the
 * settings a test's numbers and pictures depend on were patched back to their defaults one
 * incident at a time (the selection marks; the soft body's dials, after a thigh Softness left
 * at 60 ran every scripted jiggle at 60 %). The Render window's size / samples / device /
 * engine, "count camera changes as unsaved", VR support and "copy textures on save" were still
 * the user's: a test suite's result depended on the last thing its owner had clicked.
 *
 * A key belongs here only if a scripted run CANNOT run without the stored value:
 *   - the figure content roots: a figure whose data folder is found only through a configured
 *     root must still import.
 */
bool readInIsolatedRun(const QString& key) {
    return key == QLatin1String(Constants::PREF_FIGURE_CONTENT_ROOTS);
}

} // namespace

/**
 * @brief Replaces the in-memory cache with the contents of the Preferences table — all of it,
 *        or in an isolated run the rows readInIsolatedRun() names. Called once during startup,
 *        after the database connection is established.
 */
void PreferencesManager::loadFromDatabase() {
    m_preferences.clear();

    QSqlDatabase db = appDatabase();
    QSqlQuery query(db);

    if (!query.exec("SELECT PreferenceName, PreferenceValue FROM Preferences")) {
        qWarning() << "Preferences Error: Could not query the database during bootstrap."
                   << query.lastError().text();
        return;
    }

    const bool isolated = isolatedRun();
    while (query.next()) {
        const QString key = query.value("PreferenceName").toString();
        if (isolated && !readInIsolatedRun(key)) {
            continue; // (a scripted test runs on the defaults: see readInIsolatedRun)
        }
        m_preferences.insert(key, query.value("PreferenceValue"));
    }
}

QVariant PreferencesManager::getValue(const QString& key, const QVariant& defaultValue) const {
    return m_preferences.value(key, defaultValue);
}

QString PreferencesManager::rememberedDirectory(const QString& key, const QString& fallback) const {
    const QString stored = getValue(key, fallback).toString();
    if (stored.isEmpty() || !QDir(stored).exists()) return fallback;
    return stored;
}

QString PreferencesManager::rememberedDirectoryOrDocuments(const QString& key) const {
    return rememberedDirectory(key, QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
}

bool PreferencesManager::isolatedRun() {
    static const bool isolated = RunMode::isolated(); // (the rule is RunMode's: core/runmode.h)
    return isolated;
}

void PreferencesManager::setValue(const QString& key, const QVariant& value) {
    // Update the cache first so callers see the new value immediately, even if the write below fails
    m_preferences.insert(key, value);
    if (isolatedRun()) {
        return; // a scripted test's — any probing run's — settings are its own (see isolatedRun)
    }

    QSqlDatabase db = appDatabase();
    QSqlQuery query(db);
    // The upsert also refreshes PreferenceStamp: the column's DEFAULT only fires on the INSERT
    // path, so without this a row's stamp froze at its first write.
    query.prepare(
        "INSERT INTO Preferences (PreferenceName, PreferenceValue) "
        "VALUES (:key, :val) "
        "ON CONFLICT(PreferenceName) DO UPDATE SET PreferenceValue = excluded.PreferenceValue, "
        "PreferenceStamp = CURRENT_TIMESTAMP"
    );
    query.bindValue(":key", key);
    // A value of NOTHING — QString(), null as well as empty, or an invalid QVariant — is stored as
    // an empty text. Qt binds a null QString as SQL NULL, which the column (NOT NULL) refuses: the
    // write failed, only the cache changed, and the old value came back at the next start (the
    // Render window's prompt put back to the model's own returned edited; asset-db-check holds it).
    const bool nothing = !value.isValid() || value.isNull()
                         || (value.typeId() == QMetaType::QString && value.toString().isNull());
    query.bindValue(":val", nothing ? QVariant(QStringLiteral("")) : value);

    if (!query.exec()) {
        qWarning() << "Preferences Error: Failed to commit" << key << "to the database.";
        qWarning() << "Reason:" << query.lastError().text();
    }
}