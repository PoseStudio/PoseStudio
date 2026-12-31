// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_cameras.cpp
 * @brief VulkanWindow's side of the SCENE CAMERAS (scene/scenecamera.h): the list as an undoable
 *        edit, adding and removing, the camera the viewport looks through and what navigating
 *        the viewport does to it, the markers, and the scripted tests' `camera` and `view`
 *        commands. (A TU of VulkanWindow — see vulkanwindow.h for the class and its other TUs.)
 *
 * THE LIST is remembered in DeferredSceneState like the light objects (chosen before the renderer
 * exists, kept across a device loss, emptied by File → New) and saved in a project. Every change
 * goes through applyCameras.
 *
 * LOOKING THROUGH A CAMERA is a VIEW (vulkanwindow_camera.cpp: ViewPreset::Camera + the index).
 * The renderer's one Camera then stands where the scene camera stands and has its lens
 * (applyView); the rasterized picture is sharp throughout, and a render engine — a render, the
 * Rendered mode — is handed the aperture for the depth of field.
 *
 * NAVIGATING MOVES THE CAMERA. Orbiting, panning, dollying or rolling the viewport while it looks
 * through a camera is how a camera is aimed: after each such move the scene camera takes the
 * viewport camera's place and direction (cameraNavigated). The bracket of that edit is opened by
 * the first move and closed by a short timer after the last (kNavigationSettleMs) — so one
 * stretch of navigating is ONE undo entry, and a wheel's notches are not one each.
 *
 * AN EDIT from the Properties tab is a bracket, as a light's is: beginCameraEdit snapshots the list,
 * any number of setCamera calls follow (a scrub of a dial), endCameraEdit pushes ONE undo entry
 * if anything changed. Adding and removing are their own brackets. An entry remembers, beside
 * the list, which camera the tab showed and which the viewport looked through.
 */

#include "vulkanwindow.h"

#include "camera.h"
#include "headlamp.h"
#include "ikscript.h" // the scripted test's failure count
#include "model.h"
#include "scene.h"
#include "scenecamera.h"
#include "vulkanrenderer.h"
#include "vulkanwindow_script_detail.h" // say: the scripted test's log line

#include <QMouseEvent>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>

namespace pose {

namespace {

/// How long after the last navigation move the camera's edit bracket closes (one undo entry).
constexpr int kNavigationSettleMs = 900;

/// An angle in degrees brought into (-180, 180].
float wrappedDegrees(float degrees) {
    const float wrapped = std::remainder(degrees, 360.0f);
    return wrapped <= -180.0f ? wrapped + 360.0f : wrapped;
}

/// A camera's vertical half field of view for a picture of @p aspect (width over height): its
/// lens's field of view is measured along the picture's larger side.
/// (The PERSPECTIVE lens's, whatever the projection: an orthographic camera's picture is that
/// wide at its focus distance, and a fisheye draws the middle of its picture at that size.)
float verticalHalfFov(const SceneCamera& camera, float aspect) {
    const float half = 0.5f * cameraPerspectiveFieldOfView(camera);
    return aspect > 1.0f ? std::atan(std::tan(half) / aspect) : half;
}

} // namespace

std::vector<SceneCamera> VulkanWindow::cameras() const {
    return m_deferred.cameras;
}

int VulkanWindow::shownCamera() const {
    // The camera SELECTED — a camera's row in the Scene panel, or one just made — while no model
    // and no light is: what the Properties tab shows of a camera, whose marker is the bright one
    // and whose depth of field is drawn (2026-12-30: there is no Camera tab with a camera of its
    // own any more).
    if (m_outlineCamera < 0 || static_cast<std::size_t>(m_outlineCamera) >= m_deferred.cameras.size()) {
        return -1;
    }
    if (m_renderer && (scene().selectedLight() >= 0 || scene().selectedModelIndex() >= 0)) {
        return -1;
    }
    return m_outlineCamera;
}

int VulkanWindow::cameraMarkerAt(const QPointF& localPos) const {
    // A camera is picked by its MARKER, as a light is (Scene::pickLight): the point it stands at,
    // within a finger's width on screen. The camera looked through draws no marker, nor does one
    // hidden in the Scene panel, and one that is not selectable there is passed over; of two under
    // the cursor the nearer to the eye wins.
    if (!m_renderer || width() <= 0 || height() <= 0) {
        return -1;
    }
    constexpr float kPickRadiusPx = 18.0f;
    const glm::mat4 viewProj = m_renderer->camera().viewProjection();
    const int       looked = viewCamera();
    const float     x = static_cast<float>(localPos.x());
    const float     y = static_cast<float>(localPos.y());
    int             best = -1;
    float           bestDepth = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < m_deferred.cameras.size(); ++i) {
        const SceneCamera& camera = m_deferred.cameras[i];
        if (static_cast<int>(i) == looked || slotHidden(m_deferred.collections, camera.outline, false) ||
            slotUnselectable(m_deferred.collections, camera.outline)) {
            continue;
        }
        const glm::vec4 clip = viewProj * glm::vec4(camera.position, 1.0f);
        if (clip.w <= 1.0e-5f) {
            continue; // behind the eye
        }
        const float dx = (clip.x / clip.w * 0.5f + 0.5f) * static_cast<float>(width()) - x;
        const float dy = (clip.y / clip.w * 0.5f + 0.5f) * static_cast<float>(height()) - y;
        if (dx * dx + dy * dy <= kPickRadiusPx * kPickRadiusPx && clip.w < bestDepth) {
            bestDepth = clip.w;
            best = static_cast<int>(i);
        }
    }
    return best;
}

void VulkanWindow::setOutlineCamera(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= m_deferred.cameras.size()) {
        index = -1;
    }
    if (index == m_outlineCamera) {
        return;
    }
    m_outlineCamera = index;
    ++m_camerasRevision; // (the markers and the Properties tab follow)
    syncCameraMarkers();
    requestUpdate();
}

int VulkanWindow::viewCamera() const {
    return (m_view.view == ViewPreset::Camera && m_view.camera >= 0 &&
            static_cast<std::size_t>(m_view.camera) < m_deferred.cameras.size())
               ? m_view.camera
               : -1;
}

void VulkanWindow::showCamera(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= m_deferred.cameras.size() || dragInFlight()) {
        return;
    }
    // The camera is SELECTED: no model and no light is any more (the Scene panel's selection).
    if (m_renderer && (scene().selectedLight() >= 0 || scene().selectedModelIndex() >= 0)) {
        closeSettlingEdits();
        scene().setSelectedLight(-1);
        scene().setSelectedModel(-1);
    }
    setOutlineCamera(index);
}

void VulkanWindow::syncCameraMarkers() {
    if (!m_renderer) {
        return;
    }
    const float              aspect = height() > 0 ? static_cast<float>(width()) / static_cast<float>(height()) : 1.5f;
    const int                looked = viewCamera();
    const int                shown = shownCamera();
    std::vector<CameraMarker> markers;
    for (std::size_t i = 0; i < m_deferred.cameras.size(); ++i) {
        if (static_cast<int>(i) == looked) {
            continue; // the camera looked through draws no marker of itself
        }
        const SceneCamera& camera = m_deferred.cameras[i];
        if (slotHidden(m_deferred.collections, camera.outline, false)) {
            continue; // hidden in the Scene panel (its own eye, or a collection's above it)
        }
        CameraMarker       marker;
        marker.position = camera.position;
        marker.forward = cameraDirection(camera);
        const float     yaw = glm::radians(camera.turnDeg);
        const glm::vec3 levelRight(std::cos(yaw), 0.0f, -std::sin(yaw));
        const glm::vec3 levelUp = glm::cross(levelRight, marker.forward);
        const float     roll = glm::radians(camera.rollDeg);
        marker.right = std::cos(roll) * levelRight - std::sin(roll) * levelUp; // (Camera::pan's own turn)
        marker.up = std::sin(roll) * levelRight + std::cos(roll) * levelUp;
        marker.tanHalfHeight = std::tan(verticalHalfFov(camera, aspect));
        marker.tanHalfWidth = marker.tanHalfHeight * aspect;
        marker.focusDistance = camera.focusDistance;
        marker.selected = static_cast<int>(i) == shown;
        // Its headlamp: lighting the scene when looked through (headlamp.h), set to light but not
        // lighting now, or off.
        marker.headlamp = headlampOf(camera, m_deferred.lighting, shownLights()).lit ? 1
                          : camera.headlampMode != HeadlampMode::Off                        ? 2
                                                                                            : 0;
        marker.depthOfField = camera.depthOfField;
        cameraDepthOfFieldLimits(camera, marker.dofNear, marker.dofFar);
        marker.orthographic = camera.projection == CameraProjection::Orthographic;
        markers.push_back(marker);
    }
    scene().setCameraMarkers(std::move(markers));
}

void VulkanWindow::applyCameras(std::vector<SceneCamera> cameras) {
    for (SceneCamera& camera : cameras) {
        camera = clampedCamera(camera);
        camera.outline = soundSlot(m_deferred.collections, camera.outline); // (see applyLights)
    }
    m_deferred.cameras = std::move(cameras);
    ++m_camerasRevision;
    if (static_cast<std::size_t>(std::max(m_outlineCamera, 0)) >= m_deferred.cameras.size()) {
        m_outlineCamera = -1; // (the selected camera is gone)
    }
    if (m_view.view == ViewPreset::Camera && viewCamera() < 0) {
        // The camera looked through is gone: back to Perspective, where it was left.
        m_view = ViewChoice{};
        m_cameraPivotOf = -1;
        applyView();
        announceView();
    } else if (viewCamera() >= 0) {
        applyView(); // (the camera looked through may be the one that changed)
    } else {
        syncCameraMarkers();
        pushLighting();
        requestUpdate();
    }
}

void VulkanWindow::placeCameraAtFraming(SceneCamera& camera, const Camera::Framing& framing, float viewHalfFov) const {
    // The subject at the framing's aim point keeps its size in the picture: seen through a lens
    // of another angle the camera stands further off (or nearer) by the ratio of the two half
    // angles' tangents — an orthographic view's extent follows the same rule (camera.h).
    const float aspect = height() > 0 ? static_cast<float>(width()) / static_cast<float>(height()) : 1.5f;
    float       distance = framing.distance;
    if (viewHalfFov > 0.0f) {
        distance *= std::tan(viewHalfFov) / std::max(std::tan(verticalHalfFov(camera, aspect)), 1.0e-4f);
    }
    distance = std::clamp(distance, kCameraFocusMin, kCameraFocusMax);
    const float cosPitch = std::cos(framing.pitch);
    camera.position = framing.target + distance * glm::vec3(cosPitch * std::sin(framing.yaw), std::sin(framing.pitch),
                                                             cosPitch * std::cos(framing.yaw));
    camera.turnDeg = wrappedDegrees(glm::degrees(framing.yaw));
    camera.tiltDeg = glm::degrees(framing.pitch);
    camera.rollDeg = wrappedDegrees(glm::degrees(framing.roll));
    camera.focusDistance = distance;
}

int VulkanWindow::addCamera() {
    if (dragInFlight()) {
        return -1; // (a posing drag owns the view until its release)
    }
    closeSettlingEdits();
    std::vector<SceneCamera> list = m_deferred.cameras;
    SceneCamera              camera;
    if (const int looked = viewCamera(); looked >= 0) {
        camera = list[static_cast<std::size_t>(looked)]; // a copy of the camera looked through
    } else if (m_renderer) {
        // Where the view stands, seeing what it sees (see placeCameraAtFraming).
        const Camera& view = m_renderer->camera();
        placeCameraAtFraming(camera, view.framing(), 0.5f * view.fovY());
    }
    camera.name = nextCameraName(list);
    // The Scene panel: after what its collection holds (a copy stays in its camera's collection), shown.
    camera.outline.hiddenViewport = false;
    camera.outline.hiddenRender = false;
    camera.outline.order = nextOutlineOrder(camera.outline.collection);
    const std::vector<SceneCamera> before = list;
    const int                      shownBefore = shownCamera();
    const int                      lookedBefore = viewCamera();
    list.push_back(clampedCamera(camera));
    const int index = static_cast<int>(list.size()) - 1;
    m_deferred.cameras = std::move(list);
    ++m_camerasRevision;
    pushCameraUndo(before);
    m_undoStack.back().cameraShown = shownBefore;
    m_undoStack.back().cameraLooked = lookedBefore;
    enterView(ViewChoice{ViewPreset::Camera, index}); // the viewport looks through it …
    showCamera(index);                                // … and it is selected: the Properties tab shows it
    return index;
}

void VulkanWindow::removeCamera(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= m_deferred.cameras.size() || dragInFlight()) {
        return;
    }
    closeSettlingEdits();
    const std::vector<SceneCamera> before = m_deferred.cameras;
    const int                      shownBefore = shownCamera();
    const int                      lookedBefore = viewCamera();
    std::vector<SceneCamera>       list = before;
    list.erase(list.begin() + index);
    // The cameras after it move up one place: the selection and the viewport follow theirs.
    if (m_outlineCamera == index) {
        m_outlineCamera = -1;
    } else if (m_outlineCamera > index) {
        --m_outlineCamera;
    }
    if (m_view.view == ViewPreset::Camera) {
        if (m_view.camera == index) {
            m_view.camera = -1; // (applyCameras returns the viewport to Perspective)
        } else if (m_view.camera > index) {
            --m_view.camera;
            m_announcedView = ViewChoice{ViewPreset::Camera, -2}; // (the picker's entry moved: said again)
            if (m_cameraPivotOf > index) {
                --m_cameraPivotOf;
            }
        }
    }
    applyCameras(std::move(list));
    announceView();
    pushCameraUndo(before);
    m_undoStack.back().cameraShown = shownBefore;
    m_undoStack.back().cameraLooked = lookedBefore;
}

bool VulkanWindow::beginCameraEdit() {
    if (dragInFlight()) {
        return false;
    }
    if (m_cameraEdit) {
        return true;
    }
    closeSettlingEdits();
    m_cameraEdit = true;
    m_preEditCameras = m_deferred.cameras;
    return true;
}

void VulkanWindow::setCamera(int index, const SceneCamera& camera) {
    if (index < 0 || static_cast<std::size_t>(index) >= m_deferred.cameras.size()) {
        return;
    }
    if (!m_cameraEdit && !beginCameraEdit()) {
        return;
    }
    const SceneCamera& was = m_deferred.cameras[static_cast<std::size_t>(index)];
    SceneCamera        set = clampedCamera(camera);
    set.outline = was.outline; // (its place in the Scene panel is the outline's to change: see setLight)
    if (was == set) {
        return;
    }
    if (index == m_cameraPivotOf && (was.position != set.position || was.turnDeg != set.turnDeg || was.tiltDeg != set.tiltDeg)) {
        m_cameraPivotOf = -1; // moved by its numbers: the orbit's pivot is at its focus distance again
    }
    std::vector<SceneCamera> list = m_deferred.cameras;
    list[static_cast<std::size_t>(index)] = set;
    applyCameras(std::move(list));
}

void VulkanWindow::endCameraEdit() {
    if (m_cameraNavTimer != nullptr) {
        m_cameraNavTimer->stop();
    }
    if (!m_cameraEdit) {
        return;
    }
    m_cameraEdit = false;
    if (m_preEditCameras != m_deferred.cameras) {
        pushCameraUndo(m_preEditCameras);
    }
    m_preEditCameras.clear();
}

void VulkanWindow::cameraNavigated() {
    const int index = viewCamera();
    if (index < 0 || !m_renderer) {
        return;
    }
    const Camera& view = m_renderer->camera();
    SceneCamera   camera = m_deferred.cameras[static_cast<std::size_t>(index)];
    camera.position = view.position();
    camera.turnDeg = wrappedDegrees(glm::degrees(view.yaw()));
    camera.tiltDeg = glm::degrees(view.pitch());
    camera.rollDeg = wrappedDegrees(glm::degrees(view.rollAngle()));
    m_cameraPivot = view.distance(); // the orbit goes on turning about the point it turned about
    m_cameraPivotOf = index;
    if (camera.projection == CameraProjection::Orthographic) {
        // An orthographic camera's picture is as wide as its lens sees AT ITS FOCUS DISTANCE, and
        // the orbit's distance is that zoom: the wheel, through such a camera, changes the focus
        // distance (and with it what the picture holds), as it zooms a flat view.
        camera.focusDistance = view.distance();
        Camera::Aperture aperture = view.aperture();
        aperture.focusDistance = std::clamp(view.distance(), kCameraFocusMin, kCameraFocusMax);
        m_renderer->camera().setAperture(aperture);
    }
    camera = clampedCamera(camera);
    if (camera == m_deferred.cameras[static_cast<std::size_t>(index)]) {
        return;
    }
    // The bracket is opened as it stands — no closeSettlingEdits: a pan with the middle button
    // during a posing drag must not end the drag — and closed by the timer.
    if (!m_cameraEdit) {
        m_cameraEdit = true;
        m_preEditCameras = m_deferred.cameras;
    }
    // (Set in place, not through applyCameras: the renderer's camera already stands there, and
    // putting the rounded numbers back on it would nudge the view under the user's hand.)
    m_deferred.cameras[static_cast<std::size_t>(index)] = camera;
    ++m_camerasRevision;
    markProjectDirty(); // a camera is part of the document
    if (m_cameraNavTimer == nullptr) {
        m_cameraNavTimer = new QTimer(this);
        m_cameraNavTimer->setSingleShot(true);
        connect(m_cameraNavTimer, &QTimer::timeout, this, [this]() { endCameraEdit(); });
    }
    m_cameraNavTimer->start(kNavigationSettleMs);
}

int VulkanWindow::modelOrdinalOf(int sceneIndex) const {
    if (!m_renderer || scene().modelOrNull(sceneIndex) == nullptr || scene().modelAt(static_cast<std::size_t>(sceneIndex))->isAttached()) {
        return -1;
    }
    int ordinal = 0;
    for (int i = 0; i < sceneIndex; ++i) {
        const Model* model = scene().modelAt(static_cast<std::size_t>(i));
        ordinal += model != nullptr && !model->isAttached() ? 1 : 0;
    }
    return ordinal;
}

int VulkanWindow::modelAtOrdinal(int ordinal) const {
    if (!m_renderer || ordinal < 0) {
        return -1;
    }
    int seen = 0;
    for (std::size_t i = 0; i < scene().modelCount(); ++i) {
        const Model* model = scene().modelAt(i);
        if (model == nullptr || model->isAttached()) {
            continue;
        }
        if (seen++ == ordinal) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

namespace {

/// The middle of @p model as Aim at Subject reads a subject: half way across its box as posed, a
/// little above its centre (a face, not a navel). False for a model with nothing to bound.
bool modelMiddle(const Model& model, glm::vec3& out) {
    glm::vec3 lo;
    glm::vec3 hi;
    if (!model.posedBounds(lo, hi)) {
        return false;
    }
    out = glm::vec3(0.5f * (lo.x + hi.x), lo.y + 0.72f * (hi.y - lo.y), 0.5f * (lo.z + hi.z));
    return true;
}

} // namespace

glm::vec3 VulkanWindow::cameraAimTargetNow(const SceneCamera& camera) const {
    if (m_renderer && camera.aimModel >= 0) {
        const Model* model = scene().modelOrNull(modelAtOrdinal(camera.aimModel));
        if (model != nullptr) {
            if (!camera.aimJoint.empty()) {
                const int bone = model->armature().boneIndex(camera.aimJoint);
                if (bone >= 0 && static_cast<std::size_t>(bone) < model->boneCount()) {
                    return model->boneWorldPosition(static_cast<std::size_t>(bone));
                }
            }
            glm::vec3 middle;
            if (modelMiddle(*model, middle)) {
                return middle;
            }
        }
    }
    return camera.aimPoint;
}

void VulkanWindow::recordCameraAimTarget(SceneCamera& camera) const {
    camera.aimModel = -1;
    camera.aimJoint.clear();
    camera.aimPoint = lightAimPoint();
    if (!m_renderer) {
        return;
    }
    // THE JOINT SELECTED on the figure being posed — her middle with none selected. (A static
    // model selected is no figure: the scene's middle, as before.)
    const int    figureIndex = scene().activeFigureIndex();
    const Model* figure = scene().modelOrNull(figureIndex);
    if (figure == nullptr) {
        return;
    }
    camera.aimModel = modelOrdinalOf(figureIndex);
    const int bone = figure->selectedBone();
    if (bone >= 0 && static_cast<std::size_t>(bone) < figure->boneCount()) {
        camera.aimJoint = figure->armature().boneName(static_cast<std::size_t>(bone));
        camera.aimPoint = figure->boneWorldPosition(static_cast<std::size_t>(bone));
    } else {
        modelMiddle(*figure, camera.aimPoint);
    }
}

void VulkanWindow::aimCameraAtSubject(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= m_deferred.cameras.size()) {
        return;
    }
    SceneCamera camera = m_deferred.cameras[static_cast<std::size_t>(index)];
    recordCameraAimTarget(camera);
    aimCameraAt(camera, cameraAimTargetNow(camera));
    const bool opened = !m_cameraEdit;
    setCamera(index, camera);
    if (opened) {
        endCameraEdit();
    }
}

void VulkanWindow::setCameraKeepAimed(int index, bool on) {
    if (index < 0 || static_cast<std::size_t>(index) >= m_deferred.cameras.size()) {
        return;
    }
    SceneCamera camera = m_deferred.cameras[static_cast<std::size_t>(index)];
    if (camera.keepAimed == on) {
        return;
    }
    camera.keepAimed = on;
    if (on) {
        // Switched on, it is aimed at once — at what Aim at Subject would aim it at now.
        recordCameraAimTarget(camera);
        aimCameraAt(camera, cameraAimTargetNow(camera));
    }
    const bool opened = !m_cameraEdit;
    setCamera(index, camera);
    if (opened) {
        endCameraEdit();
    }
}

void VulkanWindow::syncKeptAims() {
    if (!m_renderer) {
        return;
    }
    const int looked = viewCamera();
    bool      changed = false;
    bool      lookedChanged = false;
    for (std::size_t i = 0; i < m_deferred.cameras.size(); ++i) {
        SceneCamera& camera = m_deferred.cameras[i];
        if (!camera.keepAimed) {
            continue;
        }
        const glm::vec3 target = cameraAimTargetNow(camera);
        SceneCamera     aimed = camera;
        aimCameraAt(aimed, target);
        // (A tolerance, not equality: the camera looked through comes back from the orbit's
        // angles each navigation, a rounding away from what the aim gives — equality would
        // re-aim, and ask for a frame, at every frame.)
        const auto apart = [](float a, float b, float within) { return std::abs(a - b) > within; };
        if (!apart(aimed.turnDeg, camera.turnDeg, 1.0e-3f) && !apart(aimed.tiltDeg, camera.tiltDeg, 1.0e-3f) &&
            !apart(aimed.focusDistance, camera.focusDistance, 1.0e-4f)) {
            continue;
        }
        aimed.aimPoint = target; // (its last known place: where it stays aimed if its model goes)
        camera = clampedCamera(aimed);
        changed = true;
        if (static_cast<int>(i) == looked) {
            lookedChanged = true;
            // The orbit turns about what it is aimed at: a navigation through it goes round the joint.
            m_cameraPivot = camera.focusDistance;
            m_cameraPivotOf = looked;
        }
    }
    if (!changed) {
        return;
    }
    ++m_camerasRevision;
    if (lookedChanged) {
        applyView(); // (the view goes with the camera looked through; the markers follow there)
    } else {
        syncCameraMarkers();
    }
}

void VulkanWindow::focusCameraOnSubject(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= m_deferred.cameras.size()) {
        return;
    }
    SceneCamera camera = m_deferred.cameras[static_cast<std::size_t>(index)];
    // The focus PLANE is square to the view: the subject's distance along the line of sight (a
    // subject behind the camera: its plain distance).
    const glm::vec3 toSubject = lightAimPoint() - camera.position;
    const float     along = glm::dot(toSubject, cameraDirection(camera));
    camera.focusDistance = along > kCameraFocusMin ? along : glm::length(toSubject);
    const bool opened = !m_cameraEdit;
    setCamera(index, camera);
    if (opened) {
        endCameraEdit();
    }
}

void VulkanWindow::pushCameraUndo(const std::vector<SceneCamera>& before) {
    UndoEntry entry;
    entry.kind = UndoEntry::Kind::Cameras;
    entry.cameras = before;
    entry.cameraShown = shownCamera();
    entry.cameraLooked = viewCamera();
    m_undoStack.push_back(std::move(entry));
    m_redoStack.clear();
    markProjectDirty(); // the cameras are part of the document
}

void VulkanWindow::notifyCameras() {
    const bool ownLight = sceneHasOwnLight();
    if (m_camerasRevision != m_announcedCamerasRevision || ownLight != m_announcedOwnLight) {
        m_announcedCamerasRevision = m_camerasRevision;
        m_announcedOwnLight = ownLight;
        emit camerasChanged();
    }
}

bool VulkanWindow::sceneHasOwnLight() const {
    return pose::sceneHasOwnLight(m_deferred.lighting, shownLights()); // (a light hidden in the viewport lights nothing there)
}

// ---------------------------------------------------------------------------------------------
// The scripted test's side (POSESTUDIO_IK_SCRIPT; tools/ikscripts/README.md)
// ---------------------------------------------------------------------------------------------

namespace {

/// A camera's number by its script name, in the Properties tab's units (centimetres for a place,
/// degrees, millimetres for the lens, metres for focus and clip, kelvin, percent for a shift, a
/// tint and every lens effect). False for a name that is none.
bool cameraNumber(SceneCamera& camera, const QString& field, float*& value, float& scale) {
    scale = 1.0f;
    const QString f = field.toLower();
    if (f == QLatin1String("x")) {
        value = &camera.position.x;
        scale = 100.0f;
    } else if (f == QLatin1String("y")) {
        value = &camera.position.y;
        scale = 100.0f;
    } else if (f == QLatin1String("z")) {
        value = &camera.position.z;
        scale = 100.0f;
    } else if (f == QLatin1String("turn")) {
        value = &camera.turnDeg;
    } else if (f == QLatin1String("tilt")) {
        value = &camera.tiltDeg;
    } else if (f == QLatin1String("roll")) {
        value = &camera.rollDeg;
    } else if (f == QLatin1String("focal")) {
        value = &camera.focalLengthMm;
    } else if (f == QLatin1String("sensor")) {
        value = &camera.sensorWidthMm;
    } else if (f == QLatin1String("shiftx")) {
        value = &camera.shiftX;
        scale = 100.0f;
    } else if (f == QLatin1String("shifty")) {
        value = &camera.shiftY;
        scale = 100.0f;
    } else if (f == QLatin1String("near")) {
        value = &camera.clipNear;
    } else if (f == QLatin1String("far")) {
        value = &camera.clipFar;
    } else if (f == QLatin1String("fstop")) {
        value = &camera.fStop;
    } else if (f == QLatin1String("focus")) {
        value = &camera.focusDistance;
    } else if (f == QLatin1String("bladerotation")) {
        value = &camera.bladeRotationDeg;
    } else if (f == QLatin1String("anamorphic")) {
        value = &camera.anamorphic;
    } else if (f == QLatin1String("shutter")) {
        value = &camera.shutterSpeed;
    } else if (f == QLatin1String("iso")) {
        value = &camera.iso;
    } else if (f == QLatin1String("compensation")) {
        value = &camera.exposureCompensation;
    } else if (f == QLatin1String("curvature")) {
        value = &camera.bladeCurvature;
        scale = 100.0f;
    } else if (f == QLatin1String("temperature")) {
        value = &camera.temperatureK;
    } else if (f == QLatin1String("tint")) {
        value = &camera.tint;
        scale = 100.0f;
    } else if (f == QLatin1String("headlamptemperature")) {
        value = &camera.headlampTemperatureK;
    } else if (f == QLatin1String("headlampintensity")) {
        value = &camera.headlampIntensity;
    } else if (f == QLatin1String("headlampspecular")) {
        value = &camera.headlampSpecular; // (0..1, as the tab shows it)
    } else if (f == QLatin1String("headlampshadow")) {
        value = &camera.headlampShadow;
        scale = 100.0f;
    } else {
        return false;
    }
    return true;
}

/// A view by its key (viewpreset.h's: "perspective", "top" …); false for a word that is none.
bool viewOfKey(const QString& word, ViewPreset& view) {
    const QString key = word.toLower();
    for (int slot = 0; slot < kViewSlotCount; ++slot) {
        if (key == QLatin1String(kViewKeys[slot])) {
            view = static_cast<ViewPreset>(slot);
            return true;
        }
    }
    return false;
}

} // namespace

void VulkanWindow::scriptCamera(const QStringList& w) {
    const auto note = [](const QString& text) { scriptdetail::say("[ikscript]   camera: %s\n", qPrintable(text)); };
    const QString verb = w[1].toLower();
    if (verb == QLatin1String("add")) {
        addCamera();
        return;
    }
    const auto indexOf = [&](int word) { return w.value(word).toInt(); };
    const auto valid = [&](int index) {
        if (index < 0 || static_cast<std::size_t>(index) >= m_deferred.cameras.size()) {
            note(QStringLiteral("no camera %1").arg(index));
            return false;
        }
        return true;
    };
    if (verb == QLatin1String("remove")) {
        if (valid(indexOf(2))) {
            removeCamera(indexOf(2));
        }
    } else if (verb == QLatin1String("show")) {
        if (valid(indexOf(2))) {
            showCamera(indexOf(2));
        }
    } else if (verb == QLatin1String("look")) {
        if (valid(indexOf(2))) {
            selectView(ViewPreset::Camera, indexOf(2));
        }
    } else if (verb == QLatin1String("aim")) {
        if (valid(indexOf(2))) {
            aimCameraAtSubject(indexOf(2));
        }
    } else if (verb == QLatin1String("focus")) {
        if (valid(indexOf(2))) {
            focusCameraOnSubject(indexOf(2));
        }
    } else if (verb == QLatin1String("settle")) {
        endCameraEdit(); // (what the navigation's timer does: the stretch of navigating is one entry)
    } else if (w.size() >= 4 && w[2].toLower() == QLatin1String("keepaimed")) {
        // camera <n> keepaimed <0|1>: the tab's Keep Aimed box (switched on, aimed at once).
        if (valid(indexOf(1))) {
            setCameraKeepAimed(indexOf(1), w[3].toInt() != 0);
        }
    } else {
        // camera <n> <field> <value> | camera <n> name <text> | camera <n> dof <0|1> |
        // camera <n> blades <count> | camera <n> fov <degrees> |
        // camera <n> projection <perspective|orthographic|fisheye> |
        // camera <n> exposuremode <manual|automatic|aperturepriority> |
        // camera <n> headlamp <auto|on|off|n> | camera <n> headlampcolor <r g b> (linear) |
        // camera <n> headlampcel <0|1>
        bool      isIndex = false;
        const int index = w[1].toInt(&isIndex);
        if (!isIndex || !valid(index) || w.size() < 4) {
            note(QStringLiteral("unknown command"));
            return;
        }
        SceneCamera   camera = m_deferred.cameras[static_cast<std::size_t>(index)];
        const QString field = w[2].toLower();
        float*        value = nullptr;
        float         scale = 1.0f;
        if (field == QLatin1String("name")) {
            camera.name = QStringList(w.mid(3)).join(QLatin1Char(' ')).toStdString();
        } else if (field == QLatin1String("dof")) {
            camera.depthOfField = w[3].toInt() != 0;
        } else if (field == QLatin1String("headlampcel")) {
            camera.headlampCel = w[3].toInt() != 0;
        } else if (field == QLatin1String("headlampcolor")) {
            if (w.size() < 6) {
                note(QStringLiteral("headlampcolor wants r g b"));
                return;
            }
            camera.headlampColor = glm::vec3(w[3].toFloat(), w[4].toFloat(), w[5].toFloat());
        } else if (field == QLatin1String("headlamp")) {
            // By its key (automatic / on / off, or `auto`) or its number.
            bool isNumber = false;
            int  choice = w[3].toInt(&isNumber);
            if (!isNumber) {
                choice = w[3].compare(QLatin1String("auto"), Qt::CaseInsensitive) == 0 ? 0 : -1;
                for (int i = 0; i < kHeadlampModeCount; ++i) {
                    if (w[3].compare(QLatin1String(kHeadlampModeKeys[i]), Qt::CaseInsensitive) == 0) {
                        choice = i;
                    }
                }
            }
            if (choice < 0 || choice >= kHeadlampModeCount) {
                note(QStringLiteral("unknown headlamp mode '%1'").arg(w[3]));
                return;
            }
            camera.headlampMode = static_cast<HeadlampMode>(choice);
        } else if (field == QLatin1String("projection") || field == QLatin1String("exposuremode")) {
            // By its key (a project file's, any case) or its number.
            const bool         projection = field == QLatin1String("projection");
            const char* const* keys = projection ? kCameraProjectionKeys : kCameraExposureKeys;
            const int          count = projection ? kCameraProjectionCount : kCameraExposureCount;
            bool               isNumber = false;
            int                choice = w[3].toInt(&isNumber);
            if (!isNumber) {
                choice = -1;
                for (int i = 0; i < count; ++i) {
                    if (w[3].compare(QLatin1String(keys[i]), Qt::CaseInsensitive) == 0) {
                        choice = i;
                    }
                }
            }
            if (choice < 0 || choice >= count) {
                note(QStringLiteral("unknown %1 '%2'").arg(field, w[3]));
                return;
            }
            if (projection) {
                camera.projection = static_cast<CameraProjection>(choice);
            } else {
                camera.exposureMode = static_cast<CameraExposure>(choice);
            }
        } else if (field == QLatin1String("blades")) {
            camera.blades = w[3].toInt();
        } else if (field == QLatin1String("fov")) {
            camera.focalLengthMm = cameraFocalLengthFor(glm::radians(w[3].toFloat()), camera.sensorWidthMm, camera.projection);
        } else if (cameraNumber(camera, field, value, scale)) {
            *value = w[3].toFloat() / scale;
        } else {
            note(QStringLiteral("unknown field '%1'").arg(w[2]));
            return;
        }
        if (beginCameraEdit()) {
            setCamera(index, camera);
            endCameraEdit();
        }
    }
}

void VulkanWindow::scriptView(const QStringList& w) {
    const auto    note = [](const QString& text) { scriptdetail::say("[ikscript]   view: %s\n", qPrintable(text)); };
    const QString cmd = w[0].toLower();
    if (!m_renderer) {
        return;
    }
    Camera& camera = m_renderer->camera();
    if (cmd == QLatin1String("view")) {
        // view <home | front | back | left | right | top | bottom>: THE TESTS' OWN WAY INTO A VIEW,
        // as it always was — `home` is Perspective at its default, and an axis view is entered
        // KEEPING where the view before it looked and how close (unrolled). A user's pick of a
        // view puts back what that view remembers instead: `viewpick`.
        const QString v = w.value(1).toLower();
        ViewPreset    view = ViewPreset::Perspective;
        if (v == QLatin1String("home")) {
            const Camera::Framing home = Camera::defaultFraming();
            enterView(ViewChoice{ViewPreset::Perspective, -1}, &home);
        } else if (viewOfKey(v, view) && viewIsFlat(view)) {
            Camera::Framing       carried = camera.framing();
            const Camera::Framing axis = defaultViewFraming(view);
            carried.yaw = axis.yaw;
            carried.pitch = axis.pitch;
            carried.roll = 0.0f;
            enterView(ViewChoice{view, -1}, &carried);
        } else {
            ++m_script->failures; // (it used to read as the front view, and the script went on in it)
            scriptdetail::say("[ikscript]   FAILED: view: unknown view '%s' (home | front | back | left | right | top | bottom)\n",
                              qPrintable(w.value(1)));
        }
    } else if (cmd == QLatin1String("orbit")) {
        // orbit <yawDeg> <pitchDeg>: the tests' orbit, as it always was — out of a flat view it
        // goes to Perspective first, KEEPING where the flat view looked (a user's drag in a flat
        // view does nothing: a flat view is only slid and zoomed).
        if (viewIsFlat(m_view.view)) {
            const Camera::Framing carried = camera.framing();
            enterView(ViewChoice{ViewPreset::Perspective, -1}, &carried);
        }
        camera.orbit(glm::radians(w.value(1).toFloat()), glm::radians(w.value(2).toFloat())); // (degrees in, radians to the camera)
        viewNavigated();
        requestUpdate();
    } else if (cmd == QLatin1String("viewpick")) {
        // viewpick <perspective | top | bottom | front | back | left | right> | viewpick camera <n>:
        // what the View picker does — the view entered as it was left.
        ViewPreset view = ViewPreset::Perspective;
        if (w.value(1).toLower() == QLatin1String("camera")) {
            const int index = w.value(2).toInt();
            if (index < 0 || static_cast<std::size_t>(index) >= m_deferred.cameras.size()) {
                ++m_script->failures;
                scriptdetail::say("[ikscript]   FAILED: viewpick: no camera %d\n", index);
            } else {
                selectView(ViewPreset::Camera, index);
            }
        } else if (viewOfKey(w.value(1), view)) {
            selectView(view);
        } else {
            ++m_script->failures;
            scriptdetail::say("[ikscript]   FAILED: viewpick: unknown view '%s'\n", qPrintable(w.value(1)));
        }
    } else if (cmd == QLatin1String("viewhome")) {
        resetView(); // the Home button
    } else if (cmd == QLatin1String("viewflip")) {
        flipView();
    } else if (cmd == QLatin1String("viewdrag")) {
        // viewdrag <x%> <y%> <dx%> <dy%> [middle]: a real drag of the mouse — a press at that point
        // of the view (choose one on nothing: a press on a joint poses), eight moves, the release
        // — through the window's own handlers: an orbit in Perspective or through a camera, a
        // flat view nothing (it does not turn); with `middle`, a pan.
        const Qt::MouseButton button = w.value(5).toLower() == QLatin1String("middle") ? Qt::MiddleButton : Qt::LeftButton;
        const QPointF         from(w.value(1).toDouble() * 0.01 * width(), w.value(2).toDouble() * 0.01 * height());
        const QPointF         to = from + QPointF(w.value(3).toDouble() * 0.01 * width(), w.value(4).toDouble() * 0.01 * height());
        QMouseEvent           down(QEvent::MouseButtonPress, from, mapToGlobal(from), button, button, Qt::NoModifier);
        mousePressEvent(&down);
        for (int step = 1; step <= 8; ++step) {
            const QPointF at = from + (to - from) * (step / 8.0);
            QMouseEvent   move(QEvent::MouseMove, at, mapToGlobal(at), button, button, Qt::NoModifier);
            mouseMoveEvent(&move);
        }
        QMouseEvent up(QEvent::MouseButtonRelease, to, mapToGlobal(to), button, Qt::NoButton, Qt::NoModifier);
        mouseReleaseEvent(&up);
        requestUpdate();
    } else if (cmd == QLatin1String("viewwheel")) {
        // viewwheel <notches>: the wheel over the middle of the view (a dolly; an orthographic zoom).
        const QPointF at(0.5 * width(), 0.5 * height());
        QWheelEvent   wheel(at, mapToGlobal(at), QPoint(), QPoint(0, static_cast<int>(std::lround(w.value(1).toDouble() * 120.0))),
                            Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        wheelEvent(&wheel);
    } else {
        note(QStringLiteral("unknown command"));
    }
}

bool VulkanWindow::scriptCameraMetric(const QString& name, double& value) const {
    const QString n = name.toLower();
    if (n == QLatin1String("cameras")) {
        value = static_cast<double>(m_deferred.cameras.size());
        return true;
    }
    if (n == QLatin1String("camerashown")) {
        value = shownCamera();
        return true;
    }
    if (n == QLatin1String("cameraview")) {
        value = viewCamera();
        return true;
    }
    if (n == QLatin1String("view")) {
        value = static_cast<int>(m_view.view); // 0 perspective, 1 top … 6 right, 7 a camera
        return true;
    }
    if (n.startsWith(QLatin1String("view."))) {
        if (!m_renderer) {
            return false;
        }
        // What the viewport's camera is doing now, whatever view it shows.
        const Camera& camera = m_renderer->camera();
        const QString q = n.mid(5);
        if (q == QLatin1String("yaw")) {
            value = wrappedDegrees(glm::degrees(camera.yaw()));
        } else if (q == QLatin1String("pitch")) {
            value = glm::degrees(camera.pitch());
        } else if (q == QLatin1String("roll")) {
            value = glm::degrees(camera.rollAngle());
        } else if (q == QLatin1String("distance")) {
            value = camera.distance();
        } else if (q == QLatin1String("ortho")) {
            value = camera.orthographic() ? 1.0 : 0.0;
        } else if (q == QLatin1String("x") || q == QLatin1String("y") || q == QLatin1String("z")) {
            const glm::vec3 t = camera.target();
            value = q == QLatin1String("x") ? t.x : q == QLatin1String("y") ? t.y : t.z;
        } else if (q == QLatin1String("eyex") || q == QLatin1String("eyey") || q == QLatin1String("eyez")) {
            const glm::vec3 e = camera.position();
            value = q == QLatin1String("eyex") ? e.x : q == QLatin1String("eyey") ? e.y : e.z;
        } else if (q == QLatin1String("fov")) {
            value = glm::degrees(camera.fovY()); // the vertical field of view, for the viewport as it is sized
        } else if (q == QLatin1String("aperture")) {
            value = camera.aperture().radius * 1000.0; // millimetres; 0 = no depth of field
        } else if (q == QLatin1String("exposure")) {
            value = viewLighting().exposure; // the Exposure dial as this view exposes it
        } else if (q == QLatin1String("blades")) {
            value = camera.aperture().blades; // the opening's sides as a render is handed them (0 = round)
        } else if (q == QLatin1String("look")) {
            value = m_renderer->cameraLook().any() ? 1.0 : 0.0; // whether the picture wears a camera's look
        } else if (q == QLatin1String("warps")) {
            value = m_renderer->cameraLook().warps() ? 1.0 : 0.0;
        } else if (q == QLatin1String("headlamp")) {
            value = scene().headlamp().lit ? 1.0 : 0.0; // whether a camera's headlamp lights the scene now
        } else if (q == QLatin1String("headlampcel")) {
            value = scene().headlamp().lit && scene().headlamp().cel ? 1.0 : 0.0;
        } else {
            return false;
        }
        return true;
    }
    // camera.<n>.<field>
    const QStringList parts = n.split(QLatin1Char('.'));
    if (parts.size() != 3 || parts[0] != QLatin1String("camera")) {
        return false;
    }
    bool      ok = false;
    const int index = parts[1].toInt(&ok);
    if (!ok || index < 0 || static_cast<std::size_t>(index) >= m_deferred.cameras.size()) {
        return false;
    }
    SceneCamera camera = m_deferred.cameras[static_cast<std::size_t>(index)];
    float*      number = nullptr;
    float       scale = 1.0f;
    if (parts[2] == QLatin1String("dof")) {
        value = camera.depthOfField ? 1.0 : 0.0;
    } else if (parts[2] == QLatin1String("keepaimed")) {
        value = camera.keepAimed ? 1.0 : 0.0;
    } else if (parts[2] == QLatin1String("bulb")) {
        // Its marker's bulb, as syncCameraMarkers draws it: 0 none, 1 lit, 2 on but not lighting.
        value = headlampOf(camera, m_deferred.lighting, shownLights()).lit ? 1.0
                : camera.headlampMode != HeadlampMode::Off                        ? 2.0
                                                                                  : 0.0;
    } else if (parts[2] == QLatin1String("aimmodel")) {
        value = camera.aimModel; // the target's place among the models attached to none; -1 = a point
    } else if (parts[2] == QLatin1String("aimerror")) {
        // The degrees between where the camera points and its aim target as that stands now.
        const glm::vec3 to = cameraAimTargetNow(camera) - camera.position;
        const float     length = glm::length(to);
        value = length < 1.0e-5f ? 0.0
                                 : glm::degrees(std::acos(glm::clamp(glm::dot(cameraDirection(camera), to / length), -1.0f, 1.0f)));
    } else if (parts[2] == QLatin1String("dofnear") || parts[2] == QLatin1String("doffar")) {
        float nearLimit = 0.0f;
        float farLimit = 0.0f;
        cameraDepthOfFieldLimits(camera, nearLimit, farLimit);
        value = parts[2] == QLatin1String("dofnear") ? nearLimit : farLimit; // metres; far 0 = infinity
    } else if (parts[2] == QLatin1String("projection")) {
        value = static_cast<int>(camera.projection); // 0 perspective, 1 orthographic, 2 fisheye
    } else if (parts[2] == QLatin1String("exposuremode")) {
        value = static_cast<int>(camera.exposureMode); // 0 manual, 1 automatic, 2 aperture priority
    } else if (parts[2] == QLatin1String("headlamp")) {
        value = static_cast<int>(camera.headlampMode); // 0 automatic, 1 on, 2 off
    } else if (parts[2] == QLatin1String("headlampcel")) {
        value = camera.headlampCel ? 1.0 : 0.0;
    } else if (parts[2] == QLatin1String("headlampr") || parts[2] == QLatin1String("headlampg") ||
               parts[2] == QLatin1String("headlampb")) {
        const int channel = parts[2] == QLatin1String("headlampr") ? 0 : parts[2] == QLatin1String("headlampg") ? 1 : 2;
        value = camera.headlampColor[channel]; // linear
    } else if (parts[2] == QLatin1String("autoshutter")) {
        value = cameraAutoShutter(camera); // the shutter the camera takes, as 1 / seconds
    } else if (parts[2] == QLatin1String("blades")) {
        value = camera.blades;
    } else if (parts[2] == QLatin1String("fov")) {
        value = glm::degrees(cameraFieldOfView(camera));
    } else if (parts[2] == QLatin1String("number")) {
        // The number in its default name ("Camera 3" → 3; 0 for a name that is none): what the
        // tests read the naming rule off.
        const QString text = QString::fromStdString(camera.name);
        value = text.startsWith(QLatin1String("Camera ")) ? text.mid(7).toInt() : 0;
    } else if (cameraNumber(camera, parts[2], number, scale)) {
        value = static_cast<double>(*number) * scale;
    } else {
        return false;
    }
    return true;
}

} // namespace pose
