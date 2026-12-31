// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_camera.cpp
 * @brief VulkanWindow's VIEWS: which view the viewport looks through, what each view remembers,
 *        the Home button, the view hotkeys, and the world→screen projection.
 *
 * One of the translation units of VulkanWindow — see vulkanwindow.h for the map. The camera
 * itself (scene/camera.h) is pure GLM and knows one framing and one projection; this file is
 * what makes VIEWS of it.
 *
 * THE VIEWS (viewpreset.h): Perspective, the six flat views (Top, Bottom, Front, Back, Left,
 * Right — orthographic drawings), and one per scene camera (vulkanwindow_cameras.cpp).
 *
 * EACH VIEW REMEMBERS WHERE IT STANDS. While a view is shown the renderer's camera IS its
 * framing; on the way out the framing is kept (storeViewFraming → m_viewFramings), and on the
 * way back in it is put on the camera again (applyView). So Perspective comes back as it was
 * left, and so does every flat view — its pan and its zoom. A scene camera's framing is the
 * camera object itself.
 *
 * A FLAT VIEW DOES NOT TURN. The six flat views are drawings seen square on along their axis:
 * they are slid (the middle button) and zoomed (the wheel), and a left-drag in one does nothing
 * (vulkanwindow_input.cpp). Their direction is always their axis — applyView puts it back — so
 * nothing the user does in a flat view makes it a perspective view or turns it. Perspective is
 * entered by choosing it.
 *
 * HOME (resetView) returns the view it is pressed in to that view's default — never another
 * view.
 */

#include "vulkanwindow.h"

#include "rendering/vulkanrenderer.h"
#include "scene/scene.h"

#include "constants.h"
#include "preferencesmanager.h"

#include <QKeyEvent>

#include <algorithm>
#include <cmath>

namespace pose {

namespace {

/// The flat view a Camera axis names, and back.
ViewPreset presetOfAxis(AxisView axis) {
    switch (axis) {
    case AxisView::Front:  return ViewPreset::Front;
    case AxisView::Back:   return ViewPreset::Back;
    case AxisView::Right:  return ViewPreset::Right;
    case AxisView::Left:   return ViewPreset::Left;
    case AxisView::Top:    return ViewPreset::Top;
    case AxisView::Bottom: return ViewPreset::Bottom;
    }
    return ViewPreset::Front;
}

AxisView axisOfPreset(ViewPreset view) {
    switch (view) {
    case ViewPreset::Back:   return AxisView::Back;
    case ViewPreset::Right:  return AxisView::Right;
    case ViewPreset::Left:   return AxisView::Left;
    case ViewPreset::Top:    return AxisView::Top;
    case ViewPreset::Bottom: return AxisView::Bottom;
    default:                 return AxisView::Front;
    }
}

} // namespace

Camera::Framing VulkanWindow::defaultViewFraming(ViewPreset view) {
    return viewIsFlat(view) ? Camera::axisFraming(axisOfPreset(view)) : Camera::defaultFraming();
}

void VulkanWindow::storeViewFraming() {
    const int slot = viewSlot(m_view.view);
    if (m_renderer && slot >= 0) {
        m_viewFramings[static_cast<std::size_t>(slot)] = m_renderer->camera().framing();
    }
}

void VulkanWindow::announceView() {
    if (m_announcedView != m_view) {
        m_announcedView = m_view;
        ++m_camerasRevision; // (the Properties tab shows which camera is looked through)
        emit viewChanged(m_view.view, m_view.camera);
    }
}

void VulkanWindow::applyView() {
    if (!m_renderer) {
        return;
    }
    Camera& camera = m_renderer->camera();
    const int index = viewCamera();
    if (index >= 0) {
        // THROUGH A SCENE CAMERA: its place and direction, its lens. The orbit's pivot — the point
        // a drag turns about and the wheel approaches — lies ahead of it at the focus distance
        // when the view is entered, and wherever the navigation has left it since.
        // AN ORTHOGRAPHIC CAMERA has no perspective: its picture is as wide as its lens would see
        // at the focus distance, which is therefore always the orbit's distance (its zoom).
        // A FISHEYE's picture is BENT from a wide perspective one (scene/cameralook.h): the
        // viewport draws that source — the lens of fisheyeSourceTan, unshifted — and the
        // composite bends it.
        const SceneCamera& scene = m_deferred.cameras[static_cast<std::size_t>(index)];
        const bool         ortho = scene.projection == CameraProjection::Orthographic;
        const bool         fisheye = scene.projection == CameraProjection::Fisheye;
        const float        pivot =
            (!ortho && m_cameraPivotOf == index && m_cameraPivot > 0.0f) ? m_cameraPivot : scene.focusDistance;
        Camera::Framing    framing;
        framing.yaw = glm::radians(scene.turnDeg);
        framing.pitch = glm::radians(std::clamp(scene.tiltDeg, -89.9f, 89.9f)); // (the orbit's own clamp)
        framing.roll = glm::radians(scene.rollDeg);
        framing.distance = pivot;
        const float     cosPitch = std::cos(framing.pitch);
        const glm::vec3 looks(-std::sin(framing.yaw) * cosPitch, -std::sin(framing.pitch), -std::cos(framing.yaw) * cosPitch);
        framing.target = scene.position + looks * pivot;
        camera.setOrthographic(ortho);
        camera.setFraming(framing);
        if (fisheye) {
            camera.setLens(2.0f * std::atan(fisheyeSourceTan(scene)), Camera::FovFit::LargerSide, 0.0f, 0.0f, scene.clipNear,
                           scene.clipFar);
        } else {
            camera.setLens(cameraPerspectiveFieldOfView(scene), Camera::FovFit::LargerSide, scene.shiftX, scene.shiftY,
                           scene.clipNear, scene.clipFar);
        }
        Camera::Aperture aperture;
        aperture.radius = cameraApertureRadius(scene);
        aperture.focusDistance = scene.focusDistance;
        // (A render engine's opening is a polygon or a disc: blades curved half way and more are
        // the disc — scenecamera.h's bladeCurvature.)
        aperture.blades = scene.bladeCurvature >= 0.5f ? 0 : scene.blades;
        aperture.bladeRotation = glm::radians(scene.bladeRotationDeg);
        aperture.ratio = scene.anamorphic;
        camera.setAperture(aperture);
    } else {
        const int       slot = viewSlot(m_view.view);
        Camera::Framing framing = m_viewFramings[static_cast<std::size_t>(slot < 0 ? 0 : slot)];
        if (viewIsFlat(m_view.view)) {
            // A flat view looks along its axis, unturned, whatever its slot holds (a project saved
            // by the builds of 2026-12-27 or of the morning after, whose flat views turned, opens
            // square): only where it looks AT and how far it is zoomed are its own.
            const Camera::Framing axis = defaultViewFraming(m_view.view);
            framing.yaw = axis.yaw;
            framing.pitch = axis.pitch;
            framing.roll = 0.0f;
        }
        camera.resetLens(); // (the viewport's own lens; a no-op — bit for bit — when it stands already)
        camera.setOrthographic(viewIsFlat(m_view.view));
        camera.setFraming(framing);
    }
    pushLighting();       // (a camera's exposure is on the dials while it is looked through)
    pushCameraLook();     // (… and its white balance and fisheye on the picture, with the post processing)
    syncCameraMarkers();  // (the camera looked through draws no marker of itself)
    requestUpdate();
}

void VulkanWindow::enterView(ViewChoice choice, const Camera::Framing* carried) {
    if (choice.view == ViewPreset::Camera) {
        if (choice.camera < 0 || static_cast<std::size_t>(choice.camera) >= m_deferred.cameras.size()) {
            return; // no such camera
        }
    } else {
        choice.camera = -1;
    }
    endCameraEdit();    // (navigating through a camera: its bracket closes with the view)
    storeViewFraming(); // the view being left keeps where it stands
    if (carried != nullptr && viewSlot(choice.view) >= 0) {
        m_viewFramings[static_cast<std::size_t>(viewSlot(choice.view))] = *carried;
    }
    const bool changed = choice != m_view;
    m_view = choice;
    if (choice.view == ViewPreset::Camera && changed) {
        m_cameraPivotOf = -1; // (the pivot starts at the camera's focus distance)
        ++m_camerasRevision;  // (the camera looked through draws no marker: the markers follow)
        // The camera looked through is the camera selected unless a model or a light is: with
        // nothing else selected the Properties tab shows its settings, as the Camera tab showed
        // the camera looked through; a selected figure stays the selection (shownCamera()).
        if (!m_renderer || (scene().selectedLight() < 0 && scene().selectedModelIndex() < 0)) {
            setOutlineCamera(choice.camera);
        }
    }
    applyView();
    announceView();
    if (changed || carried != nullptr) {
        noteCameraChange();
    }
}

void VulkanWindow::selectView(ViewPreset view, int camera) {
    enterView(ViewChoice{view, camera});
}

void VulkanWindow::setAxisView(AxisView view) {
    selectView(presetOfAxis(view));
}

void VulkanWindow::noteCameraChange() {
    if (PreferencesManager::instance().getValue(Constants::PREF_CAMERA_CHANGES_MARK_DIRTY,
                                              false).toBool()) {
        markProjectDirty(); // the framing is part of the document
    }
}

void VulkanWindow::viewNavigated() {
    if (viewCamera() >= 0) {
        cameraNavigated(); // the camera looked through goes where the viewport went
    } else {
        noteCameraChange();
    }
}

void VulkanWindow::resetView() {
    const int index = viewCamera();
    if (index >= 0) {
        // A CAMERA'S HOME: the default three-quarter look at the subject, seen as large as the
        // Perspective view's default shows it (the camera steps back as its lens needs). Its lens
        // and every other setting stay. One undo entry.
        SceneCamera camera = m_deferred.cameras[static_cast<std::size_t>(index)];
        placeCameraAtFraming(camera, Camera::defaultFraming(), glm::radians(25.0f));
        camera.rollDeg = 0.0f;
        m_cameraPivotOf = -1;
        const bool opened = !m_cameraEdit;
        if (opened && !beginCameraEdit()) {
            return;
        }
        setCamera(index, camera);
        if (opened) {
            endCameraEdit();
        }
        return;
    }
    const int slot = viewSlot(m_view.view);
    m_viewFramings[static_cast<std::size_t>(slot < 0 ? 0 : slot)] = defaultViewFraming(m_view.view);
    applyView();
    noteCameraChange();
}

void VulkanWindow::flipView() {
    switch (m_view.view) {
    case ViewPreset::Top:
    case ViewPreset::Bottom:
    case ViewPreset::Front:
    case ViewPreset::Back:
    case ViewPreset::Left:
    case ViewPreset::Right: {
        // The opposite side of a flat view is its counterpart — Top and Bottom, Front and Back,
        // Left and Right — entered looking at the same point from as far away (a flat view does
        // not turn: this is the one way to its other side).
        const ViewPreset other = m_view.view == ViewPreset::Top     ? ViewPreset::Bottom
                                 : m_view.view == ViewPreset::Bottom ? ViewPreset::Top
                                 : m_view.view == ViewPreset::Front  ? ViewPreset::Back
                                 : m_view.view == ViewPreset::Back   ? ViewPreset::Front
                                 : m_view.view == ViewPreset::Left   ? ViewPreset::Right
                                                                     : ViewPreset::Left;
        storeViewFraming();
        Camera::Framing carried = m_viewFramings[static_cast<std::size_t>(viewSlot(m_view.view))];
        const Camera::Framing axis = defaultViewFraming(other);
        carried.yaw = axis.yaw;
        carried.pitch = axis.pitch;
        carried.roll = 0.0f;
        enterView(ViewChoice{other, -1}, &carried);
        return;
    }
    default:
        break;
    }
    // Perspective and a camera turn half round the point they look at.
    withRenderer([this](VulkanRenderer& r) {
        r.camera().flip();
        viewNavigated();
    });
}

void VulkanWindow::frameSelected() {
    if (m_renderer && m_renderer->frameSelected()) {
        requestUpdate();
        viewNavigated();
    }
}

LightingSettings VulkanWindow::viewLighting() const {
    LightingSettings lighting = m_deferred.lighting;
    const int        index = viewCamera();
    if (index >= 0) {
        // The camera's EXPOSURE (its compensation; in manual mode its aperture, shutter and ISO
        // against the settings that leave the picture as the dials have it) is one more factor
        // on the Exposure dial for as long as the viewport — and so a render — looks through it.
        lighting.exposure *= cameraExposureFactor(m_deferred.cameras[static_cast<std::size_t>(index)]);
    }
    return lighting;
}

void VulkanWindow::pushLighting() {
    if (m_renderer) {
        scene().setLightingSettings(viewLighting());
    }
    pushHeadlamp(); // (Automatic reads the dials: a key light switched off lights it)
}

Headlamp VulkanWindow::viewHeadlamp() const {
    const int index = viewCamera();
    if (index < 0) {
        return Headlamp{};
    }
    return headlampOf(m_deferred.cameras[static_cast<std::size_t>(index)], m_deferred.lighting, shownLights());
}

void VulkanWindow::pushHeadlamp() {
    if (m_renderer) {
        scene().setHeadlamp(viewHeadlamp());
        syncCameraMarkers(); // (a marker's bulb says whether its headlamp would light the scene: Automatic reads the lights)
    }
}

bool VulkanWindow::handleViewHotkey(const QKeyEvent* event) {
    // The views, Blender's numpad convention — on the numpad AND the number row (Blender's
    // "emulate numpad"): 1/3/7 = front/right/top, Ctrl = the opposite side, 9 = flip 180°,
    // 5 = Perspective, Ctrl+5 = the Home button (this view back to its default), "." = frame
    // selected. The View menu's QAction shortcuts carry these APP-WIDE; this is the in-viewport
    // fallback (like Ctrl+Z) for a platform that hands the native window the key before the
    // shortcut map sees it.
    const Qt::KeyboardModifiers mods = event->modifiers() & ~Qt::KeypadModifier;
    const bool plain = mods == Qt::NoModifier;
    const bool ctrl = mods == Qt::ControlModifier;
    if (!plain && !ctrl) {
        return false;
    }
    // With NumLock OFF the pad sends its navigation keys instead of digits: fold those back
    // onto the digits so the pad works either way (the keypad modifier tells them apart from
    // the real End/Home/PageUp/PageDown/Delete keys).
    int key = event->key();
    if (event->modifiers().testFlag(Qt::KeypadModifier)) {
        switch (key) {
        case Qt::Key_End:      key = Qt::Key_1; break;
        case Qt::Key_PageDown: key = Qt::Key_3; break;
        case Qt::Key_Home:     key = Qt::Key_7; break;
        case Qt::Key_PageUp:   key = Qt::Key_9; break;
        case Qt::Key_Clear:    key = Qt::Key_5; break; // numpad 5 with NumLock off
        case Qt::Key_Delete:                    // the pad's "." with NumLock off
        case Qt::Key_Comma:    key = Qt::Key_Period; break; // decimal-comma layouts
        default: break;
        }
    }
    switch (key) {
    case Qt::Key_1: setAxisView(ctrl ? AxisView::Back : AxisView::Front); return true;
    case Qt::Key_3: setAxisView(ctrl ? AxisView::Left : AxisView::Right); return true;
    case Qt::Key_7: setAxisView(ctrl ? AxisView::Bottom : AxisView::Top); return true;
    case Qt::Key_9:
        if (plain) { flipView(); return true; }
        return false;
    case Qt::Key_5:
        if (plain) {
            selectView(ViewPreset::Perspective);
        } else {
            resetView(); // = the Home button
        }
        return true;
    case Qt::Key_Period:
        if (plain) { frameSelected(); return true; }
        return false;
    default:
        return false;
    }
}

bool VulkanWindow::projectToScreen(const glm::vec3& world, QPointF& out) const {
    const glm::vec4 clip = m_renderer->camera().viewProjection() * glm::vec4(world, 1.0f);
    if (clip.w <= 1e-4f) {
        return false;
    }
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    out = QPointF((ndc.x * 0.5f + 0.5f) * width(), (ndc.y * 0.5f + 0.5f) * height());
    return true;
}

} // namespace pose
