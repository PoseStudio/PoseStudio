// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file selectionsettings.cpp
 * @brief Implementation of SelectionSettings. See selectionsettings.h.
 */

#include "selectionsettings.h"

#include "constants.h"
#include "preferencesmanager.h"

#include <algorithm>

namespace {

/// A stored "#rrggbb", or @p fallback when the row is absent or does not read as a color.
QColor storedColor(const char* key, const QColor& fallback) {
    const QString name = PreferencesManager::instance().getValue(QString::fromLatin1(key)).toString();
    const QColor  color = QColor::fromString(name);
    return name.isEmpty() || !color.isValid() ? fallback : QColor(color.rgb());
}

QColor storedColor(const char* key) {
    return storedColor(key, SelectionSettings::defaultColor());
}

bool storedSwitch(const char* key) {
    return PreferencesManager::instance().getValue(QString::fromLatin1(key)).toString() != QLatin1String("0");
}

void storeSwitch(const char* key, bool on) {
    PreferencesManager::instance().setValue(QString::fromLatin1(key), on ? QStringLiteral("1") : QStringLiteral("0"));
}

void storeColor(const char* key, const QColor& color) {
    if (color.isValid()) {
        PreferencesManager::instance().setValue(QString::fromLatin1(key), color.name(QColor::HexRgb));
    }
}

/// A stored percentage, or @p fallback when the row is absent or does not read as a number.
double storedPercent(const char* key, double fallback) {
    bool         ok = false;
    const double stored = PreferencesManager::instance().getValue(QString::fromLatin1(key), fallback).toDouble(&ok);
    return ok ? std::clamp(stored, 0.0, 100.0) : fallback;
}

void storePercent(const char* key, double percent) {
    PreferencesManager::instance().setValue(QString::fromLatin1(key),
                                           QString::number(std::clamp(percent, 0.0, 100.0), 'f', 1)); // (to the tenth a fine scrub sets)
}

} // namespace

QColor SelectionSettings::defaultColor() {
    return QColor::fromString(QLatin1String(Constants::COLOR_ACCENT));
}

QColor SelectionSettings::outlineColor() {
    return storedColor(Constants::PREF_SELECTION_OUTLINE_COLOR);
}

void SelectionSettings::setOutlineColor(const QColor& color) {
    storeColor(Constants::PREF_SELECTION_OUTLINE_COLOR, color);
}

double SelectionSettings::outlineOpacity() {
    return storedPercent(Constants::PREF_SELECTION_OUTLINE_OPACITY, kDefaultOutlineOpacity);
}

void SelectionSettings::setOutlineOpacity(double percent) {
    storePercent(Constants::PREF_SELECTION_OUTLINE_OPACITY, percent);
}

QColor SelectionSettings::jointColor() {
    return storedColor(Constants::PREF_JOINT_HIGHLIGHT_COLOR);
}

void SelectionSettings::setJointColor(const QColor& color) {
    storeColor(Constants::PREF_JOINT_HIGHLIGHT_COLOR, color);
}

double SelectionSettings::jointOpacity() {
    return storedPercent(Constants::PREF_JOINT_HIGHLIGHT_OPACITY, kDefaultJointOpacity);
}

void SelectionSettings::setJointOpacity(double percent) {
    storePercent(Constants::PREF_JOINT_HIGHLIGHT_OPACITY, percent);
}

QColor SelectionSettings::defaultHoverColor() {
    return QColor(255, 255, 255);
}

QColor SelectionSettings::hoverColor() {
    return storedColor(Constants::PREF_JOINT_HOVER_COLOR, defaultHoverColor());
}

void SelectionSettings::setHoverColor(const QColor& color) {
    storeColor(Constants::PREF_JOINT_HOVER_COLOR, color);
}

double SelectionSettings::hoverOpacity() {
    return storedPercent(Constants::PREF_JOINT_HOVER_OPACITY, kDefaultHoverOpacity);
}

void SelectionSettings::setHoverOpacity(double percent) {
    storePercent(Constants::PREF_JOINT_HOVER_OPACITY, percent);
}

bool SelectionSettings::hoverEnabled() {
    return storedSwitch(Constants::PREF_JOINT_HOVER_ENABLED);
}

void SelectionSettings::setHoverEnabled(bool enabled) {
    storeSwitch(Constants::PREF_JOINT_HOVER_ENABLED, enabled);
}

bool SelectionSettings::outlineEnabled() {
    return PreferencesManager::instance().getValue(QString::fromLatin1(Constants::PREF_SELECTION_OUTLINE_ENABLED)).toString() !=
           QLatin1String("0");
}

void SelectionSettings::setOutlineEnabled(bool enabled) {
    PreferencesManager::instance().setValue(QString::fromLatin1(Constants::PREF_SELECTION_OUTLINE_ENABLED),
                                           enabled ? QStringLiteral("1") : QStringLiteral("0"));
}

bool SelectionSettings::jointEnabled() {
    return PreferencesManager::instance().getValue(QString::fromLatin1(Constants::PREF_JOINT_HIGHLIGHT_ENABLED)).toString() !=
           QLatin1String("0");
}

void SelectionSettings::setJointEnabled(bool enabled) {
    PreferencesManager::instance().setValue(QString::fromLatin1(Constants::PREF_JOINT_HIGHLIGHT_ENABLED),
                                           enabled ? QStringLiteral("1") : QStringLiteral("0"));
}

