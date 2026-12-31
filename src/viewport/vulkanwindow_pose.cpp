// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_pose.cpp
 * @brief VulkanWindow's discrete pose edits — utilities, pins, pose files, delete, the Transform
 *        tab's dials and the joint mouse mode — and the gate every edit of the scene passes
 *        (closeSettlingEdits / closeOpenPoseEdits).
 *
 * One of the translation units of VulkanWindow — see vulkanwindow.h for the map. Every
 * pose edit here is BRACKETED the same way: refuse while a button-held drag owns the pose
 * (dragInFlight), close every self-completing edit (closeOpenPoseEdits — the release settle,
 * the fall, an open dial edit — each commits its own entry), snapshot m_preEditPose, edit, run the
 * settled-pose hook, commitPoseUndo (a no-op when nothing changed), request a frame. A pose
 * entry records the figure it belongs to, so undo re-activates that figure before applying it.
 * (The stack itself — one chronological list of every kind of edit — is applied in
 * vulkanwindow_undo.cpp; each kind is PUSHED in its feature's file: a pose here, the lighting
 * dials in vulkanwindow_environment.cpp, a material edit in vulkanwindow_materials.cpp, the
 * light objects in vulkanwindow_lights.cpp, the cartoon settings in vulkanwindow_toon.cpp.)
 */

#include "vulkanwindow.h"

#include "rendering/vulkanrenderer.h"
#include "scene/model.h"
#include "scene/scene.h"

#include <QCursor>
#include <QGuiApplication>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace pose {

namespace {
/// THE JOINT MOUSE MODE's feel (jointModalMove). Where a dial's swing crosses the screen the limb
/// follows the mouse one to one — but never faster than a lever this long would (in pixels, per
/// radian): a finger seen with the whole figure in view is a few pixels long, and followed one to
/// one a pixel of mouse would be several degrees of knuckle. Also the rate of the plain
/// left-right fallback: 150 pixels of mouse a radian, 2.6 pixels a degree.
constexpr double kModalMinLeverPx = 150.0;
/// WHICH WAY the mouse turns a dial is settled when the mode begins, and kept for the gesture: a
/// bend whose swing crosses the screen with a lever of this many pixels or more is FOLLOWED (the
/// limb goes the way the mouse goes); one that goes toward or away from the camera — and every
/// twist, which turns the limb about its own length — is turned by the mouse's left-right, right
/// for more. (Settled afresh at every move it flipped mid-gesture: a thigh flexed in the front
/// view starts straight at the camera and comes up the screen as it rises, and the mouse that
/// had been bending it by going right stopped doing anything.)
constexpr double kModalFollowFromPx = 40.0;
/// ... and a followed swing that turns toward the camera mid-gesture keeps its last direction
/// once its lever on screen is shorter than this (a vector that short points nowhere).
constexpr double kModalMinDirectionPx = 12.0;
constexpr double kDegreesPerRadian = 57.29577951308232;
} // namespace

void VulkanWindow::landAnimatedEdits() {
    finishIkSettle();
    finishGroundFall();
}

void VulkanWindow::closeSettlingEdits() {
    landAnimatedEdits();
    if (m_pinDrag.active) {
        // A joined pin's marker still held (an undo, a pose utility or an import by its shortcut
        // in the middle of the drag; or a press whose release never arrived): what it moved is
        // kept, as its release would keep it — and the rest of that press is nobody's (left in
        // the mask, the next mouse move would orbit the camera: closeOpenPoseEdits' rule).
        endPinPointGesture();
        m_pointer.activeDragButtons &= ~Qt::LeftButton;
        m_pointer.leftClickCandidate = false;
    }
    endJointTransformEdit(); // (the joint mouse mode's too: what it made is kept)
    endMaterialEdit();       // (a material scrub's bracket: what it set is kept)
    endLightEdit();          // (a light scrub's too)
    endCameraEdit();         // (... and a camera's: a dial's, or a stretch of navigating through one)
}

void VulkanWindow::closeOpenPoseEdits() {
    closeSettlingEdits();
    if (m_ik.dragging) {
        const bool heldByMouse = m_ik.byMouse;
        abortIkDrag(); // a stale drag (or a delete mid-gesture): no settle, the entry is kept
        if (heldByMouse) {
            // The rest of that press is nobody's. The left button may well still be DOWN (File →
            // New or an import by its shortcut, the context menu's Delete, in the middle of a
            // drag): left in the mask, the very next mouse move took the orbit branch — no click
            // candidate, so the camera turned from the first pixel and left an orthographic view.
            // (Not inside abortIkDrag: a new press sets the bit BEFORE its stale-drag close-out.)
            m_pointer.activeDragButtons &= ~Qt::LeftButton;
            m_pointer.leftClickCandidate = false;
        }
    }
}

void VulkanWindow::commitPoseUndo() {
    if (m_renderer && scene().capturePose() != m_preEditPose) {
        UndoEntry entry;
        entry.kind = UndoEntry::Kind::Pose;
        entry.pose = m_preEditPose;
        entry.figure = scene().activeFigureIndex();
        m_undoStack.push_back(std::move(entry));
        m_redoStack.clear();
        markProjectDirty(); // a committed pose edit is a document change
    }
}

void VulkanWindow::runPoseUtility(PoseUtility what) {
    if (!m_renderer || dragInFlight()) {
        return; // not mid-gesture: the rig captured its pins and pose at drag start
    }
    closeOpenPoseEdits(); // land the previous release / hold first; this edit starts from its result
    m_preEditPose = scene().capturePose();
    switch (what) {
    case PoseUtility::ResetJoint:
        scene().resetSelectedJoint(false);
        break;
    case PoseUtility::ResetLimb:
        scene().resetSelectedJoint(true);
        break;
    case PoseUtility::ResetPose:
        scene().resetPose();
        break;
    case PoseUtility::MirrorPose:
        scene().mirrorPose();
        break;
    case PoseUtility::MirrorLimb:
        scene().mirrorSelectedLimb();
        break;
    }
    scene().finalizePose(); // the settled-pose hook (correctives already follow per frame)
    commitPoseUndo();       // no-op if nothing changed (no selection, already at rest)
    requestUpdate();
}

// --- The Properties tab's joint dials -------------------------------------------------------------------

JointTransform VulkanWindow::jointTransform() const {
    return m_renderer ? scene().selectedJointTransform() : JointTransform{};
}

bool VulkanWindow::beginJointTransformEdit() {
    if (m_transformEdit) {
        return true; // already open (a set opened it, or a nested begin)
    }
    if (!m_renderer || dragInFlight()) {
        return false; // not mid-gesture: the drag owns the pose until its release
    }
    closeOpenPoseEdits(); // land a release settle / fall first; this edit starts from its result
    m_preEditPose = scene().capturePose();
    m_transformEdit = true;
    for (bool& valid : m_dialAskedValid) {
        valid = false; // (a new bracket: the first ask of each dial is measured against the pose)
    }
    // (A static model's rows: its transform as the bracket finds it — see m_editStaticModel. A
    // figure's: her transform too, which her Scale changes — m_editFigureModel.)
    m_editStaticModel = -1;
    m_editFigureModel = -1;
    if (jointTransform().figure.isStatic) {
        const int sel = scene().selectedModelIndex(); // (the rows are the selected model's)
        if (const Model* model = sel >= 0 ? scene().modelAt(static_cast<std::size_t>(sel)) : nullptr) {
            m_editStaticModel = sel;
            m_preEditStaticTransform = model->transform();
        }
    } else if (const Model* figure = scene().modelOrNull(scene().activeFigureIndex())) {
        m_editFigureModel = scene().activeFigureIndex();
        m_preEditFigureTransform = figure->transform();
    }
    return true;
}

void VulkanWindow::setJointTransformDial(int dial, double value, bool absolute) {
    if (!beginJointTransformEdit()) {
        return;
    }
    // (Limits clamp and the body volumes stop it inside; correctives follow live on the GPU.)
    const bool  inRange = dial >= 0 && dial < 3;
    const bool  knownAsk = inRange && m_dialAskedValid[dial];
    const float previous = knownAsk ? m_dialAsked[dial] : 0.0f;
    primeDialSoftBody(); // (THE SOFT BODY RUNS ON: the springs start here, so the turn is felt)
    if (scene().setSelectedJointDial(dial, static_cast<float>(value), absolute, knownAsk ? &previous : nullptr)) {
        continueDialSoftBody();
        requestUpdate();
    }
    if (inRange) {
        m_dialAsked[dial] = static_cast<float>(value);
        m_dialAskedValid[dial] = true;
    }
}

void VulkanWindow::setFigurePosition(int axis, double cm) {
    if (!beginJointTransformEdit()) {
        return;
    }
    primeDialSoftBody();
    if (scene().setFigurePosition(axis, static_cast<float>(cm))) {
        continueDialSoftBody();
        requestUpdate();
    }
}

void VulkanWindow::setFigureRotation(int axis, double degrees) {
    if (!beginJointTransformEdit()) {
        return;
    }
    primeDialSoftBody();
    if (scene().setFigureRotationDeg(axis, static_cast<float>(degrees))) {
        continueDialSoftBody();
        requestUpdate();
    }
}

void VulkanWindow::setFigureScale(int axis, double pct) {
    if (!beginJointTransformEdit()) {
        return;
    }
    if (scene().setFigureScalePct(axis, static_cast<float>(pct))) {
        requestUpdate();
    }
}

ObjectDimensions VulkanWindow::objectDimensions() const {
    return m_renderer ? scene().selectedDimensions() : ObjectDimensions{};
}

void VulkanWindow::setObjectSize(int axis, double metres) {
    if (!beginJointTransformEdit()) {
        return;
    }
    if (scene().setStaticSize(axis, static_cast<float>(metres))) {
        requestUpdate();
    }
}

void VulkanWindow::endJointTransformEdit() {
    if (!m_transformEdit) {
        return;
    }
    m_transformEdit = false;
    const bool modal = m_modal.kind >= 0; // the joint mouse mode is this bracket: it ends with it
    m_modal.kind = -1;
    const int staticModel = m_editStaticModel;
    m_editStaticModel = -1;
    const int figureModel = m_editFigureModel;
    m_editFigureModel = -1;
    if (m_renderer) {
        scene().finalizePose(); // the settled-pose hook (correctives already followed the dial live)
        const Model* figure = scene().modelOrNull(figureModel);
        if (figure != nullptr && figure->transform() != m_preEditFigureTransform) {
            // Her Scale changed: one entry of the pose and the transform together.
            UndoEntry entry;
            entry.kind = UndoEntry::Kind::Pose;
            entry.pose = m_preEditPose;
            entry.figure = figureModel;
            entry.hasTransform = true;
            entry.transform = m_preEditFigureTransform;
            m_undoStack.push_back(std::move(entry));
            m_redoStack.clear();
            markProjectDirty();
        } else {
            commitPoseUndo(); // no-op if the dial never moved the pose
        }
        // A STATIC model's placement is no pose (no undo entry), but it is saved with the project:
        // moved, turned or scaled, the document has changed.
        const Model* model = (staticModel >= 0 && static_cast<std::size_t>(staticModel) < scene().modelCount())
                                 ? scene().modelAt(static_cast<std::size_t>(staticModel))
                                 : nullptr;
        if (model != nullptr && model->transform() != m_preEditStaticTransform) {
            markProjectDirty();
        }
        requestUpdate();
    }
    if (modal) {
        emit jointModalChanged(-1);
    }
}

// --- The joint mouse mode (B / S / T) ------------------------------------------------------------

bool VulkanWindow::beginJointModal(int kind, const QPointF& cursor) {
    clearJointHover(); // (the mode owns the pointer: nothing is offered for a click)
    if (!m_renderer || kind < 0 || kind >= kJointDialCount) {
        return false;
    }
    if (m_modal.kind >= 0) {
        // The same key again drops the mode; another of the three drops it and begins that one.
        const bool same = m_modal.kind == kind;
        cancelJointModal();
        if (same) {
            return false;
        }
    }
    if (dragInFlight()) {
        return false; // the drag owns the pose (and the mouse) until its release
    }
    // Nor while a button pressed in the viewport is still DOWN (an orbit, a pan, a click not yet
    // released): that button's release is not the mode's — begun here, the mode would have had a
    // click's release select another model, or clear the selection, under its open edit. (Asked
    // of the mouse as it is: a button whose release never reached this window blocks nothing.)
    if (m_pointer.activeDragButtons & QGuiApplication::mouseButtons()) {
        return false;
    }
    closeSettlingEdits(); // a release settle, a fall, the tab's own open edit: this one starts from their result
    const JointTransform now = jointTransform();
    if (!now.valid || !now.dials[kind].enabled) {
        return false; // nothing selected, or a motion the joint does not have (a hinge elbow's side bend)
    }
    if (!beginJointTransformEdit()) {
        return false;
    }
    m_modal.kind = kind;
    m_modal.cursor = cursor;
    QPointF direction;
    double  leverPx = 0.0;
    m_modal.follow = kind != static_cast<int>(JointDialKind::Twist) && jointModalSwing(direction, leverPx) &&
                    leverPx >= kModalFollowFromPx;
    m_modal.direction = m_modal.follow ? direction : QPointF(1.0, 0.0);
    emit jointModalChanged(kind);
    return true;
}

bool VulkanWindow::toggleJointModal(int kind) {
    // (A scripted test's cursor stands in the middle of the view: the desktop's is somebody else's.)
    const QPointF cursor = m_script ? QPointF(width() * 0.5, height() * 0.5) : QPointF(mapFromGlobal(QCursor::pos()));
    return beginJointModal(kind, cursor);
}

void VulkanWindow::moveJointModalTo(const QPointF& globalPos) {
    jointModalMove(mapFromGlobal(globalPos)); // the viewport's own frame, as its mouseMoveEvent reads it
}

bool VulkanWindow::jointModalSwing(QPointF& direction, double& leverPx) const {
    JointDialSweep sweep;
    QPointF        from, to;
    if (m_modal.kind < 0 || !m_renderer || !scene().selectedJointDialSweep(m_modal.kind, sweep) ||
        !projectToScreen(sweep.tip, from) || !projectToScreen(sweep.tip + sweep.tipPerDegree, to)) {
        return false;
    }
    const QPointF perDegree = to - from;
    const double  length = std::hypot(perDegree.x(), perDegree.y());
    leverPx = length * kDegreesPerRadian;
    if (length <= 0.0) {
        return false;
    }
    direction = perDegree / length;
    return true;
}

void VulkanWindow::jointModalMove(const QPointF& cursor) {
    if (m_modal.kind < 0 || !m_renderer) {
        return;
    }
    const QPointF move = cursor - m_modal.cursor;
    m_modal.cursor = cursor;
    if (move.isNull()) {
        return;
    }
    const JointTransform now = jointTransform();
    JointDialSweep       sweep;
    if (!now.valid || !now.dials[m_modal.kind].enabled || !scene().selectedJointDialSweep(m_modal.kind, sweep) ||
        sweep.degreesPerUnit <= 0.0f) {
        confirmJointModal(); // the joint went away under the mode (another figure, a cleared selection)
        return;
    }
    // THE LIMB GOES THE WAY THE MOUSE GOES: the dial's swing, projected — where the limb's far end
    // moves on screen per degree — is the direction that counts, and along it the end follows the
    // mouse one to one (a lever of so many pixels a radian). Read afresh at every move, so a
    // mouse carried round the joint carries the limb round with it. A dial that was not followed
    // when the mode began (see kModalFollowFromPx) is turned by left-right throughout.
    double leverPx = 0.0;
    if (m_modal.follow) {
        QPointF direction;
        if (jointModalSwing(direction, leverPx) && leverPx >= kModalMinDirectionPx) {
            m_modal.direction = direction;
        } else {
            leverPx = 0.0; // (turned toward the camera: the last direction, at the floor's pace)
        }
    }
    const QPointF direction = m_modal.direction;
    const double  along = move.x() * direction.x() + move.y() * direction.y();
    const double degrees = along / std::max(leverPx, kModalMinLeverPx) * kDegreesPerRadian;
    // (From the value the pose HAS: the limits and the body stop a dial short of what it is
    // asked, and the mouse turned back must move the joint at once, not first undo an overshoot.)
    // … and THE GROUP's other joints turn by that same change — the mouse's own. The dial bracket
    // moves them by the change between two ASKS (the panel's rule: it re-asks absolute values),
    // and an ask made from the read-back is not the last ask plus the mouse's move once the
    // primary has been stopped short: turned back off a limit, the others went back by the move
    // AND the shortfall. Forgetting the last ask makes the set measure against the pose instead.
    m_dialAskedValid[m_modal.kind] = false;
    setJointTransformDial(m_modal.kind, now.dials[m_modal.kind].value + degrees / sweep.degreesPerUnit);
}

void VulkanWindow::confirmJointModal() {
    if (m_modal.kind >= 0) {
        endJointTransformEdit(); // the undo entry; ends the mode with the bracket
    }
}

void VulkanWindow::cancelJointModal() {
    if (m_modal.kind < 0) {
        return;
    }
    m_modal.kind = -1;
    m_transformEdit = false; // the bracket is dropped, not committed
    m_editStaticModel = -1;
    if (m_renderer) {
        scene().applyPose(m_preEditPose); // as it was at the key
        scene().finalizePose();
        requestUpdate();
    }
    emit jointModalChanged(-1);
}

void VulkanWindow::notifyJointTransform() {
    JointTransform now = jointTransform();
    if (now != m_announcedJointTransform) {
        m_announcedJointTransform = std::move(now);
        emit jointTransformChanged();
    }
}

void VulkanWindow::resetSelectedJoint() { runPoseUtility(PoseUtility::ResetJoint); }
void VulkanWindow::resetSelectedLimb() { runPoseUtility(PoseUtility::ResetLimb); }
void VulkanWindow::resetPose() { runPoseUtility(PoseUtility::ResetPose); }
void VulkanWindow::mirrorPose() { runPoseUtility(PoseUtility::MirrorPose); }
void VulkanWindow::mirrorSelectedLimb() { runPoseUtility(PoseUtility::MirrorLimb); }

void VulkanWindow::togglePinSelectedJoint() {
    if (!m_renderer || dragInFlight()) {
        return; // the rig captured its pins at drag start
    }
    closeOpenPoseEdits();
    m_preEditPose = scene().capturePose(); // a pin toggle is an undoable pose edit
    scene().togglePinSelectedBone();
    commitPoseUndo();
    requestUpdate();
}

void VulkanWindow::togglePinSelectionTogether() {
    if (!m_renderer || dragInFlight() || scene().selectionJoinState() == 0) {
        return; // (the rig captured its pins at drag start; or there is nothing to join or release)
    }
    closeOpenPoseEdits();
    m_preEditPose = scene().capturePose(); // the pairs ride the pose snapshot ("@join:" rows)
    if (scene().togglePinSelectionTogether() != 0) {
        commitPoseUndo();
    }
    requestUpdate();
}

// --- THE PIN POINTS of the joined pins: a marker pressed, dragged over the body, let go ---------

PinPointRef VulkanWindow::pinPointAt(const QPointF& localPos) const {
    if (!m_renderer) {
        return PinPointRef{};
    }
    return scene().pickPinPoint(m_renderer->camera(), static_cast<float>(localPos.x()), static_cast<float>(localPos.y()),
                                static_cast<float>(width()), static_cast<float>(height()));
}

bool VulkanWindow::beginPinPointGesture(const QPointF& localPos) {
    const PinPointRef ref = pinPointAt(localPos);
    if (!ref.valid() || poseEditInFlight()) {
        return false;
    }
    // (The pose snapshot an undo entry holds is the ACTIVE figure's: the pin's figure is the one.)
    if (scene().activeFigureIndex() != ref.model || scene().selectedModelIndex() != ref.model) {
        scene().setActiveFigure(ref.model);
    }
    m_pinDrag = PinPointDrag();
    m_pinDrag.active = true;
    m_pinDrag.ref = ref;
    scene().setPinPointMark(ref); // lit for as long as it is held
    setCursor(Qt::ClosedHandCursor);
    return true;
}

void VulkanWindow::pinPointDragMove(const QPointF& localPos) {
    if (!m_pinDrag.active || !m_renderer) {
        return;
    }
    // The pose as the drag found it, taken before the first change — one undo entry for the
    // whole drag (commitPoseUndo compares: a drag that ends where it began records nothing).
    PoseSnapshot before;
    if (!m_pinDrag.moved) {
        before = scene().capturePose();
    }
    if (!scene().movePinPointTo(m_pinDrag.ref, cursorRay(localPos), m_pinDrag.depth)) {
        return; // (the cursor is off the figure, or the point is there already)
    }
    if (!m_pinDrag.moved) {
        m_pinDrag.moved = true;
        m_preEditPose = std::move(before);
    }
    requestUpdate();
}

void VulkanWindow::pinPointDragDepth(float notches, const QPointF& cursorPos) {
    if (!m_pinDrag.active || !m_renderer) {
        return;
    }
    // Scroll up pushes the point AWAY from the eye — toward the far skin — and scroll down brings
    // it to the skin under the pointer: the posing drag's own wheel convention. A tenth of the
    // way through the body part a notch.
    constexpr float kDepthPerNotch = 0.1f;
    m_pinDrag.depth = std::clamp(m_pinDrag.depth + notches * kDepthPerNotch, 0.0f, 1.0f);
    pinPointDragMove(cursorPos);
}

void VulkanWindow::endPinPointGesture() {
    if (!m_pinDrag.active) {
        return;
    }
    const bool moved = m_pinDrag.moved;
    m_pinDrag = PinPointDrag();
    unsetCursor();
    if (m_renderer) {
        scene().setPinPointMark(PinPointRef{}); // (the next hover lights it again)
        if (moved) {
            commitPoseUndo(); // the points ride the pose snapshot
        }
        requestUpdate();
    }
}

void VulkanWindow::hoverPinPoint(const QPointF& localPos) {
    if (!m_renderer || m_pinDrag.active || dragInFlight()) {
        return;
    }
    const PinPointRef under = pinPointAt(localPos);
    if (under == scene().pinPointMark()) {
        return;
    }
    scene().setPinPointMark(under);
    // (The open hand says "this can be picked up" where the lit marker alone might be missed.)
    if (under.valid()) {
        setCursor(Qt::OpenHandCursor);
    } else {
        unsetCursor();
    }
    requestUpdate();
}

namespace {
/// THE HOVER HIGHLIGHT's throttle: a pick at most this often while the pointer moves (the pick
/// re-skins the figure on the processor, 2-4 ms: a tenth of a core at this pace).
constexpr int kJointHoverMs = 30;
} // namespace

void VulkanWindow::scheduleJointHover(const QPointF& localPos) {
    if (!m_renderer || m_script || m_selectionStyle.hoverOpacity <= 0.0f) {
        return;
    }
    m_jointHover.pos = localPos;
    if (m_jointHover.timer == nullptr) {
        m_jointHover.timer = new QTimer(this);
        m_jointHover.timer->setSingleShot(true);
        connect(m_jointHover.timer, &QTimer::timeout, this, [this]() {
            // (A button that went down since is a gesture's: its press cleared the hover.)
            if (QGuiApplication::mouseButtons() == Qt::NoButton) {
                hoverJointAt(m_jointHover.pos);
            }
        });
    }
    if (!m_jointHover.timer->isActive()) {
        m_jointHover.timer->start(kJointHoverMs);
    }
}

void VulkanWindow::hoverJointAt(const QPointF& localPos) {
    if (!m_renderer) {
        return;
    }
    // Whose the pointer is: a drag's, the joint mouse mode's or a marker's — and a marker under it
    // (a press there takes the marker, not the joint behind it) — leave nothing lit.
    const bool free = m_selectionStyle.hoverOpacity > 0.0f && !dragInFlight() && !m_ik.settling && !m_pinDrag.active &&
                      !m_lightDrag.active && m_modal.kind < 0 && !vrModeActive() && width() > 0 && height() > 0 &&
                      !scene().pinPointMark().valid() && lightAt(localPos) < 0 && cameraMarkerAt(localPos) < 0;
    const bool changed = free ? scene().hoverJointAt(static_cast<float>(localPos.x()), static_cast<float>(localPos.y()),
                                                     static_cast<float>(width()), static_cast<float>(height()),
                                                     m_renderer->camera())
                              : scene().setHoverJoint(-1, -1);
    if (changed) {
        requestUpdate();
    }
}

void VulkanWindow::clearJointHover() {
    if (m_jointHover.timer != nullptr) {
        m_jointHover.timer->stop();
    }
    if (m_renderer && scene().setHoverJoint(-1, -1)) {
        requestUpdate();
    }
}

void VulkanWindow::resetPinPoint(const PinPointRef& ref) {
    if (!m_renderer || dragInFlight() || !ref.valid()) {
        return;
    }
    closeOpenPoseEdits();
    if (scene().activeFigureIndex() != ref.model || scene().selectedModelIndex() != ref.model) {
        scene().setActiveFigure(ref.model);
    }
    m_preEditPose = scene().capturePose();
    if (scene().resetPinPoint(ref)) {
        commitPoseUndo();
    }
    requestUpdate();
}

void VulkanWindow::removeJoinedPin(const PinPointRef& ref) {
    if (!m_renderer || dragInFlight() || !ref.valid()) {
        return;
    }
    closeOpenPoseEdits();
    if (scene().activeFigureIndex() != ref.model || scene().selectedModelIndex() != ref.model) {
        scene().setActiveFigure(ref.model);
    }
    m_preEditPose = scene().capturePose();
    if (scene().removeJoinedPin(ref)) {
        commitPoseUndo();
    }
    requestUpdate();
}

void VulkanWindow::unpinAllJoints() {
    if (!m_renderer || dragInFlight()) {
        return;
    }
    closeOpenPoseEdits();
    m_preEditPose = scene().capturePose();
    scene().unpinAllBones();
    commitPoseUndo();
    requestUpdate();
}

void VulkanWindow::deleteSelectedObject() {
    if (!m_renderer || m_lightDrag.active) {
        return; // (not mid-gesture: a light being dragged is the selection, and the drag holds its index)
    }
    if (scene().selectedLight() >= 0) {
        removeLight(scene().selectedLight()); // the selection is a light: it goes (one undo entry)
        return;
    }
    if (const int camera = shownCamera(); camera >= 0) {
        removeCamera(camera); // the selection is a camera: it goes (one undo entry)
        return;
    }
    deleteModel(scene().selectedModelIndex());
}

bool VulkanWindow::savePose(const QString& path) {
    // The pose as it RESTS, not a transient mid-settle / mid-fall frame — and nothing else is
    // ended: a save READS. (It used to pass the edits' gate, which aborted a drag still held and
    // committed a scrub still in flight: the held button then orbited the camera, and one
    // gesture became two undo entries.)
    landAnimatedEdits();
    return m_renderer && scene().savePose(path.toStdString());
}

bool VulkanWindow::loadPose(const QString& path) {
    if (!m_renderer) {
        m_deferred.pendingPose = path; // applied after the queued figure is drained (open-with a .pose)
        return true;
    }
    if (dragInFlight()) {
        return false; // the drag owns the pose until its release
    }
    // An undoable pose edit like any other: the file replaces the whole snapshot (rotations,
    // translations, pins), and Ctrl+Z brings the previous pose back.
    closeOpenPoseEdits(); // don't let a still-animating release settle fight the loaded pose
    m_preEditPose = scene().capturePose();
    if (!scene().loadPose(path.toStdString())) {
        return false;
    }
    scene().finalizePose();
    commitPoseUndo();
    requestUpdate(); // repaint with the restored pose
    return true;
}

} // namespace pose
