// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file objectpanel.cpp
 * @brief Implementation of ObjectPanel. See objectpanel.h.
 */

#include "objectpanel.h"

#include "constants.h"
#include "dragnumberbox.h"
#include "menupickerbutton.h"
#include "preferencesmanager.h"
#include "viewportwidget.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QLineEdit>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace pose {

namespace {

/// The position rows, in centimetres. The RANGE is only a bound on what can be typed — a figure
/// walked or carried far from where it was imported, a splat scene placed a street away, must be
/// shown where it stands: a box that clamped what it shows (at five metres, once) read 500 for a
/// figure at 620, and the next scrub, which sets an absolute position from the value shown, moved
/// her 1.2 m on its first pixel. A full sweep of the box is ten metres whatever the range.
constexpr double kPositionRangeCm = 100000.0;
constexpr double kPositionScrubCm = 1000.0;

/// A static model's scale rows (percent of its imported size) and the size rows (metres).
constexpr double kScaleMostPct = 100000.0;
constexpr double kSizeLeastM = 0.001;
constexpr double kSizeMostM = 100000.0;
constexpr double kSizeScrubM = 2.0; // a full sweep of a size box: two metres

/// The Dimensions rows in their order on the page: Height (Y), Width (X), Length (Z) — and which
/// axis of ObjectDimensions::size each reads.
constexpr int kDimensionAxis[3] = {1, 0, 2};

/// The Units picker's entries, in LengthUnits order.
constexpr LengthUnits kUnitSystems[3] = {LengthUnits::Metric, LengthUnits::Imperial, LengthUnits::Psu};

int unitsIndex(LengthUnits units) {
    for (int i = 0; i < 3; ++i) {
        if (kUnitSystems[i] == units) {
            return i;
        }
    }
    return 0;
}

} // namespace

ObjectPanel::ObjectPanel(ViewportWidget* viewport, QWidget* parent)
    : QWidget(parent), m_viewport(viewport), m_folds(Constants::PREF_OBJECT_GROUPS_OPEN, "object.group") {
    setObjectName(QStringLiteral("ObjectPanel"));
    m_unitSystem = lengthUnitsFromKey(
        PreferencesManager::instance().getValue(Constants::PREF_DIMENSION_UNITS, QString()).toString().toStdString());
    buildUi();
    m_poll = new QTimer(this);
    m_poll->setInterval(250);
    connect(m_poll, &QTimer::timeout, this, [this]() { refreshDimensions(); });
    if (m_viewport) {
        // The figure's or the object's place changed — by a drag, the Ground button, undo, a pose
        // load, one of these rows: the rows follow.
        connect(m_viewport, &ViewportWidget::jointTransformChanged, this, &ObjectPanel::refresh);
    }
    refresh();
}

void ObjectPanel::buildUi() {
    const propertyrows::ScrollColumn tab = propertyrows::makeScrollColumn(this, QStringLiteral("ObjectContent"), 12);
    buildTransformGroup(tab.column);
    buildDimensionsGroup(tab.column);
    tab.column->addStretch(1);
    tab.finish();
}

void ObjectPanel::buildTransformGroup(QVBoxLayout* col) {
    // --- Transform: where the figure (or the object) stands, which way it faces, and an object's
    // scale. The letter after each name is the WORLD axis it moves along or turns about (Y is up).
    m_transformForm = m_folds.add(col, tr("Transform")).form;
    const std::array<QString, 9> labels = {tr("Left-Right (X)"), tr("Up-Down (Y)"), tr("Back-Forward (Z)"),
                                           tr("Turn (Y)"),       tr("Tilt (X)"),    tr("Roll (Z)"),
                                           tr("Scale (X)"),      tr("Scale (Y)"),   tr("Scale (Z)")};
    const std::array<QString, 9> tips = {
        tr("Moves the whole figure, as posed, or the object to her left (positive) or right, along X, in centimetres."),
        tr("Moves the whole figure or the object up (positive) or down, along Y, in centimetres. The Ground button puts "
           "it back on the floor."),
        tr("Moves the whole figure or the object forward (positive, the way an unturned figure faces) or back, along Z, "
           "in centimetres."),
        tr("Turns the whole figure or the object about the vertical (Y), in degrees: 0 faces the way it was imported, "
           "positive turns her toward her left."),
        tr("Tilts the whole figure or the object forward (positive, face down) or back, in degrees, about its own "
           "left-right axis (X)."),
        tr("Rolls the whole figure or the object toward her left (positive) or right, in degrees, about its own "
           "front-back axis (Z)."),
        tr("The object's size along its own X (left-right), in percent of the size it was imported at."),
        tr("The object's size along its own Y (up-down), in percent of the size it was imported at."),
        tr("The object's size along its own Z (back-forward), in percent of the size it was imported at."),
    };
    // A FIGURE's Scale is one value for all three axes, the first Scale row relabelled (refresh).
    m_objectScaleLabel = labels[6];
    m_objectScaleTip = tips[6];
    m_figureScaleTip = tr("The figure's size, in percent of the size she was imported at: one value for all three "
                          "axes, so she keeps her proportions. She grows from where her soles stand.");
    for (int i = 0; i < 9; ++i) {
        propertyrows::ScrubRow& row = m_rows[static_cast<std::size_t>(i)];
        const QString&          label = labels[static_cast<std::size_t>(i)];
        const QString&          tip = tips[static_cast<std::size_t>(i)];
        // Centimetres to a tenth, whole degrees, whole percent of the imported size.
        row = i < 3   ? propertyrows::makeScrubRow(label, tip, -kPositionRangeCm, kPositionRangeCm, 1.0, 1)
              : i < 6 ? propertyrows::makeScrubRow(label, tip, -180.0, 180.0, 1.0, 0)
                      : propertyrows::makeScrubRow(label, tip, 1.0, kScaleMostPct, 5.0, 0);
        row.form = m_transformForm;
        m_labelColumn.add(row.label);
        row.box->setOrigin(i < 6 ? 0.0 : 100.0); // (as imported)
        row.box->setSuffix(i < 3 ? QStringLiteral(" cm") : i < 6 ? QStringLiteral("\u00B0") : QStringLiteral(" %"));
        if (i < 3) {
            row.box->setScrubSpan(kPositionScrubCm);
        } else if (i >= 6) {
            row.box->setScrubSpan(400.0);
        }
        row.box->setProperty("testId", QStringLiteral("object.transform")); // (the scripted test's `ui`: row i)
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
        connect(row.box, &DragNumberBox::valueChanged, this, [this, i](double value) {
            if (!m_viewport) {
                return;
            }
            // (A value set outside the box's own bracket — the scripted test's `ui set` — is a whole
            // gesture of its own: left open, the next edit would have joined it.)
            const bool own = !m_boxGesture && m_viewport->beginJointTransformEdit();
            if (i < 3) {
                m_viewport->setFigurePosition(i, value);
            } else if (i < 6) {
                m_viewport->setFigureRotation(i - 3, value);
            } else {
                setScale(i - 6, value);
            }
            if (own) {
                m_viewport->endJointTransformEdit();
            }
            refresh();
        });
        row.restore->setToolTip(i < 3   ? tr("Back to 0: where it was imported")
                                : i < 6 ? tr("Back to 0: as it was imported")
                                        : tr("Back to 100: the size it was imported at"));
        connect(row.restore, &QToolButton::clicked, this, [this, i]() {
            if (m_viewport && m_viewport->beginJointTransformEdit()) {
                if (i < 3) {
                    m_viewport->setFigurePosition(i, 0.0);
                } else if (i < 6) {
                    m_viewport->setFigureRotation(i - 3, 0.0);
                } else {
                    setScale(i - 6, 100.0);
                }
                m_viewport->endJointTransformEdit();
                refresh();
            }
        });
        m_transformForm->addRow(row.label, row.field);
    }

    m_keepProportions = new QCheckBox(tr("Keep Proportions"));
    m_keepProportions->setProperty("testId", QStringLiteral("object.keepproportions"));
    m_keepProportions->setToolTip(tr("When on, a Scale or a size set on one axis scales the object alike on all "
                                     "three, so its shape is kept."));
    m_transformForm->addRow(QString(), m_keepProportions);
}

void ObjectPanel::buildDimensionsGroup(QVBoxLayout* col) {
    // --- Dimensions: how big the object is, in the unit system the Units picker names.
    const propertyrows::CollapsibleGroup group = m_folds.add(col, tr("Dimensions"));
    m_dimensionsGroup = group.box;
    m_dimensionsForm = group.form;

    m_units = new MenuPickerButton;
    propertyrows::stylePickerField(m_units);
    m_units->setProperty("testId", QStringLiteral("object.units"));
    m_units->setToolTip(tr("How the sizes are shown: Metric (centimetres, metres from 10 m), Imperial (feet and inches) "
                           "or PoseStudio units (PSU: one unit is one metre, as in Blender).\n"
                           "A size can be typed in any of them, whichever is shown: 180 cm, 1.8 m, 5' 11\", 6 ft, 1.8 psu."));
    m_units->setItems({{tr("Metric"), false, QString()},
                       {tr("Imperial"), false, QString()},
                       {tr("PoseStudio Units (PSU)"), false, QString()}});
    m_units->setCurrentIndex(unitsIndex(m_unitSystem));
    connect(m_units, &MenuPickerButton::currentChanged, this, &ObjectPanel::setUnits);
    m_dimensionsForm->addRow(tr("Units"), m_units);
    m_labelColumn.add(qobject_cast<QLabel*>(m_dimensionsForm->labelForField(m_units)));

    const std::array<QString, 4> labels = {tr("Height (Y)"), tr("Width (X)"), tr("Length (Z)"), tr("Standing Height")};
    const std::array<QString, 4> tips = {
        tr("How tall it is, along Y (up). A figure's follows her pose: crouching, she is less tall."),
        tr("How wide it is, along X (left-right). A figure's is measured across her own left and right, as she is turned."),
        tr("How long it is, along Z (back-forward). A figure's is measured along the way she faces."),
        tr("How tall the figure stands, soles to crown, whatever her pose: her height as a tape measure reads it. "
           "Her Scale (in Transform) changes it."),
    };
    for (int i = 0; i < 4; ++i) {
        DimensionRow& row = m_dims[static_cast<std::size_t>(i)];
        row.label = new QLabel(labels[static_cast<std::size_t>(i)]);
        row.label->setToolTip(tips[static_cast<std::size_t>(i)]);
        m_labelColumn.add(row.label);

        row.box = new DragNumberBox;
        row.box->setToolTip(tips[static_cast<std::size_t>(i)]);
        row.box->setRange(kSizeLeastM, kSizeMostM);
        row.box->setSingleStep(0.001);
        row.box->setDecimals(4);
        row.box->setFineStep(0.0001);
        row.box->setOrigin(0.0);
        row.box->setScrubSpan(kSizeScrubM);
        row.box->setDisplayFormatter([this](double metres) { return QString::fromStdString(formatLength(metres, m_unitSystem)); });
        row.box->setInputParser([this](const QString& text, double& out) {
            return parseLength(text.toStdString(), m_unitSystem, out) && out > 0.0;
        });
        row.box->setProperty("testId", QStringLiteral("object.dims")); // (the scripted test's `ui`: 0 Height, 1 Width, 2 Length)

        row.readout = new QLineEdit;
        row.readout->setObjectName(QStringLiteral("PropertyFileField"));
        row.readout->setReadOnly(true);
        row.readout->setFocusPolicy(Qt::NoFocus);
        row.readout->setToolTip(tips[static_cast<std::size_t>(i)]);
        row.readout->setProperty("testId", QStringLiteral("object.dimsread"));
        row.readout->setAlignment(Qt::AlignCenter); // (as a box shows its value)

        row.restore = propertyrows::makeRestoreButton();
        row.restore->setToolTip(tr("Back to the size it was imported at"));
        {
            // Hidden with a read-only size, the button keeps its room: the sizes line up with the
            // boxes above them whichever is shown.
            QSizePolicy keep = row.restore->sizePolicy();
            keep.setRetainSizeWhenHidden(true);
            row.restore->setSizePolicy(keep);
        }

        // (A child of the form's own widget from the start: the rows are ADDED in another order
        // than they are made in, below, and a widget takes its place among its parent's children
        // when it is given the parent - which is the order the scripted test counts them in.)
        row.field = new QWidget(m_dimensionsForm->parentWidget());
        auto* line = new QHBoxLayout(row.field);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(4);
        line->addWidget(row.box, 1);
        line->addWidget(row.readout, 1);
        line->addWidget(row.restore);

        if (i < 3) {
            const int axis = kDimensionAxis[i];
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
            connect(row.box, &DragNumberBox::valueChanged, this, [this, axis](double metres) {
                const bool own = m_viewport && !m_boxGesture && m_viewport->beginJointTransformEdit();
                setSize(axis, metres);
                if (own) {
                    m_viewport->endJointTransformEdit();
                }
                refresh();
            });
            connect(row.restore, &QToolButton::clicked, this, [this, axis]() {
                if (m_viewport && m_viewport->beginJointTransformEdit()) {
                    setScale(axis, 100.0);
                    m_viewport->endJointTransformEdit();
                    refresh();
                }
            });
        } else {
            row.box->hide();
            row.restore->setEnabled(false);
            row.restore->setVisible(false);
        }
    }
    // The rows as listed: the Standing Height first, right under Units (a figure's one size that
    // no pose changes), then Height, Width, Length. (Made, and parented, in the order above all
    // the same: the scripted test names a box or a readout by that order, 3 the Standing Height.)
    for (const int i : {3, 0, 1, 2}) {
        const DimensionRow& row = m_dims[static_cast<std::size_t>(i)];
        m_dimensionsForm->addRow(row.label, row.field);
    }

    m_dimensionsHint = new QLabel(tr("A figure's size is measured off her body as posed; her Scale, in Transform, "
                                     "makes her larger or smaller."));
    propertyrows::styleHint(m_dimensionsHint);
    m_dimensionsHint->setWordWrap(true);
    m_dimensionsForm->addRow(m_dimensionsHint);
}

void ObjectPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // The two groups are two forms: one label column for both (propertyrows::alignLabelColumn
    // says why this waits for the first show).
    m_labelColumn.alignOnce();
    refresh();
    m_poll->start();
}

void ObjectPanel::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    m_poll->stop();
}

void ObjectPanel::setUnits(int index) {
    m_unitSystem = kUnitSystems[std::clamp(index, 0, 2)];
    m_units->setCurrentIndex(unitsIndex(m_unitSystem));
    PreferencesManager::instance().setValue(Constants::PREF_DIMENSION_UNITS, QString::fromLatin1(lengthUnitsKey(m_unitSystem)));
    refreshDimensions(true);
}

void ObjectPanel::setScale(int axis, double pct) {
    if (!m_viewport) {
        return;
    }
    const JointTransform::Figure& fig = m_shownFigure;
    // (A figure's Scale is uniform already: Keep Proportions is a static object's.)
    if (m_keepProportions->isChecked() && fig.valid && fig.isStatic && fig.scalePct[axis] > 0.0f) {
        const double factor = pct / static_cast<double>(fig.scalePct[axis]);
        for (int a = 0; a < 3; ++a) {
            m_viewport->setFigureScale(a, static_cast<double>(fig.scalePct[a]) * factor);
        }
        return;
    }
    m_viewport->setFigureScale(axis, pct);
}

void ObjectPanel::setSize(int axis, double metres) {
    if (!m_viewport) {
        return;
    }
    const float now = m_shownDims.valid ? m_shownDims.size[axis] : 0.0f;
    if (m_keepProportions->isChecked() && m_shownFigure.valid && now > 0.0f) {
        const double factor = metres / static_cast<double>(now);
        for (int a = 0; a < 3; ++a) {
            m_viewport->setFigureScale(a, static_cast<double>(m_shownFigure.scalePct[a]) * factor);
        }
        return;
    }
    m_viewport->setObjectSize(axis, metres);
}

void ObjectPanel::refresh() {
    const JointTransform::Figure fig = m_viewport ? m_viewport->jointTransform().figure : JointTransform::Figure{};
    m_shownFigure = fig;
    const std::array<double, 9> values = {fig.x,       fig.y,         fig.z,         fig.turnDeg,  fig.tipDeg,
                                          fig.tiltDeg, fig.scalePct[0], fig.scalePct[1], fig.scalePct[2]};
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        propertyrows::ScrubRow& row = m_rows[i];
        {
            // Signals blocked: mirroring the scene into the row must not move it back.
            const QSignalBlocker blocker(row.box);
            row.box->setValue(fig.valid ? values[i] : (i >= 6 ? 100.0 : 0.0));
        }
        propertyrows::setRowEnabled(row, fig.valid);
        if (i == 6) {
            // A figure's Scale: this one row, uniform; an object's: its X, and Y and Z below it.
            const bool figure = fig.valid && !fig.isStatic;
            row.label->setText(figure ? tr("Scale") : m_objectScaleLabel);
            row.label->setToolTip(figure ? m_figureScaleTip : m_objectScaleTip);
            row.box->setToolTip(figure ? m_figureScaleTip : m_objectScaleTip);
            m_transformForm->setRowVisible(row.field, fig.valid);
        } else if (i > 6) {
            m_transformForm->setRowVisible(row.field, fig.isStatic);
        }
    }
    m_transformForm->setRowVisible(m_keepProportions, fig.isStatic);
    refreshDimensions(true);
}

void ObjectPanel::refreshDimensions(bool force) {
    const ObjectDimensions dims = m_viewport ? m_viewport->objectDimensions() : ObjectDimensions{};
    if (!force && dims == m_shownDims) {
        return;
    }
    m_shownDims = dims;
    // A null has no size; neither has a model that is not measured (nothing selected).
    m_dimensionsGroup->setVisible(dims.valid && !m_shownFigure.isNull);
    const bool editable = dims.valid && dims.editable;
    for (int i = 0; i < 4; ++i) {
        DimensionRow& row = m_dims[static_cast<std::size_t>(i)];
        const double  metres = i < 3 ? static_cast<double>(dims.size[kDimensionAxis[i]]) : static_cast<double>(dims.standingHeight);
        if (i < 3) {
            row.box->setVisible(editable);
            row.restore->setVisible(editable);
            row.readout->setVisible(!editable);
            {
                const QSignalBlocker blocker(row.box);
                row.box->setValue(std::max(metres, kSizeLeastM));
            }
            row.box->update(); // (the formatter reads the unit system: a change of it alone repaints)
        } else {
            m_dimensionsForm->setRowVisible(row.field, dims.valid && dims.hasStanding);
        }
        row.readout->setText(dims.valid ? QString::fromStdString(formatLength(metres, m_unitSystem)) : QString());
    }
    m_dimensionsForm->setRowVisible(m_dimensionsHint, dims.valid && !editable);
}

} // namespace pose
