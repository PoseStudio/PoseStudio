// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file softbodypanel.h
 * @brief The "Soft Body Physics" properties tab: the switches and dials of the posing engine's
 *        soft body — the breasts (armaturebreasts.cpp), the buttocks (armaturebuttocks.cpp), the
 *        thighs (armaturethighs.cpp) and the contact at folded knees and elbows
 *        (armaturefoldcontact.cpp).
 *
 * A self-contained docker panel (its own module, like EnvironmentPanel and TransformPanel), built
 * from the shared row builders (propertyrows.h):
 *
 *   Enable soft body physics   the master switch: off, every figure keeps both as sculpted
 *   Breasts                    their own switch; Softness (%) scales everything they do — the
 *                              hang in a pose and the bounce alike — and Bounce (%) only how much
 *                              a quick move or a landing sets them bouncing, on top of it
 *   Buttocks                   their own switch and a Softness (%) of their own
 *   Thighs                     their own switch and a Softness (%) of their own
 *   Knees and Elbows           the fold contact's switch and its Amount (%): how far the flesh
 *                              presses and spreads where a limb folds (the press whole at 100,
 *                              the spread going on to 200)
 *   Restore Defaults           everything back to the calibrated amounts, all on
 *
 * The values are PREFERENCES (PREF_SOFTBODY_*): remembered between sessions, read into the
 * engine's process-wide settings (softbody::setBreastMotion …) by applyStoredSettings — at
 * startup before any figure is imported (main.cpp), and by the panel after every change, which
 * then has the viewport re-pose the figures at once (ViewportWidget::applySoftBodySettings).
 * Nothing here is a pose edit: no undo entry, nothing in a pose file. Until 2026-11-07 these
 * switches were a Preferences → Posing page (PosingPreferencesPanel); the user asked for a tab
 * with controls in it ("a toggle on/off, and a slider to control the Softness of the breasts and
 * one for the buttocks"), and one place is better than two.
 */

#ifndef SOFTBODYPANEL_H
#define SOFTBODYPANEL_H

#include <QWidget>

class QCheckBox;
class QPushButton;

namespace pose {

class DragNumberBox;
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

private:
    void buildUi();
    /// Mirrors the stored preferences into the widgets (signals blocked: nothing re-poses).
    void refresh();
    /// Writes one preference, applies the stored settings to the engine and re-poses the figures.
    void store(const char* key, const QString& value);
    /// Every preference back to its default (written as such: on, 100), applied and mirrored.
    void restoreDefaults();

    ViewportWidget* m_viewport = nullptr;
    QCheckBox*      m_enabled = nullptr;
    QCheckBox*      m_breasts = nullptr;
    DragNumberBox*  m_breastSoftness = nullptr;
    DragNumberBox*  m_breastBounce = nullptr;
    QCheckBox*      m_buttocks = nullptr;
    DragNumberBox*  m_buttockSoftness = nullptr;
    QCheckBox*      m_thighs = nullptr;        ///< SOFT THIGHS: the thighs jiggle with the legs' movement.
    DragNumberBox*  m_thighSoftness = nullptr;
    QCheckBox*      m_folds = nullptr; ///< FOLD CONTACT: a knee's and an elbow's skins press where the limb folds.
    DragNumberBox*  m_foldAmount = nullptr; ///< ... and how far (the fields' weight: press, spread and the crease's shadow alike).
    QPushButton*    m_reset = nullptr;
};

} // namespace pose

#endif // SOFTBODYPANEL_H
