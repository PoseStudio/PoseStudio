// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_script_commands.cpp
 * @brief The scripted in-app test's COMMANDS, by family: what each line of a script does.
 *
 * One of the three files of the script runner on VulkanWindow (see vulkanwindow_script.cpp, the
 * step driver, and ikscript.h). The driver logs a line and asks each family here in turn; a
 * family answers ScriptFlow::NotMine for a command that is not its own, Malformed for one of its
 * own with too few words (CommandWord: both FAIL the run when no family takes the line), Next
 * when the line is done, and Wait when the line now waits for the app — a drag's ticks, a
 * release's settle, a shot's frame — whose end calls the driver again. A NEW COMMAND is one
 * branch of its family: `} else if (command.is("name", <words it needs>)) {`.
 *
 * Every command goes through the window's OWN functions — the picker, the press path, the dial
 * bracket, the handlers — never through desktop input, and prints what it did as `[ikscript]`
 * lines: those lines are a baseline compared byte for byte between runs. The commands of a
 * feature that has a translation unit of its own are forwarded there (`render` and `render …
 * cartoon`, `savematerial`, `applymaterial`, `lamp`, `toon`). tools/ikscripts/README.md is the
 * command reference: a command added here is added there.
 */

#include "vulkanwindow.h"

#include "ikscript.h"
#include "builtinlibrary.h" // the scripted `asset openfile`'s built-in files
#include "librarypaths.h"   // the scripted Favorites steps' Materials Library files
#include "importformats.h" // the scripted `import`'s route by extension
#include "renderwindowrequest.h" // the scripted `renderwindow`'s four ways
#include "rendering/vulkanrenderer.h"
#include "scene/armature.h"
#include "scene/ik/ikrig.h"
#include "scene/model.h"
#include "scene/scene.h"
#include "vulkanwindow_script_detail.h"

#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace pose {

using namespace scriptdetail;

namespace {

/// The bone a "<bone>[@share]" spec NAMES, as this figure calls it (@p name), and the joint a
/// click on it selects (a face-rig bone's name: the head) — -1 where the figure has no such bone.
/// What `pin` and `press` compare the pick with: the pick is honest, and on another body it is
/// not always the bone the script names.
int namedPosingBone(const Armature* arm, const QString& spec, std::string& name) {
    name = figureBoneName(arm, spec.section(QLatin1Char('@'), 0, 0).toStdString());
    return arm != nullptr ? arm->knownPosingBone(arm->boneIndex(name)) : -1;
}

} // namespace

/// What ViewportWidget's hooks could not do with a `ui` or an `app` line (see scriptUiCommand):
/// kept for the runner to print. @p failure: the line did nothing and the run fails.
void VulkanWindow::scriptUiProblem(const QString& problem, bool failure) {
    if (m_script) {
        m_script->uiProblem = problem;
        m_script->uiProblemFails = failure;
    }
}

/// Prints the problem the last `ui` / `app` request left, if any, and counts it where it fails.
void VulkanWindow::scriptSayUiProblem(const char* command) {
    IkScript& s = *m_script;
    if (s.uiProblem.isEmpty()) {
        return;
    }
    s.failures += s.uiProblemFails ? 1 : 0;
    say("[ikscript]   %s%s: %s\n", s.uiProblemFails ? "FAILED: " : "", command, qPrintable(s.uiProblem));
    s.uiProblem.clear();
}

// --- The camera: view, orbit, frame, lookat, closeup, shade ----------------------------------
ScriptFlow VulkanWindow::scriptCameraCommand(const QString& cmd, const QStringList& w, const QString& /*line*/) {
    CommandWord      command(cmd, w);
    const WordNumber num{w};
    if (command.is("view", 2) || command.is("orbit") || command.is("viewpick", 2) || command.is("viewhome") ||
        command.is("viewflip") || command.is("viewdrag", 5) || command.is("viewwheel", 2)) {
        // THE VIEWS (vulkanwindow_cameras.cpp, scriptView). `view <name>` and `orbit` are the
        // tests' own way about, as they always were: an axis view entered KEEPING where the view
        // before it looked, an orbit out of a flat view going to Perspective with what it showed.
        // What a USER's hand does — a view picked (it comes back as it was left), the Home
        // button, a drag — is `viewpick`, `viewhome`, `viewflip`, `viewdrag`, `viewwheel`.
        scriptView(w);
    } else if (command.is("camera", 2)) {
        // camera add | remove <n> | show <n> | look <n> | aim <n> | focus <n> |
        // settle | <n> <field> <value>: THE SCENE CAMERAS (the Properties tab's camera page), each as its control
        // does it — see scriptCamera.
        scriptCamera(w);
    } else if (command.is("create", 2)) {
        // create <cube|wedge|sphere|cylinder|cone|torus|capsule|plane|cyclorama1|cyclorama2|null>:
        // THE CREATE MENU's made objects — see scriptCreate.
        scriptCreate(w);
    } else if (command.is("frame")) {
        frameSelected();
    } else if (command.is("lookat", 5)) {
        // lookat <x> <y> <z> <radius m>: the camera framed on a WORLD point — a splat scene's
        // face or hands, which no bone names (closeup frames a joint).
        m_renderer->camera().frame(glm::vec3(num(1), num(2), num(3)), std::max(0.02f, num(4)));
        requestUpdate();
    } else if (command.is("closeup", 3)) {
        // closeup <bone> <radius m>: the camera framed on that joint — a hand, a foot, the face
        // (what a user does with the wheel and a pan before posing a finger).
        const Armature* arm = scene().figureArmature();
        const int       bone = scriptBone(arm, w[1].toStdString());
        if (bone >= 0) {
            m_renderer->camera().frame(arm->boneWorldPosition(static_cast<std::size_t>(bone)), std::max(0.02f, num(2)));
            requestUpdate();
        } else {
            say("[ikscript]   unknown bone\n");
        }
    } else if (command.is("closeupbreast", 3)) {
        // closeupbreast <l|r> <radius m>: the camera framed on that breast's apex as posed (its
        // chest carried, the soft body's move left out) — a breast's joint lies deep in the chest,
        // and a close-up on it puts the camera inside the body; orbit about the apex after.
        const Armature* arm = scene().figureArmature();
        glm::vec3       apex(0.0f);
        if (arm != nullptr && arm->breastApexPosed(w[1].startsWith(QLatin1Char('l'), Qt::CaseInsensitive) ? 0 : 1, apex)) {
            m_renderer->camera().frame(glm::vec3(arm->transform() * glm::vec4(apex, 1.0f)), std::max(0.02f, num(2)));
            requestUpdate();
        } else {
            say("[ikscript]   no breast there (or the soft body is off)\n");
        }
    } else if (command.is("shade", 2)) {
        setShadeMode(w[1].toInt());
    } else {
        return command.unclaimed();
    }
    return ScriptFlow::Next;
}

// --- Pose edits: pose, reset, the pose utilities (resetjoint, resetlimb, mirrorpose, mirrorlimb),
//     undo, redo, ground, lift, fk, the Figure rows (move, scale, turn /
//     tip / tilt), dial, and the joint mouse mode (modal, app, modalmove, modalkeep / modaldrop) ---
ScriptFlow VulkanWindow::scriptPoseCommand(const QString& cmd, const QStringList& w, const QString& line) {
    CommandWord      command(cmd, w);
    const WordNumber num{w};
    if (command.is("pose", 2)) {
        if (!loadPose(line.section(QLatin1Char(' '), 1).trimmed())) {
            say("[ikscript]   pose not loaded\n");
        }
    } else if (command.is("reset")) {
        runPoseUtility(PoseUtility::ResetPose);
    } else if (command.is("resetjoint") || command.is("resetlimb") || command.is("mirrorlimb")) {
        // resetjoint / resetlimb / mirrorlimb [<bone>]: Edit → Reset Selected Joint / Reset Limb /
        // Mirror Limb to Other Side, on the selected joint — or, with a bone named, on that
        // joint, selected by name first as `fk` selects its own (the hips have no skin of their
        // own to click) — through the menu's own path (runPoseUtility: one undo entry, nothing
        // while a drag owns the pose, nothing with no joint selected).
        if (w.size() > 1 && scene().selectBoneByName(figureBoneName(scene().figureArmature(), w[1].toStdString())) < 0) {
            say("[ikscript]   unknown bone\n");
        } else {
            runPoseUtility(cmd == QLatin1String("resetjoint")  ? PoseUtility::ResetJoint
                           : cmd == QLatin1String("resetlimb") ? PoseUtility::ResetLimb
                                                               : PoseUtility::MirrorLimb);
        }
    } else if (command.is("mirrorpose")) {
        runPoseUtility(PoseUtility::MirrorPose); // Edit → Mirror Pose: the body's sides swapped, one undo entry
    } else if (command.is("undo")) {
        undo();
    } else if (command.is("redo")) {
        redo();
    } else if (command.is("ground")) {
        groundFigure();
    } else if (command.is("lift", 2)) {
        // lift <metres>: the active figure raised that far off the floor, as posed — what a pose
        // that bends the knees, or a pose file, leaves a figure at. `ground` then drops her.
        closeOpenPoseEdits();
        scene().translateModelY(scene().activeFigureIndex(), num(1));
        requestUpdate();
    } else if (command.is("fk", 5)) {
        // fk <bone> <dx> <dy> <dz>: the joint turned by that many degrees about its own
        // channels, as a Transform dial turns one (through the limits and the FK collision
        // stop), as one undoable edit.
        if (scene().selectBoneByName(figureBoneName(scene().figureArmature(), w[1].toStdString())) >= 0) {
            closeOpenPoseEdits();
            m_preEditPose = scene().capturePose();
            scene().nudgeSelectedBone(glm::vec3(num(2), num(3), num(4)));
            scene().finalizePose();
            commitPoseUndo();
            requestUpdate();
        } else {
            say("[ikscript]   unknown bone\n");
        }
    } else if (command.is("move", 4)) {
        // move <dx> <dy> <dz>: the whole figure moved by that, in world centimetres (the
        // Properties tab's Transform group: her left, up, forward), one undoable edit.
        if (beginJointTransformEdit()) {
            const JointTransform::Figure fig = jointTransform().figure;
            setFigurePosition(0, fig.x + num(1));
            setFigurePosition(1, fig.y + num(2));
            setFigurePosition(2, fig.z + num(3));
            endJointTransformEdit();
        } else {
            say("[ikscript]   move refused (a drag owns the pose)\n");
        }
    } else if (command.is("scale", 4)) {
        // scale <x%> <y%> <z%>: a STATIC model's scale along its own X, Y and Z (the Properties
        // tab's three Scale rows); for a figure, her Scale (the last value set: uniform).
        if (beginJointTransformEdit()) {
            setFigureScale(0, num(1));
            setFigureScale(1, num(2));
            setFigureScale(2, num(3));
            endJointTransformEdit();
        } else {
            say("[ikscript]   scale refused (a drag owns the pose)\n");
        }
    } else if (command.is("scale", 2)) {
        // scale <percent>: a STATIC model's scale, the same on all three axes — or the FIGURE's
        // Scale (Model::setFigureScale: one value, about the point between her soles).
        if (beginJointTransformEdit()) {
            setFigureScale(-1, num(1));
            endJointTransformEdit();
        } else {
            say("[ikscript]   scale refused (a drag owns the pose)\n");
        }
    } else if (command.is("size", 3)) {
        // size <x|y|z> <metres>: a STATIC model's size along its own axis (the Dimensions group's
        // Width / Height / Length: its scale on that axis).
        const QString axisWord = w[1].toLower();
        const int     axis = axisWord == QLatin1String("x") ? 0 : axisWord == QLatin1String("y") ? 1 : axisWord == QLatin1String("z") ? 2 : -1;
        if (axis < 0) {
            return ScriptFlow::Malformed;
        }
        if (beginJointTransformEdit()) {
            setObjectSize(axis, num(2));
            endJointTransformEdit();
        } else {
            say("[ikscript]   size refused (a drag owns the pose)\n");
        }
    } else if (command.is("turn", 2) || command.is("tip", 2) || command.is("tilt", 2)) {
        // turn / tip / tilt <degrees>: the whole figure's rotation about the vertical, about
        // her own lateral axis (forward positive), about her own forward axis (her left down
        // positive) — the Figure group's three rows.
        if (beginJointTransformEdit()) {
            setFigureRotation(cmd == QLatin1String("turn") ? 0 : cmd == QLatin1String("tip") ? 1 : 2, num(1));
            endJointTransformEdit();
        } else {
            say("[ikscript]   %s refused (a drag owns the pose)\n", qPrintable(cmd));
        }
    } else if (command.is("dial", 3)) {
        // dial <forward|sideways|twist> <value> [abs] (`bend` and `side`, the tab's names, are
        // taken too; any other name FAILS the run and turns nothing — it used to turn the twist):
        // the selected joint's Transform-tab dial set
        // to that value, the way the tab does it (one bracketed, undoable edit); with a group the
        // others turn by the same change — or, `abs`, to the value itself (the restore buttons).
        int dial = 0;
        if (!dialByName(w[1].toLower(), dial)) {
            ++m_script->failures;
            say("[ikscript]   FAILED: dial: unknown dial '%s' (forward | sideways | twist)\n", qPrintable(w[1]));
        } else if (beginJointTransformEdit()) {
            setJointTransformDial(dial, w[2].toDouble(), w.size() > 3 && w[3].toLower() == QLatin1String("abs"));
            endJointTransformEdit();
        } else {
            say("[ikscript]   dial refused (a drag owns the pose)\n");
        }
    } else if (command.is("modal", 2)) {
        // modal <bend|side|twist>: the B / S / T key — a key event handed to the window's own
        // keyPressEvent, so the routing is the real one (the same key again drops the mode,
        // another of the three switches). The mode reads the desktop's cursor at the key; the
        // script's stands at the middle of the view instead: only its moves count.
        int dial = 0;
        if (!dialByName(w[1].toLower(), dial)) {
            ++m_script->failures; // (it used to read as the twist)
            say("[ikscript]   FAILED: modal: unknown dial '%s' (bend | side | twist)\n", qPrintable(w[1]));
        } else {
            QKeyEvent press(QEvent::KeyPress, dial == 0 ? Qt::Key_B : dial == 1 ? Qt::Key_S : Qt::Key_T, Qt::NoModifier);
            keyPressEvent(&press);
            m_modal.cursor = QPointF(width() * 0.5, height() * 0.5);
            m_pointer.lastPos = m_modal.cursor;
            say("[ikscript]   joint mouse mode %s\n", m_modal.kind >= 0 ? "on" : "off");
        }
    } else if (command.is("app", 2)) {
        // app <b|s|t|esc|enter|click|rclick> / app move <dxPx> <dyPx> [steps]: the same input
        // arriving at the APPLICATION with the viewport not focused — the Edit menu's action
        // for the key, and key and mouse events delivered to the main window, where the mode's
        // application-wide filter (JointModalInput) must pick them up. ViewportWidget makes them.
        // (The menu's actions are enabled by the joint the Transform state last ANNOUNCED, which
        // follows the rendered frame; the script does not wait for one: bring it up to date.)
        notifyJointTransform();
        const QString what = w[1].toLower();
        const bool    move = what == QLatin1String("move") && w.size() > 3;
        m_script->uiProblem.clear();
        emit appInputRequested(what, move ? QPointF(num(2), num(3)) : QPointF(),
                               move ? std::max(1, w.size() > 4 ? w[4].toInt() : 20) : 1);
        scriptSayUiProblem("app");
        say("[ikscript]   joint mouse mode %s\n", m_modal.kind >= 0 ? "on" : "off");
    } else if (command.is("modalmove", 3)) {
        // modalmove <dxPx> <dyPx> [steps]: the mouse moved that far (+y down) with no button
        // held, in that many move events (20 by default) through the window's mouseMoveEvent.
        const int     steps = std::max(1, w.size() > 3 ? w[3].toInt() : 20);
        const QPointF step(num(1) / steps, num(2) / steps);
        for (int k = 0; k < steps; ++k) {
            const QPointF at = m_pointer.lastPos + step;
            QMouseEvent   move(QEvent::MouseMove, at, mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            mouseMoveEvent(&move);
        }
    } else if (command.is("modalkeep") || command.is("modaldrop")) {
        // modalkeep [enter] / modaldrop [esc]: the left click (or Enter) that keeps the result /
        // the right click (or Esc) that puts the joint back — press AND release through the
        // window's handlers, so a click that leaked through the mode would show as a changed
        // selection, a drag, or the context menu it must not open.
        const bool keep = cmd == QLatin1String("modalkeep");
        if (w.size() > 1) {
            QKeyEvent press(QEvent::KeyPress, keep ? Qt::Key_Return : Qt::Key_Escape, Qt::NoModifier);
            keyPressEvent(&press);
        } else {
            const Qt::MouseButton button = keep ? Qt::LeftButton : Qt::RightButton;
            const QPointF         at = m_pointer.lastPos;
            QMouseEvent down(QEvent::MouseButtonPress, at, mapToGlobal(at), button, button, Qt::NoModifier);
            mousePressEvent(&down);
            QMouseEvent up(QEvent::MouseButtonRelease, at, mapToGlobal(at), button, Qt::NoButton, Qt::NoModifier);
            mouseReleaseEvent(&up);
        }
    } else {
        return command.unclaimed();
    }
    return ScriptFlow::Next;
}

/// `press` / `cpress` / `spress <bone>[@share]`: THE PRESS — the real pick at the bone's pixel, then
/// the press path (an IK drag begins, plain, scoped by Ctrl, or of the Shift group), with the
/// grab-by-name fallback where the pick lands on another part of the body. A press that began a
/// drag opens the script's drag state (`drag`, `wheel`, `release` then act on it).
ScriptFlow VulkanWindow::scriptPress(const QString& cmd, const QStringList& w) {
    IkScript& s = *m_script;
    // The real press: the picker at the pixel, then the press path (the IK drag, which takes its undo snapshot).
    // cpress is the Ctrl press (IkScope::Part): the SCOPED drag of the grabbed chain alone for
    // a limb, the head or the spine, the FIGURE MOVE for a grab of the hips.
    const bool scoped = cmd == QLatin1String("cpress");
    // spress is the SHIFT press (THE GROUP): the pressed joint joins the selection as its primary
    // and the whole group is dragged through it.
    const bool shift = cmd == QLatin1String("spress");
    // (scriptPixelOf selects the named bone to find its pixel, which a plain press relies on;
    // the Shift press must find the selection AS IT WAS — a member pressed again is the
    // primary, a selected joint not pressed becomes a secondary — so it is put back.)
    const Armature*        before = scene().figureArmature();
    const int              prevPrimary = before != nullptr ? before->selectedBone() : -1;
    const std::vector<int> prevGroup = scene().groupBones();
    QPointF px;
    if (!scriptPixelOf(w[1], px)) {
        return ScriptFlow::Next;
    }
    if (shift) {
        scene().restoreSelection(prevPrimary, prevGroup);
    }
    closeOpenPoseEdits();
    bool began = (shift ? beginGroupGesture(px) : beginJointGesture(px, scoped)) && m_ik.dragging;
    // The pick is honest: what it finds is what is under that pixel. On another body that is
    // not always the bone the script names — a broad character's hanging arm covers her chest
    // from the side, one hand covers the other — and the gesture that follows is then some
    // other gesture (a whole gallery of "chest" drags once hauled an upper arm about). When
    // the pick lands on ANOTHER PART of the body — the rig would drag a different joint than
    // the one named — the bone is grabbed by name instead, at the same point, and the log says
    // so. (A small bone OF the named one, a pectoral for the chest, is what a user's click
    // finds too, and stands: the rig drags the named joint.)
    {
        const Armature* found = scene().figureArmature();
        std::string     name;
        const int       wanted = namedPosingBone(found, w[1], name);
        const QString   share = w[1].section(QLatin1Char('@'), 1, 1);
        // (A DIGIT drag has no rig effector: what it drags is the selected digit's joint.)
        const int         dragged = found && found->ikDigitDrag() ? found->selectedBone()
                                    : found && found->ikRig() ? found->ikRig()->dragEffector() : -1;
        if (!shift && began && found && wanted >= 0 && !found->sameRigidSegment(found->selectedBone(), wanted) &&
            found->ikRig() && dragged != wanted) {
            const std::string other = found->boneName(static_cast<std::size_t>(found->selectedBone()));
            abortIkDrag();
            scene().selectBoneByName(name);
            if (!share.isEmpty()) {
                scene().setIkGrabOnSegment(share.toFloat());
            }
            began = beginIkDrag(scoped);
            say("[ikscript]   the pick found %s there, not %s: grabbed by name instead\n", other.c_str(), name.c_str());
        }
    }
    if (!began) {
        say("[ikscript]   press at px(%.0f %.0f) began no drag\n", px.x(), px.y());
        return ScriptFlow::Next;
    }
    const Armature* arm = scene().figureArmature();
    s.dragging = true;
    s.cursorPx = px;
    s.cursorWorld = m_ik.planePoint;
    s.jumpMax = 0.0f;
    s.jumpBone = -1;
    s.jumpTick = s.dragTicks = 0;
    s.pressPositions = s.lastPositions = jointPositions(arm);
    say("[ikscript]   pressed %s at px(%.0f %.0f), grab point (%.3f %.3f %.3f)\n",
        arm && arm->selectedBone() >= 0 ? arm->boneName(static_cast<std::size_t>(arm->selectedBone())).c_str() : "?",
        px.x(), px.y(), m_ik.planePoint.x, m_ik.planePoint.y, m_ik.planePoint.z);
    requestUpdate();
    return ScriptFlow::Next;
}

// --- The mouse on the figure: pin, sclick, unpinall, pick2d, clickat / clickpx, click, press /
//     cpress / spress (scriptPress), drag / dragw / dragv, wheel, release -------------------------
ScriptFlow VulkanWindow::scriptGestureCommand(const QString& cmd, const QStringList& w, const QString& /*line*/) {
    CommandWord      command(cmd, w);
    IkScript&        s = *m_script;
    const WordNumber num{w};
    if (command.is("pin", 2)) {
        // The joint a CLICK there finds — and, since the pick is the SKIN's (2026-09-26), the named
        // bone by name where the click lands on another part of the body (a hanging hand covers
        // the hip from the side: the click pinned a finger, and a "seated, hips pinned" lean had no
        // seat), as press does.
        QPointF px;
        if (scriptPixelOf(w[1], px)) {
            const int picked = boneAt(px);
            const Armature* found = scene().figureArmature();
            std::string     name;
            const int       wanted = namedPosingBone(found, w[1], name);
            if (wanted >= 0 && (picked < 0 || !found->sameRigidSegment(picked, wanted))) {
                if (picked >= 0) {
                    say("[ikscript]   the pick found %s there, not %s: pinned by name instead\n",
                        found->boneName(static_cast<std::size_t>(picked)).c_str(), name.c_str());
                }
                scene().selectBoneByName(name);
            }
            if (scene().hasSelectedBone()) {
                togglePinSelectedJoint();
            }
        }
    } else if (command.is("sclick", 2)) {
        // sclick <bone>: the Shift+CLICK at the bone's pixel — adds the joint to THE GROUP (as its
        // primary) or removes a member; prints the group afterwards.
        const Armature*        before = scene().figureArmature();
        const int              prevPrimary = before != nullptr ? before->selectedBone() : -1;
        const std::vector<int> prevGroup = scene().groupBones();
        QPointF px;
        if (scriptPixelOf(w[1], px)) {
            scene().restoreSelection(prevPrimary, prevGroup); // (the lookup selected the bone by name: see spress)
            closeOpenPoseEdits();
            const bool began = beginGroupGesture(px);
            if (began) {
                const int clicked = m_ik.groupClickBone;
                abortIkDrag();
                if (clicked >= 0) {
                    scene().removeGroupBone(clicked);
                    m_ik.groupClickBone = -1;
                }
            }
            const Armature* arm = scene().figureArmature();
            std::string     members = arm && arm->selectedBone() >= 0
                                          ? arm->boneName(static_cast<std::size_t>(arm->selectedBone()))
                                          : std::string("nothing");
            for (const int member : scene().groupBones()) {
                members += " + " + (arm ? arm->boneName(static_cast<std::size_t>(member)) : std::string("?"));
            }
            say("[ikscript]   shift-click at px(%.0f %.0f): the group is %s\n", px.x(), px.y(), members.c_str());
            requestUpdate();
        }
    } else if (command.is("pintogether")) {
        // pintogether [<bone>]: Shift+P — the selected joints (the Shift+click selection: `sclick`)
        // pinned to each other, or released when they all are; one joint's joined pins released.
        // The key itself, as a key event handed to the viewport's own handler. With a bone named,
        // that joint is selected first, by name and alone (a click at a hand's pixel finds a
        // finger as often as the hand).
        if (w.size() > 1) {
            std::string name;
            if (namedPosingBone(scene().figureArmature(), w[1], name) < 0 || scene().selectBoneByName(name) < 0) {
                say("[ikscript]   pintogether: unknown bone '%s'\n", name.c_str());
                return ScriptFlow::Malformed;
            }
        }
        const int before = scene().selectionJoinState();
        QKeyEvent press(QEvent::KeyPress, Qt::Key_P, Qt::ShiftModifier);
        keyPressEvent(&press);
        const Armature* arm = scene().figureArmature();
        say("[ikscript]   pin together: %s; %zu joined pin(s)\n",
            before > 0 ? "joined" : before < 0 ? "released" : "nothing to do", arm != nullptr ? arm->joinedPins().size() : std::size_t{0});
    } else if (command.is("join", 3) || command.is("unjoin", 3)) {
        // join <bone> <bone> / unjoin <bone> <bone>: the two joints selected by NAME (the first the
        // primary) and Shift+P pressed — where that does what the command says (two joints already
        // pinned together are left so by `join`). The window's own path: one undo entry.
        const Armature* arm = scene().figureArmature();
        std::string     nameA;
        std::string     nameB;
        const int       a = namedPosingBone(arm, w[1], nameA);
        const int       b = namedPosingBone(arm, w[2], nameB);
        if (a < 0 || b < 0 || a == b) {
            say("[ikscript]   %s: unknown bone, or the same one twice ('%s' '%s')\n", qPrintable(cmd), nameA.c_str(), nameB.c_str());
            return ScriptFlow::Malformed;
        }
        closeOpenPoseEdits();
        scene().restoreSelection(a, std::vector<int>{b});
        const bool wantsJoined = command.is("join", 3);
        const int  state = scene().selectionJoinState();
        if ((wantsJoined && state > 0) || (!wantsJoined && state < 0)) {
            togglePinSelectionTogether();
        }
        say("[ikscript]   %s and %s: %s\n", nameA.c_str(), nameB.c_str(),
            scene().figureArmature()->bonesPinnedTogether(a, b) ? "pinned together" : "not pinned together");
        requestUpdate();
    } else if (command.is("movepin", 4) || command.is("resetpin", 3) || command.is("hoverpin", 3)) {
        // THE PIN POINTS of a joined pin (the pin made on <joint> and <partner>; the end is <joint>'s):
        //   movepin <joint> <partner> <bone>[@share] [depth%]: the marker DRAGGED — a left press at
        //     its pixel, eight moves to the pixel of the named bone's joint (or of the point that
        //     share of the way along its limb segment), wheel notches to the depth asked (percent
        //     of the way through the body part there: 50, the gesture's own, when not given), and
        //     the release: all of it Qt events handed to the window's own handlers.
        //   resetpin <joint> <partner>: the point back at its joint (the marker's menu entry).
        //   hoverpin <joint> <partner>: the pointer moved onto the marker, no button held (`pinlit`).
        const Armature* arm = scene().figureArmature();
        std::string     jointName;
        std::string     partnerName;
        const int       joint = namedPosingBone(arm, w[1], jointName);
        const int       partner = namedPosingBone(arm, w[2], partnerName);
        const int       pin = arm != nullptr ? arm->findJoinedPin(joint, partner) : -1;
        if (joint < 0 || partner < 0 || pin < 0) {
            say("[ikscript]   %s: '%s' and '%s' are not pinned together\n", qPrintable(cmd), jointName.c_str(), partnerName.c_str());
            return ScriptFlow::Malformed;
        }
        const PinPointRef ref{scene().activeFigureIndex(), pin, arm->joinedPins()[static_cast<std::size_t>(pin)].a == joint ? 0 : 1};
        glm::vec3         markerWorld(0.0f);
        QPointF           from;
        if (!scene().pinPointWorld(ref, markerWorld) || !projectToScreen(markerWorld, from)) {
            say("[ikscript]   %s: the pin point of %s is not in view\n", qPrintable(cmd), jointName.c_str());
            return ScriptFlow::NoDrag;
        }
        if (cmd == QLatin1String("resetpin")) {
            resetPinPoint(ref);
            say("[ikscript]   pin point of %s (pinned to %s): back at its joint\n", jointName.c_str(), partnerName.c_str());
        } else if (cmd == QLatin1String("hoverpin")) {
            QMouseEvent move(QEvent::MouseMove, from, mapToGlobal(from), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            mouseMoveEvent(&move);
            say("[ikscript]   pointer on the pin point of %s: %s\n", jointName.c_str(),
                scene().pinPointMark() == ref ? "its marker is lit" : "NOT lit");
        } else {
            // Where to: the named bone's joint, or the point along its limb segment.
            const std::string boneName = figureBoneName(arm, w[3].section(QLatin1Char('@'), 0, 0).toStdString());
            const QString     share = w[3].section(QLatin1Char('@'), 1, 1);
            const int         bone = arm->boneIndex(boneName);
            int               nearJoint = -1;
            int               farJoint = -1;
            if (bone < 0 || (!share.isEmpty() && !arm->segmentJoints(bone, nearJoint, farJoint))) {
                say("[ikscript]   movepin: unknown bone, or no limb segment: '%s'\n", boneName.c_str());
                return ScriptFlow::Malformed;
            }
            const glm::vec3 targetWorld = share.isEmpty()
                                              ? arm->boneWorldPosition(static_cast<std::size_t>(bone))
                                              : glm::mix(arm->boneWorldPosition(static_cast<std::size_t>(nearJoint)),
                                                         arm->boneWorldPosition(static_cast<std::size_t>(farJoint)), share.toFloat());
            QPointF to;
            if (!projectToScreen(targetWorld, to)) {
                say("[ikscript]   movepin: '%s' is not in view\n", boneName.c_str());
                return ScriptFlow::NoDrag;
            }
            QMouseEvent down(QEvent::MouseButtonPress, from, mapToGlobal(from), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            mousePressEvent(&down);
            if (!m_pinDrag.active) {
                QMouseEvent up(QEvent::MouseButtonRelease, from, mapToGlobal(from), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                mouseReleaseEvent(&up);
                say("[ikscript]   movepin: the press at px(%.0f %.0f) did NOT take the marker\n", from.x(), from.y());
                return ScriptFlow::NoDrag;
            }
            for (int step = 1; step <= 8; ++step) {
                const QPointF at = from + (to - from) * (step / 8.0);
                QMouseEvent   move(QEvent::MouseMove, at, mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                mouseMoveEvent(&move);
            }
            if (w.size() > 4) {
                // (The wheel: a tenth of the way through a notch, from the gesture's own half.)
                const int   notches = static_cast<int>(std::lround((num(4) * 0.01 - 0.5) / 0.1));
                QWheelEvent wheel(to, mapToGlobal(to), QPoint(), QPoint(0, notches * 120), Qt::LeftButton, Qt::NoModifier,
                                  Qt::NoScrollPhase, false);
                wheelEvent(&wheel);
            }
            QMouseEvent up(QEvent::MouseButtonRelease, to, mapToGlobal(to), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            mouseReleaseEvent(&up);
            const Armature::JoinedPin& now = scene().figureArmature()->joinedPins()[static_cast<std::size_t>(pin)];
            say("[ikscript]   pin point of %s dragged px(%.0f %.0f) -> px(%.0f %.0f): on %s, %.1f mm from that bone's joint\n",
                jointName.c_str(), from.x(), from.y(), to.x(), to.y(),
                now.point(ref.end).bone >= 0 ? arm->boneName(static_cast<std::size_t>(now.point(ref.end).bone)).c_str() : "?",
                glm::length(now.point(ref.end).offset) * 1000.0f);
        }
        requestUpdate();
    } else if (command.is("unpinall")) {
        unpinAllJoints();
    } else if (command.is("pick2d", 2)) {
        scene().setPick2D(w[1] == QLatin1String("on")); // (the A/B probe: the 2D pick alone, as before 2026-09-26)
    } else if (command.is("clickat", 4) || command.is("clickpx", 3)) {
        // clickat <x> <y> <z>: a real LEFT CLICK — a press and its release, no move between —
        // at the pixel a WORLD point (metres) is seen at, through the window's own handlers:
        // exactly what a user's click there does (a joint taken and let go, the model under
        // the cursor selected, or the selection cleared). `selection` then reads the model.
        // clickpx <x%> <y%>: the same at a point of the VIEW, in percent of its width and
        // height from the top left (so a script does not depend on the window's size).
        QPointF    at;
        const bool byPixel = cmd == QLatin1String("clickpx");
        if (byPixel) {
            at = QPointF(num(1) * 0.01 * width(), num(2) * 0.01 * height());
        }
        if (m_renderer && (byPixel || projectToScreen(glm::vec3(num(1), num(2), num(3)), at))) {
            QMouseEvent down(QEvent::MouseButtonPress, at, mapToGlobal(at), Qt::LeftButton, Qt::LeftButton,
                             Qt::NoModifier);
            mousePressEvent(&down);
            QMouseEvent up(QEvent::MouseButtonRelease, at, mapToGlobal(at), Qt::LeftButton, Qt::NoButton,
                           Qt::NoModifier);
            mouseReleaseEvent(&up);
            say("[ikscript]   click at px(%.0f %.0f): model %d is selected\n", at.x(), at.y(),
                scene().selectedModelIndex());
        } else {
            say("[ikscript]   clickat: the point is not in view\n");
        }
        requestUpdate();
    } else if (command.is("click", 2)) {
        // click <bone>[@share] [dxPx dyPx]: the pick at the bone's pixel — moved by that many
        // pixels where given (+y down): the tip of a toe lies beyond its last joint's pixel.
        QPointF px;
        if (scriptPixelOf(w[1], px)) {
            px += QPointF(num(2), num(3));
            const int picked = boneAt(px);
            const Armature* arm = scene().figureArmature();
            say("[ikscript]   click at px(%.0f %.0f): picked %s\n", px.x(), px.y(),
                picked >= 0 && arm ? arm->boneName(static_cast<std::size_t>(picked)).c_str() : "nothing");
            requestUpdate();
        }
    } else if (command.is("hover", 2)) {
        // hover <bone>[@share] [dxPx dyPx] | hover px <x%> <y%> | hover off: THE HOVER HIGHLIGHT as
        // the pointer resting at that bone's pixel (or at that place of the view) makes it — the
        // window's own pick, with no button and nothing selected — or taken away. A real pointer
        // never lights anything in a scripted run. `hover` / `hoverbone.<bone>` / `hoverlit.<bone>`.
        QPointF    px;
        const bool byPixel = w[1].compare(QLatin1String("px"), Qt::CaseInsensitive) == 0;
        bool       aimed = false;
        if (byPixel) {
            px = QPointF(num(2) * 0.01 * width(), num(3) * 0.01 * height());
            aimed = true;
        } else if (w[1].compare(QLatin1String("off"), Qt::CaseInsensitive) != 0) {
            // (The by-name pixel lookup SELECTS the bone: the selection is put back — a hover selects nothing.)
            const Armature*        before = scene().figureArmature();
            const int              prevPrimary = before != nullptr ? before->selectedBone() : -1;
            const std::vector<int> prevGroup = scene().groupBones();
            if (scriptPixelOf(w[1], px)) {
                scene().restoreSelection(prevPrimary, prevGroup);
                px += QPointF(num(2), num(3));
                aimed = true;
            }
        }
        if (!aimed) {
            clearJointHover();
            say("[ikscript]   hover: off\n");
        } else {
            hoverJointAt(px);
            int model = -1;
            int bone = -1;
            scene().hoverJoint(model, bone);
            const Model* figure = model >= 0 ? scene().modelOrNull(model) : nullptr;
            say("[ikscript]   hover at px(%.0f %.0f): %s\n", px.x(), px.y(),
                figure != nullptr && bone >= 0 ? figure->armature().boneName(static_cast<std::size_t>(bone)).c_str() : "nothing");
        }
        requestUpdate();
    } else if (command.is("press", 2) || command.is("cpress", 2) || command.is("spress", 2)) {
        return scriptPress(cmd, w);
    } else if (command.is("dragbreast", 7)) {
        if (!s.dragging) {
            return ScriptFlow::NoDrag;
        }
        // dragbreast <l|r> <dx> <dy> <dz> <moveTicks> <holdTicks>: the cursor's WORLD target moves
        // to that breast's apex as posed plus an offset (metres) — a hand laid on a breast, or a
        // fingertip pressed into it, whatever the figure's proportions (scene/breastdent.h's looks).
        const Armature* arm = scene().figureArmature();
        glm::vec3       apex(0.0f);
        if (arm == nullptr || !arm->breastApexPosed(w[1].startsWith(QLatin1Char('l'), Qt::CaseInsensitive) ? 0 : 1, apex)) {
            say("[ikscript]   no breast there (or the soft body is off)\n");
            return ScriptFlow::Next;
        }
        s.worldMove = true;
        s.fromWorld = s.cursorWorld;
        s.toWorld = glm::vec3(arm->transform() * glm::vec4(apex, 1.0f)) + glm::vec3(num(2), num(3), num(4));
        s.moveTicks = std::max(1, static_cast<int>(num(5)));
        s.holdTicks = std::max(0, static_cast<int>(num(6)));
        s.tick = 0;
        s.moving = true;
        return ScriptFlow::Wait;
    } else if (command.is("dragto", 7)) {
        if (!s.dragging) {
            return ScriptFlow::NoDrag;
        }
        // dragto <bone> <dx> <dy> <dz> <moveTicks> <holdTicks>: the cursor's WORLD target moves so
        // that the dragged joint is asked to <bone>'s joint as it stands plus an offset (metres,
        // +x her left, +y up, +z in front of her) — a knee taken to the other knee, a hand to the
        // other wrist, whatever the figure's proportions (where dragw's offsets are one body's).
        const Armature* arm = scene().figureArmature();
        const int       other = arm != nullptr ? scriptBone(arm, w[1].toStdString()) : -1;
        const int       held = arm != nullptr ? arm->selectedBone() : -1;
        if (other < 0 || held < 0) {
            say("[ikscript]   dragto: no bone %s (or nothing held)\n", qPrintable(w[1]));
            return ScriptFlow::Malformed;
        }
        s.worldMove = true;
        s.fromWorld = s.cursorWorld;
        s.toWorld = s.cursorWorld + (arm->boneWorldPosition(static_cast<std::size_t>(other)) - arm->boneWorldPosition(static_cast<std::size_t>(held))) +
                    glm::vec3(num(2), num(3), num(4));
        s.moveTicks = std::max(1, static_cast<int>(num(5)));
        s.holdTicks = std::max(0, static_cast<int>(num(6)));
        s.tick = 0;
        s.moving = true;
        return ScriptFlow::Wait;
    } else if (command.is("drag") || command.is("dragw") || command.is("dragv")) {
        if (!s.dragging) {
            return ScriptFlow::NoDrag; // (a press that began no drag has said so)
        }
        // drag <dxPx> <dyPx> <moveTicks> <holdTicks>: the cursor moves in SCREEN space (logical
        // pixels, +y DOWN, from where it is) — through the real drag plane, as the mouse does.
        // dragw <dx> <dy> <dz> <moveTicks> <holdTicks>: the cursor's WORLD target moves (metres)
        // — the harness's gestures, for parity.
        // dragv <right> <up> <moveTicks> <holdTicks>: a SCREEN-space drag too, given in metres
        // along the view's right and up axes at the grab's depth ("10cm to screen-right").
        s.worldMove = cmd == QLatin1String("dragw");
        if (cmd == QLatin1String("dragv")) {
            const glm::mat4 view = m_renderer->camera().view();
            const glm::vec3 right(view[0][0], view[1][0], view[2][0]);
            const glm::vec3 up(view[0][1], view[1][1], view[2][1]);
            QPointF         to = s.cursorPx;
            projectToScreen(s.cursorWorld + right * num(1) + up * num(2), to);
            s.fromPx = s.cursorPx;
            s.toPx = to;
            s.moveTicks = std::max(1, static_cast<int>(num(3)));
            s.holdTicks = std::max(0, static_cast<int>(num(4)));
        } else if (s.worldMove) {
            s.fromWorld = s.cursorWorld;
            s.toWorld = s.cursorWorld + glm::vec3(num(1), num(2), num(3));
            s.moveTicks = std::max(1, static_cast<int>(num(4)));
            s.holdTicks = std::max(0, static_cast<int>(num(5)));
        } else {
            s.fromPx = s.cursorPx;
            s.toPx = s.cursorPx + QPointF(num(1), num(2));
            s.moveTicks = std::max(1, static_cast<int>(num(3)));
            s.holdTicks = std::max(0, static_cast<int>(num(4)));
        }
        s.tick = 0;
        s.moving = true;
        return ScriptFlow::Wait; // the 60 Hz tick drives it (scriptDragTick), and comes back here when done
    } else if (command.is("wheel")) {
        if (!s.dragging) {
            return ScriptFlow::NoDrag;
        }
        stepIkDepth(num(1), s.cursorPx);
    } else if (command.is("release")) {
        if (!s.dragging) {
            return ScriptFlow::NoDrag;
        }
        scriptReport("release");
        s.dragging = false;
        if (m_ik.poseChanged) {
            beginIkRelease();
            s.awaitingSettle = true;
            requestUpdate();
            return ScriptFlow::Wait; // onIkTick calls scriptSettled()
        }
        abortIkDrag(); // a press that never moved: a click
    } else {
        return command.unclaimed();
    }
    return ScriptFlow::Next;
}

/// `overlay …`: THE OVERLAYS (materialoverlay.h), the way the tab's Overlays section edits the
/// selected zone's stack — every form one undoable edit, reaching every zone painted
/// on the zone's color map:
///   overlay add [image]                     a new overlay on top: EMPTY, as the tab's
///                                           + Add Overlay makes it, or with its picture
///   overlay remove <n> | overlay move <n> <to>
///   overlay <n> <field> <value>             enabled, opacity, brightness, contrast, gamma,
///                                           hue, saturation, gloss, metallic,
///                                           bumpstrength, normalstrength,
///                                           displacementstrength, offsetx, offsety,
///                                           rotation, scale (the tab's units),
///                                           blend <name|index>
///   overlay <n> tint <r> <g> <b>            the card's Base Color: display (sRGB) values 0..1
///   overlay <n> name <text…>                its name (a new one is "Overlay N")
///   overlay <n> map <color|opacity|metallic|bump|normal|displacement> <image|none>
/// (`map opacity` is the Opacity row's map: the overlay's mask.)
/// <n> counts from 0, the lowest layer. A relative image path is a test asset's (as
/// `texture`'s: POSESTUDIO_IK_SCRIPT_ASSETS, else the output folder).
ScriptFlow VulkanWindow::scriptOverlay(const QStringList& w) {
    IkScript&        s = *m_script;
    const WordNumber num{w};
    std::vector<MaterialOverlay> stack = materialView().params.overlays;
    const QString                what = w[1].toLower();
    const auto                   imagePath = [&](const QString& given) -> std::string {
        if (given.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0) {
            return std::string();
        }
        return s.assetPath(given).toStdString();
    };
    bool changed = false;
    bool understood = true; // (false: a form with too few words — `overlay remove`, `overlay 0 opacity`)
    if (what == QLatin1String("add")) {
        MaterialOverlay overlay;
        overlay.name = "Overlay " + std::to_string(nextOverlayNumber(stack, "Overlay")); // (as the tab names one)
        if (w.size() > 2) {
            overlay.color = imagePath(w[2]);
        }
        stack.push_back(std::move(overlay));
        changed = true;
    } else if (w.size() > 2) {
        const bool indexFirst = what != QLatin1String("remove") && what != QLatin1String("move");
        bool       ok = false;
        const int  n = (indexFirst ? w[1] : w[2]).toInt(&ok);
        if (!ok || n < 0 || static_cast<std::size_t>(n) >= stack.size()) {
            say("[ikscript]   overlay %s: no such overlay (the zone has %d)\n", qPrintable(indexFirst ? w[1] : w[2]),
                static_cast<int>(stack.size()));
        } else if (what == QLatin1String("remove")) {
            stack.erase(stack.begin() + n);
            changed = true;
        } else if (what == QLatin1String("move") && w.size() > 3) {
            const int       to = std::clamp(w[3].toInt(), 0, static_cast<int>(stack.size()) - 1);
            MaterialOverlay moved = std::move(stack[static_cast<std::size_t>(n)]);
            stack.erase(stack.begin() + n);
            stack.insert(stack.begin() + to, std::move(moved));
            changed = true;
        } else if (indexFirst && w.size() > 3 && w[2].compare(QLatin1String("name"), Qt::CaseInsensitive) == 0) {
            stack[static_cast<std::size_t>(n)].name = w.mid(3).join(QLatin1Char(' ')).toStdString();
            changed = true;
        } else if (indexFirst && w.size() > 5 && w[2].compare(QLatin1String("tint"), Qt::CaseInsensitive) == 0) {
            stack[static_cast<std::size_t>(n)].tint = glm::clamp(glm::vec3(num(3), num(4), num(5)), glm::vec3(0.0f), glm::vec3(1.0f));
            changed = true;
        } else if (indexFirst && w.size() > 4 && w[2].compare(QLatin1String("map"), Qt::CaseInsensitive) == 0) {
            OverlayElement element = OverlayElement::Color;
            if (overlayElementByName(w[3].toLower().toStdString(), element)) {
                overlayElementSource(stack[static_cast<std::size_t>(n)], element) = imagePath(w[4]);
                changed = true;
            } else {
                say("[ikscript]   overlay element '%s' unknown\n", qPrintable(w[3]));
            }
        } else if (indexFirst && w.size() > 3) {
            OverlayField field = OverlayField::Opacity;
            OverlayBlend blend = OverlayBlend::Multiply;
            if (!overlayFieldByName(w[2].toLower().toStdString(), field)) {
                say("[ikscript]   overlay field '%s' unknown\n", qPrintable(w[2]));
            } else if (field == OverlayField::Blend && overlayBlendByName(w[3].toLower().toStdString(), blend)) {
                stack[static_cast<std::size_t>(n)].blend = blend;
                changed = true;
            } else {
                setOverlayField(stack[static_cast<std::size_t>(n)], field, num(3));
                changed = true;
            }
        } else {
            understood = false;
        }
    } else {
        understood = false;
    }
    if (changed && !setMaterialOverlays(stack)) {
        say("[ikscript]   overlay: no zone selected\n");
    }
    return understood ? ScriptFlow::Next : ScriptFlow::Malformed;
}

// --- The Materials tab: select, zone, zones, material, matreset, texture, overlay
//     (scriptOverlay), savematerial, applymaterial ----------------------------------------------
ScriptFlow VulkanWindow::scriptMaterialCommand(const QString& cmd, const QStringList& w, const QString& /*line*/) {
    CommandWord      command(cmd, w);
    IkScript&        s = *m_script;
    const WordNumber num{w};
    if (command.is("select", 2)) {
        // select <index>: the model selected, as a click on it does (-1 = none) — the way a
        // script reaches a STATIC model's materials (it has no joint to click).
        scene().setSelectedModel(static_cast<int>(num(1)));
        requestUpdate();
    } else if (command.is("zone", 2) || command.is("zones", 2)) {
        // zone <index|name>: a click on one material in the Materials tab's list (it alone
        // selected); zones <index|name> <index|name> …: several selected, the first the one the
        // tab shows (the list's Shift / Ctrl clicks) — an edit then reaches every one of them;
        // zones all: every material of the object (the list's Select All).
        const MaterialView view = materialView();
        const auto         indexOf = [&](const QString& word) {
            bool ok = false;
            int  index = word.toInt(&ok);
            if (ok) {
                return index;
            }
            for (std::size_t i = 0; i < view.zones.size(); ++i) {
                if (QString::fromStdString(view.zones[i]).compare(word, Qt::CaseInsensitive) == 0) {
                    return static_cast<int>(i);
                }
            }
            say("[ikscript]   material '%s' unknown\n", qPrintable(word));
            return -1;
        };
        std::vector<int> zones;
        const bool       all = w.size() == 2 && w[1].compare(QLatin1String("all"), Qt::CaseInsensitive) == 0;
        for (std::size_t i = 0; all && i < view.zones.size(); ++i) {
            zones.push_back(static_cast<int>(i));
        }
        for (int i = 1; !all && i < w.size(); ++i) {
            if (const int index = indexOf(w[i]); index >= 0) {
                zones.push_back(index);
            }
        }
        if (zones.empty()) {
            return ScriptFlow::Malformed;
        }
        if (cmd.compare(QLatin1String("zone"), Qt::CaseInsensitive) == 0) {
            setMaterialZone(zones.front());
        } else {
            setMaterialZones(zones, zones.front());
        }
    } else if (command.is("material", 3)) {
        // material <field> <value> | material <color> <r> <g> <b> (linear; `color` the base
        // color, else a materialColorName — specularcolor, coatcolor, sheencolor,
        // transmissioncolor, emissioncolor, subsurfacecolor, scattercolor): every SELECTED
        // material set the way the Materials tab does it (one bracketed, undoable edit; the
        // fields and their display units are the tab's — materialparams.h). `material hidden 1`
        // is the list's eye on the selected materials.
        bool          known = true;
        bool          isColor = false;
        MaterialColor which = MaterialColor::Base;
        MaterialField field = MaterialField::Roughness;
        if (w.size() > 4 && (w[1].compare(QLatin1String("color"), Qt::CaseInsensitive) == 0 ||
                             materialColorByName(w[1].toLower().toStdString(), which))) {
            isColor = true;
        } else if (!materialFieldByName(w[1].toLower().toStdString(), field)) {
            known = false;
            say("[ikscript]   material field '%s' unknown\n", qPrintable(w[1]));
        }
        if (known && beginMaterialEdit()) {
            const glm::vec3 color(static_cast<float>(num(2)), static_cast<float>(num(3)), static_cast<float>(w.size() > 4 ? num(4) : 0.0));
            const float     value = static_cast<float>(num(2));
            editSelectedMaterials([isColor, which, field, color, value](MaterialParams& p, const MaterialParams&, const MaterialParams&) {
                if (isColor) {
                    materialColorRef(p, which) = color;
                } else {
                    setMaterialField(p, field, value);
                }
            });
            endMaterialEdit();
        }
    } else if (command.is("matreset")) {
        // matreset [all]: the tab's Reset Material (the selected materials) / Reset All Materials.
        resetSelectedMaterial(w.size() > 1 && w[1].compare(QLatin1String("all"), Qt::CaseInsensitive) == 0);
    } else if (command.is("texture", 3)) {
        // texture <slot> <path|none|imported>: the tab's Textures group — the selected zone's
        // slot replaced by an image file (no spaces in the path: the line is split on them),
        // cleared, or put back to the imported map; one undoable edit. The slot names are
        // materialMapName's (materialparams.h) — thirty-five of them, listed in
        // tools/ikscripts/README.md's row of materials/textures.txt.
        MaterialMap map = MaterialMap::BaseColor;
        if (!materialMapByName(w[1].toLower().toStdString(), map)) {
            say("[ikscript]   texture slot '%s' unknown\n", qPrintable(w[1]));
        } else {
            const QString what = w[2];
            QString       source;
            if (what.compare(QLatin1String("imported"), Qt::CaseInsensitive) == 0) {
                source = QString::fromLatin1(kImportedTexture);
            } else if (what.compare(QLatin1String("none"), Qt::CaseInsensitive) != 0) {
                // A relative path is a test asset's: against POSESTUDIO_IK_SCRIPT_ASSETS (the
                // folder tools/materials/make_test_assets.py wrote), else the output folder.
                source = s.assetPath(what);
            }
            if (!setMaterialTexture(map, source)) {
                say("[ikscript]   texture '%s' could not be applied\n", qPrintable(what));
            }
        }
    } else if (command.is("overlay", 2)) {
        return scriptOverlay(w);
    } else if (command.is("savematerial", 2)) {
        // savematerial <name.psm> [noicon] [link] [<size>]: the Materials tab's Save — the
        // selected zone's material written into the run's folder (<name> may carry folders),
        // its textures collected beside it (`link`: named where they are) and its ball icon
        // rendered as <name>.png (metrics: matfile.ok, matfile.copied / .reused / .written /
        // .linked / .embedded, maticon.ok, maticon.engine, maticon.size,
        // maticon.<r|g|b|a>.<x%>.<y%>).
        scriptSaveMaterial(w);
    } else if (command.is("applymaterial", 2)) {
        // applymaterial <name.psm>: a saved material put on the selected zone, as a
        // double-click in the Materials Library does (metrics: matfile.ok, matfile.missing,
        // matfile.relocated). applymaterial <file.mtlx> [<material>]: a material of a
        // MaterialX document (the first, or the one named) the same way (matfile.materials:
        // how many the file holds; matfile.notes: what it could not carry, counted).
        // applymaterial <file.duf>: a shader preset on the selected zone, or a MATERIAL PRESET —
        // an object's named surfaces, each put on its zone of the scene, one undo step
        // (matpreset.surfaces / .matched / .zones / .models / .unmatched / .inert).
        scriptApplyMaterial(w);
    } else {
        return command.unclaimed();
    }
    return ScriptFlow::Next;
}

// --- The document: saveproject, openproject, new, import, delete -----------------------------
ScriptFlow VulkanWindow::scriptDocumentCommand(const QString& cmd, const QStringList& w, const QString& line) {
    CommandWord      command(cmd, w);
    IkScript& s = *m_script;
    if (command.is("saveproject", 2)) {
        // saveproject <name.pss>: File -> Save As into the run's folder (the .pss document).
        const QString path = s.runPath(w[1]);
        QString       reason; // (the writer's, where it refused the scene as a document: the Save box shows it)
        const bool    saved = saveProjectFile(path, &reason);
        if (saved) {
            setProjectPath(path); // as the menu's Save As does: the document's path, and clean
            setProjectClean();
        }
        say("[ikscript]   project %s: %s%s%s%s\n", saved ? "saved" : "NOT saved", qPrintable(path), reason.isEmpty() ? "" : " (",
            qPrintable(reason), reason.isEmpty() ? "" : ")");
    } else if (command.is("openproject", 2)) {
        // openproject <name.pss>: File -> Open from the run's folder (else a test asset of that
        // name: a project made for the test) — the scene reset and every figure re-imported and
        // restored (the recovery dialog's re-pointing is not driven here).
        std::vector<std::string> missing;
        std::string              error;
        const int status = loadProjectFile(s.runOrAssetPath(w[1]), {}, missing, error);
        say("[ikscript]   project %s%s%s\n", status == 0 ? "opened" : status == 1 ? "has missing sources" : "NOT opened: ",
            status < 0 ? error.c_str() : "", status == 1 ? (" " + missing.front()).c_str() : "");
    } else if (command.is("new")) {
        resetToEmptyScene(); // File -> New's scene reset (the menu's prompt and panel reset are not driven here)
    } else if (command.is("import", 2)) {
        // import <file>: File → Import, without its dialogs — a model, a figure or a Gaussian
        // splat scene by its extension, added to the scene as it stands (a relative path
        // resolves like `texture`'s: POSESTUDIO_IK_SCRIPT_ASSETS, else the output folder).
        const QString file = s.assetPath(line.section(QLatin1Char(' '), 1).trimmed());
        PendingImport import;
        import.path = file;
        import.kind = importKindOf(file);
        closeSettlingEdits();
        if (!runImport(import, /*showProgress=*/false)) {
            say("[ikscript]   %s was NOT imported\n", qPrintable(file));
        }
        requestUpdate();
    } else if (command.is("fithair")) {
        // fithair [<file> | $<VARIABLE>]: a native HAIR PRESET fitted onto the figure being
        // posed — what importing it does (vulkanwindow_hair.cpp: an object of its own attached to
        // her, one undo entry). The file named (a relative path
        // resolves like `import`'s), the file an environment variable names ($NAME), else the
        // run's POSESTUDIO_IK_SCRIPT_HAIR: hair wearables are vendor content, no test asset, so a
        // script names none of its own.
        const QString named = line.section(QLatin1Char(' '), 1).trimmed();
        const QString variable = named.isEmpty() ? QStringLiteral("POSESTUDIO_IK_SCRIPT_HAIR")
                                 : named.startsWith(QLatin1Char('$')) ? named.mid(1)
                                                                      : QString();
        const QString file = variable.isEmpty() ? s.assetPath(named) : qEnvironmentVariable(variable.toUtf8().constData());
        if (file.isEmpty()) {
            say("[ikscript]   fithair: no file named, and %s is not set\n", qPrintable(variable));
            return ScriptFlow::Malformed;
        }
        closeSettlingEdits();
        say("[ikscript]   %s %s\n", qPrintable(file), fitHairFile(ImportFormats::absolutePath(file), /*showProgress=*/false) ? "fitted" : "was NOT fitted");
        requestUpdate();
    } else if (command.is("hairshadewait")) {
        // hairshadewait: with POSESTUDIO_HAIR_SHADE_BACKGROUND=1 (a fitted hair's shading baked
        // in the background, as outside a script: syncHairShade), the application runs on until
        // no bake is under way or waited for — three minutes at most, then a failure.
        constexpr qint64 kBudgetMs = 180000;
        QElapsedTimer    clock;
        QEventLoop       loop;
        QTimer           poll;
        clock.start();
        connect(&poll, &QTimer::timeout, &loop, [&]() {
            requestUpdate(); // (the look for what waits is the frame's)
            if (!hairShadePending() || clock.elapsed() >= kBudgetMs) {
                loop.quit();
            }
        });
        poll.start(50);
        loop.exec();
        if (!m_renderer || !m_script) {
            return ScriptFlow::Next;
        }
        if (hairShadePending()) {
            ++m_script->failures;
            say("[ikscript]   HAIRSHADEWAIT FAILED: the hair's shading was still being baked after three minutes\n");
        } else {
            say("[ikscript]   the hair's shading stands\n");
        }
    } else if (command.is("removehair")) {
        // removehair: the hair fitted onto the figure being posed taken off (the context menu's
        // Remove Hair; one undo entry).
        closeSettlingEdits();
        if (!removeHairFrom(scene().activeFigureIndex())) {
            say("[ikscript]   no hair was taken off\n");
        }
        requestUpdate();
    } else if (command.is("delete")) {
        // delete: the Delete key — the selected light goes (one undo entry), else the selected
        // model (whose own entries leave the undo history; a piece attached to a figure, her hair,
        // is taken off her instead: one undo entry).
        deleteSelectedObject();
        requestUpdate();
    } else {
        return command.unclaimed();
    }
    return ScriptFlow::Next;
}

// --- The application around the viewport: ui, outlinestyle / jointstyle, prefs, renderwindow,
//     windowsize, uishot, asset ---------------------------------------------------------------
ScriptFlow VulkanWindow::scriptUiCommand(const QString& cmd, const QStringList& w, const QString& /*line*/) {
    CommandWord      command(cmd, w);
    IkScript&        s = *m_script;
    const WordNumber num{w};
    if (command.is("ui", 3)) {
        // ui click <id> [n] | ui set <id> <n> <value> | ui check <id> <n> <0|1> | ui pick <id> <n> <k>:
        // one of the application's widgets driven in-process — the n-th (from 0, in creation
        // order) carrying the dynamic property `testId` == <id> — through its own slot, as a
        // user's click, scrub or pick would run it; no desktop input. What a panel's `overlay`
        // / `material` commands cannot show: that ITS buttons are wired to the right thing.
        // (The tabs follow the rendered frame, which the script does not wait for: bring them
        // up to date first.)
        notifyJointTransform();
        notifyMaterialView();
        // (Also: ui call <id> <n> <slot> [int] — one of the widget's own slots or invokables
        // taking an int (ui post: the same from the event loop, for a slot that opens a modal
        // dialog); ui type <id> <n> <text…> — a line edit's text; ui key <id> <n>
        // <enter|esc> — that key to the widget. What opens, fills and closes an inline editor.
        // And: ui scrub <id> <n> <% of its width> [shift] — a press, a drag that far and a
        // release on a scrub field, through its own mouse handlers; `shift` holds Shift (the
        // fine scrub). And: ui tooltip <id> [n] — the pointer resting on it: the tooltip it
        // shows, kept up for `uishot`; read by `uitipwidth.` / `uitiplines.`. And: ui row <id>
        // <n> <row> [shift] [ctrl] — a click on that row of a list, with those keys held.)
        // (WHAT WENT WRONG comes back through scriptUiProblem, which ViewportWidget calls while it
        // handles the request: a widget that is not there, of another kind than the verb drives,
        // or a verb there is none of FAILS the run — the script believed it had made a step —
        // and a disabled widget is said, since a script may be showing exactly that.)
        s.uiProblem.clear();
        emit uiActionRequested(w[1].toLower(), w[2], w.size() > 3 ? w[3].toInt() : 0, w.size() > 4 ? w[4].toDouble() : 0.0,
                               w.size() > 4 ? w.mid(4).join(QLatin1Char(' ')) : QString());
        scriptSayUiProblem("ui");
    } else if (command.is("outlinestyle", 3) || command.is("jointstyle", 3) || command.is("hoverstyle", 3)) {
        // outlinestyle <rrggbb> <opacity%> / jointstyle <rrggbb> <opacity%>: the selection
        // outline's / the joint highlight's color (hex, no #: a # begins a comment) and opacity,
        // as Preferences → Selection hands them to the viewport — nothing is stored.
        const QColor color = QColor::fromString(QLatin1Char('#') + w[1]);
        if (!color.isValid()) {
            say("[ikscript]   %s: '%s' is no rrggbb color\n", qPrintable(cmd), qPrintable(w[1]));
        } else if (cmd == QLatin1String("outlinestyle")) {
            setSelectionOutline(color, static_cast<float>(num(2) / 100.0));
        } else if (cmd == QLatin1String("hoverstyle")) {
            setJointHover(color, static_cast<float>(num(2) / 100.0)); // (the hover highlight's)
        } else {
            setJointHighlight(color, static_cast<float>(num(2) / 100.0));
        }
    } else if (command.is("prefs", 2)) {
        // prefs <tab>: the Preferences dialog opened on that tab, as Edit → Preferences opens it
        // (from the event loop: give it a `wait` before driving its widgets with `ui`; picture
        // it with `uishot`, close it with `ui click preferences.close`).
        emit preferencesRequested(w.mid(1).join(QLatin1Char(' ')));
    } else if (command.is("renderwindow")) {
        // renderwindow [start|show|cartoon|close]: the Render window — plain, opened with NOTHING
        // started (a test's door to its controls); `start` as Render → Render Image does it (a
        // render begun); `show` as Render → Show Render Window does it (raised as it is, or —
        // closed — opened blank and rendering); `cartoon` as Render → Cartoon Settings… does it
        // (its Cartoon tab; closed, opened blank and making a Cartoon render); `close` closed as
        // its close button closes it (its render ended and cleared). From the event loop: `wait`
        // before driving it with `ui`; `renderactive` reads 1 while its render runs,
        // `uivalue.render.picture.0` −1 while it shows no picture.
        const QString how = w.size() > 1 ? w[1].toLower() : QString();
        int request = renderwindowrequest::kOpenQuietly;
        if (how == QLatin1String("start")) {
            request = renderwindowrequest::kRender;
        } else if (how == QLatin1String("show")) {
            request = renderwindowrequest::kShow;
        } else if (how == QLatin1String("cartoon")) {
            request = renderwindowrequest::kCartoonSettings;
        } else if (how == QLatin1String("close")) {
            request = renderwindowrequest::kClose;
        } else if (!how.isEmpty()) {
            say("[ikscript]   renderwindow: '%s' is not start, show, cartoon or close\n", qPrintable(how));
            return ScriptFlow::Malformed;
        }
        emit renderWindowRequested(request);
    } else if (command.is("windowsize", 3)) {
        // windowsize <width> <height>: the main window resized, as the user resizes it (logical
        // pixels). The viewport follows through its own resize events: `wait` a few ticks.
        emit scriptWindowSizeRequested(std::max(400, w[1].toInt()), std::max(300, w[2].toInt()));
    } else if (command.is("uishot", 2)) {
        // uishot <name>: ui/<name>.png of the application's widgets — the side tabs (start on
        // one with POSESTUDIO_TAB=<title>); in a folder of its own, beside the viewport's shots
        // and out of their contact sheet. The Properties tab is brought up to date first: it
        // follows the rendered frame, and the script does not wait for one here.
        // An environment bake in flight is waited for first, as for a `shot`: the Environment
        // tab's caption and its key-light rows follow what has LANDED (scriptAwaitEnvironment).
        if (!scriptAwaitEnvironment("UISHOT", w[1])) {
            return ScriptFlow::Next;
        }
        notifyJointTransform();
        notifyMaterialView();
        notifyLights();
        QDir(s.outDir).mkpath(QStringLiteral("ui"));
        emit uiShotRequested(s.runPath(QStringLiteral("ui/") + w[1] + QStringLiteral(".png")));
    } else if (command.is("asset", 3)) {
        // asset rename <file> <name> | duplicate <file> | move <file> <folder> | delete <file>
        //     | export <file or folder> <zip> | install <zip> <folder> [replace]:
        // the library browser's file operations on files of the run's folder (what its
        // context menu's entries do, without their dialogs; a delete is for good, not to
        // the trash). Every path is relative to the run's folder; a rename's <name> is a
        // name, and the file of a duplicate or a delete is the REST OF THE LINE (a duplicate's
        // name has a space in it). Read the outcome with `exists.<path>` / `count.<glob>`.
        QStringList words = w.mid(1);
        const QString op = words[0].toLower();
        if (op == QLatin1String("duplicate") || op == QLatin1String("delete") || op == QLatin1String("openfile")) {
            words = QStringList{op, words.mid(1).join(QLatin1Char(' '))};
        }
        const auto inRun = [&s](const QString& path) { return QDir::cleanPath(s.absoluteRunPath(path)); };
        // (`openfile <file>`: the file opened as a double-click in the library opens it — a path
        // in the run's folder, else in the BUILT-IN library: `asset openfile Backdrops/…`.)
        // (`favorite` / `filein` / `moveto <file>`: the Favorites' steps — a path in the run's
        // folder, else in the folder the Materials Library browses: `asset favorite Metals/Gold.material`.)
        const bool favoritesStep = op == QLatin1String("favorite") || op == QLatin1String("filein") || op == QLatin1String("moveto");
        if (op == QLatin1String("openfile") && !QFileInfo::exists(inRun(words[1])) && QFileInfo(words[1]).isRelative()) {
            words[1] = QDir::cleanPath(BuiltInLibrary::root() + QLatin1Char('/') + words[1]);
        } else if (favoritesStep && !QFileInfo::exists(inRun(words[1])) && QFileInfo(words[1]).isRelative()) {
            words[1] = QDir::cleanPath(LibraryPaths::materialsDirectory() + QLatin1Char('/') + words[1]);
        } else {
            words[1] = inRun(words[1]);
        }
        if (words.size() > 2 && op != QLatin1String("rename")) {
            words[2] = inRun(words[2]);
        }
        if (op == QLatin1String("install") || op == QLatin1String("move")) {
            QDir().mkpath(words.value(2));
        } else if (op == QLatin1String("export")) {
            QDir().mkpath(QFileInfo(words.value(2)).absolutePath()); // (a save dialog names a folder that is there)
        }
        emit libraryOperationRequested(words);
    } else {
        return command.unclaimed();
    }
    return ScriptFlow::Next;
}

// --- Pictures: shotref / renderref, shotbase / renderbase, probe, render, shot ----------------
ScriptFlow VulkanWindow::scriptPictureCommand(const QString& cmd, const QStringList& w, const QString& /*line*/) {
    CommandWord      command(cmd, w);
    IkScript& s = *m_script;
    if (command.is("shotref")) {
        // shotref / renderref: the last `shot` (the last `render`) is kept as THE REFERENCE —
        // `shot.fromref` (`render.fromref`) then reads how far a later one is from it: the
        // mean difference of their channels, 0-255. For "this picture is nearer to that one
        // than to the other" — which of two readings of a normal map shows the relief a
        // height map of the same relief shows.
        s.shotReference = s.shotImage;
    } else if (command.is("renderref")) {
        s.renderReference = s.renderImage;
    } else if (command.is("shotbase")) {
        // shotbase / renderbase: the last shot (render) is kept as THE BASE — the view WITHOUT
        // the thing being compared. `shot.likeref` (`render.likeref`) is then how alike the
        // last picture's and the reference's CHANGES from the base are: +1 the same relief lit
        // the same way, -1 the relief turned over, whatever their strengths.
        s.shotBase = s.shotImage;
    } else if (command.is("renderbase")) {
        s.renderBase = s.renderImage;
    } else if (command.is("probe", 4)) {
        // probe <x> <y> <z>: a WORLD point (metres) — `render.probe.<r|g|b|a|lum>` then reads the
        // last render's picture where that point is seen (through the viewport's camera as
        // it stands: a render of the viewport's own size frames what the viewport frames).
        s.probeSet = true;
        s.probe[0] = w[1].toFloat();
        s.probe[1] = w[2].toFloat();
        s.probe[2] = w[3].toFloat();
    } else if (command.is("render", 2)) {
        // render <name> [<width> <height>] [<samples>] [<device text>|cpu] [nodenoise] [transparent]:
        // a PRODUCTION RENDER of the scene as it stands, through the render engine, run to its
        // end and saved as render/<name>.png (metrics: render.ok, render.seconds, render.mean,
        // render.covered). Of the scene as its environment lights it: a bake in flight is waited
        // for first (scriptAwaitEnvironment) — a render reads the panorama that has LANDED.
        if (scriptAwaitEnvironment("RENDER", w[1])) {
            scriptRender(w);
        }
    } else if (command.is("shot", 2)) {
        s.shotPath = s.runPath(w[1] + QStringLiteral(".png"));
        // (A shot is of the scene as its environment lights it: a bake in flight — the startup
        // panorama's, an `environment` line's, a project's — is waited for, so a shot needs no
        // `wait` of a guessed length before it. scriptAwaitEnvironment.)
        if (!scriptAwaitEnvironment("SHOT", s.shotPath)) {
            return ScriptFlow::Next;
        }
        s.awaitingShot = true;
        // (In the Cartoon Shaded mode a shot is of the textures as the settings draw them: the
        // cartoon maps still in the making are waited for — a shot must not depend on how fast
        // a worker thread was.)
        if (m_renderer->scene().isCartoon()) {
            makeToonMapsNow();
        }
        // (... and of a fitted hair as its cut-outs shade it: the bake the window makes in the
        // background is made here and now — syncHairShade.)
        if (!hairShadeInBackground()) {
            m_renderer->scene().syncAttachedOcclusion();
        }
        m_renderer->requestCapture();
        requestUpdate();
        // A window that is MINIMIZED (or hidden) draws no frame, and the shot would wait for
        // good — a run started on a desktop in use, its window put away by the user, hung at
        // its next `shot` with nothing in the log. After 20 s the shot is given up as a
        // FAILURE (the exit code counts it) and the script goes on.
        const int serial = ++s.shotSerial;
        QTimer::singleShot(20000, this, [this, serial]() {
            if (m_script && m_script->awaitingShot && m_script->shotSerial == serial) {
                m_script->awaitingShot = false;
                ++m_script->failures;
                say("[ikscript]   SHOT FAILED: no frame was drawn in 20 s (is the window minimized or hidden?) - %s\n",
                    qPrintable(m_script->shotPath));
                scriptStep();
            }
        });
        return ScriptFlow::Wait; // renderFrame calls scriptFrameRendered()
    } else {
        return command.unclaimed();
    }
    return ScriptFlow::Next;
}

// --- Lighting: light, lamp, environment ------------------------------------------------------
ScriptFlow VulkanWindow::scriptLightingCommand(const QString& cmd, const QStringList& w, const QString& line) {
    CommandWord      command(cmd, w);
    IkScript& s = *m_script;
    if (command.is("light", 3)) {
        // light <dial> <value>: one of the Environment tab's dials, as the tab sets it (no undo
        // entry; the tab's own widgets are not told). THE DIALS ARE lightingsettings.h's TABLES
        // — kLightingFloats, kLightingSwitches and kLightingChoices: a dial is named by its key
        // there (the project file's own name for it, in any case: `light shadowReach 3`), so a
        // dial added to the struct is a dial the scripts can set, with nothing to add here. What
        // is kept here is only the scripts' SHORT NAMES for some of them.
        static const struct {
            const char* name; ///< as the scripts write it
            const char* key;  ///< the dial's key in lightingsettings.h
        } kShortNames[] = {
            {"diffuse", "diffuseIntensity"},   {"specular", "specularIntensity"}, {"ambient", "ambientFill"},
            {"key", "keyIntensity"},           {"rotation", "environmentRotationDeg"}, {"azimuth", "keyAzimuthDeg"},
            {"elevation", "keyElevationDeg"},  {"rim", "rimIntensity"},           {"shadows", "shadowsEnabled"},
            {"backdrop", kLightingBackdropModeKey},
        };
        LightingSettings lighting = m_deferred.lighting;
        QString          dial = w[1];
        const float      value = w[2].toFloat();
        for (const auto& shortName : kShortNames) {
            if (dial.compare(QLatin1String(shortName.name), Qt::CaseInsensitive) == 0) {
                dial = QString::fromLatin1(shortName.key);
                break;
            }
        }
        const auto named = [&dial](const char* key) { return dial.compare(QLatin1String(key), Qt::CaseInsensitive) == 0; };
        bool       known = false;
        for (const LightingFloat& entry : kLightingFloats) {
            if (named(entry.key)) {
                lighting.*entry.member = value;
                known = true;
            }
        }
        for (const LightingSwitch& entry : kLightingSwitches) {
            if (named(entry.key)) {
                lighting.*entry.member = value != 0.0f;
                known = true;
            }
        }
        for (const LightingChoice& entry : kLightingChoices) {
            if (named(entry.key)) {
                lighting.*entry.member = static_cast<int>(value);
                known = true;
            }
        }
        if (!known) {
            say("[ikscript]   unknown light dial '%s'\n", qPrintable(w[1]));
        }
        setLightingSettings(lighting);
    } else if (command.is("lamp", 2)) {
        // lamp add <kind> | remove <n> | select <n> | aim <n> | click <n> | drag <n> <dx%> <dy%> |
        // <n> <field> <value>: the LIGHT OBJECTS (the Lights tab), each as its control or the
        // mouse does it — see scriptLamp.
        scriptLamp(w);
    } else if (command.is("outline", 2)) {
        // outline collection add | collection remove <id> | rename <kind> <id> <name> |
        // hide <kind> <id> <viewport|render> <0|1> | move <kind> <id> <collection> [<order>] |
        // select <kind> <id> [<bone>] | delete <kind> <id>: THE SCENE PANEL's edits, each as the
        // panel makes it — see scriptOutline.
        scriptOutline(w, line);
    } else if (command.is("toon", 2)) {
        // toon <key> <value> | <color key> <r> <g> <b> | style <index|name> | lines <0|1> |
        // paper <0|1> | pattern <0|1|2> | undo: THE CARTOON RENDERER's settings (the Cartoon
        // tab), as the tab sets them — see scriptToon.
        scriptToon(w);
    } else if (command.is("post", 2)) {
        // post <key> <value> | reset | undo: THE POST PROCESSING (the Render window's Post
        // Processing tab), as the tab sets it — see scriptPost.
        scriptPost(w);
    } else if (command.is("postpreview", 2)) {
        // postpreview on|off: whether the VIEWPORT previews the post processing (a test hook:
        // it is the rendered picture's alone) — see scriptPostPreview.
        scriptPostPreview(w);
    } else if (command.is("backdrop", 2)) {
        // backdrop <picture> | none: THE IMAGE BACKDROP's picture, picked as the Environment tab
        // picks it (and the Image mode with it) — see scriptBackdrop.
        scriptBackdrop(w, line);
    } else if (command.is("environment", 2)) {
        // environment <file.hdr|.exr>: the Environment tab's panorama pick (a relative path
        // resolves like `texture`'s). The bake runs off-thread: a `shot`, `uishot`, `render` or
        // `tracedwait` after it waits for the bake to land by itself (scriptAwaitEnvironment);
        // a METRIC read right after does not — `wait` before reading the key light's auto-aim.
        const QString file = s.assetPath(line.section(QLatin1Char(' '), 1).trimmed());
        setEnvironmentFile(file);
    } else {
        return command.unclaimed();
    }
    return ScriptFlow::Next;
}

} // namespace pose
