// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file softbodypanel.cpp
 * @brief Implements the "Soft Body Physics" properties tab (see softbodypanel.h).
 */

#include "softbodypanel.h"

#include "constants.h"
#include "dragnumberbox.h"
#include "preferencesmanager.h"
#include "propertyrows.h"
#include "softbodysettings.h"
#include "viewportwidget.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

namespace pose {

namespace {

/// A stored on/off preference; absent = on (the app ships with the soft body on).
bool storedOn(const char* key) {
    const QString v = PreferencesManager::instance().getValue(key).toString();
    return v.isEmpty() ? true : v != QStringLiteral("0");
}

/// A stored 0-200 % dial; absent = 100 (the calibrated amount).
int storedPercent(const char* key) {
    bool      ok = false;
    const int v = PreferencesManager::instance().getValue(key).toString().toInt(&ok);
    return ok ? qBound(0, v, 200) : 100;
}

QString onOff(bool on) {
    return on ? QStringLiteral("1") : QStringLiteral("0");
}

QString percent(double value) {
    return QString::number(static_cast<int>(value + 0.5));
}

DragNumberBox* makePercentBox(const QString& tip) {
    auto* box = new DragNumberBox;
    box->setRange(0.0, 200.0);
    box->setSingleStep(5.0);
    box->setFineStep(1.0); // Shift: whole percent (the dials are stored as whole numbers)
    box->setDecimals(0);
    box->setOrigin(100.0); // the calibrated amount: the bar fills from it, either way
    box->setToolTip(tip);
    return box;
}

} // namespace

void SoftBodyPanel::applyStoredSettings() {
    softbody::setEnabled(storedOn(Constants::PREF_SOFTBODY_ENABLED));
    softbody::setBreastMotion(storedOn(Constants::PREF_SOFTBODY_BREASTS),
                              static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_BREAST_STRENGTH)) / 100.0f,
                              static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_BREAST_BOUNCE)) / 100.0f);
    softbody::setButtockMotion(storedOn(Constants::PREF_SOFTBODY_BUTTOCKS),
                               static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_BUTTOCK_STRENGTH)) / 100.0f);
    softbody::setThighMotion(storedOn(Constants::PREF_SOFTBODY_THIGHS),
                             static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_THIGH_STRENGTH)) / 100.0f);
    softbody::setFoldContact(storedOn(Constants::PREF_SOFTBODY_FOLDS),
                             static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_FOLD_STRENGTH)) / 100.0f);
}

SoftBodyPanel::SoftBodyPanel(ViewportWidget* viewport, QWidget* parent)
    : QWidget(parent), m_viewport(viewport) {
    setObjectName(QStringLiteral("SoftBodyPanel"));
    buildUi();
    refresh();
}

void SoftBodyPanel::buildUi() {
    const propertyrows::ScrollColumn tab = propertyrows::makeScrollColumn(this, QStringLiteral("SoftBodyContent"), 12);
    QVBoxLayout*                     col = tab.column;

    // --- The master switch ---
    QFormLayout* master = propertyrows::addGroup(col, tr("Soft Body Physics"));
    m_enabled = new QCheckBox(tr("Enable soft body physics"));
    m_enabled->setToolTip(tr("Turns the soft body on or off for every figure in the scene. Off, the breasts, the "
                             "buttocks and the thighs stay as the figure was sculpted, and a folded knee or elbow "
                             "passes through itself."));
    m_enabled->setProperty("testId", QStringLiteral("softbody.enabled")); // (the scripts' `ui check`)
    master->addRow(m_enabled);
    connect(m_enabled, &QCheckBox::toggled, this, [this](bool on) { store(Constants::PREF_SOFTBODY_ENABLED, onOff(on)); });

    // --- Breasts ---
    QFormLayout* breasts = propertyrows::addGroup(col, tr("Breasts"));
    m_breasts = new QCheckBox(tr("Breasts follow the pose and bounce"));
    m_breasts->setToolTip(tr("The breasts hang and swing with the chest's orientation against gravity — bending forward, "
                             "lying down, hanging from a hand — and bounce when the chest moves quickly or she lands, "
                             "by the size the figure has: a flat chest does not move."));
    breasts->addRow(m_breasts);
    connect(m_breasts, &QCheckBox::toggled, this, [this](bool on) { store(Constants::PREF_SOFTBODY_BREASTS, onOff(on)); });

    m_breastSoftness = makePercentBox(tr("How far the breasts move — the hang in a pose and the bounce alike. 100 is the "
                                         "calibrated amount for the figure's own bust, 0 holds them as sculpted, 200 "
                                         "doubles it."));
    connect(m_breastSoftness, &DragNumberBox::valueChanged, this,
            [this](double v) { store(Constants::PREF_SOFTBODY_BREAST_STRENGTH, percent(v)); });
    auto* softnessRestore = propertyrows::makeRestoreButton();
    softnessRestore->setToolTip(tr("Back to 100: the calibrated amount"));
    connect(softnessRestore, &QToolButton::clicked, this, [this]() { m_breastSoftness->setValue(100.0); });
    breasts->addRow(tr("Softness (%)"), propertyrows::rowWithRestore(m_breastSoftness, softnessRestore));

    m_breastBounce = makePercentBox(tr("How much a quick move or a landing sets the breasts bouncing, on top of the "
                                       "softness. 100 is the calibrated amount, 0 leaves only the hang of the pose, 200 "
                                       "doubles the bounce."));
    connect(m_breastBounce, &DragNumberBox::valueChanged, this,
            [this](double v) { store(Constants::PREF_SOFTBODY_BREAST_BOUNCE, percent(v)); });
    auto* bounceRestore = propertyrows::makeRestoreButton();
    bounceRestore->setToolTip(tr("Back to 100: the calibrated amount"));
    connect(bounceRestore, &QToolButton::clicked, this, [this]() { m_breastBounce->setValue(100.0); });
    breasts->addRow(tr("Bounce (%)"), propertyrows::rowWithRestore(m_breastBounce, bounceRestore));

    // --- Buttocks ---
    QFormLayout* buttocks = propertyrows::addGroup(col, tr("Buttocks"));
    m_buttocks = new QCheckBox(tr("Buttocks jiggle with movement"));
    m_buttocks->setToolTip(tr("The buttocks jiggle with the hips' movement — a quick drag, a landing — and never hang: a "
                              "pose by itself leaves them as sculpted."));
    buttocks->addRow(m_buttocks);
    connect(m_buttocks, &QCheckBox::toggled, this, [this](bool on) { store(Constants::PREF_SOFTBODY_BUTTOCKS, onOff(on)); });

    m_buttockSoftness = makePercentBox(tr("How far the buttocks jiggle. 100 is the calibrated amount, 0 holds them still, "
                                          "200 doubles it."));
    connect(m_buttockSoftness, &DragNumberBox::valueChanged, this,
            [this](double v) { store(Constants::PREF_SOFTBODY_BUTTOCK_STRENGTH, percent(v)); });
    auto* buttockRestore = propertyrows::makeRestoreButton();
    buttockRestore->setToolTip(tr("Back to 100: the calibrated amount"));
    connect(buttockRestore, &QToolButton::clicked, this, [this]() { m_buttockSoftness->setValue(100.0); });
    buttocks->addRow(tr("Softness (%)"), propertyrows::rowWithRestore(m_buttockSoftness, buttockRestore));

    // --- Thighs ---
    QFormLayout* thighs = propertyrows::addGroup(col, tr("Thighs"));
    m_thighs = new QCheckBox(tr("Thighs jiggle with movement"));
    m_thighs->setProperty("testId", QStringLiteral("softbody.thighs")); // (the scripts' `ui check`)
    m_thighs->setToolTip(tr("The flesh of the thighs jiggles with the legs' movement — a leg swung or a knee drawn up "
                            "quickly, a step, a jolt of the hips, a landing — most on the inner thigh and the back of "
                            "it, and never hangs: a pose by itself leaves them as sculpted."));
    thighs->addRow(m_thighs);
    connect(m_thighs, &QCheckBox::toggled, this, [this](bool on) { store(Constants::PREF_SOFTBODY_THIGHS, onOff(on)); });

    m_thighSoftness = makePercentBox(tr("How far the thighs jiggle. 100 is the calibrated amount, 0 holds them still, "
                                        "200 doubles it."));
    m_thighSoftness->setProperty("testId", QStringLiteral("softbody.thighsoftness"));
    connect(m_thighSoftness, &DragNumberBox::valueChanged, this,
            [this](double v) { store(Constants::PREF_SOFTBODY_THIGH_STRENGTH, percent(v)); });
    auto* thighRestore = propertyrows::makeRestoreButton();
    thighRestore->setToolTip(tr("Back to 100: the calibrated amount"));
    connect(thighRestore, &QToolButton::clicked, this, [this]() { m_thighSoftness->setValue(100.0); });
    thighs->addRow(tr("Softness (%)"), propertyrows::rowWithRestore(m_thighSoftness, thighRestore));

    // --- Knees and elbows ---
    QFormLayout* folds = propertyrows::addGroup(col, tr("Knees and Elbows"));
    m_folds = new QCheckBox(tr("Flesh presses together where a limb folds"));
    m_folds->setProperty("testId", QStringLiteral("softbody.folds")); // (the scripts' `ui check`)
    m_folds->setToolTip(tr("Where a knee or an elbow folds far enough for the calf to meet the back of the thigh, or "
                           "the forearm the upper arm, the two press against each other and their flesh spreads at "
                           "the sides, by the figure's own shape. Off, the two pass through each other."));
    folds->addRow(m_folds);
    connect(m_folds, &QCheckBox::toggled, this, [this](bool on) { store(Constants::PREF_SOFTBODY_FOLDS, onOff(on)); });

    m_foldAmount = makePercentBox(tr("How far the flesh presses and spreads where a knee or an elbow folds. 100 is the "
                                     "calibrated amount for the figure's own shape, 0 leaves the two passing through "
                                     "each other, 200 doubles it: a figure with more flesh may want more, a lean one "
                                     "less."));
    m_foldAmount->setProperty("testId", QStringLiteral("softbody.foldamount")); // (the scripts' `ui set`)
    connect(m_foldAmount, &DragNumberBox::valueChanged, this,
            [this](double v) { store(Constants::PREF_SOFTBODY_FOLD_STRENGTH, percent(v)); });
    auto* foldRestore = propertyrows::makeRestoreButton();
    foldRestore->setToolTip(tr("Back to 100: the calibrated amount"));
    connect(foldRestore, &QToolButton::clicked, this, [this]() { m_foldAmount->setValue(100.0); });
    folds->addRow(tr("Amount (%)"), propertyrows::rowWithRestore(m_foldAmount, foldRestore));

    auto* hint = new QLabel(tr("Every change applies to the figures in the scene at once and is remembered between "
                               "sessions. Nothing here is written into the pose or a pose file."));
    hint->setObjectName(QStringLiteral("SoftBodyHint"));
    hint->setWordWrap(true);
    col->addWidget(hint);

    // --- Restore ---
    m_reset = new QPushButton(tr("Restore Defaults"));
    m_reset->setObjectName(QStringLiteral("PropertyResetButton"));
    m_reset->setToolTip(tr("Everything back to the calibrated amounts, all on"));
    col->addWidget(m_reset, 0, Qt::AlignLeft);
    connect(m_reset, &QPushButton::clicked, this, &SoftBodyPanel::restoreDefaults);

    col->addStretch(1);
    tab.finish();
}

void SoftBodyPanel::refresh() {
    const QSignalBlocker b1(m_enabled), b2(m_breasts), b3(m_breastSoftness), b4(m_breastBounce), b5(m_buttocks),
        b6(m_buttockSoftness), b7(m_folds), b8(m_thighs), b9(m_thighSoftness), b10(m_foldAmount);
    m_enabled->setChecked(storedOn(Constants::PREF_SOFTBODY_ENABLED));
    m_breasts->setChecked(storedOn(Constants::PREF_SOFTBODY_BREASTS));
    m_breastSoftness->setValue(storedPercent(Constants::PREF_SOFTBODY_BREAST_STRENGTH));
    m_breastBounce->setValue(storedPercent(Constants::PREF_SOFTBODY_BREAST_BOUNCE));
    m_buttocks->setChecked(storedOn(Constants::PREF_SOFTBODY_BUTTOCKS));
    m_buttockSoftness->setValue(storedPercent(Constants::PREF_SOFTBODY_BUTTOCK_STRENGTH));
    m_thighs->setChecked(storedOn(Constants::PREF_SOFTBODY_THIGHS));
    m_thighSoftness->setValue(storedPercent(Constants::PREF_SOFTBODY_THIGH_STRENGTH));
    m_folds->setChecked(storedOn(Constants::PREF_SOFTBODY_FOLDS));
    m_foldAmount->setValue(storedPercent(Constants::PREF_SOFTBODY_FOLD_STRENGTH));
    // The parts' rows read as off while the master is: what the figure does is the master's say.
    const bool on = m_enabled->isChecked();
    m_breasts->setEnabled(on);
    m_breastSoftness->setEnabled(on && m_breasts->isChecked());
    m_breastBounce->setEnabled(on && m_breasts->isChecked());
    m_buttocks->setEnabled(on);
    m_buttockSoftness->setEnabled(on && m_buttocks->isChecked());
    m_thighs->setEnabled(on);
    m_thighSoftness->setEnabled(on && m_thighs->isChecked());
    m_folds->setEnabled(on);
    m_foldAmount->setEnabled(on && m_folds->isChecked());
}

void SoftBodyPanel::store(const char* key, const QString& value) {
    PreferencesManager::instance().setValue(key, value);
    applyStoredSettings();
    refresh(); // (the rows' enabled state follows the switches)
    if (m_viewport) {
        m_viewport->applySoftBodySettings();
    }
}

void SoftBodyPanel::storeDefaults() {
    PreferencesManager& prefs = PreferencesManager::instance();
    for (const char* key : {Constants::PREF_SOFTBODY_ENABLED, Constants::PREF_SOFTBODY_BREASTS, Constants::PREF_SOFTBODY_BUTTOCKS,
                            Constants::PREF_SOFTBODY_THIGHS, Constants::PREF_SOFTBODY_FOLDS}) {
        prefs.setValue(key, QStringLiteral("1"));
    }
    for (const char* key : {Constants::PREF_SOFTBODY_BREAST_STRENGTH, Constants::PREF_SOFTBODY_BREAST_BOUNCE,
                            Constants::PREF_SOFTBODY_BUTTOCK_STRENGTH, Constants::PREF_SOFTBODY_THIGH_STRENGTH,
                            Constants::PREF_SOFTBODY_FOLD_STRENGTH}) {
        prefs.setValue(key, QStringLiteral("100"));
    }
}

void SoftBodyPanel::restoreDefaults() {
    storeDefaults();
    applyStoredSettings();
    refresh();
    if (m_viewport) {
        m_viewport->applySoftBodySettings();
    }
}

} // namespace pose
