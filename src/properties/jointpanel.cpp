// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file jointpanel.cpp
 * @brief Implementation of JointPanel. See jointpanel.h.
 */

#include "jointpanel.h"

#include "constants.h"
#include "dragnumberbox.h"
#include "jointtransform.h"
#include "propertyrows.h"
#include "sceneoutline.h"
#include "viewportwidget.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

namespace pose {

JointPanel::JointPanel(ViewportWidget* viewport, QWidget* parent)
    : QWidget(parent), m_viewport(viewport), m_folds(Constants::PREF_JOINT_GROUPS_OPEN, "joint.group") {
    setObjectName(QStringLiteral("JointPanel"));
    buildUi();
    if (m_viewport) {
        // The selection or the selected joint's pose changed — by a drag, the B / S / T keys,
        // undo, a pose load, one of these dials: the rows follow.
        connect(m_viewport, &ViewportWidget::jointTransformChanged, this, &JointPanel::refresh);
    }
    refresh();
}

void JointPanel::buildUi() {
    const propertyrows::ScrollColumn tab = propertyrows::makeScrollColumn(this, QStringLiteral("JointContent"), 12);
    QVBoxLayout*                     col = tab.column;

    // --- Rotation: the three dials, in JointDialKind order ---
    QFormLayout* rotation = m_folds.add(col, tr("Rotation")).form;
    const std::array<QString, 3> labels = {tr("Bend"), tr("Side-Side"), tr("Twist")};
    const std::array<QString, 3> tips = {
        tr("Bends the joint in its natural direction. 0 is the rest pose, 100 is fully bent; "
           "negative values bend it the other way, as far as the joint allows.\n"
           "In the viewport: press B and move the mouse.\n"
           "With several joints selected (Shift+click), all of them turn by the same amount."),
        tr("Bends the joint in its secondary direction. 0 is the rest pose, 100 is the joint's limit; "
           "negative values bend it the other way, as far as the joint allows.\n"
           "In the viewport: press S and move the mouse.\n"
           "With several joints selected (Shift+click), all of them turn by the same amount."),
        tr("Turns the joint about its own length. 0 is the rest pose, 100 is the joint's limit; "
           "negative values turn it the other way, as far as the joint allows.\n"
           "In the viewport: press T and move the mouse.\n"
           "With several joints selected (Shift+click), all of them turn by the same amount."),
    };
    for (int i = 0; i < 3; ++i) {
        Row& row = m_rows[static_cast<std::size_t>(i)];
        row = propertyrows::makeScrubRow(labels[static_cast<std::size_t>(i)], tips[static_cast<std::size_t>(i)], -100.0, 100.0, 1.0, 0);
        row.form = rotation;
        m_labelColumn.add(row.label);
        row.box->setOrigin(0.0); // the rest pose: the bar fills from it, either way
        row.box->setProperty("testId", QStringLiteral("joint.dial")); // (the scripted test's `ui`: 0 Bend, 1 Side-Side, 2 Twist)
        // One undo entry per completed gesture (a scrub or a type-in), not one per value it
        // passes through: the box brackets the user's changes with these two signals.
        connect(row.box, &DragNumberBox::editingStarted, this, [this]() {
            m_boxGesture = true;
            if (m_viewport) {
                m_viewport->beginJointTransformEdit();
            }
        });
        connect(row.box, &DragNumberBox::editingFinished, this, [this]() {
            m_boxGesture = false;
            if (m_viewport) {
                m_viewport->endJointTransformEdit();
            }
        });
        // Live: every value the box lands on poses the joint. The pose may rest short of it (a
        // joint limit, the body in the way), so the row is read back at once. A value set
        // OUTSIDE the box's own scrub or type-in (a script's `ui set`) is a whole gesture of its
        // own — left to open the bracket by itself, the next edit's undo took it with it.
        connect(row.box, &DragNumberBox::valueChanged, this, [this, i](double value) {
            if (!m_viewport) {
                return;
            }
            const bool own = !m_boxGesture && m_viewport->beginJointTransformEdit();
            m_viewport->setJointTransformDial(i, value);
            if (own) {
                m_viewport->endJointTransformEdit();
            }
            refresh();
        });

        // Per-row restore: just this dial back to 0, the rest pose.
        row.restore->setToolTip(tr("Back to the rest pose (every selected joint's, with several selected)"));
        connect(row.restore, &QToolButton::clicked, this, [this, i]() {
            if (m_viewport && m_viewport->beginJointTransformEdit()) {
                m_viewport->setJointTransformDial(i, 0.0, true); // (every selected joint's, with a group)
                m_viewport->endJointTransformEdit(); // registers no entry if the dial was already at 0
                refresh();
            }
        });

        rotation->addRow(row.label, row.field);
    }

    // --- Reset All, and the way back to the figure's own page ---
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    m_reset = new QPushButton(tr("Reset All"));
    m_reset->setObjectName(QStringLiteral("PropertyResetButton"));
    m_reset->setProperty("testId", QStringLiteral("joint.reset"));
    m_reset->setToolTip(tr("Returns all three dials to 0: the selected joint's rest pose (every selected joint's, with several selected)"));
    connect(m_reset, &QPushButton::clicked, this, &JointPanel::resetRotation);
    buttons->addWidget(m_reset);
    m_figure = new QPushButton(tr("Figure Properties"));
    m_figure->setObjectName(QStringLiteral("PropertyResetButton"));
    m_figure->setProperty("testId", QStringLiteral("joint.figure"));
    m_figure->setToolTip(tr("Selects the figure this joint belongs to: her place, turn, scale and dimensions. (Her row in "
                            "the Scene panel does the same.)"));
    connect(m_figure, &QPushButton::clicked, this, &JointPanel::showFigure);
    buttons->addWidget(m_figure);
    buttons->addStretch(1);
    col->addLayout(buttons);

    col->addStretch(1);
    tab.finish();
}

void JointPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // (propertyrows::alignLabelColumn says why this waits for the first show.)
    m_labelColumn.alignOnce();
}

void JointPanel::refresh() {
    const JointTransform state = m_viewport ? m_viewport->jointTransform() : JointTransform{};
    m_reset->setEnabled(state.valid);
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        Row&                        row = m_rows[i];
        const JointTransform::Dial& dial = state.dials[i];
        const bool                  on = state.valid && dial.enabled;
        {
            // Signals blocked: mirroring the pose into the row must not pose the figure back.
            const QSignalBlocker blocker(row.box);
            if (on) {
                row.box->setRange(dial.minValue, dial.maxValue);
                row.box->setValue(dial.value);
            } else {
                row.box->setRange(-100.0, 100.0);
                row.box->setValue(0.0);
            }
        }
        // (After the value: disabling a box mid-gesture ends the gesture, which closes its edit.)
        propertyrows::setRowEnabled(row, on);
    }
}

void JointPanel::resetRotation() {
    if (!m_viewport || !m_viewport->beginJointTransformEdit()) {
        return;
    }
    for (int i = 0; i < 3; ++i) {
        m_viewport->setJointTransformDial(i, 0.0, true); // (every selected joint's, with a group)
    }
    m_viewport->endJointTransformEdit();
    refresh();
}

void JointPanel::showFigure() {
    if (!m_viewport) {
        return;
    }
    const OutlineSelection selection = m_viewport->selectedOutlineItem();
    if (selection.valid && selection.kind == OutlineKind::Bone) {
        m_viewport->selectOutlineItem(OutlineKind::Figure, selection.id); // (her joint selection cleared: her page)
    }
}

} // namespace pose
