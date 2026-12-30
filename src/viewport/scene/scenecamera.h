// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file scenecamera.h
 * @brief THE CAMERA OBJECTS: the cameras a user places in the scene — "Camera 1", "Camera 2" … —
 *        each a real camera's body, lens and settings as plain data, and what those numbers mean.
 *
 * A scene camera is a VIEW with a lens: the viewport looks through it (the View picker lists
 * every camera under the fixed views), and a render made while it is looked through is that
 * camera's picture. The Camera tab edits one; the viewport's own navigation moves the camera it
 * looks through; a project saves them all.
 *
 * WHERE IT LOOKS is the light objects' two angles (scenelight.h) and a third: TURN, about the
 * vertical (0 = toward -Z, at a figure from her front; positive counter-clockwise seen from
 * above), TILT, below the horizon (90 = straight down), and ROLL, about its own line of sight
 * (positive = the camera turned clockwise as seen from behind it: a Dutch angle).
 * cameraDirection() is the one reading of the first two, aimCameraAt() its inverse — and they are
 * the orbit camera's yaw and pitch (scene/camera.h), so a view and a camera hand their framing to
 * each other with no conversion.
 *
 * THE LENS is a real one's: a FOCAL LENGTH in millimetres in front of a SENSOR so many
 * millimetres wide. The field of view that gives (cameraFieldOfView) is the picture's LARGER
 * side's — a landscape picture's width, a portrait picture's height, as a camera turned on its
 * side — so the same lens frames the same subject whichever way the picture is turned.
 *
 * THE PROJECTION is how that lens draws: PERSPECTIVE (an ordinary lens: straight lines stay
 * straight), ORTHOGRAPHIC (no perspective at all: the picture is as wide as the perspective
 * lens's would be AT THE FOCUS DISTANCE, whatever the distance of what is in it) or FISHEYE (an
 * equisolid fisheye, r = 2 f sin(theta / 2): a very wide field, bent — cameraFieldOfView is
 * then 4 asin(sensor / 4 f), up to a full circle).
 *
 * DEPTH OF FIELD is the aperture's: at an F-STOP of N the lens opening is focal length / N wide,
 * what stands at the FOCUS DISTANCE is sharp and the rest blurs by how far it is from there, in
 * the shape of the aperture's BLADES. A render engine draws it (the Rendered viewport mode and a
 * render); the rasterized viewport modes are sharp throughout.
 *
 * EXPOSURE: the scene's own exposure is the Environment tab's dial, and a camera multiplies it —
 * by its exposure COMPENSATION (in stops) and, in the MANUAL mode, by what its aperture, shutter
 * speed and ISO let in against the neutral setting (cameraExposureFactor): a stop less light,
 * half the picture's brightness, as on a real camera in manual mode. AUTOMATIC leaves the
 * brightness to the scene (the camera exposes "correctly" whatever its aperture), and APERTURE
 * PRIORITY does too, with the shutter speed it would take worked out from the aperture and the
 * ISO (cameraAutoShutter) — shown, and the one a later motion blur would use.
 *
 * WHITE BALANCE is the light the camera takes for white: a TEMPERATURE in kelvin (the scene's
 * light is neutral at kCameraDaylightK — set lower, a tungsten lamp's, and the picture turns
 * blue; higher, warm) and a TINT between green and magenta. (THE LENS EFFECTS — distortion,
 * chromatic aberration, vignette, softness, flare — are not a camera's: they are the scene's
 * POST PROCESSING, postsettings.h, with the bloom and the film grain; what each does to the
 * picture, and the white balance with them, is cameralook.h's.)
 *
 * KEEP AIMED: Aim at Subject turns the camera to look at the joint selected on the figure being
 * posed (her middle with none selected; the scene's middle with no figure) and focuses there; with
 * Keep Aimed on, the camera stays aimed and focused on that joint whenever it is moved — dragged,
 * typed, navigated through — or the figure is posed under it. Its Turn and Tilt are then the aim's.
 *
 * THE FOCUS DISTANCE IS ALSO THE POINT THE CAMERA TURNS ABOUT when the viewport navigates
 * through it: orbiting goes round what is in focus, and a dolly toward it keeps it in focus.
 *
 * THE HEADLAMP is a light the camera carries: it shines from the camera along its line of
 * sight, as bright everywhere in the picture (a distant light, so walking the camera back
 * leaves the subject as brightly lit), at a colour TEMPERATURE through a GEL (colortemperature.h:
 * white at 5500 K) and an INTENSITY in the key light's units. Its MODE: Off (as a camera is
 * made), On, or AUTOMATIC — lit only while the scene has no light of its own (no light
 * object switched on, and the Environment tab's key light at 0: the environment alone),
 * headlamp.h's headlampOf. Its SPECULAR CONTRIBUTION is the share of its highlights a surface
 * shows (0 = it lights the diffuse alone), its CAST SHADOWS how dark the shadows it casts in a
 * render are (0 = none). With CEL SHADING on, the cartoon renderer cuts its tones from the
 * headlamp instead of the key light: the side of a form turned from the camera is its shadow
 * side, wherever the camera stands. It lights the scene only while the viewport looks through
 * its camera, and in a render made through it.
 *
 * Qt-free (std + GLM): the Qt layer shows and edits these, the render core reads them.
 */

#ifndef SCENECAMERA_H
#define SCENECAMERA_H

#include "colortemperature.h"
#include "sceneoutline.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace pose {

/// How a camera's lens draws (the file comment). The values are a project file's and a script's.
enum class CameraProjection { Perspective = 0, Orthographic = 1, Fisheye = 2 };
inline constexpr int         kCameraProjectionCount = 3;
inline constexpr const char* kCameraProjectionKeys[kCameraProjectionCount] = {"perspective", "orthographic", "fisheye"};

/// Who sets the picture's brightness (EXPOSURE in the file comment), in the tab's order.
enum class CameraExposure { Manual = 0, Automatic = 1, AperturePriority = 2 };
inline constexpr int         kCameraExposureCount = 3;
inline constexpr const char* kCameraExposureKeys[kCameraExposureCount] = {"manual", "automatic", "aperturePriority"};

/// When a camera's headlamp lights the scene (HEADLAMP in the file comment), in the tab's order.
/// The keys are a project file's and a script's.
enum class HeadlampMode { Automatic = 0, On = 1, Off = 2 };
inline constexpr int         kHeadlampModeCount = 3;
inline constexpr const char* kHeadlampModeKeys[kHeadlampModeCount] = {"automatic", "on", "off"};
inline constexpr float       kHeadlampIntensityMax = 20.0f;

/// The light the scene is neutral under: a camera at this white balance changes no colour.
inline constexpr float kCameraDaylightK = kNeutralTemperatureK;
inline constexpr float kCameraTemperatureMin = kTemperatureMinK; ///< (colortemperature.h's black body fit holds from 1667 K)
inline constexpr float kCameraTemperatureMax = kTemperatureMaxK;

struct SceneCamera {
    std::string name;

    // --- Placement ---
    glm::vec3 position{1.1f, 1.35f, 2.35f}; ///< metres
    float     turnDeg = 25.0f;              ///< where it looks, about the vertical (see the file comment)
    float     tiltDeg = 10.0f;              ///< … and below the horizon
    float     rollDeg = 0.0f;               ///< … and turned about its own line of sight
    // KEEP AIMED (the file comment): re-aimed — and re-focused — at its target whenever the
    // camera or the target moves. The target is a JOINT of a model (the joint selected when Aim
    // at Subject was pressed), or the model's middle, or a point.
    bool        keepAimed = false;
    int         aimModel = -1;  ///< the target model's place among the scene's models that are attached to none (a project's order); -1 = aimPoint
    std::string aimJoint;       ///< … its joint by name ("" = the model's middle, as Aim at Subject reads it)
    glm::vec3   aimPoint{0.0f, 1.2f, 0.0f}; ///< the target where no model is (and the last known place of one)

    // --- Body and lens ---
    CameraProjection projection = CameraProjection::Perspective; ///< how the lens draws (the file comment)
    float focalLengthMm = 50.0f; ///< the lens (a longer one sees less, larger)
    float sensorWidthMm = 36.0f; ///< the sensor's larger side (36 = a full-frame camera's)
    float shiftX = 0.0f;         ///< the lens shifted sideways, as a share of the picture's width (+ = sees further right)
    float shiftY = 0.0f;         ///< … and up, as a share of its height (+ = sees higher: a shift lens)
    float clipNear = 0.05f;      ///< metres: nothing nearer is drawn
    float clipFar = 1000.0f;     ///< metres: nothing further

    // --- Depth of field ---
    bool  depthOfField = false;    ///< off = everything sharp, whatever the aperture
    float fStop = 2.8f;            ///< the aperture, as focal length / opening (a smaller number = more blur, more light)
    float focusDistance = 2.6f;    ///< metres to what is sharp — and the point the camera turns about (the file comment)
    int   blades = 0;              ///< the aperture's blades: 0 = a round opening, 3..16 = a polygon of that many sides
    float bladeRotationDeg = 0.0f; ///< the polygon turned
    float bladeCurvature = 0.0f;   ///< the blades' edges: 0 = straight (a polygon), 1 = curved until the opening is round
    float anamorphic = 1.0f;       ///< the blur's shape: 1 = round, 2 = an anamorphic lens's upright ovals

    // --- Exposure ---
    CameraExposure exposureMode = CameraExposure::Automatic; ///< who sets the brightness (see EXPOSURE)
    float shutterSpeed = 125.0f;       ///< as "1 / this" seconds (125 = 1/125 s)
    float iso = 100.0f;                ///< the sensor's sensitivity
    float exposureCompensation = 0.0f; ///< stops, added in every mode (+1 = twice as bright)

    // --- White balance ---
    float temperatureK = kCameraDaylightK; ///< the light taken for white, kelvin
    float tint = 0.0f;                     ///< -1 = toward green .. +1 = toward magenta

    // --- Headlamp (HEADLAMP in the file comment) ---
    HeadlampMode headlampMode = HeadlampMode::Off;
    float        headlampTemperatureK = kNeutralTemperatureK; ///< its light's colour temperature (colortemperature.h)
    glm::vec3    headlampColor{1.0f, 1.0f, 1.0f};               ///< its GEL: LINEAR rgb, white lets the temperature's colour through
    float        headlampIntensity = 1.0f;        ///< the irradiance it gives a surface facing it (the key light's units)
    float        headlampSpecular = 1.0f;         ///< 0..1: the share of its highlights a surface shows
    float        headlampShadow = 1.0f;           ///< 0..1: how dark its shadows are in a render
    bool         headlampCel = false;             ///< the cartoon renderer's tones cut from the headlamp, not the key light
    /// Its place in the Scene panel's outline (sceneoutline.h). Hidden in the viewport, a camera
    /// draws no marker; a camera is in no render, so its render switch is never read.
    OutlineSlot  outline;

    bool operator==(const SceneCamera& o) const {
        return name == o.name && position == o.position && turnDeg == o.turnDeg && tiltDeg == o.tiltDeg &&
               rollDeg == o.rollDeg && keepAimed == o.keepAimed && aimModel == o.aimModel && aimJoint == o.aimJoint &&
               aimPoint == o.aimPoint && focalLengthMm == o.focalLengthMm && sensorWidthMm == o.sensorWidthMm &&
               shiftX == o.shiftX && shiftY == o.shiftY && clipNear == o.clipNear && clipFar == o.clipFar &&
               depthOfField == o.depthOfField && fStop == o.fStop && focusDistance == o.focusDistance &&
               blades == o.blades && bladeRotationDeg == o.bladeRotationDeg && anamorphic == o.anamorphic &&
               exposureMode == o.exposureMode && shutterSpeed == o.shutterSpeed && iso == o.iso &&
               exposureCompensation == o.exposureCompensation && projection == o.projection &&
               bladeCurvature == o.bladeCurvature && temperatureK == o.temperatureK && tint == o.tint &&
               headlampMode == o.headlampMode && headlampTemperatureK == o.headlampTemperatureK &&
               headlampColor == o.headlampColor &&
               headlampIntensity == o.headlampIntensity && headlampSpecular == o.headlampSpecular &&
               headlampShadow == o.headlampShadow && headlampCel == o.headlampCel &&
               outline == o.outline;
    }
    bool operator!=(const SceneCamera& o) const { return !(*this == o); }
};

/// The limits every reader holds a camera's numbers to (the tab's rows, a project file, a script).
inline constexpr float kCameraFocalMin = 4.0f;
inline constexpr float kCameraFocalMax = 1200.0f;
inline constexpr float kCameraSensorMin = 2.0f;
inline constexpr float kCameraSensorMax = 120.0f;
inline constexpr float kCameraFStopMin = 0.5f;
inline constexpr float kCameraFStopMax = 64.0f;
inline constexpr float kCameraFocusMin = 0.05f; ///< metres
inline constexpr float kCameraFocusMax = 1000.0f;
inline constexpr float kCameraShiftMost = 1.0f;
inline constexpr int   kCameraBladesMost = 16;

/// @p camera with every number inside its limits (a hand-edited project, a script's value).
inline SceneCamera clampedCamera(SceneCamera camera) {
    const auto finite = [](float v, float fallback) { return std::isfinite(v) ? v : fallback; };
    const SceneCamera fresh;
    camera.position = glm::vec3(finite(camera.position.x, fresh.position.x), finite(camera.position.y, fresh.position.y),
                                finite(camera.position.z, fresh.position.z));
    camera.turnDeg = finite(camera.turnDeg, 0.0f);
    camera.tiltDeg = std::clamp(finite(camera.tiltDeg, 0.0f), -89.9f, 89.9f);
    camera.rollDeg = std::clamp(finite(camera.rollDeg, 0.0f), -180.0f, 180.0f);
    camera.focalLengthMm = std::clamp(finite(camera.focalLengthMm, fresh.focalLengthMm), kCameraFocalMin, kCameraFocalMax);
    camera.sensorWidthMm = std::clamp(finite(camera.sensorWidthMm, fresh.sensorWidthMm), kCameraSensorMin, kCameraSensorMax);
    camera.shiftX = std::clamp(finite(camera.shiftX, 0.0f), -kCameraShiftMost, kCameraShiftMost);
    camera.shiftY = std::clamp(finite(camera.shiftY, 0.0f), -kCameraShiftMost, kCameraShiftMost);
    camera.clipNear = std::clamp(finite(camera.clipNear, fresh.clipNear), 0.001f, 100.0f);
    camera.clipFar = std::clamp(finite(camera.clipFar, fresh.clipFar), camera.clipNear + 0.1f, 100000.0f);
    camera.fStop = std::clamp(finite(camera.fStop, fresh.fStop), kCameraFStopMin, kCameraFStopMax);
    camera.focusDistance = std::clamp(finite(camera.focusDistance, fresh.focusDistance), kCameraFocusMin, kCameraFocusMax);
    camera.blades = camera.blades < 3 ? 0 : std::min(camera.blades, kCameraBladesMost);
    camera.bladeRotationDeg = std::clamp(finite(camera.bladeRotationDeg, 0.0f), -180.0f, 180.0f);
    camera.anamorphic = std::clamp(finite(camera.anamorphic, 1.0f), 1.0f, 2.0f);
    camera.bladeCurvature = std::clamp(finite(camera.bladeCurvature, 0.0f), 0.0f, 1.0f);
    camera.projection = static_cast<CameraProjection>(std::clamp(static_cast<int>(camera.projection), 0, kCameraProjectionCount - 1));
    camera.exposureMode = static_cast<CameraExposure>(std::clamp(static_cast<int>(camera.exposureMode), 0, kCameraExposureCount - 1));
    camera.temperatureK = std::clamp(finite(camera.temperatureK, kCameraDaylightK), kCameraTemperatureMin, kCameraTemperatureMax);
    camera.tint = std::clamp(finite(camera.tint, 0.0f), -1.0f, 1.0f);
    camera.shutterSpeed = std::clamp(finite(camera.shutterSpeed, fresh.shutterSpeed), 0.1f, 16000.0f);
    camera.iso = std::clamp(finite(camera.iso, fresh.iso), 25.0f, 409600.0f);
    camera.exposureCompensation = std::clamp(finite(camera.exposureCompensation, 0.0f), -10.0f, 10.0f);
    camera.headlampMode = static_cast<HeadlampMode>(std::clamp(static_cast<int>(camera.headlampMode), 0, kHeadlampModeCount - 1));
    camera.aimModel = std::max(camera.aimModel, -1);
    camera.aimPoint = glm::vec3(finite(camera.aimPoint.x, fresh.aimPoint.x), finite(camera.aimPoint.y, fresh.aimPoint.y),
                                finite(camera.aimPoint.z, fresh.aimPoint.z));
    camera.headlampTemperatureK = std::clamp(finite(camera.headlampTemperatureK, kNeutralTemperatureK), kTemperatureMinK, kTemperatureMaxK);
    for (int c = 0; c < 3; ++c) {
        camera.headlampColor[c] = std::clamp(finite(camera.headlampColor[c], 1.0f), 0.0f, 100.0f);
    }
    camera.headlampIntensity = std::clamp(finite(camera.headlampIntensity, fresh.headlampIntensity), 0.0f, kHeadlampIntensityMax);
    camera.headlampSpecular = std::clamp(finite(camera.headlampSpecular, 1.0f), 0.0f, 1.0f);
    camera.headlampShadow = std::clamp(finite(camera.headlampShadow, 1.0f), 0.0f, 1.0f);
    return camera;
}

/// The unit direction @p camera LOOKS in.
inline glm::vec3 cameraDirection(const SceneCamera& camera) {
    const float turn = glm::radians(camera.turnDeg);
    const float tilt = glm::radians(camera.tiltDeg);
    return glm::vec3(-std::sin(turn) * std::cos(tilt), -std::sin(tilt), -std::cos(turn) * std::cos(tilt));
}

/// Turns @p camera to look at @p target from where it stands (left alone when it stands on it),
/// and — with @p focus — focuses it there. The roll is kept.
inline void aimCameraAt(SceneCamera& camera, const glm::vec3& target, bool focus = true) {
    const glm::vec3 to = target - camera.position;
    const float     length = glm::length(to);
    if (length < 1.0e-5f) {
        return;
    }
    const glm::vec3 d = to / length;
    camera.tiltDeg = std::clamp(glm::degrees(std::asin(glm::clamp(-d.y, -1.0f, 1.0f))), -89.9f, 89.9f);
    if (std::abs(d.x) > 1.0e-6f || std::abs(d.z) > 1.0e-6f) {
        camera.turnDeg = glm::degrees(std::atan2(-d.x, -d.z));
    }
    if (focus) {
        camera.focusDistance = std::clamp(length, kCameraFocusMin, kCameraFocusMax);
    }
}

/// The field of view (radians) of the picture's LARGER side that the lens gives on the sensor,
/// and the focal length that gives a field of view (the tab shows either).
/// (A FISHEYE's is the equisolid lens's, 4 asin(sensor / 4 f) — a full circle, 2 pi, where the
/// lens's image circle is smaller than the sensor; an orthographic camera's is the perspective
/// lens's, which sets how wide its picture is at the focus distance.)
inline constexpr float kCameraFullCircle = 6.2831853f;
inline float cameraFieldOfView(const SceneCamera& camera) {
    const float focal = std::max(camera.focalLengthMm, 0.1f);
    if (camera.projection == CameraProjection::Fisheye) {
        const float share = 0.25f * camera.sensorWidthMm / focal;
        return share >= 1.0f ? kCameraFullCircle : 4.0f * std::asin(share);
    }
    return 2.0f * std::atan(0.5f * camera.sensorWidthMm / focal);
}
inline float cameraFocalLengthFor(float fieldOfViewRadians, float sensorWidthMm,
                                  CameraProjection projection = CameraProjection::Perspective) {
    if (projection == CameraProjection::Fisheye) {
        return 0.25f * sensorWidthMm / std::sin(0.25f * std::clamp(fieldOfViewRadians, 0.02f, kCameraFullCircle));
    }
    return 0.5f * sensorWidthMm / std::tan(0.5f * std::clamp(fieldOfViewRadians, 0.002f, 3.1f));
}
/// The field of view of the PERSPECTIVE lens of @p camera's focal length and sensor, whatever
/// its projection (an orthographic camera's picture is this wide at its focus distance).
inline float cameraPerspectiveFieldOfView(const SceneCamera& camera) {
    return 2.0f * std::atan(0.5f * camera.sensorWidthMm / std::max(camera.focalLengthMm, 0.1f));
}

/// The lens opening's RADIUS in metres (a renderer's aperture size): focal length / (2 N) — and
/// nothing with the depth of field off.
inline float cameraApertureRadius(const SceneCamera& camera) {
    return camera.depthOfField ? 0.0005f * camera.focalLengthMm / std::max(camera.fStop, 0.1f) : 0.0f;
}

/// The DEPTH OF FIELD's limits (metres along the line of sight) of @p camera focused at its focus
/// distance: what lies between @p nearOut and @p farOut is acceptably sharp — a circle of confusion
/// of 0.03 mm on a full-frame sensor, in proportion on another — and @p farOut is 0 where the
/// sharp zone runs out to infinity (the camera is focused at its hyperfocal distance or beyond).
inline void cameraDepthOfFieldLimits(const SceneCamera& camera, float& nearOut, float& farOut) {
    const double f = std::max(static_cast<double>(camera.focalLengthMm), 0.1) * 1.0e-3;           // m
    const double n = std::max(static_cast<double>(camera.fStop), 0.1);
    const double c = 0.03e-3 * std::max(static_cast<double>(camera.sensorWidthMm), 0.1) / 36.0; // m
    const double s = std::max(static_cast<double>(camera.focusDistance), 1.0e-3);
    const double h = f * f / (n * c) + f; // the hyperfocal distance
    nearOut = static_cast<float>(s * (h - f) / (h + s - 2.0 * f));
    farOut = s >= h ? 0.0f : static_cast<float>(s * (h - f) / (h - s));
}

/// The exposure value of an aperture, a shutter speed (as 1 / seconds) and an ISO, in stops: the
/// photographer's EV, at ISO 100's sensitivity. One more = half the light.
inline float cameraExposureValue(float fStop, float shutterSpeed, float iso) {
    return std::log2(std::max(fStop * fStop * shutterSpeed, 1.0e-6f)) - std::log2(std::max(iso, 1.0f) / 100.0f);
}

/// What @p camera multiplies the scene's exposure by (see EXPOSURE in the file comment). NEUTRAL
/// — exactly 1 — for a camera as it is made: the manual setting is measured against the struct's
/// own aperture, shutter and ISO, so switching Manual on changes nothing until one of them moves.
inline float cameraExposureFactor(const SceneCamera& camera) {
    float stops = camera.exposureCompensation;
    if (camera.exposureMode == CameraExposure::Manual) {
        const SceneCamera neutral;
        stops += cameraExposureValue(neutral.fStop, neutral.shutterSpeed, neutral.iso) -
                 cameraExposureValue(camera.fStop, camera.shutterSpeed, camera.iso);
    }
    return std::pow(2.0f, std::clamp(stops, -20.0f, 20.0f));
}

/// The shutter speed (as 1 / seconds) a camera in the AUTOMATIC or APERTURE PRIORITY mode takes:
/// the one that lets in, at its aperture and ISO, what the neutral setting lets in — so opening
/// the aperture a stop halves the time. (Manual: the camera's own.)
inline float cameraAutoShutter(const SceneCamera& camera) {
    if (camera.exposureMode == CameraExposure::Manual) {
        return camera.shutterSpeed;
    }
    const SceneCamera neutral;
    const float       fStop = std::max(camera.fStop, 0.1f);
    const float       speed = neutral.shutterSpeed * (neutral.fStop * neutral.fStop) / (fStop * fStop) * (std::max(camera.iso, 1.0f) / neutral.iso);
    return std::clamp(speed, 0.1f, 16000.0f);
}

/// The white balance presets the tab offers (kelvin). "Custom" is any other temperature.
struct CameraWhiteBalance {
    const char* name;
    float       kelvin;
};
inline constexpr CameraWhiteBalance kCameraWhiteBalances[] = {
    {"Candlelight", 1900.0f}, {"Tungsten", 3200.0f}, {"Fluorescent", 4000.0f}, {"Daylight", kCameraDaylightK},
    {"Flash", 6000.0f},       {"Cloudy", 6500.0f},   {"Shade", 7500.0f},
};
inline constexpr int kCameraWhiteBalanceCount = static_cast<int>(sizeof(kCameraWhiteBalances) / sizeof(kCameraWhiteBalances[0]));
inline constexpr int kCameraWhiteBalanceDaylight = 3;
/// The row of kCameraWhiteBalances that is @p kelvin (to 10 K), or -1 = custom.
inline int cameraWhiteBalanceRow(float kelvin) {
    for (int i = 0; i < kCameraWhiteBalanceCount; ++i) {
        if (std::abs(kCameraWhiteBalances[i].kelvin - kelvin) < 10.0f) {
            return i;
        }
    }
    return -1;
}

/// The sensors the tab offers by name (their larger side, millimetres). "Custom" is any other width.
struct CameraSensor {
    const char* name;
    float       widthMm;
};
inline constexpr CameraSensor kCameraSensors[] = {
    {"Full Frame (36 mm)", 36.0f},       {"Medium Format (44 mm)", 43.8f}, {"Super 35 (25 mm)", 24.89f},
    {"APS-C (23.6 mm)", 23.6f},          {"Micro Four Thirds (17.3 mm)", 17.3f},
    {"1-inch (13.2 mm)", 13.2f},         {"Phone (9.8 mm)", 9.8f},
};
inline constexpr int kCameraSensorCount = static_cast<int>(sizeof(kCameraSensors) / sizeof(kCameraSensors[0]));
/// The row of kCameraSensors that is @p widthMm (to a twentieth of a millimetre), or -1 = custom.
inline int cameraSensorRow(float widthMm) {
    for (int i = 0; i < kCameraSensorCount; ++i) {
        if (std::abs(kCameraSensors[i].widthMm - widthMm) < 0.05f) {
            return i;
        }
    }
    return -1;
}

/// The first free name of the form "Camera N" among @p cameras.
inline std::string nextCameraName(const std::vector<SceneCamera>& cameras) {
    for (int n = 1;; ++n) {
        const std::string candidate = "Camera " + std::to_string(n);
        bool              taken = false;
        for (const SceneCamera& camera : cameras) {
            taken = taken || camera.name == candidate;
        }
        if (!taken) {
            return candidate;
        }
    }
}

} // namespace pose

#endif // SCENECAMERA_H
