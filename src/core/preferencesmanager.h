// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file preferencesmanager.h
 * @brief Declares PreferencesManager, a singleton in-memory cache of user settings.
 *
 * Settings are loaded from SQLite once at startup and kept in a QHash so reads never
 * touch the database. Writes update the cache immediately and persist to disk.
 */

#ifndef PREFERENCESMANAGER_H
#define PREFERENCESMANAGER_H

#include <QHash>
#include <QString>
#include <QVariant>

/**
 * @class PreferencesManager
 * @brief Process-wide cache of user settings, backed by the Preferences SQLite table.
 *
 * Not thread-safe — like the rest of PoseStudio's UI code, this is meant to be used
 * only from the Qt main/GUI thread.
 */
class PreferencesManager {
public:
    /// Returns the single shared instance (lazily constructed on first call).
    static PreferencesManager& instance() {
        static PreferencesManager instance;
        return instance;
    }

    // Non-copyable: a second cache could fall out of sync with the database.
    PreferencesManager(const PreferencesManager&) = delete;
    PreferencesManager& operator=(const PreferencesManager&) = delete;

    /// Loads the Preferences table into the in-memory cache: every row — or, in an isolated run
    /// (below), only the few a run cannot do without. Call once at startup.
    void loadFromDatabase();

    /// Returns the cached value for `key`, or `defaultValue` if it isn't set.
    QVariant getValue(const QString& key, const QVariant& defaultValue = QVariant()) const;

    /// Updates the cache and immediately persists the new value to the database — except in an
    /// isolated run (below), where the cache alone changes.
    void setValue(const QString& key, const QVariant& value);

    /// A SCRIPTED TEST RUN (POSESTUDIO_IK_SCRIPT, tools/ikscripts) — and every other probing
    /// run: the bench, a skeleton dump, a picture lever (RunMode::probing) — is ISOLATED from the
    /// stored preferences, both ways:
    ///  - it WRITES none: a script may drive a preferences page or a tab's switches, and what
    ///    it sets must serve that run and never become the user's own settings — setValue()
    ///    updates the cache alone;
    ///  - it READS none but the few it cannot run without (the figure content roots; the list
    ///    is readInIsolatedRun() in the .cpp): every setting starts at its default, so a run's
    ///    numbers and pictures do not depend on what the person at this machine last chose.
    /// With POSESTUDIO_IK_SCRIPT_PREFS=1 such a run reads and writes the preferences as any
    /// other run does (how the storing itself is checked). The condition is RunMode::isolated()
    /// (core/runmode.h), which the database reads too: an isolated run works on a private copy
    /// of the whole database (initializeDatabase), so the other tables — the asset folders,
    /// collections, favorites — are as far out of its reach as this one.
    static bool isolatedRun();

    /// The folder stored under `key` if it is set and still exists on disk, else `fallback`.
    /// The one implementation of the "start the file dialog where the user was last time"
    /// rule shared by File → Import, Add Asset Folder (both entry points), and pose save/load —
    /// a remembered folder that was since moved or deleted must never leave a dialog stranded.
    QString rememberedDirectory(const QString& key, const QString& fallback) const;

    /// rememberedDirectory() with the user's Documents folder as the fallback: where the File
    /// menu's dialogs (Import, pose and project save / open) start until a folder is remembered.
    QString rememberedDirectoryOrDocuments(const QString& key) const;

private:
    PreferencesManager() = default;
    ~PreferencesManager() = default;

    QHash<QString, QVariant> m_preferences;
};

#endif // PREFERENCESMANAGER_H