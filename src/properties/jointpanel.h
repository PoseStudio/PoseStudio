// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file jointpanel.h
 * @brief The Properties tab's JOINT page: the selected joint's rotation as three dials.
 *
 * (2026-12-30; the user: "remove the transform tab which currently only seems to be for joints.
 * These should go into the Properties tab when a joint is selected replacing the main figure's
 * properties.") It was the side panel's Transform tab, TransformPanel, until then. With a joint
 * selected — a click on the figure in the viewport, a bone row of the Scene panel — the Properties
 * tab shows this page in place of the figure's own (PropertiesPanel: its heading names the joint
 * and her); with the figure itself selected, her page (ObjectPanel).
 *
 * THE ROTATION GROUP (collapsible, its fold remembered: PREF_JOINT_GROUPS_OPEN): three
 * DragNumberBox rows —
 *
 *   Bend       the joint's natural direction (a knee's fold, a spine joint's forward bend)
 *   Side-Side  its secondary direction
 *   Twist      the turn about its own length
 *
 * — each on the same scale: 0 is the rest pose, 100 is the joint's limit in that direction, and a
 * negative value bends it the other way in the same proportion until the other limit stops it (a
 * knee reads -7..100). Which Euler channel each dial turns, its scale and its range are the
 * armature's business (Armature::jointDial); the page only mirrors what the viewport reports
 * (ViewportWidget::jointTransform) and sends the values the user sets. A row whose motion the
 * joint does not have (a locked channel — an elbow has no side bend) is disabled.
 *
 * Live both ways: a dial scrub poses the figure as it moves (an FK rotation through the joint
 * limits and the collision stop — the row shows where the pose actually rests), and the rows
 * follow the figure whenever the pose or the selection changes by any other means — an IK drag,
 * the viewport's B / S / T mouse mode (which turns these same dials), undo, a pose load
 * (ViewportWidget::jointTransformChanged).
 *
 * Undo: every completed gesture (a scrub, a type-in, a row's restore button, Reset All) is
 * ONE entry on the viewport's unified undo stack, bracketed begin/endJointTransformEdit.
 *
 * Beside the group: Reset All (`joint.reset`) and Figure Properties (`joint.figure`), which
 * selects the figure the joint belongs to — her page again. The dials are `joint.dial` 0-2 for a
 * scripted test.
 *
 * (The dials carry no axis letter: they turn the joint about its OWN axes — a knee's bend is
 * about the knee's hinge, whichever way the leg points — which no world axis names.)
 */

#ifndef JOINTPANEL_H
#define JOINTPANEL_H

#include "propertyrows.h"

#include <QWidget>

#include <array>

class QPushButton;

namespace pose {

class ViewportWidget;

class JointPanel : public QWidget {
    Q_OBJECT

public:
    /// @param viewport The viewport whose selected joint this page shows and poses. Not owned.
    explicit JointPanel(ViewportWidget* viewport, QWidget* parent = nullptr);

protected:
    /// The first show: the label column of the Rotation group.
    void showEvent(QShowEvent* event) override;

private:
    void buildUi();
    /// Mirrors the viewport's selected-joint state into the rows (signals blocked: nothing here
    /// re-poses the figure).
    void refresh();
    /// Sets every dial the joint has back to 0 — the joint's rest pose, its limb's twist included
    /// — as one undoable edit.
    void resetRotation();
    /// Selects the figure the joint belongs to: the Properties tab shows her page.
    void showFigure();

    /// One dial row: its label (dimmed with the row), the scrub field, the restore button
    /// (propertyrows.h).
    using Row = propertyrows::ScrubRow;

    ViewportWidget*           m_viewport = nullptr;
    bool                      m_boxGesture = false; // a box's own scrub or type-in is open (its bracket)
    std::array<Row, 3>        m_rows; // indexed by JointDialKind
    QPushButton*              m_reset = nullptr;
    QPushButton*              m_figure = nullptr;
    propertyrows::FoldMemory  m_folds;
    propertyrows::LabelColumn m_labelColumn; // the three rows' labels
};

} // namespace pose

#endif // JOINTPANEL_H
