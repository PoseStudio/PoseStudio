// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file lightspanel.h
 * @brief The Properties tab's LIGHT page: the selected LIGHT OBJECT's numbers
 *        (viewport/scene/scenelight.h — a point, spot, area or sun light).
 *
 * (2026-12-30: the page of the Properties tab — properties/propertiespanel.h — shown while a light
 * is selected; until then the Lights tab, with a list of its own. A light is added with the
 * Create menu, selected by its marker or its row in the Scene panel, deleted there or with the
 * Delete key.)
 *
 * Two collapsible groups (their fold remembered: propertyrows::FoldMemory), TRANSFORM — where the
 * light stands and shines, Aim at Subject — and LIGHT — its name, kind, switch, temperature, gel,
 * intensity, the kind's numbers, shadows.
 *
 * The page holds no state of its own but which sections are showing: it MIRRORS the viewport's
 * list (ViewportWidget::lights / selectedLight, re-read on lightsChanged — which a drag of a
 * light's marker in the viewport, undo and an opened project announce as a slider here does)
 * and every control sets ONE field of the selected light through the viewport's edit bracket,
 * so a scrub is one undo entry and Ctrl+Z steps back through the lights as through the pose.
 *
 * Built from the shared row builders (propertyrows.h), with the rows of a kind shown for that
 * kind alone: a spot's cone, an area light's size, a sun's angular size.
 */

#ifndef LIGHTSPANEL_H
#define LIGHTSPANEL_H

#include "colorswatch.h"
#include "propertyrows.h"
#include "scenelight.h"

#include <QStringList>
#include <QWidget>

#include <array>
#include <functional>

class QCheckBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QVBoxLayout;

namespace pose {

class MenuPickerButton;
class ViewportWidget;

class LightsPanel : public QWidget {
    Q_OBJECT

public:
    explicit LightsPanel(ViewportWidget* viewport, QWidget* parent = nullptr);

protected:
    void showEvent(QShowEvent* event) override;
    /// The Name field's Esc: what was typed is dropped — the light's name back in the field — and
    /// the focus leaves it.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /// The selected light's numbers, in the order of their rows (the scripted test's
    /// `ui set lights.field <n>`).
    enum Field {
        // Transform
        PosX = 0, // cm
        PosY,
        PosZ,
        Turn, // degrees
        Tilt,
        // Light
        Temperature, // kelvin
        Intensity,
        Radius,   // cm (point, spot)
        Cone,     // degrees (spot)
        Blend,    // percent (spot)
        Width,    // cm (area)
        Height,   // cm (area)
        SunAngle, // degrees (sun)
        FieldCount
    };
    /// One scrub-field row (propertyrows.h); its `form` hides the row for a kind that lacks the field.
    using Row = propertyrows::ScrubRow;

    /// The whole page, top to bottom, through the two builders below.
    void buildUi();
    void buildTransformGroup(QVBoxLayout* col); ///< Transform: where it stands and shines, Aim at Subject
    void buildLightGroup(QVBoxLayout* col);     ///< Light: name, kind, switch, temperature, gel, the kind's numbers, shadows
    /// Re-reads the viewport's list and selection into every control (signals blocked).
    void refresh();
    /// One row of @p form for field @p which (@p suffix: the unit its value is shown with).
    void addRow(QFormLayout* form, Field which, const QString& label, const QString& tip, double lo, double hi,
                double step, int decimals, const QString& suffix = QString());
    /// The field's value of @p light in the tab's units, and its setter.
    static double fieldValue(const SceneLight& light, Field which);
    static void   setFieldValue(SceneLight& light, Field which, double value);
    /// The value a row's restore button puts back, in the tab's units: what a NEW light of
    /// @p kind has (SceneLight's defaults, and defaultLightIntensity for the Intensity).
    static double defaultFieldValue(LightKind kind, Field which);
    /// Whether a light of @p kind has the field at all (a point light has no aim: no Turn, no Tilt).
    static bool fieldApplies(LightKind kind, Field which);

    /// Applies @p change to the selected light as ONE undoable edit of its own.
    void editSelected(const std::function<void(SceneLight&)>& change);
    /// … or inside the bracket a scrub has open (no bracket of its own).
    void setSelected(const std::function<void(SceneLight&)>& change);
    void pickColor();

    ViewportWidget* m_viewport = nullptr;

    propertyrows::FoldMemory m_folds; // the two groups' fold (PREF_LIGHT_GROUPS_OPEN)

    QWidget*          m_details = nullptr; // the groups: greyed with no light selected
    QLineEdit*        m_name = nullptr;
    int               m_nameLight = -1; // the light the Name field's text belongs to (the one shown at the last refresh)
    MenuPickerButton* m_kind = nullptr;
    QCheckBox*        m_enabled = nullptr;
    QCheckBox*        m_shadow = nullptr;
    QPushButton*      m_color = nullptr;
    QPushButton*      m_aim = nullptr;
    std::array<Row, FieldCount> m_rows{};
    propertyrows::LabelColumn   m_labelColumn; // every row label (the fields' and Name / Kind / Color): one column over the two forms
    int                         m_restoreTipKind = -1; // the LightKind the restore buttons' tooltips were written for

    colorswatch::ColorPick m_colorPick;       // the Color row's dialog, while one is open
    int                    m_colorLight = -1; // the light it edits
};

} // namespace pose

#endif // LIGHTSPANEL_H
