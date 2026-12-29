// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file camerapanel.cpp
 * @brief Implements the "Camera" properties tab (see camerapanel.h).
 */

#include "camerapanel.h"

#include "dragnumberbox.h"
#include "menupickerbutton.h"
#include "propertyrows.h"
#include "viewportwidget.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace pose {

namespace {

/// The sensors' names are scenecamera.h's Qt-free literals; these are the same literals where a
/// translation extractor finds them (the viewport strip's rule for its picker tables). A sensor
/// added to kCameraSensors is added here: the count is asserted.
const char* const kSensorNoops[] = {
    QT_TRANSLATE_NOOP("CameraPanel", "Full Frame (36 mm)"),          QT_TRANSLATE_NOOP("CameraPanel", "Medium Format (44 mm)"),
    QT_TRANSLATE_NOOP("CameraPanel", "Super 35 (25 mm)"),            QT_TRANSLATE_NOOP("CameraPanel", "APS-C (23.6 mm)"),
    QT_TRANSLATE_NOOP("CameraPanel", "Micro Four Thirds (17.3 mm)"), QT_TRANSLATE_NOOP("CameraPanel", "1-inch (13.2 mm)"),
    QT_TRANSLATE_NOOP("CameraPanel", "Phone (9.8 mm)"),
};
static_assert(sizeof(kSensorNoops) / sizeof(kSensorNoops[0]) == kCameraSensorCount,
              "a sensor is missing from kSensorNoops (or the other way round)");

QString sensorLabel(int row) {
    return QCoreApplication::translate("CameraPanel", kCameraSensors[row].name);
}

/// The white balance presets as the list names them, in kCameraWhiteBalances' order (the
/// temperatures are scenecamera.h's; Daylight is the one a new camera has).
const char* const kWhiteBalanceLabels[] = {
    QT_TRANSLATE_NOOP("CameraPanel", "Candlelight"), QT_TRANSLATE_NOOP("CameraPanel", "Tungsten"),
    QT_TRANSLATE_NOOP("CameraPanel", "Fluorescent"), QT_TRANSLATE_NOOP("CameraPanel", "Daylight (Default)"),
    QT_TRANSLATE_NOOP("CameraPanel", "Flash"),       QT_TRANSLATE_NOOP("CameraPanel", "Cloudy"),
    QT_TRANSLATE_NOOP("CameraPanel", "Shade"),
};
static_assert(sizeof(kWhiteBalanceLabels) / sizeof(kWhiteBalanceLabels[0]) == kCameraWhiteBalanceCount,
              "a white balance preset is missing from kWhiteBalanceLabels (or the other way round)");

/// A push button in the tabs' small-button look.
QPushButton* smallButton(const QString& text, const QString& tip, const char* testId) {
    auto* button = new QPushButton(text);
    button->setObjectName(QStringLiteral("PropertyResetButton"));
    button->setToolTip(tip);
    button->setProperty("testId", QString::fromLatin1(testId));
    return button;
}

/// The row of kCameraWhiteBalances that @p camera's white balance is — a preset is a temperature
/// with no tint — or -1 = custom.
int whiteBalanceRowOf(const SceneCamera& camera) {
    return std::abs(camera.tint) < 0.005f ? cameraWhiteBalanceRow(camera.temperatureK) : -1;
}

} // namespace

CameraPanel::CameraPanel(ViewportWidget* viewport, QWidget* parent) : QWidget(parent), m_viewport(viewport) {
    setObjectName(QStringLiteral("CameraPanel"));
    setProperty("testId", QStringLiteral("camera.panel"));
    buildUi();
    if (m_viewport) {
        connect(m_viewport, &ViewportWidget::camerasChanged, this, &CameraPanel::refresh);
    }
    refresh();
}

double CameraPanel::fieldValue(const SceneCamera& camera, Field which) {
    switch (which) {
    case PosX: return camera.position.x * 100.0;
    case PosY: return camera.position.y * 100.0;
    case PosZ: return camera.position.z * 100.0;
    case Turn: return camera.turnDeg;
    case Tilt: return camera.tiltDeg;
    case Roll: return camera.rollDeg;
    case SensorWidth: return camera.sensorWidthMm;
    case FocalLength: return camera.focalLengthMm;
    case FieldOfView: return glm::degrees(cameraFieldOfView(camera));
    case ShiftX: return camera.shiftX * 100.0;
    case ShiftY: return camera.shiftY * 100.0;
    case ClipNear: return camera.clipNear;
    case ClipFar: return camera.clipFar;
    case FStop: return camera.fStop;
    case FocusDistance: return camera.focusDistance;
    case Blades: return camera.blades;
    case BladeRotation: return camera.bladeRotationDeg;
    case Curvature: return camera.bladeCurvature * 100.0;
    case Anamorphic: return camera.anamorphic;
    case Shutter: return camera.shutterSpeed;
    case Iso: return camera.iso;
    case Compensation: return camera.exposureCompensation;
    case Temperature: return camera.temperatureK;
    case Tint: return camera.tint * 100.0;
    default: return 0.0;
    }
}

void CameraPanel::setFieldValue(SceneCamera& camera, Field which, double value) {
    const float v = static_cast<float>(value);
    switch (which) {
    case PosX: camera.position.x = v / 100.0f; break;
    case PosY: camera.position.y = v / 100.0f; break;
    case PosZ: camera.position.z = v / 100.0f; break;
    case Turn: camera.turnDeg = v; break;
    case Tilt: camera.tiltDeg = v; break;
    case Roll: camera.rollDeg = v; break;
    case SensorWidth: camera.sensorWidthMm = v; break;
    case FocalLength: camera.focalLengthMm = v; break;
    // The field of view is the focal length said the other way: on the sensor, and through the
    // projection, as they are.
    case FieldOfView:
        camera.focalLengthMm = cameraFocalLengthFor(glm::radians(v), camera.sensorWidthMm, camera.projection);
        break;
    case ShiftX: camera.shiftX = v / 100.0f; break;
    case ShiftY: camera.shiftY = v / 100.0f; break;
    case ClipNear: camera.clipNear = v; break;
    case ClipFar: camera.clipFar = v; break;
    case FStop: camera.fStop = v; break;
    case FocusDistance: camera.focusDistance = v; break;
    case Blades: camera.blades = static_cast<int>(std::lround(value)); break;
    case BladeRotation: camera.bladeRotationDeg = v; break;
    case Curvature: camera.bladeCurvature = v / 100.0f; break;
    case Anamorphic: camera.anamorphic = v; break;
    case Shutter: camera.shutterSpeed = v; break;
    case Iso: camera.iso = v; break;
    case Compensation: camera.exposureCompensation = v; break;
    case Temperature: camera.temperatureK = v; break;
    case Tint: camera.tint = v / 100.0f; break;
    default: break;
    }
}

double CameraPanel::defaultFieldValue(Field which) {
    return fieldValue(SceneCamera(), which); // (the struct's defaults ARE the tab's)
}

void CameraPanel::addRow(QFormLayout* form, Field which, const QString& label, const QString& tip, double lo, double hi,
                         double step, int decimals) {
    Row& row = m_rows[static_cast<std::size_t>(which)];
    row = propertyrows::makeScrubRow(label, tip, lo, hi, step, decimals);
    row.form = form;
    m_labelColumn.add(row.label);
    // A value whose range is wide and whose useful moves are small is scrubbed over a span of
    // its own (DragNumberBox::setScrubSpan): a longer move is several sweeps, or typed. A value
    // that runs both ways from a rest value fills from there (setOrigin).
    switch (which) {
    case FocalLength: row.box->setScrubSpan(200.0); break;
    case FieldOfView: row.box->setScrubSpan(180.0); break;
    case SensorWidth: row.box->setScrubSpan(40.0); break;
    case ShiftX:
    case ShiftY:
    case Compensation:
    case BladeRotation:
    case Tint:
    case Turn:
    case Tilt:
    case Roll: row.box->setOrigin(0.0); break;
    case ClipNear: row.box->setScrubSpan(1.0); break;
    case ClipFar: row.box->setScrubSpan(1000.0); break;
    case FStop: row.box->setScrubSpan(16.0); break;
    case FocusDistance: row.box->setScrubSpan(5.0); break;
    case Blades: row.box->setFineStep(0.0); break; // a count: no tenths
    case Shutter: row.box->setScrubSpan(500.0); break;
    case Iso: row.box->setScrubSpan(1600.0); break;
    case Temperature:
        row.box->setOrigin(kCameraDaylightK);
        row.box->setScrubSpan(6000.0);
        row.box->setFineStep(10.0);
        break;
    case PosX:
    case PosY:
    case PosZ:
        row.box->setOrigin(0.0);
        row.box->setScrubSpan(400.0); // a sweep of the box is four metres
        break;
    default: break;
    }
    row.box->setProperty("testId", QStringLiteral("camera.field")); // (the scripted test's `ui`: the Field's number)
    // One undo entry per completed gesture (a scrub or a type-in).
    connect(row.box, &DragNumberBox::editingStarted, this, [this]() {
        if (m_viewport) {
            m_viewport->beginCameraEdit();
        }
    });
    connect(row.box, &DragNumberBox::editingFinished, this, [this]() {
        if (m_viewport) {
            m_viewport->endCameraEdit();
        }
    });
    connect(row.box, &DragNumberBox::valueChanged, this,
            [this, which](double value) { setShown([which, value](SceneCamera& camera) { setFieldValue(camera, which, value); }); });
    row.restore->setToolTip(tr("Back to %1").arg(defaultFieldValue(which)));
    connect(row.restore, &QToolButton::clicked, this, [this, which]() {
        editShown([which](SceneCamera& camera) { setFieldValue(camera, which, defaultFieldValue(which)); });
    });
    form->addRow(row.label, row.field);
}

MenuPickerButton* CameraPanel::addPicker(QFormLayout* form, const QString& label, const QString& tip,
                                         const QStringList& entries, const char* testId) {
    auto* picker = new MenuPickerButton;
    propertyrows::stylePickerField(picker);
    picker->setToolTip(tip);
    picker->setProperty("testId", QString::fromLatin1(testId));
    QList<MenuPickerButton::Item> items;
    for (const QString& entry : entries) {
        items.push_back({entry, false, QString(), true});
    }
    picker->setItems(items);
    form->addRow(label, picker);
    m_labelColumn.add(qobject_cast<QLabel*>(form->labelForField(picker)));
    return picker;
}

void CameraPanel::buildUi() {
    const propertyrows::ScrollColumn tab = propertyrows::makeScrollColumn(this, QStringLiteral("CameraContent"), 12);
    QVBoxLayout*                     col = tab.column;
    m_scroll = tab.scroll;

    buildList(col);

    // --- The camera shown: everything below the list ---
    m_details = new QWidget;
    auto* details = new QVBoxLayout(m_details);
    details->setContentsMargins(0, 0, 0, 0);
    details->setSpacing(12);
    // (The rows are BUILT in the Field enum's order: the scripted `ui set camera.field <n>`
    // counts them as built.)
    buildTransformGroup(details);
    buildLensGroup(details);
    buildFocusGroup(details);
    buildExposureGroup(details);
    buildColorGroup(details);

    col->addWidget(m_details);
    col->addStretch(1);
    tab.finish();
}

void CameraPanel::buildList(QVBoxLayout* col) {
    QFormLayout* list = propertyrows::addGroup(col, tr("Cameras"));
    m_picker = new MenuPickerButton;
    propertyrows::stylePickerField(m_picker);
    m_picker->setToolTip(tr("The camera shown below. The viewport's View list looks through a camera."));
    m_picker->setProperty("testId", QStringLiteral("camera.picker"));
    connect(m_picker, &MenuPickerButton::currentChanged, this, [this](int index) {
        if (m_viewport) {
            m_viewport->showCamera(index);
            refresh(); // (at once: the window announces it with its next frame)
        }
    });
    list->addRow(m_picker);

    // Add and Delete at the row's left, Look Through at its right end — under the right edge of
    // the camera list above, which spans the same row.
    auto* buttons = new QWidget;
    auto* buttonRow = new QHBoxLayout(buttons);
    buttonRow->setContentsMargins(0, 0, 0, 0);
    buttonRow->setSpacing(8);
    m_add = smallButton(tr("Add Camera"),
                        tr("Adds a camera where the viewport is looking from, and looks through it. The cameras are "
                           "named Camera 1, Camera 2 and so on; each is one of the views in the viewport's View list."),
                        "camera.add");
    connect(m_add, &QPushButton::clicked, this, [this]() {
        if (m_viewport) {
            m_viewport->addCamera();
        }
    });
    m_remove = smallButton(tr("Delete Camera"), tr("Removes the camera shown below"), "camera.remove");
    connect(m_remove, &QPushButton::clicked, this, [this]() {
        if (m_viewport && m_viewport->shownCamera() >= 0) {
            m_viewport->removeCamera(m_viewport->shownCamera());
        }
    });
    m_look = smallButton(tr("Look Through"),
                         tr("Switches the viewport to the camera shown here: orbiting, panning and zooming then move the "
                            "camera itself. It is lit while the viewport looks through this camera; to leave, choose "
                            "another view in the viewport's View list."),
                         "camera.look");
    // Checkable for its LIT state alone: a press always asks for the camera — already looked
    // through, that changes nothing — and refresh() puts the lit state back as the view has it.
    m_look->setCheckable(true);
    connect(m_look, &QPushButton::clicked, this, [this]() {
        if (m_viewport && m_viewport->shownCamera() >= 0 && m_viewport->viewCamera() != m_viewport->shownCamera()) {
            m_viewport->selectView(ViewPreset::Camera, m_viewport->shownCamera());
        }
        refresh();
    });
    buttonRow->addWidget(m_add);
    buttonRow->addWidget(m_remove);
    buttonRow->addStretch(1);
    buttonRow->addWidget(m_look);
    list->addRow(buttons);

    m_empty = new QLabel(tr("The scene has no camera yet: the viewport looks through its own views. Add Camera makes a "
                            "camera of the view as it stands, with a lens, an aperture and an exposure of its own."));
    propertyrows::styleHint(m_empty);
    m_empty->setWordWrap(true);
    list->addRow(m_empty);
}

void CameraPanel::buildTransformGroup(QVBoxLayout* details) {
    QFormLayout* place = propertyrows::addGroup(details, tr("Transform"));
    addRow(place, PosX, tr("Left-Right (cm)"), tr("Where the camera stands: to the figure's left (positive) or right"),
           -10000.0, 10000.0, 1.0, 0);
    addRow(place, PosY, tr("Up-Down (cm)"), tr("How high the camera stands over the floor"), -10000.0, 10000.0, 1.0, 0);
    addRow(place, PosZ, tr("Back-Forward (cm)"),
           tr("Where the camera stands: in front of the figure (positive, the way an unturned figure faces) or behind"),
           -10000.0, 10000.0, 1.0, 0);
    addRow(place, Turn, tr("Turn (°)"),
           tr("Where the camera looks, about the vertical: 0 looks toward the back of the scene — at a figure from her "
              "front — and positive values turn it counter-clockwise seen from above"),
           -180.0, 180.0, 1.0, 0);
    addRow(place, Tilt, tr("Tilt (°)"), tr("Where the camera looks, below the horizon: 0 is level, positive looks down"),
           -89.9, 89.9, 1.0, 0);
    addRow(place, Roll, tr("Roll (°)"), tr("The camera turned about its own line of sight: a tilted horizon"), -180.0, 180.0,
           1.0, 0);

    m_aim = smallButton(tr("Aim at Subject"), tr("Turns the camera to look at the figure from where it stands, and focuses on her"),
                        "camera.aim");
    connect(m_aim, &QPushButton::clicked, this, [this]() {
        if (m_viewport && m_viewport->shownCamera() >= 0) {
            m_viewport->aimCameraAtSubject(m_viewport->shownCamera());
        }
    });
    auto* aimHolder = new QWidget;
    auto* aimRow = new QHBoxLayout(aimHolder);
    aimRow->setContentsMargins(0, 0, 0, 0);
    aimRow->addWidget(m_aim);
    aimRow->addStretch(1);
    place->addRow(aimHolder);
}

void CameraPanel::buildLensGroup(QVBoxLayout* details) {
    QFormLayout* lens = propertyrows::addGroup(details, tr("Camera Body && Lens"));

    QStringList sensors;
    for (int i = 0; i < kCameraSensorCount; ++i) {
        sensors.push_back(sensorLabel(i));
    }
    m_sensor = addPicker(lens, tr("Sensor Format"),
                         tr("The camera's sensor. A smaller sensor behind the same lens sees less: the crop of a smaller "
                            "camera."),
                         sensors, "camera.sensor");
    connect(m_sensor, &MenuPickerButton::currentChanged, this, [this](int index) {
        if (index >= 0 && index < kCameraSensorCount) {
            editShown([index](SceneCamera& c) { c.sensorWidthMm = kCameraSensors[index].widthMm; });
        }
    });
    addRow(lens, SensorWidth, tr("Sensor Width (mm)"), tr("The sensor's longer side"), kCameraSensorMin, kCameraSensorMax,
           0.5, 1);

    m_projection = addPicker(lens, tr("Projection Type"),
                             tr("How the lens draws. Perspective is an ordinary lens. Orthographic has no perspective at "
                                "all: things keep their size whatever their distance, and the picture is as wide as the "
                                "lens would see at the focus distance. Fisheye is a very wide lens that bends straight "
                                "lines — give it a short focal length (8 to 16 mm on a full-frame sensor)."),
                             {tr("Perspective"), tr("Orthographic"), tr("Fisheye")}, "camera.projection");
    connect(m_projection, &MenuPickerButton::currentChanged, this, [this](int index) {
        if (index >= 0 && index < kCameraProjectionCount) {
            editShown([index](SceneCamera& c) { c.projection = static_cast<CameraProjection>(index); });
        }
    });

    addRow(lens, FocalLength, tr("Focal Length (mm)"),
           tr("The lens. A short lens (24, 35) sees wide and stretches depth; a long one (85, 135) sees narrow and "
              "flattens it — a portrait lens. 50 is close to how the eye sees."),
           kCameraFocalMin, kCameraFocalMax, 1.0, 0);
    addRow(lens, FieldOfView, tr("Field of View (°)"),
           tr("How wide the camera sees across the picture's longer side: the focal length said the other way, on the "
              "sensor above. Setting one sets the other."),
           1.0, 360.0, 1.0, 1);
    addRow(lens, ShiftX, tr("Lens Shift X (%)"),
           tr("The lens shifted sideways, as a share of the picture's width: the picture moves and its perspective stays"),
           -100.0 * kCameraShiftMost, 100.0 * kCameraShiftMost, 1.0, 0);
    addRow(lens, ShiftY, tr("Lens Shift Y (%)"),
           tr("The lens shifted up, as a share of the picture's height: a shift lens's rise, which takes in a tall subject "
              "with the camera held level, so that upright lines stay upright"),
           -100.0 * kCameraShiftMost, 100.0 * kCameraShiftMost, 1.0, 0);
    addRow(lens, ClipNear, tr("Clip Start (m)"), tr("Nothing nearer to the camera than this is drawn"), 0.001, 100.0, 0.01,
           3);
    addRow(lens, ClipFar, tr("Clip End (m)"), tr("Nothing further from the camera than this is drawn"), 0.2, 100000.0,
           10.0, 0);
}

void CameraPanel::buildFocusGroup(QVBoxLayout* details) {
    QFormLayout* focus = propertyrows::addGroup(details, tr("Focus && Depth of Field"));
    m_depthOfField = new QCheckBox(tr("Depth of field"));
    m_depthOfField->setToolTip(tr("On, only what stands at the focus distance is sharp, and the rest blurs by the aperture. "
                                  "It shows in the Rendered viewport mode and in a Cycles render; the other viewport modes "
                                  "draw everything sharp."));
    m_depthOfField->setProperty("testId", QStringLiteral("camera.dof"));
    connect(m_depthOfField, &QCheckBox::toggled, this,
            [this](bool on) { editShown([on](SceneCamera& c) { c.depthOfField = on; }); });
    focus->addRow(m_depthOfField);

    addRow(focus, FStop, tr("Aperture (F-Stop)"),
           tr("The aperture: 1.4 and 2 are wide open — a thin slice in focus, a soft background — 8 and 11 keep most of "
              "the scene sharp. In the Manual exposure mode a smaller number also lets in more light."),
           kCameraFStopMin, kCameraFStopMax, 0.1, 1);
    addRow(focus, FocusDistance, tr("Focus Distance (m)"),
           tr("How far from the camera the sharp plane lies. It is also the point the camera turns about when you orbit "
              "while looking through it, and where an orthographic camera's picture is as wide as its lens."),
           kCameraFocusMin, kCameraFocusMax, 0.05, 2);
    // Focus on Subject stands under the Focus Distance FIELD: a row whose label is empty, so the
    // button starts where the scrub fields start.
    m_focus = smallButton(tr("Focus on Subject"), tr("Sets the focus distance to the figure's distance from the camera"),
                          "camera.focus");
    connect(m_focus, &QPushButton::clicked, this, [this]() {
        if (m_viewport && m_viewport->shownCamera() >= 0) {
            m_viewport->focusCameraOnSubject(m_viewport->shownCamera());
        }
    });
    auto* focusHolder = new QWidget;
    auto* focusRow = new QHBoxLayout(focusHolder);
    focusRow->setContentsMargins(0, 0, 0, 0);
    focusRow->addWidget(m_focus);
    focusRow->addStretch(1);
    auto* focusLabel = new QLabel;
    focus->addRow(focusLabel, focusHolder);
    m_labelColumn.add(focusLabel);

    addRow(focus, Blades, tr("Aperture Blades"),
           tr("The aperture's blades, which shape the blurred highlights: 0 is a round opening, 5 to 9 a polygon of "
              "that many sides"),
           0.0, kCameraBladesMost, 1.0, 0);
    addRow(focus, BladeRotation, tr("Aperture Rotation (°)"), tr("The polygon turned"), -180.0, 180.0, 1.0, 0);
    addRow(focus, Curvature, tr("Aperture Curvature"),
           tr("How curved the blades' edges are, in percent: 0 is a polygon with straight sides, 100 a round opening. "
              "A render draws the highlights as the polygon up to 50 and round from there."),
           0.0, 100.0, 1.0, 0);
    addRow(focus, Anamorphic, tr("Bokeh Ratio"),
           tr("The blur's shape — the anamorphic ratio: 1 is round, 2 the upright ovals of an anamorphic cinema lens"), 1.0,
           2.0, 0.05, 2);
}

void CameraPanel::buildExposureGroup(QVBoxLayout* details) {
    QFormLayout* exposure = propertyrows::addGroup(details, tr("Exposure"));
    m_exposureMode = addPicker(exposure, tr("Exposure Mode"),
                               tr("Who sets how bright the picture is. Manual: the aperture, the shutter speed and the ISO "
                                  "do, as on a camera — each stop of aperture, each halving of the shutter time and each "
                                  "halving of the ISO halves the light (f/2.8, 1/125 s, ISO 100 leave the scene as the "
                                  "Environment tab's Exposure has it). Automatic: the camera exposes for the scene "
                                  "whatever its settings. Aperture Priority: you choose the aperture and the ISO, and the "
                                  "camera the shutter speed that keeps the picture as bright."),
                               {tr("Manual"), tr("Automatic"), tr("Aperture Priority")}, "camera.exposuremode");
    connect(m_exposureMode, &MenuPickerButton::currentChanged, this, [this](int index) {
        if (index >= 0 && index < kCameraExposureCount) {
            editShown([index](SceneCamera& c) { c.exposureMode = static_cast<CameraExposure>(index); });
        }
    });

    addRow(exposure, Shutter, tr("Shutter Speed (1/s)"),
           tr("The shutter speed, as one over this many seconds: 125 is 1/125 s. In the Manual mode a faster shutter lets "
              "in less light; in the other modes this shows the speed the camera takes."),
           0.1, 16000.0, 5.0, 0);
    addRow(exposure, Iso, tr("ISO"),
           tr("The sensor's sensitivity. In the Manual mode twice the ISO is twice as bright; in Aperture Priority it "
              "shortens the shutter time instead."),
           25.0, 409600.0, 25.0, 0);
    addRow(exposure, Compensation, tr("Exposure Compensation"),
           tr("Brighter or darker than the mode gives, in stops: +1 is twice as bright. It applies in every mode."), -10.0,
           10.0, 0.1, 1);
    m_exposureNote = new QLabel;
    propertyrows::styleHint(m_exposureNote);
    m_exposureNote->setWordWrap(true);
    exposure->addRow(m_exposureNote);
}

void CameraPanel::buildColorGroup(QVBoxLayout* details) {
    QFormLayout* color = propertyrows::addGroup(details, tr("White Balance && Color"));
    QStringList  presets;
    for (const char* label : kWhiteBalanceLabels) {
        presets.push_back(QCoreApplication::translate("CameraPanel", label));
    }
    m_whiteBalance = addPicker(color, tr("White Balance Preset"),
                               tr("The light the camera takes for white. Daylight leaves the scene's colors as they are; "
                                  "a preset for warmer light (Tungsten, Candlelight) turns the picture cooler, one for "
                                  "cooler light (Cloudy, Shade) warmer — as a camera set for the wrong light does."),
                               presets, "camera.whitebalance");
    connect(m_whiteBalance, &MenuPickerButton::currentChanged, this, [this](int index) {
        if (index >= 0 && index < kCameraWhiteBalanceCount) {
            editShown([index](SceneCamera& c) {
                c.temperatureK = kCameraWhiteBalances[index].kelvin;
                c.tint = 0.0f; // (a preset is a temperature alone)
            });
        }
    });
    addRow(color, Temperature, tr("Temperature (K)"),
           tr("The white balance, as the color temperature of the light the camera takes for white: 5500 K, daylight, "
              "changes nothing. Lower turns the picture blue, higher warm."),
           kCameraTemperatureMin, kCameraTemperatureMax, 50.0, 0);
    addRow(color, Tint, tr("Tint"), tr("The white balance between green (negative) and magenta (positive), in percent"), -100.0,
           100.0, 1.0, 0);

    auto* hint = new QLabel(tr("The white balance shows in every viewport mode and in every render. Depth of field is "
                               "drawn by the Rendered mode and a Cycles render. Lens effects, bloom and film grain are "
                               "on the Render window's Post Processing tab."));
    propertyrows::styleHint(hint);
    hint->setWordWrap(true);
    details->addWidget(hint);
}

void CameraPanel::scrollForShot() {
    // A developer lever for the UI shot — the tab is taller than a window:
    // POSESTUDIO_CAMERA_SCROLL=<0..1> scrolls it that fraction of the way down when it is shown
    // and when its groups appear (the first camera), as the Soft Body tab's
    // POSESTUDIO_SOFTBODY_SCROLL does.
    static const float fraction =
        qEnvironmentVariableIsSet("POSESTUDIO_CAMERA_SCROLL") ? qEnvironmentVariable("POSESTUDIO_CAMERA_SCROLL").toFloat() : -1.0f;
    if (fraction >= 0.0f) {
        propertyrows::scrollToFraction(m_scroll, fraction);
    }
}

void CameraPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    m_labelColumn.alignOnce(); // one label column over the tab's forms (propertyrows::alignLabelColumn)
    scrollForShot();
}

void CameraPanel::refresh() {
    const std::vector<SceneCamera> cameras = m_viewport ? m_viewport->cameras() : std::vector<SceneCamera>();
    const int                      shown = m_viewport ? m_viewport->shownCamera() : -1;
    const int                      looked = m_viewport ? m_viewport->viewCamera() : -1;
    const bool                     has = shown >= 0 && static_cast<std::size_t>(shown) < cameras.size();

    // The picker: every camera by name. Its menu is rebuilt only when the names changed (this
    // runs at every frame of a move made while looking through a camera).
    {
        const QSignalBlocker blocker(m_picker);
        QStringList names;
        for (const SceneCamera& camera : cameras) {
            names.push_back(QString::fromStdString(camera.name));
        }
        if (names != m_pickerNames) {
            m_pickerNames = names;
            QList<MenuPickerButton::Item> items;
            for (const QString& name : names) {
                items.push_back({name, false, QString(), true});
            }
            m_picker->setItems(items);
        }
        if (has) {
            m_picker->setCurrentIndex(shown);
        } else {
            m_picker->setDetachedCaption(cameras.empty() ? tr("No cameras") : tr("Select a camera"));
        }
        m_picker->setEnabled(!cameras.empty());
    }
    m_remove->setEnabled(has);
    {
        const QSignalBlocker blocker(m_look);
        m_look->setEnabled(has);
        m_look->setChecked(has && looked == shown);
    }
    m_empty->setVisible(cameras.empty());
    m_details->setEnabled(has);
    const bool detailsShown = !m_details->isHidden();
    m_details->setVisible(!cameras.empty());
    if (!detailsShown && !cameras.empty()) {
        scrollForShot(); // (the groups have just come: the lever's place exists only now)
    }

    const SceneCamera camera = has ? cameras[static_cast<std::size_t>(shown)] : SceneCamera();
    const bool        manual = camera.exposureMode == CameraExposure::Manual;
    {
        const QSignalBlocker b1(m_sensor), b2(m_depthOfField), b3(m_projection), b4(m_exposureMode), b5(m_whiteBalance);
        const int sensorRow = cameraSensorRow(camera.sensorWidthMm);
        if (sensorRow >= 0) {
            m_sensor->setCurrentIndex(sensorRow);
        } else {
            m_sensor->setDetachedCaption(tr("Custom"));
        }
        m_projection->setCurrentIndex(static_cast<int>(camera.projection));
        m_exposureMode->setCurrentIndex(static_cast<int>(camera.exposureMode));
        const int balanceRow = whiteBalanceRowOf(camera);
        if (balanceRow >= 0) {
            m_whiteBalance->setCurrentIndex(balanceRow);
        } else {
            m_whiteBalance->setDetachedCaption(tr("Custom"));
        }
        m_depthOfField->setChecked(camera.depthOfField);
    }
    for (int f = 0; f < FieldCount; ++f) {
        Row& row = m_rows[static_cast<std::size_t>(f)];
        if (row.box == nullptr) {
            continue;
        }
        const QSignalBlocker blocker(row.box);
        // (Outside the Manual mode the Shutter Speed row SHOWS the speed the camera takes.)
        row.box->setValue(f == Shutter && !manual ? static_cast<double>(cameraAutoShutter(camera))
                                                  : fieldValue(camera, static_cast<Field>(f)));
    }
    // What a row has no say in is greyed: a fisheye's shift, the aperture's shape without depth
    // of field, the shutter outside the Manual mode, the ISO in the Automatic one.
    // (The aperture serves the depth of field and two exposure modes.)
    const bool dof = has && camera.depthOfField;
    const bool polygon = dof && camera.blades >= 3;
    const bool shifts = has && camera.projection != CameraProjection::Fisheye;
    propertyrows::setRowEnabled(m_rows[ShiftX], shifts);
    propertyrows::setRowEnabled(m_rows[ShiftY], shifts);
    propertyrows::setRowEnabled(m_rows[FStop], dof || (has && camera.exposureMode != CameraExposure::Automatic));
    propertyrows::setRowEnabled(m_rows[Blades], dof);
    propertyrows::setRowEnabled(m_rows[Curvature], polygon);
    propertyrows::setRowEnabled(m_rows[BladeRotation], polygon && camera.bladeCurvature < 0.5f);
    propertyrows::setRowEnabled(m_rows[Anamorphic], dof);
    propertyrows::setRowEnabled(m_rows[Shutter], has && manual);
    propertyrows::setRowEnabled(m_rows[Iso], has && camera.exposureMode != CameraExposure::Automatic);

    // The exposure, said in stops against the scene's own (the Environment tab's Exposure).
    const double stops = std::log2(static_cast<double>(cameraExposureFactor(camera)));
    if (std::abs(stops) < 0.005) {
        m_exposureNote->setText(tr("The picture is as bright as the Environment tab's Exposure makes it."));
    } else if (stops > 0.0) {
        m_exposureNote->setText(tr("%1 stops brighter than the Environment tab's Exposure.").arg(stops, 0, 'f', 2));
    } else {
        m_exposureNote->setText(tr("%1 stops darker than the Environment tab's Exposure.").arg(-stops, 0, 'f', 2));
    }
}

void CameraPanel::setShown(const std::function<void(SceneCamera&)>& change) {
    if (!m_viewport) {
        return;
    }
    const std::vector<SceneCamera> cameras = m_viewport->cameras();
    const int                      shown = m_viewport->shownCamera();
    if (shown < 0 || static_cast<std::size_t>(shown) >= cameras.size()) {
        return;
    }
    SceneCamera camera = cameras[static_cast<std::size_t>(shown)];
    change(camera);
    m_viewport->setCamera(shown, camera);
}

void CameraPanel::editShown(const std::function<void(SceneCamera&)>& change) {
    if (!m_viewport || !m_viewport->beginCameraEdit()) {
        return;
    }
    setShown(change);
    m_viewport->endCameraEdit();
    refresh();
}

} // namespace pose
