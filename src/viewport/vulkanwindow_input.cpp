// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_input.cpp
 * @brief VulkanWindow's mouse, wheel and keyboard handlers, the object context menu, and the
 *        cursor→world helpers.
 *
 * One of the translation units of VulkanWindow — see vulkanwindow.h for the map. The
 * handlers here are ROUTING: they decide which gesture a press/move/key belongs to and hand it
 * to the gesture's own code (the IK drag and the fall in vulkanwindow_ik.cpp, the pose
 * edits in vulkanwindow_pose.cpp, the camera in vulkanwindow_camera.cpp). The one rule every
 * branch obeys: a camera move acts only on buttons in m_pointer.activeDragButtons — pressed IN this
 * window — because a modal dialog closing over the native child window can leak a button-held
 * move to us and snap the camera (the "event-leak class" of bugs).
 */

#include "vulkanwindow.h"

#include "rendering/vulkanrenderer.h"
#include "scene/armature.h"
#include "scene/model.h"
#include "scene/scene.h"

#include <QAction>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QStyleHints>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <vector>

namespace pose {

namespace {
// Input tuning. Kept local for now; promote to Constants / a preference once the
// navigation-preferences panel grows a "viewport" section.
constexpr float kOrbitRadiansPerPixel = 0.008f;
constexpr float kPanPerPixel = 0.0015f;
constexpr float kDollyPerWheelStep = 0.12f; // per 120-unit wheel notch
} // namespace

bool VulkanWindow::pointerUnbent(const QEvent* event, const QPointF& position, QPointF& unbent) const {
    if (!m_renderer || !event->spontaneous() || !m_renderer->cameraLook().warps() || width() <= 0 || height() <= 0) {
        return false;
    }
    const glm::vec2 uv(static_cast<float>(position.x()) / static_cast<float>(width()),
                       static_cast<float>(position.y()) / static_cast<float>(height()));
    glm::vec2 source;
    if (!lensSourceUv(m_renderer->cameraLook(), static_cast<float>(width()), static_cast<float>(height()), uv, source)) {
        return false;
    }
    unbent = QPointF(static_cast<qreal>(source.x) * width(), static_cast<qreal>(source.y) * height());
    return true;
}

Ray VulkanWindow::cursorRay(const QPointF& localPos) const {
    return m_renderer->camera().screenPointToRay(
        static_cast<float>(localPos.x()), static_cast<float>(localPos.y()),
        static_cast<float>(width()), static_cast<float>(height()));
}

int VulkanWindow::boneAt(const QPointF& localPos) {
    return scene().selectBoneAt(static_cast<float>(localPos.x()), static_cast<float>(localPos.y()),
                                static_cast<float>(width()), static_cast<float>(height()),
                                m_renderer->camera());
}

void VulkanWindow::mousePressEvent(QMouseEvent* event) {
    if (QPointF unbent; pointerUnbent(event, event->position(), unbent)) {
        // (Under a lens that bends the picture: the same event at the place the scene is read by.)
        QMouseEvent at(event->type(), unbent, event->globalPosition(), event->button(), event->buttons(), event->modifiers());
        mousePressEvent(&at);
        return;
    }
    clearJointHover(); // (a press is a gesture's: the hover highlight comes back with the next plain move)
    // THE JOINT MOUSE MODE owns the mouse while it is on (B / S / T: beginJointModal): a left
    // click keeps what it made, a right click puts the joint back — and neither is a press on
    // the scene: no selection, no drag, no context menu (the matching release is the mode's too).
    // Any other button does nothing until the mode is over.
    if (m_modal.kind >= 0) {
        if (event->button() == Qt::LeftButton) {
            confirmJointModal();
        } else if (event->button() == Qt::RightButton) {
            cancelJointModal();
        }
        m_modal.swallow |= event->button();
        m_pointer.lastPos = event->position();
        return;
    }
    // A LIGHT's drag in flight (the left button holds its marker): another button is no new
    // interaction. Let through, a right press closed the drag's open edit (closeSettlingEdits,
    // below) — one drag became two undo entries — and its release offered the light's menu, whose
    // Delete left the drag pointing at whatever light took the deleted one's place.
    if ((m_lightDrag.active || m_pinDrag.active) && event->button() != Qt::LeftButton) {
        return; // (a joined pin's marker held the same way: vulkanwindow_pose.cpp)
    }
    // A new interaction must not overlap a still-animating release settle, a figure still
    // falling (a drag captures the floor at its start), or an open dial edit (its pose snapshot
    // would be overwritten below). A live button-held drag is left alone here: a right press
    // while the left button drags is the context-menu-mid-drag case, handled by the menu's actions.
    closeSettlingEdits();
    m_pointer.lastPos = event->position();
    m_pointer.activeDragButtons |= event->button(); // a drag with this button started in the viewport

    // Left-press priority: (0) a joint -> select it + full-body-IK drag of it (the body follows:
    // feet pinned, auto-balanced) — THE posing gesture, no modifier; (1) Ctrl + a joint -> select
    // it + a SCOPED IK drag of it (the grabbed chain alone moves: a limb up to the body, the head
    // and neck, the spine over a still pelvis); (2) empty space -> orbit the camera — or, if
    // released without dragging, a CLICK that selects the model under the cursor / clears the
    // selection (see the release).
    if (event->button() == Qt::LeftButton && m_renderer) {
        m_pointer.leftClickCandidate = false;
        m_pointer.leftPressPos = event->position();
        m_pointer.leftPressPlain = !event->modifiers().testFlag(Qt::ShiftModifier) &&
                                   !event->modifiers().testFlag(Qt::ControlModifier);
        // A left press while a left-button gesture is still flagged means its release never
        // reached this window (a modal/shortcut swallowed the mouse-up — the m_pointer.activeDragButtons
        // event-leak class): close it out, or the 60 Hz timer runs forever and this press hijacks
        // into IK-dragging the old joint.
        if (m_ik.dragging) {
            abortIkDrag();
        }
        m_ik.groupClickBone = -1;
        // A LIGHT's marker comes first: it is a small handle drawn over everything, and a press
        // on it selects the light and drags it (vulkanwindow_lights.cpp).
        endLightGesture(); // (a stale one, whose release never reached this window)
        if (beginLightGesture(event->position())) {
            requestUpdate();
            return;
        }
        // A CAMERA's marker next (one not looked through): a press on it selects that camera — its
        // settings on the Properties tab — and moves nothing. To move a camera, look through it and
        // navigate, or use its Transform rows.
        if (const int camera = cameraMarkerAt(event->position()); camera >= 0) {
            showCamera(camera);
            requestUpdate();
            return;
        }
        // A JOINED PIN's marker next: the same kind of handle, on the body — a plain press on it
        // picks its pin point up, to be dragged to another place on the figure (beginPinPointGesture).
        // With Shift or Ctrl held the press is the joint's, as ever: the marker of a fresh pin sits
        // right on its joint, and the selection and the scoped drag must still reach that joint.
        if (!event->modifiers().testFlag(Qt::ShiftModifier) && !event->modifiers().testFlag(Qt::ControlModifier) &&
            beginPinPointGesture(event->position())) {
            requestUpdate();
            return;
        }
        scene().setPinPointMark(PinPointRef{}); // (a press that takes no marker: none is lit under it)
        // (Shift: THE GROUP — the press extends the selection and drags the whole group; see
        // beginGroupGesture.)
        const bool began = event->modifiers().testFlag(Qt::ShiftModifier)
                               ? beginGroupGesture(event->position())
                               : beginJointGesture(event->position(),
                                                   event->modifiers().testFlag(Qt::ControlModifier));
        if (!began) {
            m_pointer.leftClickCandidate = true; // the orbit gesture, until it moves
        }
        m_ik.byMouse = began && m_ik.dragging; // (this drag is the mouse's: see mouseMoveEvent's close-out)
        requestUpdate(); // reflect the new selection (outline / skeleton highlight)
    }
}

bool VulkanWindow::hasSelection() const {
    return m_outlineCamera >= 0 ||
           (m_renderer && (m_renderer->scene().selectedModelIndex() >= 0 || m_renderer->scene().selectedLight() >= 0));
}

void VulkanWindow::clearSelection() {
    if (!m_renderer || m_ik.dragging || m_lightDrag.active || m_pinDrag.active) {
        return;
    }
    setOutlineCamera(-1); // (the selection was a camera, perhaps: a row of the Scene panel)
    if (scene().selectedLight() >= 0) {
        closeSettlingEdits();
        scene().setSelectedLight(-1); // the selection was a light
        requestUpdate();
        return;
    }
    if (scene().selectedModelIndex() < 0) {
        return;
    }
    // (A release settle, the landing bounce, an open dial edit: landed and committed first, as a
    // press does — the bounce BORROWS the selection, and with it taken from under the bounce its
    // drag lost its effector and gave the user's joint back on a model no longer selected.)
    closeSettlingEdits();
    scene().setSelectedModel(-1); // and the joint selection with it
    requestUpdate();              // the outline goes away
}

void VulkanWindow::selectModelAtClick(const QPointF& localPos) {
    // The model the cursor is ON (Scene::pickModel: the nearest surface under it — a figure's or
    // a prop's mesh, a Gaussian splat scene's splats — and, on no surface, the nearest model
    // whose bounds the cursor's ray enters), else -1 = clear the selection. Selecting a figure also makes it the posing target;
    // deselecting drops its joint selection with it (Scene::setSelectedModel).
    const Ray ray = cursorRay(localPos);
    const int picked = scene().pickModel(ray);
    setOutlineCamera(-1); // (a click in the viewport: the camera is no longer the selection)
    if (scene().selectedLight() >= 0) {
        scene().setSelectedLight(-1); // a click off the lights' markers: the light is deselected
        requestUpdate();
    }
    if (picked != scene().selectedModelIndex()) {
        scene().setSelectedModel(picked);
        requestUpdate(); // the outline moved / went away
    }
    // The material zone under the click, for the Materials tab (a figure's joint pick records
    // it the same way; a static model's surface is cast here).
    if (picked >= 0 && scene().selectZoneAt(ray)) {
        requestUpdate(); // (the frame's notify tells the tab)
    }
}

bool VulkanWindow::selectAttachmentAtClick(const QPointF& localPos) {
    const Ray    ray = cursorRay(localPos);
    const int    picked = scene().pickModel(ray);
    const Model* model = picked >= 0 ? scene().modelAt(static_cast<std::size_t>(picked)) : nullptr;
    if (model == nullptr || !model->isAttached()) {
        return false;
    }
    scene().setSelectedModel(picked); // (her joint selection goes with her: the hair is the selection)
    scene().selectZoneAt(ray);        // (the zone under the click, for the Materials tab)
    requestUpdate();
    return true;
}

void VulkanWindow::mouseReleaseEvent(QMouseEvent* event) {
    if (QPointF unbent; pointerUnbent(event, event->position(), unbent)) {
        QMouseEvent at(event->type(), unbent, event->globalPosition(), event->button(), event->buttons(), event->modifiers());
        mouseReleaseEvent(&at);
        return;
    }
    if (m_modal.swallow & event->button()) {
        m_modal.swallow &= ~event->button(); // the click that ended the joint mouse mode: all of it
        return;
    }
    if (event->buttons() == Qt::NoButton) {
        scheduleJointHover(event->position()); // (the pointer is free again: what is under it now)
    }
    const bool pressedHere = m_pointer.activeDragButtons.testFlag(event->button());
    m_pointer.activeDragButtons &= ~event->button();
    if (event->button() == Qt::LeftButton && m_lightDrag.active) {
        endLightGesture(); // a light's drag: its one undo entry (a press that never moved: none)
        m_pointer.leftClickCandidate = false;
        requestUpdate();
        return;
    }
    if (event->button() == Qt::LeftButton && m_pinDrag.active) {
        endPinPointGesture(); // a joined pin's marker: likewise
        m_pointer.leftClickCandidate = false;
        hoverPinPoint(event->position()); // (the pointer is still on it: it stays lit)
        requestUpdate();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        if (dragInFlight() && m_renderer) {
            // (A plain press on a joint released as a click — no solve moved the pose — where the
            // cursor is on HER HAIR, which the press saw through: the hair is selected.)
            const bool plainClick = m_ik.dragging && !m_ik.poseChanged && m_pointer.leftPressPlain;
            releaseIkDrag(); // a click on a joint ends with nothing; a drag goes to its animated settle
            if (plainClick) {
                selectAttachmentAtClick(m_pointer.leftPressPos);
            }
            requestUpdate();
        } else if (m_pointer.leftClickCandidate && m_renderer) {
            // The orbit gesture that never began: a CLICK. The pointer never left the platform's
            // drag distance of the press (the move handler drops the candidate the moment it
            // does), so it selects what's under the cursor (or clears the selection on empty
            // space). A real orbit — however short, and wherever it ends: back on the press
            // point too — leaves the selection alone, so orbiting around a figure can't deselect it.
            const bool moved = (event->position() - m_pointer.leftPressPos).manhattanLength() >=
                               QGuiApplication::styleHints()->startDragDistance();
            if (!moved) {
                selectModelAtClick(event->position());
            }
        }
        m_pointer.leftClickCandidate = false;
    }
    // Right-click (on release, the desktop convention) opens the object context menu. The right
    // button drives no camera motion, so there's nothing to disambiguate from a drag here — but
    // the click must be OURS: a release whose press this window never saw (a dialog or a menu
    // closing over the viewport with the button down) opens nothing, the rule every other button
    // follows.
    if (event->button() == Qt::RightButton && pressedHere) {
        showObjectContextMenu(event->position(), event->globalPosition().toPoint());
    }
}

void VulkanWindow::showObjectContextMenu(const QPointF& localPos, const QPoint& globalPos) {
    if (!m_renderer || m_lightDrag.active || m_pinDrag.active) {
        return; // (no menu under a light's drag: its actions would act on the light being moved)
    }
    // A joint under the cursor gets the pin actions (selecting it, so the skeleton overlay —
    // when shown — highlights which joint the menu acts on); the model under the cursor gets
    // Delete. Both can apply. Not while a pose edit owns the joints (a right-click mid-drag).
    // A light's marker under the cursor: the light's own menu.
    if (const int light = lightAt(localPos); light >= 0 && !poseEditInFlight()) {
        selectLight(light);
        requestUpdate();
        QMenu    lightMenu;
        QAction* aim = lightMenu.addAction(tr("Aim at Subject"));
        QAction* toggle = lightMenu.addAction(m_deferred.lights[static_cast<std::size_t>(light)].enabled ? tr("Switch Off")
                                                                                                          : tr("Switch On"));
        lightMenu.addSeparator();
        QAction* remove = lightMenu.addAction(tr("Delete Light"));
        QAction* picked = lightMenu.exec(globalPos);
        if (picked != nullptr && picked == aim) {
            aimLightAtSubject(light);
        } else if (picked != nullptr && picked == toggle) {
            SceneLight changed = m_deferred.lights[static_cast<std::size_t>(light)];
            changed.enabled = !changed.enabled;
            setLight(light, changed);
            endLightEdit();
        } else if (picked != nullptr && picked == remove) {
            removeLight(light);
        }
        requestUpdate();
        return;
    }
    // A JOINED PIN's marker under the cursor: the pin's own menu — its point back at the joint it
    // was made on, or the two released from each other. (The joint's menu is a pixel further off.)
    if (const PinPointRef pinPoint = pinPointAt(localPos); pinPoint.valid() && !poseEditInFlight()) {
        scene().setPinPointMark(pinPoint);
        requestUpdate();
        QMenu    pinMenu;
        QAction* toJoint = pinMenu.addAction(tr("Move Pin Point Back to Joint"));
        toJoint->setEnabled(!scene().pinPointAtJoint(pinPoint));
        pinMenu.addSeparator();
        QAction* release = pinMenu.addAction(tr("Unpin from Each Other"));
        QAction* picked = pinMenu.exec(globalPos);
        scene().setPinPointMark(PinPointRef{});
        if (picked != nullptr && picked == toJoint) {
            resetPinPoint(pinPoint);
        } else if (picked != nullptr && picked == release) {
            removeJoinedPin(pinPoint);
        }
        requestUpdate();
        return;
    }
    // (A right-click selects the joint under it, which clears the Shift+click selection — unless
    // the joint is ONE OF that selection: then the menu is the selection's, and "Pin Together"
    // has the joints it was opened for.)
    const int              figureBefore = scene().activeFigureIndex();
    const Armature*        armBefore = scene().figureArmature();
    const int              primaryBefore = armBefore != nullptr ? armBefore->selectedBone() : -1;
    const std::vector<int> groupBefore = scene().groupBones();
    const int joint = poseEditInFlight() ? -1 : boneAt(localPos);
    if (joint >= 0 && !groupBefore.empty() && scene().activeFigureIndex() == figureBefore &&
        (joint == primaryBefore || std::find(groupBefore.begin(), groupBefore.end(), joint) != groupBefore.end())) {
        scene().restoreSelection(primaryBefore, groupBefore);
    }
    const int picked = scene().pickModel(cursorRay(localPos));
    if (joint < 0 && picked < 0) {
        return; // empty space — no menu (for now)
    }

    // THE FIGURE THE MENU'S RESET POSE ACTS ON: the clicked joint's (boneAt made its figure the
    // active one), else the clicked model where it is a figure (a click on a figure that found no
    // joint). A static model has no pose to reset, nor has a piece attached to a figure (her hair).
    int poseFigure = -1;
    if (joint >= 0) {
        poseFigure = scene().activeFigureIndex();
    } else if (const Model* model = picked >= 0 ? scene().modelAt(static_cast<std::size_t>(picked)) : nullptr;
               model != nullptr && model->isFigure()) {
        poseFigure = picked;
    }

    QMenu menu;
    QAction* pinAction = nullptr;
    QAction* joinAction = nullptr;
    QAction* unpinAllAction = nullptr;
    QAction* resetJointAction = nullptr;
    QAction* resetLimbAction = nullptr;
    QAction* resetPoseAction = nullptr;
    QAction* mirrorLimbAction = nullptr;
    if (joint >= 0) {
        pinAction = menu.addAction(scene().selectedBonePinned() ? tr("Unpin Joint\tP")
                                                                : tr("Pin Joint\tP"));
        // PIN TOGETHER: the Shift+click selection's joints pinned to each other — or, where they
        // are (or one joint with joined pins is selected), released.
        const int joinState = scene().selectionJoinState();
        if (joinState > 0) {
            joinAction = menu.addAction(tr("Pin Together\tShift+P"));
        } else if (joinState < 0) {
            joinAction = menu.addAction(tr("Unpin from Each Other\tShift+P"));
        }
        if (scene().hasPinnedBones()) {
            unpinAllAction = menu.addAction(tr("Unpin All Joints"));
        }
        // Pose utilities on the clicked joint (boneAt selected it): "limb" = the joint and
        // everything below it; Reset Pose the whole figure. The Edit menu carries the same plus
        // Mirror Pose.
        menu.addSeparator();
        resetJointAction = menu.addAction(tr("Reset Joint"));
        resetLimbAction = menu.addAction(tr("Reset Limb"));
        resetPoseAction = menu.addAction(tr("Reset Pose"));
        mirrorLimbAction = menu.addAction(tr("Mirror Limb to Other Side"));
        if (picked >= 0) {
            menu.addSeparator();
        }
    } else if (poseFigure >= 0) {
        // A figure clicked where no joint was found: its whole-pose reset, then Delete.
        resetPoseAction = menu.addAction(tr("Reset Pose"));
        menu.addSeparator();
    }
    // A figure WEARING HAIR (pieces attached to her: vulkanwindow_hair.cpp) — the clicked one, the
    // one the clicked piece is attached to, else the figure the clicked joint is on: all of it
    // taken off. (Delete, below, takes the clicked piece alone.)
    int hairFigure = picked >= 0 ? picked : poseFigure;
    if (const int wearer = scene().attachedToIndex(hairFigure); wearer >= 0) {
        hairFigure = wearer;
    }
    QAction* removeHairAction = hairFigure >= 0 && !scene().attachmentsOf(hairFigure).empty() && !poseEditInFlight()
                                    ? menu.addAction(tr("Remove Hair"))
                                    : nullptr;
    QAction* deleteAction = picked >= 0 ? menu.addAction(tr("Delete")) : nullptr;
    QAction* chosen = menu.exec(globalPos);
    if (chosen != nullptr && chosen == resetJointAction) {
        runPoseUtility(PoseUtility::ResetJoint);
    } else if (chosen != nullptr && chosen == resetLimbAction) {
        runPoseUtility(PoseUtility::ResetLimb);
    } else if (chosen != nullptr && chosen == resetPoseAction) {
        // The pose utilities act on the ACTIVE figure, and the undo entry records it: the clicked
        // figure is made the active one (and the selection) first — what the menu was opened on.
        if (poseFigure != scene().activeFigureIndex() || scene().selectedModelIndex() != poseFigure) {
            scene().setActiveFigure(poseFigure);
        }
        runPoseUtility(PoseUtility::ResetPose);
    } else if (chosen != nullptr && chosen == mirrorLimbAction) {
        runPoseUtility(PoseUtility::MirrorLimb);
    } else if (chosen != nullptr && chosen == pinAction) {
        togglePinSelectedJoint();
    } else if (chosen != nullptr && chosen == joinAction) {
        togglePinSelectionTogether();
    } else if (chosen != nullptr && chosen == unpinAllAction) {
        unpinAllJoints();
    } else if (chosen != nullptr && chosen == removeHairAction) {
        removeHairFrom(hairFigure);
    } else if (chosen != nullptr && chosen == deleteAction) {
        deleteModel(picked);
    }
    requestUpdate(); // selection highlight / pin markers changed even if nothing was chosen
}

void VulkanWindow::mouseMoveEvent(QMouseEvent* event) {
    if (!m_renderer) {
        return;
    }
    if (QPointF unbent; pointerUnbent(event, event->position(), unbent)) {
        QMouseEvent at(event->type(), unbent, event->globalPosition(), event->button(), event->buttons(), event->modifiers());
        mouseMoveEvent(&at);
        return;
    }
    const QPointF delta = event->position() - m_pointer.lastPos;
    m_pointer.lastPos = event->position();
    if (m_modal.kind >= 0) {
        // The joint mouse mode: every move turns the selected joint's dial, button or no button
        // (a QWindow gets move events with none held). It requests its own frame when the pose moves.
        jointModalMove(event->position());
        return;
    }
    // A DRAG WHOSE RELEASE NEVER ARRIVED. Qt drops the mouse events of a window that a modal
    // dialog blocks, so a dialog opening under the held button (the update prompt three seconds
    // after launch, Save As from Ctrl+S, an error box) — or an Alt+Tab, which takes the capture
    // — loses the mouse-up, and the drag stayed "in flight" with no button held: the 60 Hz timer
    // went on solving, and the Transform and Lights tabs' edits, undo and redo, Load Pose, the
    // Ground button and File → Open were all refused, silently, until the next left press in the
    // viewport. The first move that shows the left button UP ends such a drag as its release
    // would have: a joint's — the MOUSE's own (a VR controller's drag is its trigger's, a
    // script's its `release`) — and a light marker's (which then also gave back the right
    // click, Esc and Delete it had been swallowing).
    if (!m_script && !(event->buttons() & Qt::LeftButton)) {
        if (m_ik.dragging && m_ik.byMouse) {
            releaseIkDrag();
            requestUpdate();
        }
        if (m_lightDrag.active) {
            endLightGesture();
            requestUpdate();
        }
        if (m_pinDrag.active) {
            endPinPointGesture(); // (a joined pin's marker: the same lost release)
            requestUpdate();
        }
    }

    // Only act on buttons that are BOTH held now AND were pressed inside this window. Using
    // event->buttons() alone would let a leaked move (e.g. as the modal Import dialog closes
    // over us with a button still logically down) snap the camera from a stale last-position.
    const Qt::MouseButtons active = m_pointer.activeDragButtons & event->buttons();

    Camera& camera = m_renderer->camera();
    if ((active & Qt::LeftButton) && m_lightDrag.active) {
        lightDragMove(event->position()); // a light follows the cursor in its drag plane
    } else if ((active & Qt::LeftButton) && m_pinDrag.active) {
        pinPointDragMove(event->position()); // a joined pin's point goes to what the cursor is on (its own frame request)
        return;
    } else if ((active & Qt::LeftButton) && m_ik.dragging) {
        // Full-body IK: the grabbed joint tracks the cursor within the camera-parallel plane
        // through its grab point. The plane's depth changes ONLY by explicit wheel steps
        // (wheelEvent), never from the solve, so it can't feed back.
        glm::vec3 target;
        if (dragPlaneHit(event->position(), target)) {
            setIkTarget(target);
            // Deliberately NO solve here: the 60 Hz timer is the SOLE caller of
            // issueIkTarget(). Solving per mouse event stacked extra solves on top of the
            // timer's — with a high-polling-rate mouse the damped-motion dynamics (all tuned
            // in per-tick units) ran several times faster than designed.
        }
    } else if ((active & Qt::LeftButton) && viewIsFlat(m_view.view)) {
        // A FLAT VIEW DOES NOT TURN: the six flat views (Top, Bottom, Front, Back, Left, Right)
        // are drawings seen square on, and are only slid (the middle button) and zoomed (the
        // wheel). A left-drag on nothing in one does nothing; a press that stays a click still
        // selects or clears on its release. (The user, 2026-12-28: "the 6 flat views ... should
        // not have the ability to rotate at all ... only zoom and pan". For a day they turned —
        // Top and Bottom about the line of sight, the side views round the up.)
        if (m_pointer.leftClickCandidate) {
            const QPointF sincePress = event->position() - m_pointer.leftPressPos;
            if (sincePress.manhattanLength() >= QGuiApplication::styleHints()->startDragDistance()) {
                m_pointer.leftClickCandidate = false; // a drag, not a click: its release selects nothing
            }
        }
        return; // nothing changed, no frame
    } else if (active & Qt::LeftButton) {
        // A press that may still be a CLICK (it hit no joint) orbits nothing while the pointer
        // stays within the platform's drag distance of it: a click made with a pixel or two of
        // hand jitter must not turn the view — which also drops an orthographic axis view to
        // perspective. The orbit BEGINS when the pointer first leaves that distance, with the
        // whole movement since the press, so nothing of the gesture is lost and the view stands
        // where it would have had it turned from the first pixel.
        QPointF turn = delta;
        if (m_pointer.leftClickCandidate) {
            const QPointF sincePress = event->position() - m_pointer.leftPressPos;
            if (sincePress.manhattanLength() < QGuiApplication::styleHints()->startDragDistance()) {
                return; // still a click: nothing changed, no frame
            }
            m_pointer.leftClickCandidate = false; // an orbit from here on, whatever the release finds
            turn = sincePress;
        }
        // Grabbing the scene, both ways (the other 3D applications' turntable): drag right and the
        // scene turns right; drag DOWN and it tips toward you — the camera rises to look from above
        // — drag up and the camera sinks to look from below. (Until 2026-11-11 the vertical was the
        // other way round, an airplane's yoke: mouse forward looked down.)
        if (!turn.isNull()) {
            camera.orbit(-static_cast<float>(turn.x()) * kOrbitRadiansPerPixel,
                         static_cast<float>(turn.y()) * kOrbitRadiansPerPixel);
            viewNavigated(); // (a scene camera looked through goes where the view went)
        }
    } else if (active & Qt::MiddleButton) {
        camera.pan(static_cast<float>(delta.x()) * kPanPerPixel,
                   static_cast<float>(delta.y()) * kPanPerPixel);
        viewNavigated();
    } else {
        // Plain hover (QWindow gets move events with no buttons held): nothing changed, so don't
        // schedule a frame — an unconditional requestUpdate() here redraws the whole scene at
        // mouse-move rate, exactly the idle churn event-driven rendering exists to avoid. The one
        // thing a hover shows is a JOINED PIN's marker under the pointer, lit as the handle it is:
        // it asks for its own frame, and only when what is lit changes.
        if (!event->buttons()) {
            hoverPinPoint(event->position());
            scheduleJointHover(event->position()); // ... and the joint a click here would select
        }
        return;
    }
    requestUpdate();
}

void VulkanWindow::wheelEvent(QWheelEvent* event) {
    if (!m_renderer) {
        return;
    }
    if (QPointF unbent; pointerUnbent(event, event->position(), unbent)) {
        QWheelEvent at(unbent, event->globalPosition(), event->pixelDelta(), event->angleDelta(), event->buttons(),
                       event->modifiers(), event->phase(), event->inverted());
        wheelEvent(&at);
        return;
    }
    const float steps = static_cast<float>(event->angleDelta().y()) / 120.0f;
    if (event->buttons() == Qt::NoButton) {
        scheduleJointHover(event->position()); // (the view moves under a still pointer)
    }
    if (m_lightDrag.active && (m_pointer.activeDragButtons & event->buttons() & Qt::LeftButton)) {
        // DEPTH during a light's drag, as during a joint's: each notch moves the drag's plane
        // along the view, the light staying under the pointer.
        lightDragDepth(steps, event->position());
        requestUpdate();
        return;
    }
    if (m_pinDrag.active && (m_pointer.activeDragButtons & event->buttons() & Qt::LeftButton)) {
        // ... and during a joined pin's marker drag: how far THROUGH the body part under the
        // pointer its point sits — up, toward the far skin; down, to the skin under the pointer.
        pinPointDragDepth(steps, event->position());
        return;
    }
    if (m_ik.dragging && (m_pointer.activeDragButtons & event->buttons() & Qt::LeftButton)) {
        // DEPTH during a full-body-IK drag. The cursor only ever places the grabbed joint within
        // the camera-parallel drag plane, so without this every "bring the hand forward" needed a
        // release, an orbit, and a second drag. Each notch moves the drag plane along the view
        // direction — scroll up (the dolly-in direction) pushes the joint AWAY from the camera,
        // scroll down pulls it toward it — by a fraction of the plane's distance from the camera,
        // so the step matches the view's scale, and the raw target is re-derived from the
        // CURRENT cursor through the moved plane so the joint stays under the pointer while its
        // depth changes. The 60 Hz timer picks the new target up like any cursor motion (same
        // filter, same damped follower), so a notch reads as a smooth push rather than a jump, and the
        // Armature's floor clamp on the drag target still applies. The plane is kept at least
        // 10cm in front of the camera: pulled through it, the cursor ray could no longer hit it.
        stepIkDepth(steps, event->position());
        requestUpdate(); // the drag timer issues the moved target on its next tick
        return;
    }
    m_renderer->camera().dolly(steps * kDollyPerWheelStep);
    viewNavigated();
    requestUpdate();
}

void VulkanWindow::focusOutEvent(QFocusEvent* event) {
    // The clicks and releases will never reach us: don't leave the joint mouse mode on (what it
    // made is kept, as a click would keep it — nothing springs back behind the user's back), and
    // don't leave the button mask set (it would keep blocking the view hotkeys). A live IK drag is
    // left alone: the mouse-up may still arrive (a held button keeps the capture through most
    // focus changes), and one whose release IS lost is ended by the next mouse move that shows
    // the button up (mouseMoveEvent) or, failing that, the stale close-out at the next press. A
    // LIGHT marker's drag ends here, kept as the joint mouse mode's result is: it has no timer
    // that could finish it, and while it is flagged the right click, Esc and Delete are its.
    endLightGesture();
    endPinPointGesture(); // (a joined pin's marker: kept where it was taken, like the light)
    confirmJointModal();
    m_modal.swallow = Qt::NoButton;
    m_pointer.activeDragButtons = Qt::NoButton;
    m_pointer.leftClickCandidate = false;
    QWindow::focusOutEvent(event);
}

void VulkanWindow::keyPressEvent(QKeyEvent* event) {
    // Fallback path: the Edit-menu actions carry the app-wide Ctrl+Z/Ctrl+Y shortcuts, but keep
    // handling the raw keys here too in case a platform delivers them to the native window
    // without the shortcut map consuming them first. Ctrl+SHIFT+Z is redo (the second standard
    // redo key, and the 3D tools' usual one): the Edit menu's action carries every redo key of
    // the platform, so it works from a panel too, and this handler is the fallback for it as well.
    if (m_renderer && event->modifiers().testFlag(Qt::ControlModifier)) {
        if (event->key() == Qt::Key_Z) {
            if (event->modifiers().testFlag(Qt::ShiftModifier)) {
                redo();
            } else {
                undo();
            }
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Y) {
            redo();
            event->accept();
            return;
        }
    }
    // THE JOINT MOUSE MODE (see beginJointModal): B / S / T with a joint selected turns on its
    // Bend / Side-Side / Twist dial — moving the mouse then turns it, a left click (or Enter)
    // keeps the result, Esc, a right click or the same key again puts the joint back; the strip
    // shows the mode's badge. The Edit menu's actions carry these keys APPLICATION-WIDE (they
    // must work whichever panel has the focus); this is the in-viewport fallback, like Ctrl+Z
    // and the view keys, for a key the shortcut map did not take. No modifiers (Ctrl+S and the
    // like stay free), and the key's auto-repeats are swallowed: a key held a moment too long
    // must not toggle the mode off again. Refused while a drag owns the pose; a settle or fall
    // still animating is landed first.
    if (m_renderer && event->modifiers() == Qt::NoModifier &&
        (event->key() == Qt::Key_B || event->key() == Qt::Key_S || event->key() == Qt::Key_T)) {
        if (!event->isAutoRepeat()) {
            toggleJointModal(event->key() == Qt::Key_B ? 0 : event->key() == Qt::Key_S ? 1 : 2);
        }
        event->accept();
        return;
    }
    if (m_modal.kind >= 0 && event->key() == Qt::Key_Escape) {
        cancelJointModal();
        event->accept();
        return;
    }
    if (m_modal.kind >= 0 && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        confirmJointModal();
        event->accept();
        return;
    }
    // Camera views (Blender's numpad convention; the View menu's QAction shortcuts carry these
    // app-wide, this is the in-viewport fallback like Ctrl+Z). Not while a button drag owns the
    // camera or the pose.
    if (m_renderer && !dragInFlight() &&
        !(m_pointer.activeDragButtons & (Qt::LeftButton | Qt::MiddleButton)) && handleViewHotkey(event)) {
        event->accept();
        return;
    }
    // Delete — or Backspace, the key labelled Delete on Mac keyboards — removes the SELECTED
    // object, like the context menu's Delete. Handled here (viewport focus) rather than as a
    // window-level shortcut, which would hijack Delete from the Asset Manager's tree and grid.
    // Not mid-gesture: a drag owns the figure until it's released.
    if (m_renderer && (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) &&
        event->modifiers() == Qt::NoModifier && !dragInFlight()) {
        deleteSelectedObject();
        event->accept();
        return;
    }
    // P toggles the pin on the selected joint (the joint is then held in place through IK drags
    // of other joints). Not mid-gesture: the rig captured its pins at drag start.
    if (m_renderer && event->key() == Qt::Key_P && event->modifiers() == Qt::NoModifier &&
        !dragInFlight() && scene().hasSelectedBone()) {
        togglePinSelectedJoint();
        event->accept();
        return;
    }
    // Shift+P pins the selected joints TOGETHER — to each other, not to the world: the Shift+click
    // selection's joints, pair by pair; pressed again on the same joints (or on one joint that has
    // joined pins) it releases them.
    if (m_renderer && event->key() == Qt::Key_P && event->modifiers() == Qt::ShiftModifier &&
        !dragInFlight() && scene().hasSelectedBone()) {
        togglePinSelectionTogether();
        event->accept();
        return;
    }
    QWindow::keyPressEvent(event);
}

} // namespace pose
