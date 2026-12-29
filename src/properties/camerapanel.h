// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file camerapanel.h
 * @brief The "Camera" properties tab: the scene's cameras, and the one shown as a real camera's
 *        settings.
 *
 * A SCENE CAMERA (scene/scenecamera.h) is a camera the user adds to the scene: it has a place, a
 * body and a lens, an aperture, a shutter, a sensitivity, a white balance and a lens's own flaws,
 * and it is one of the views the viewport can look through (the View picker lists every camera
 * after the seven built-in views). This tab is where they are made and set, top to bottom:
 *
 *   - CAMERAS: which camera the tab shows; Add Camera, Delete Camera and — at the row's right
 *     end, under the picker's right edge — Look Through, which switches the viewport to the
 *     camera shown (pressed again while the viewport already looks through it, it does nothing:
 *     the View list is how a view is left);
 *   - TRANSFORM: where it stands and where it looks, and Aim at Subject;
 *   - CAMERA BODY & LENS: the sensor (a format, or a width), the projection (perspective,
 *     orthographic, fisheye), the focal length (or, the same thing said the other way, the field
 *     of view), a shift lens's two shifts, and the clip distances;
 *   - FOCUS & DEPTH OF FIELD: the switch, the aperture, the focus distance with Focus on Subject
 *     under its field, and the aperture's shape (blades, rotation, curvature, bokeh ratio);
 *   - EXPOSURE: the mode (manual, automatic, aperture priority), shutter, ISO, compensation;
 *   - WHITE BALANCE & COLOR: a preset, the temperature, the tint.
 *
 * (The LENS EFFECTS — distortion, chromatic aberration, vignette, softness, flare — are the
 * Render window's Post Processing tab's, with the bloom and the film grain: properties/postpanel.h.)
 *
 * (A camera's NAME is shown by the picker and the View list and is not edited here yet.)
 *
 * It is the Lights tab's twin in its plumbing: the tab keeps NO camera state of its own — it
 * mirrors ViewportWidget::cameras() / shownCamera() / viewCamera() on every camerasChanged
 * (signals blocked), and every gesture is one undo entry through the viewport's camera bracket
 * (beginCameraEdit / setCamera / endCameraEdit). The rows are propertyrows.h's; the tab is styled
 * with the other properties tabs through its `propertyTab` property.
 *
 * UNITS, as the rows show them: millimetres for the lens and the sensor, METRES for the focus
 * distance and the clip distances, centimetres for the place, degrees for every angle, kelvin
 * for the temperature, "1 / n" seconds for the shutter, stops for the compensation, and percent
 * for the shifts, the curvature, the tint and every lens effect.
 */

#ifndef CAMERAPANEL_H
#define CAMERAPANEL_H

#include "propertyrows.h"
#include "scenecamera.h"

#include <QStringList>
#include <QWidget>

#include <array>
#include <functional>

class QCheckBox;
class QFormLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace pose {

class MenuPickerButton;
class ViewportWidget;

class CameraPanel : public QWidget {
    Q_OBJECT

public:
    explicit CameraPanel(ViewportWidget* viewport, QWidget* parent = nullptr);

protected:
    void showEvent(QShowEvent* event) override;

private:
    void scrollForShot(); ///< POSESTUDIO_CAMERA_SCROLL (a UI shot's lever)


private:
    /// The shown camera's numbers, in the order of their rows (the scripted test's
    /// `ui set camera.field <n>` counts them as built: top to bottom).
    enum Field {
        // Transform
        PosX = 0, // cm
        PosY,
        PosZ,
        Turn, // degrees
        Tilt,
        Roll,
        // Camera Body & Lens
        SensorWidth, // mm
        FocalLength, // mm
        FieldOfView, // degrees of the picture's larger side: the focal length said the other way
        ShiftX,      // percent of the picture's width
        ShiftY,      // percent of its height
        ClipNear,    // m
        ClipFar,     // m
        // Focus & Depth of Field
        FStop,
        FocusDistance, // m
        Blades,        // 0 = round, 3..16
        BladeRotation, // degrees
        Curvature,     // percent: 0 straight blades .. 100 a round opening
        Anamorphic,    // the blur's ratio, 1..2
        // Exposure
        Shutter, // as 1 / n seconds
        Iso,
        Compensation, // stops
        // White Balance & Color
        Temperature, // kelvin
        Tint,        // percent: -100 green .. +100 magenta
        FieldCount
    };
    using Row = propertyrows::ScrubRow;

    /// The whole tab, top to bottom, through the builders below.
    void buildUi();
    void buildList(QVBoxLayout* col);           ///< Cameras: the picker; Add / Delete / Look Through; the empty-scene note
    void buildTransformGroup(QVBoxLayout* col); ///< Transform: where it stands and looks; Aim at Subject
    void buildLensGroup(QVBoxLayout* col);      ///< Camera Body & Lens: sensor, projection, focal length, shift, clip
    void buildFocusGroup(QVBoxLayout* col);     ///< Focus & Depth of Field: switch, aperture, focus, the opening's shape
    void buildExposureGroup(QVBoxLayout* col);  ///< Exposure: the mode, shutter, ISO, compensation
    void buildColorGroup(QVBoxLayout* col);     ///< White Balance & Color: preset, temperature, tint; the tab's closing note
    /// Re-reads the viewport's cameras into every control (signals blocked).
    void refresh();
    /// One row of @p form for field @p which.
    void addRow(QFormLayout* form, Field which, const QString& label, const QString& tip, double lo, double hi,
                double step, int decimals);
    /// A picker in the tabs' field look, as a row of @p form under @p label.
    MenuPickerButton* addPicker(QFormLayout* form, const QString& label, const QString& tip, const QStringList& entries,
                                const char* testId);
    /// The field's value of @p camera in the tab's units, and its setter.
    static double fieldValue(const SceneCamera& camera, Field which);
    static void   setFieldValue(SceneCamera& camera, Field which, double value);
    /// What a row's restore button puts back: a new camera's value (SceneCamera's defaults).
    static double defaultFieldValue(Field which);

    /// Applies @p change to the shown camera as ONE undoable edit of its own.
    void editShown(const std::function<void(SceneCamera&)>& change);
    /// … or inside the bracket a scrub has open (no bracket of its own).
    void setShown(const std::function<void(SceneCamera&)>& change);

    ViewportWidget* m_viewport = nullptr;

    MenuPickerButton* m_picker = nullptr; // which camera the tab shows
    QStringList       m_pickerNames;      // the names its menu was last built for
    QPushButton*      m_add = nullptr;
    QPushButton*      m_remove = nullptr;
    QPushButton*      m_look = nullptr; // lit while the viewport looks through the camera shown
    QLabel*           m_empty = nullptr;

    QWidget*          m_details = nullptr;      // everything below the list
    MenuPickerButton* m_sensor = nullptr;       // the sensor formats, and Custom
    MenuPickerButton* m_projection = nullptr;   // perspective / orthographic / fisheye
    MenuPickerButton* m_exposureMode = nullptr; // manual / automatic / aperture priority
    MenuPickerButton* m_whiteBalance = nullptr; // the presets, and Custom
    QCheckBox*        m_depthOfField = nullptr;
    QPushButton*      m_focus = nullptr;
    QPushButton*      m_aim = nullptr;
    QLabel*           m_exposureNote = nullptr; // what the exposure settings come to, in stops
    std::array<Row, FieldCount> m_rows{};
    propertyrows::LabelColumn   m_labelColumn;
    QScrollArea*              m_scroll = nullptr; ///< the tab's scroll area (the UI shot's lever: POSESTUDIO_CAMERA_SCROLL)
};

} // namespace pose

#endif // CAMERAPANEL_H
