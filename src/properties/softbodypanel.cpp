// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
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
#include <QShowEvent>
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

/// A dial's value as the whole percent it is stored as, and that as the preference's text.
int wholePercent(double value) {
    return static_cast<int>(value + 0.5);
}

QString percent(double value) {
    return QString::number(wholePercent(value));
}

} // namespace

void SoftBodyPanel::applyStoredSettings() {
    softbody::setEnabled(storedOn(Constants::PREF_SOFTBODY_ENABLED));
    softbody::setBreastMotion(storedOn(Constants::PREF_SOFTBODY_BREASTS),
                              static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_BREAST_STRENGTH)) / 100.0f,
                              static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_BREAST_BOUNCE)) / 100.0f);
    softbody::setBreastSquish(static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_BREAST_SQUISH)) / 100.0f);
    softbody::setBreastSettle(static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_BREAST_WEIGHT)) / 100.0f);
    softbody::setButtockMotion(storedOn(Constants::PREF_SOFTBODY_BUTTOCKS),
                               static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_BUTTOCK_STRENGTH)) / 100.0f);
    softbody::setThighMotion(storedOn(Constants::PREF_SOFTBODY_THIGHS),
                             static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_THIGH_STRENGTH)) / 100.0f);
    softbody::setFoldContact(storedOn(Constants::PREF_SOFTBODY_FOLDS),
                             static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_FOLD_STRENGTH)) / 100.0f);
    softbody::setHairMotion(storedOn(Constants::PREF_SOFTBODY_HAIR),
                            static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_HAIR_HOLD)) / 100.0f,
                            static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_HAIR_WEIGHT)) / 100.0f,
                            static_cast<float>(storedPercent(Constants::PREF_SOFTBODY_HAIR_SWAY)) / 100.0f);
}

SoftBodyPanel::Row SoftBodyPanel::addPercentRow(QFormLayout* form, const char* key, const QString& label, const QString& tip,
                                                const char* testId) {
    Row row = propertyrows::makeScrubRow(label, tip, 0.0, 200.0, 5.0, 0);
    row.form = form;
    m_labelColumn.add(row.label);
    row.box->setFineStep(1.0); // Shift: whole percent (the dials are stored as whole numbers)
    row.box->setOrigin(100.0); // the calibrated amount: the bar fills from it, either way
    row.box->setProperty("testId", QString::fromLatin1(testId)); // (the scripts' `ui set`)
    // LIVE WHILE THE GESTURE LASTS, STORED WHEN IT ENDS. A stored preference is a database write
    // (PreferencesManager::setValue: an autocommitted statement, a journal sync), and written at
    // every value a scrub passes through that was up to forty a sweep — two hundred with Shift.
    // Inside the box's own bracket (a scrub, a type-in) a value only sets the engine from the
    // widgets; the bracket's end stores what the dial then reads, once. A value that arrives
    // outside a gesture — the restore arrow, a scripted `ui set` — is a whole gesture and is
    // stored at once.
    DragNumberBox* const box = row.box;
    connect(box, &DragNumberBox::editingStarted, this, [this]() { ++m_gestureDepth; });
    connect(box, &DragNumberBox::editingFinished, this, [this, key, box]() {
        if (m_gestureDepth > 0) {
            --m_gestureDepth;
        }
        if (storedPercent(key) != wholePercent(box->value())) {
            store(key, percent(box->value()));
        }
    });
    connect(box, &DragNumberBox::valueChanged, this, [this, key](double v) {
        if (m_gestureDepth > 0) {
            applyFromWidgets();
        } else {
            store(key, percent(v));
        }
    });
    row.restore->setToolTip(tr("Back to 100: the calibrated amount"));
    connect(row.restore, &QToolButton::clicked, this, [box]() { box->setValue(100.0); });
    form->addRow(row.label, row.field);
    return row;
}

SoftBodyPanel::SoftBodyPanel(ViewportWidget* viewport, QWidget* parent)
    : QWidget(parent), m_viewport(viewport), m_groupFolds(Constants::PREF_SOFTBODY_GROUPS_OPEN, "softbody.group") {
    setObjectName(QStringLiteral("SoftBodyPanel"));
    buildUi();
    refresh();
}

void SoftBodyPanel::buildUi() {
    const propertyrows::ScrollColumn tab = propertyrows::makeScrollColumn(this, QStringLiteral("SoftBodyContent"), 12);
    QVBoxLayout*                     col = tab.column;
    m_scroll = tab.scroll;

    // --- The master switch ---
    QFormLayout* master = m_groupFolds.add(col, tr("Soft Body Physics")).form;
    m_enabled = new QCheckBox(tr("Enable soft body physics"));
    m_enabled->setToolTip(tr("Turns the soft body on or off for every figure in the scene. Off, the breasts, the "
                             "buttocks and the thighs stay as the figure was sculpted, a folded knee or elbow "
                             "passes through itself, and the hair keeps the shape it was modelled in, rigid with the head."));
    m_enabled->setProperty("testId", QStringLiteral("softbody.enabled")); // (the scripts' `ui check`)
    master->addRow(m_enabled);
    connect(m_enabled, &QCheckBox::toggled, this, [this](bool on) { store(Constants::PREF_SOFTBODY_ENABLED, onOff(on)); });

    // --- Breasts ---
    QFormLayout* breasts = m_groupFolds.add(col, tr("Breasts")).form;
    m_breasts = new QCheckBox(tr("Breasts follow the pose and bounce"));
    m_breasts->setToolTip(tr("The breasts hang and swing with the chest's orientation against gravity — bending forward, "
                             "lying down, hanging from a hand — and bounce when the chest moves quickly or she lands, "
                             "by the size the figure has: a flat chest does not move."));
    m_breasts->setProperty("testId", QStringLiteral("softbody.breasts")); // (the scripts' `ui check`)
    breasts->addRow(m_breasts);
    connect(m_breasts, &QCheckBox::toggled, this, [this](bool on) { store(Constants::PREF_SOFTBODY_BREASTS, onOff(on)); });

    m_breastSoftness = addPercentRow(breasts, Constants::PREF_SOFTBODY_BREAST_STRENGTH, tr("Softness (%)"),
                                     tr("How far the breasts move — the hang in a pose and the bounce alike. 100 is the "
                                        "calibrated amount for the figure's own bust, 0 holds them as sculpted, 200 "
                                        "doubles it."),
                                     "softbody.breastsoftness");

    m_breastBounce = addPercentRow(breasts, Constants::PREF_SOFTBODY_BREAST_BOUNCE, tr("Bounce (%)"),
                                     tr("How much a quick move or a landing sets the breasts bouncing, on top of the "
                                        "softness. 100 is the calibrated amount, 0 leaves only the hang of the pose, 200 "
                                        "doubles the bounce."),
                                     "softbody.breastbounce");

    m_breastSquish = addPercentRow(breasts, Constants::PREF_SOFTBODY_BREAST_SQUISH, tr("Squish (%)"),
                                     tr("How far a breast gives and changes shape where an arm, a hand or a leg presses "
                                        "on it: it is compressed along the push and swells out around it, the fuller the "
                                        "breast the more. 100 is the calibrated amount for the figure's own bust; at 0 "
                                        "the breast only moves out of the way as one piece; 200 gives further and swells "
                                        "twice as much."),
                                     "softbody.breastsquish");

    m_breastWeight = addPercentRow(breasts, Constants::PREF_SOFTBODY_BREAST_WEIGHT, tr("Weight (%)"),
                                     tr("How far the breasts settle under their own weight, beyond the shape they were "
                                        "sculpted in: a little lower down the chest when she stands, the nipple tipping a "
                                        "little down, and a little further toward the lower side when she lies on her "
                                        "side — the fuller the breast, the more. 100 is a little; 0 keeps the sculpted "
                                        "shape; 200 doubles it."),
                                     "softbody.breastweight");

    // --- Buttocks ---
    QFormLayout* buttocks = m_groupFolds.add(col, tr("Buttocks")).form;
    m_buttocks = new QCheckBox(tr("Buttocks jiggle with movement"));
    m_buttocks->setToolTip(tr("The buttocks jiggle with the hips' movement — a quick drag, a landing — and never hang: a "
                              "pose by itself leaves them as sculpted."));
    m_buttocks->setProperty("testId", QStringLiteral("softbody.buttocks"));
    buttocks->addRow(m_buttocks);
    connect(m_buttocks, &QCheckBox::toggled, this, [this](bool on) { store(Constants::PREF_SOFTBODY_BUTTOCKS, onOff(on)); });

    m_buttockSoftness = addPercentRow(buttocks, Constants::PREF_SOFTBODY_BUTTOCK_STRENGTH, tr("Softness (%)"),
                                     tr("How far the buttocks jiggle. 100 is the calibrated amount, 0 holds them still, "
                                        "200 doubles it."),
                                     "softbody.buttocksoftness");

    // --- Thighs ---
    QFormLayout* thighs = m_groupFolds.add(col, tr("Thighs")).form;
    m_thighs = new QCheckBox(tr("Thighs jiggle with movement"));
    m_thighs->setProperty("testId", QStringLiteral("softbody.thighs")); // (the scripts' `ui check`)
    m_thighs->setToolTip(tr("The flesh of the thighs jiggles with the legs' movement — a leg swung or a knee drawn up "
                            "quickly, a step, a jolt of the hips, a landing — most on the inner thigh and the back of "
                            "it, and never hangs: a pose by itself leaves them as sculpted."));
    thighs->addRow(m_thighs);
    connect(m_thighs, &QCheckBox::toggled, this, [this](bool on) { store(Constants::PREF_SOFTBODY_THIGHS, onOff(on)); });

    m_thighSoftness = addPercentRow(thighs, Constants::PREF_SOFTBODY_THIGH_STRENGTH, tr("Softness (%)"),
                                     tr("How far the thighs jiggle. 100 is the calibrated amount, 0 holds them still, "
                                        "200 doubles it."),
                                     "softbody.thighsoftness");

    // --- Knees and elbows ---
    QFormLayout* folds = m_groupFolds.add(col, tr("Knees and Elbows")).form;
    m_folds = new QCheckBox(tr("Flesh presses together where a limb folds"));
    m_folds->setProperty("testId", QStringLiteral("softbody.folds")); // (the scripts' `ui check`)
    m_folds->setToolTip(tr("Where a knee or an elbow folds far enough for the calf to meet the back of the thigh, or "
                           "the forearm the upper arm, the two press against each other and their flesh spreads at "
                           "the sides, by the figure's own shape. Off, the two pass through each other."));
    folds->addRow(m_folds);
    connect(m_folds, &QCheckBox::toggled, this, [this](bool on) { store(Constants::PREF_SOFTBODY_FOLDS, onOff(on)); });

    m_foldAmount = addPercentRow(folds, Constants::PREF_SOFTBODY_FOLD_STRENGTH, tr("Amount (%)"),
                                     tr("How far the flesh presses and swells where a knee or an elbow folds. 100 is the "
                                        "calibrated amount for the figure's own shape; lower, the two give way less, and "
                                        "at 0 they pass through each other. Above 100 the press stays as it is and the "
                                        "flesh beside the crease swells further, up to one and a half times at 200: "
                                        "rounder lips, more at the sides. A figure with more flesh may want more, a lean "
                                        "one less."),
                                     "softbody.foldamount");

    // --- Hair ---
    QFormLayout* hair = m_groupFolds.add(col, tr("Hair")).form;
    m_hair = new QCheckBox(tr("Hair hangs and swings"));
    m_hair->setProperty("testId", QStringLiteral("softbody.hair")); // (the scripts' `ui check`)
    m_hair->setToolTip(tr("Long hair hangs from the head and falls the way gravity pulls it, swings when the head moves "
                          "quickly, and rests on the shoulders, the back and the floor instead of passing through "
                          "them. What lies on the skull, and short hair, rides the head. Off, the hair keeps the shape "
                          "it was modelled in, rigid with the head. For hair made of cards (strips of hair texture), "
                          "as most characters' is."));
    hair->addRow(m_hair);
    connect(m_hair, &QCheckBox::toggled, this, [this](bool on) { store(Constants::PREF_SOFTBODY_HAIR, onOff(on)); });

    m_hairHold = addPercentRow(hair, Constants::PREF_SOFTBODY_HAIR_HOLD, tr("Style Hold (%)"),
                                     tr("How firmly the hair keeps the shape it was styled in. At 100 it stands as modelled "
                                        "when she stands as imported and gives way to gravity when she bows, lies down or "
                                        "hangs upside down; at 0 it hangs limp from the head; 200 holds the style almost "
                                        "rigid."),
                                     "softbody.hairhold");
    m_hairWeight = addPercentRow(hair, Constants::PREF_SOFTBODY_HAIR_WEIGHT, tr("Weight (%)"),
                                 tr("How heavy the hair is. At 100 it stands as styled when she stands as imported; heavier, up "
                                    "to 200, it droops below its style even standing and hangs lower in every pose; lighter, it "
                                    "keeps more of its style when she bows or lies down, and at 0 it keeps the shape it was "
                                    "styled in whatever the pose."),
                                 "softbody.hairweight");
    m_hairSway = addPercentRow(hair, Constants::PREF_SOFTBODY_HAIR_SWAY, tr("Sway (%)"),
                               tr("How freely the hair swings when she moves. At 100 the calibrated swing; less, it follows the "
                                  "head more closely, and at 0 it moves with the head and falls into its new hang without "
                                  "swinging past it; more, up to 200, it swings further and for longer."),
                               "softbody.hairsway");

    auto* hint = new QLabel(tr("Every change applies to the figures in the scene at once and is remembered between "
                               "sessions. Nothing here is written into the pose or a pose file."));
    propertyrows::styleHint(hint);
    hint->setWordWrap(true);
    col->addWidget(hint);

    // --- Restore ---
    m_reset = new QPushButton(tr("Restore Defaults"));
    m_reset->setObjectName(QStringLiteral("PropertyResetButton"));
    m_reset->setToolTip(tr("Everything back to the calibrated amounts, all on"));
    m_reset->setProperty("testId", QStringLiteral("softbody.reset"));
    col->addWidget(m_reset, 0, Qt::AlignLeft);
    connect(m_reset, &QPushButton::clicked, this, &SoftBodyPanel::restoreDefaults);

    col->addStretch(1);
    tab.finish();
}

void SoftBodyPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // (One label column over the groups' forms: propertyrows::alignLabelColumn says why at the first show.)
    m_labelColumn.alignOnce();
    // (A developer lever for the UI shot — the tab is taller than a window:
    // POSESTUDIO_SOFTBODY_SCROLL=<0..1> scrolls it that fraction of the way down at its show. The
    // Cartoon tab's POSESTUDIO_CARTOON_SCROLL is its twin.)
    static const float fraction =
        qEnvironmentVariableIsSet("POSESTUDIO_SOFTBODY_SCROLL") ? qEnvironmentVariable("POSESTUDIO_SOFTBODY_SCROLL").toFloat() : -1.0f;
    if (fraction >= 0.0f) {
        propertyrows::scrollToFraction(m_scroll, fraction);
    }
}

void SoftBodyPanel::refresh() {
    const QSignalBlocker b1(m_enabled), b2(m_breasts), b3(m_breastSoftness.box), b4(m_breastBounce.box), b5(m_buttocks),
        b6(m_buttockSoftness.box), b7(m_folds), b8(m_thighs), b9(m_thighSoftness.box), b10(m_foldAmount.box), b11(m_breastSquish.box), b12(m_breastWeight.box),
        b13(m_hair), b14(m_hairHold.box), b15(m_hairWeight.box), b16(m_hairSway.box);
    m_enabled->setChecked(storedOn(Constants::PREF_SOFTBODY_ENABLED));
    m_breasts->setChecked(storedOn(Constants::PREF_SOFTBODY_BREASTS));
    m_breastSoftness.box->setValue(storedPercent(Constants::PREF_SOFTBODY_BREAST_STRENGTH));
    m_breastBounce.box->setValue(storedPercent(Constants::PREF_SOFTBODY_BREAST_BOUNCE));
    m_breastSquish.box->setValue(storedPercent(Constants::PREF_SOFTBODY_BREAST_SQUISH));
    m_breastWeight.box->setValue(storedPercent(Constants::PREF_SOFTBODY_BREAST_WEIGHT));
    m_buttocks->setChecked(storedOn(Constants::PREF_SOFTBODY_BUTTOCKS));
    m_buttockSoftness.box->setValue(storedPercent(Constants::PREF_SOFTBODY_BUTTOCK_STRENGTH));
    m_thighs->setChecked(storedOn(Constants::PREF_SOFTBODY_THIGHS));
    m_thighSoftness.box->setValue(storedPercent(Constants::PREF_SOFTBODY_THIGH_STRENGTH));
    m_folds->setChecked(storedOn(Constants::PREF_SOFTBODY_FOLDS));
    m_foldAmount.box->setValue(storedPercent(Constants::PREF_SOFTBODY_FOLD_STRENGTH));
    m_hair->setChecked(storedOn(Constants::PREF_SOFTBODY_HAIR));
    m_hairHold.box->setValue(storedPercent(Constants::PREF_SOFTBODY_HAIR_HOLD));
    m_hairWeight.box->setValue(storedPercent(Constants::PREF_SOFTBODY_HAIR_WEIGHT));
    m_hairSway.box->setValue(storedPercent(Constants::PREF_SOFTBODY_HAIR_SWAY));
    // The parts' rows read as off while the master is: what the figure does is the master's say.
    // A dial greys WHOLE — its label and its restore arrow with the box: the arrow of a greyed
    // dial used to stay live, and wrote the preference of a part that was switched off.
    const bool on = m_enabled->isChecked();
    m_breasts->setEnabled(on);
    propertyrows::setRowEnabled(m_breastSoftness, on && m_breasts->isChecked());
    propertyrows::setRowEnabled(m_breastBounce, on && m_breasts->isChecked());
    propertyrows::setRowEnabled(m_breastSquish, on && m_breasts->isChecked());
    propertyrows::setRowEnabled(m_breastWeight, on && m_breasts->isChecked());
    m_buttocks->setEnabled(on);
    propertyrows::setRowEnabled(m_buttockSoftness, on && m_buttocks->isChecked());
    m_thighs->setEnabled(on);
    propertyrows::setRowEnabled(m_thighSoftness, on && m_thighs->isChecked());
    m_folds->setEnabled(on);
    propertyrows::setRowEnabled(m_foldAmount, on && m_folds->isChecked());
    m_hair->setEnabled(on);
    propertyrows::setRowEnabled(m_hairHold, on && m_hair->isChecked());
    propertyrows::setRowEnabled(m_hairWeight, on && m_hair->isChecked());
    propertyrows::setRowEnabled(m_hairSway, on && m_hair->isChecked());
}

void SoftBodyPanel::applyFromWidgets() {
    // (The whole percent each dial would be stored as: what a scrub shows live is exactly what
    // its end stores — applyStoredSettings' arithmetic on the widgets' values.)
    const auto share = [](const Row& row) { return static_cast<float>(wholePercent(row.box->value())) / 100.0f; };
    softbody::setEnabled(m_enabled->isChecked());
    softbody::setBreastMotion(m_breasts->isChecked(), share(m_breastSoftness), share(m_breastBounce));
    softbody::setBreastSquish(share(m_breastSquish));
    softbody::setBreastSettle(share(m_breastWeight));
    softbody::setButtockMotion(m_buttocks->isChecked(), share(m_buttockSoftness));
    softbody::setThighMotion(m_thighs->isChecked(), share(m_thighSoftness));
    softbody::setFoldContact(m_folds->isChecked(), share(m_foldAmount));
    softbody::setHairMotion(m_hair->isChecked(), share(m_hairHold), share(m_hairWeight), share(m_hairSway));
    if (m_viewport) {
        m_viewport->applySoftBodySettings();
    }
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
                            Constants::PREF_SOFTBODY_THIGHS, Constants::PREF_SOFTBODY_FOLDS, Constants::PREF_SOFTBODY_HAIR}) {
        prefs.setValue(key, QStringLiteral("1"));
    }
    for (const char* key : {Constants::PREF_SOFTBODY_BREAST_STRENGTH, Constants::PREF_SOFTBODY_BREAST_BOUNCE,
                            Constants::PREF_SOFTBODY_BREAST_SQUISH, Constants::PREF_SOFTBODY_BREAST_WEIGHT, Constants::PREF_SOFTBODY_BUTTOCK_STRENGTH, Constants::PREF_SOFTBODY_THIGH_STRENGTH,
                            Constants::PREF_SOFTBODY_FOLD_STRENGTH, Constants::PREF_SOFTBODY_HAIR_HOLD,
                            Constants::PREF_SOFTBODY_HAIR_WEIGHT, Constants::PREF_SOFTBODY_HAIR_SWAY}) {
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
