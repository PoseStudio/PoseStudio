// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file objectpanel.h
 * @brief The Properties tab's OBJECT PAGE: where the selected figure or object stands and how big
 *        it is — the Transform and the Dimensions groups.
 *
 * Shown by the Properties tab (PropertiesPanel) for a selected figure, object, primitive, Gaussian
 * splat scene or null. Two collapsible groups, their fold state remembered
 * (PREF_OBJECT_GROUPS_OPEN):
 *
 * TRANSFORM — Left-Right (X) / Up-Down (Y) / Back-Forward (Z) in centimetres and Turn (Y) /
 * Tilt (X) / Roll (Z) in degrees (the camera page's names: Tilt is always about X, Roll about Z;
 * the code, the scripts and a project still call the last two tip and tilt): for a FIGURE her rig root's pose translation and rotation (a pose
 * edit, one undo entry a gesture — what the Properties tab's Transform group was until 2026-12-30);
 * for a STATIC model its model transform, and then also Scale (X) / (Y) / (Z) in percent of the
 * size it was imported at, with **Keep Proportions** (a scale or a size set on one axis scales the
 * other two alike). The letters name the WORLD axis each row moves or turns about (Y is up in
 * PoseStudio). See JointTransform::Figure.
 *
 * DIMENSIONS — Height (Y), Width (X), Length (Z), and for a figure her STANDING HEIGHT, how tall
 * she stands whatever her pose (ObjectDimensions). A static model's three sizes are editable (a
 * size set is its scale on that axis); a figure's are read off her posed body and cannot be set
 * (she is not scaled). The unit system — Metric, Imperial or PSU (PoseStudio units: one unit is
 * one metre) — is the **Units** picker's, stored in PREF_DIMENSION_UNITS (scene/lengthunits.h:
 * how a length is shown and what may be typed). A null has no Dimensions.
 *
 * Live: the rows follow the scene's jointTransformChanged and re-read the dimensions four times
 * a second while the page is shown (a figure's change with her pose, which no signal names).
 */

#ifndef OBJECTPANEL_H
#define OBJECTPANEL_H

#include "jointtransform.h"
#include "lengthunits.h"
#include "propertyrows.h"

#include <QWidget>

#include <array>

class QCheckBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QTimer;
class QToolButton;

namespace pose {

class DragNumberBox;
class MenuPickerButton;
class ViewportWidget;

class ObjectPanel : public QWidget {
    Q_OBJECT

public:
    /// @param viewport The viewport whose selected object this page shows and places. Not owned.
    explicit ObjectPanel(ViewportWidget* viewport, QWidget* parent = nullptr);

public slots:
    /// Re-reads the selected object's transform and dimensions (signals blocked).
    void refresh();
    /// The Units picker's choice (0 Metric, 1 Imperial, 2 PSU), as a pick sets it: stored, shown.
    void setUnits(int index);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void buildUi();
    void buildTransformGroup(QVBoxLayout* col);
    void buildDimensionsGroup(QVBoxLayout* col);
    /// The Dimensions rows re-read (the 250 ms poll and refresh).
    void refreshDimensions(bool force = false);
    /// A scale row's value set, Keep Proportions applied: every axis scaled by the same factor.
    void setScale(int axis, double pct);
    /// A size set on @p axis, in metres (a static model's: its scale there), Keep Proportions applied.
    void setSize(int axis, double metres);

    /// One Dimensions row: the editable box (a static model's) and the read-only text (a figure's),
    /// one of the two shown, and the restore button (a static model's, back to its imported size).
    struct DimensionRow {
        QLabel*        label = nullptr;
        DragNumberBox* box = nullptr;
        QLineEdit*     readout = nullptr;
        QToolButton*   restore = nullptr;
        QWidget*       field = nullptr;
    };

    ViewportWidget*                m_viewport = nullptr;
    std::array<propertyrows::ScrubRow, 9> m_rows; // x, y, z (cm), turn, tilt (tip), roll (tilt) (deg), scale x, y, z (%)
    QFormLayout*                   m_transformForm = nullptr;
    QCheckBox*                     m_keepProportions = nullptr;
    // The first Scale row reads "Scale (X)" for an object and "Scale" for a figure (one value, all
    // three axes): its label and tooltips for each (refresh).
    QString                        m_objectScaleLabel;
    QString                        m_objectScaleTip;
    QString                        m_figureScaleTip;
    bool                           m_boxGesture = false; // a box's own scrub or type-in is under way
    QFormLayout*                   m_dimensionsForm = nullptr;
    QWidget*                       m_dimensionsGroup = nullptr; // the whole collapsible group (hidden for a null)
    MenuPickerButton*              m_units = nullptr;
    std::array<DimensionRow, 4>    m_dims; // height (Y), width (X), length (Z), standing height
    QLabel*                        m_dimensionsHint = nullptr;
    QTimer*                        m_poll = nullptr;
    JointTransform::Figure         m_shownFigure;  // what the Transform rows last showed
    ObjectDimensions               m_shownDims;    // what the Dimensions rows last showed
    LengthUnits                    m_unitSystem = LengthUnits::Metric;
    propertyrows::FoldMemory       m_folds;
    propertyrows::LabelColumn      m_labelColumn;
};

} // namespace pose

#endif // OBJECTPANEL_H
