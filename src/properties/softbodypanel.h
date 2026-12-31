// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file softbodypanel.h
 * @brief The "Soft Body Physics" properties tab: the switches and dials of the posing engine's
 *        soft body — the breasts (armaturebreasts.cpp), the buttocks (armaturebuttocks.cpp), the
 *        thighs (armaturethighs.cpp) and the contact at folded knees and elbows
 *        (armaturefoldcontact.cpp).
 *
 * A self-contained docker panel (its own module, like EnvironmentPanel and JointPanel), built
 * from the shared row builders (propertyrows.h):
 *
 *   Enable soft body physics   the master switch: off, every figure keeps its breasts, buttocks
 *                              and thighs as sculpted, and a folded knee or elbow is not pressed
 *   Breasts                    their own switch; Softness (%) scales everything they do — the
 *                              hang in a pose and the bounce alike — and Bounce (%) only how much
 *                              a quick move or a landing sets them bouncing, on top of it
 *   Buttocks                   their own switch and a Softness (%) of their own
 *   Thighs                     their own switch and a Softness (%) of their own
 *   Knees and Elbows           the fold contact's switch and its Amount (%): how far the flesh
 *                              presses and spreads where a limb folds (the press whole at 100,
 *                              the spread going on to 200)
 *   Hair                       THE HAIR's switch (armaturehair.cpp): long hair hangs from the
 *                              head, swings and rests on the body; its Style Hold (%): how
 *                              firmly it keeps the shape it was styled in; its Weight (%): how
 *                              hard gravity pulls it; and its Sway (%): how freely it swings
 *                              when she moves
 *   Restore Defaults           everything back to the calibrated amounts, all on
 *
 * The values are PREFERENCES (PREF_SOFTBODY_*): remembered between sessions, read into the
 * engine's process-wide settings (softbody::setBreastMotion …) by applyStoredSettings — at
 * startup before any figure is imported (main.cpp), and by the panel after every change, which
 * then has the viewport re-pose the figures at once (ViewportWidget::applySoftBodySettings).
 * A dial that is being DRAGGED applies live — the engine is set straight from the widgets at
 * every value it passes through — and is stored once, when the drag (or the type-in) ends: a
 * stored preference is a database write, and one a mouse move is a disk sync a mouse move.
 * Nothing here is a pose edit: no undo entry, nothing in a pose file. Until 2026-11-07 these
 * switches were a Preferences → Posing page (PosingPreferencesPanel); the user asked for a tab
 * with controls in it ("a toggle on/off, and a slider to control the Softness of the breasts and
 * one for the buttocks"), and one place is better than two.
 */

#ifndef SOFTBODYPANEL_H
#define SOFTBODYPANEL_H

#include "propertyrows.h"

#include <QWidget>

class QCheckBox;
class QFormLayout;
class QPushButton;
class QScrollArea;

namespace pose {

class ViewportWidget;

class SoftBodyPanel : public QWidget {
    Q_OBJECT

public:
    /// @param viewport The viewport whose figures re-pose when a setting changes. Not owned.
    explicit SoftBodyPanel(ViewportWidget* viewport, QWidget* parent = nullptr);

    /// Reads the stored preferences into the engine's settings — at startup, before any figure
    /// is imported (main.cpp), and by the panel after every change.
    static void applyStoredSettings();
    /// Every soft-body preference at its default (on, 100) — the tab's Restore Defaults, and how
    /// an isolated scripted run starts (main.cpp: its gates and pictures are calibrated on the
    /// defaults, whatever the user has dialed; such a run writes nothing). Not applied to the
    /// engine: applyStoredSettings does that.
    static void storeDefaults();

protected:
    /// The first show: one label column over the tab's groups (and the UI shot's scroll lever).
    void showEvent(QShowEvent* event) override;

private:
    /// One dial row (propertyrows.h): its label, its 0–200 % scrub field and its restore arrow.
    using Row = propertyrows::ScrubRow;

    void buildUi();
    /// A percent dial for preference @p key — 0 to 200, 100 the calibrated amount, the bar filling
    /// from it either way — appended to @p form: its changes stored, its arrow back to 100.
    Row addPercentRow(QFormLayout* form, const char* key, const QString& label, const QString& tip, const char* testId);
    /// Mirrors the stored preferences into the widgets (signals blocked: nothing re-poses).
    void refresh();
    /// Writes one preference, applies the stored settings to the engine and re-poses the figures.
    void store(const char* key, const QString& value);
    /// The engine set from the WIDGETS as they stand — the switches, and every dial at the whole
    /// percent it would be stored as — and the figures re-posed; nothing is stored. A dial's live
    /// path while a gesture on it is open.
    void applyFromWidgets();
    /// Every preference back to its default (written as such: on, 100), applied and mirrored.
    void restoreDefaults();

    ViewportWidget* m_viewport = nullptr;
    QCheckBox*      m_enabled = nullptr;
    QCheckBox*      m_breasts = nullptr;
    Row             m_breastSoftness;
    Row             m_breastBounce;
    Row             m_breastSquish;    ///< How far a breast gives and changes shape under a limb that presses on it (armaturebreastsquash.cpp).
    Row             m_breastWeight;    ///< How far the breasts settle under gravity beyond the sculpt (armaturebreasts.cpp's kBreastSettle).
    QCheckBox*      m_buttocks = nullptr;
    Row             m_buttockSoftness;
    QCheckBox*      m_thighs = nullptr; ///< SOFT THIGHS: the thighs jiggle with the legs' movement.
    Row             m_thighSoftness;
    QCheckBox*      m_folds = nullptr; ///< FOLD CONTACT: a knee's and an elbow's skins press where the limb folds.
    Row             m_foldAmount;      ///< ... and how far: the fields' weight — the press whole from 100, the swell beside
                                       ///< the crease going on past it at half the dial's pace (armaturefoldcontact.cpp).
    QCheckBox*      m_hair = nullptr;  ///< THE HAIR: card hair hangs, swings and lies on the body (armaturehair.cpp).
    Row             m_hairHold;        ///< ... its Style Hold: how firmly it keeps its styled shape ...
    Row             m_hairWeight;      ///< ... its Weight: how hard gravity pulls it ...
    Row             m_hairSway;        ///< ... and its Sway: how freely it swings when she moves.
    QPushButton*    m_reset = nullptr;
    int             m_gestureDepth = 0; ///< open scrubs / type-ins on the dials (their values apply live, unstored)
    propertyrows::LabelColumn m_labelColumn; ///< the dials' labels: one column over the tab's groups
    propertyrows::FoldMemory  m_groupFolds;  ///< the groups fold, and are remembered (PREF_SOFTBODY_GROUPS_OPEN)
    QScrollArea*    m_scroll = nullptr; ///< the tab's scroll area (the UI shot's lever: POSESTUDIO_SOFTBODY_SCROLL)
};

} // namespace pose

#endif // SOFTBODYPANEL_H
