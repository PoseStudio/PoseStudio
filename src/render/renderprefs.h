// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderprefs.h
 * @brief How the Render window's parts read and write their stored settings (the preferences
 *        database, core/preferencesmanager.h): three small readers and ONE writer.
 *
 * THE WRITER WRITES ONLY WHAT CHANGED (put): a tab stores its settings at every change of any of
 * its controls and at every render, and each value written is a transaction of the preferences
 * database — so a value that is stored already is not written again. GUI thread only, as the
 * preferences are.
 */

#ifndef RENDERPREFS_H
#define RENDERPREFS_H

#include "preferencesmanager.h"

#include <QString>
#include <QtGlobal>

namespace pose::renderprefs {

/// Stores @p value under @p key unless that is what is stored.
inline void put(const char* key, const QString& value) {
    PreferencesManager& prefs = PreferencesManager::instance();
    if (prefs.getValue(key).toString() != value) {
        prefs.setValue(key, value);
    }
}
inline void put(const char* key, int value) { put(key, QString::number(value)); }
inline void put(const char* key, bool value) { put(key, value ? QStringLiteral("1") : QStringLiteral("0")); }

/// The text stored under @p key ("" for none).
inline QString text(const char* key) {
    return PreferencesManager::instance().getValue(key).toString();
}

/// The whole number stored under @p key, within [@p least, @p most]; @p fallback when none, or
/// something that is no number, is stored.
inline int number(const char* key, int fallback, int least, int most) {
    bool      ok = false;
    const int stored = text(key).toInt(&ok);
    return ok ? qBound(least, stored, most) : fallback;
}

/// The switch stored under @p key ("1" on, "0" off); @p fallback when nothing is stored.
inline bool flag(const char* key, bool fallback) {
    const QString stored = text(key);
    return stored.isEmpty() ? fallback : stored != QLatin1String("0");
}

} // namespace pose::renderprefs

#endif // RENDERPREFS_H
