// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkanwindow_ik.cpp
 * @brief VulkanWindow's full-body-IK drag loop and the animated ground fall — the interaction
 *        state machines that run on timers.
 *
 * One of the translation units of VulkanWindow — see vulkanwindow.h for the map. The
 * IK drag is the viewport's posing gesture and its MOTION is engineered, not just its end pose
 * (CLAUDE.md, the FBIK section): the mouse only records a raw target; the 60 Hz timer is the
 * SOLE solve driver, low-pass filtering that target (IkCursorFilter, shared with the harness so
 * the app and the tests run the identical loop) and issuing it once per tick; the release hands
 * off to an ANIMATED settle on the same timer; and everything that must not overlap a settle or
 * a fall lands it first (finishIkSettle / finishGroundFall). The Model/Armature side of the loop
 * lives in scene/armatureik*.cpp — this file only drives it at the viewport's tick order.
 */

#include "vulkanwindow.h"

#include "ikdiagnostics.h"
#include "rendering/vulkanrenderer.h"
#include "scene/model.h"
#include "scene/scene.h"

#include <QTimer>
#include <QtGlobal>

#include <algorithm>
#include <cmath>
#include <utility>

namespace pose {

void VulkanWindow::onIkTick() {
    if (!m_renderer) {
        m_ikTimer->stop();
        m_ik.settling = false;
        return;
    }
    const qint64 tickStart = m_diag ? m_diag->tickBegin() : 0;
    if (m_diag && m_diag->benchActive && m_ik.dragging) {
        benchAdvance(); // the scripted cursor: moves m_ik.lastTarget along the bench path
    }
    if (m_script && m_ik.dragging) {
        scriptDragTick(); // the scripted test's cursor (vulkanwindow_script.cpp)
    }
    if (m_ik.settling) {
        // Animated release settle: one capped round per tick until the feet land (the landing
        // tick's frame is requested by finishIkSettle itself).
        if (scene().settleBoneIkTick()) {
            requestUpdate();
        } else {
            finishIkSettle();
            if (m_diag && m_diag->benchActive) {
                benchFinish();
            }
            if (m_script) {
                scriptSettled();
            }
        }
    } else if (m_ik.dragging && m_ik.hasTarget) {
        // Redraw only when the solve actually moved the pose: under a still cursor it converges
        // to the same pose every tick, and re-rendering an unchanged frame at 60 Hz would burn
        // GPU/battery for nothing (rendering is event-driven everywhere else too).
        if (issueIkTarget()) {
            m_ik.poseChanged = true; // a real edit: the release may settle + commit undo
            requestUpdate();
        }
    }
    if (m_diag) {
        glm::vec3  effector;
        const bool live = m_ik.dragging && m_ik.hasTarget && scene().ikGrabPointWorld(effector);
        m_diag->tickEnd(tickStart, live ? &effector : nullptr, m_ik.lastTarget);
    }
}

bool VulkanWindow::issueIkTarget() {
    // The raw cursor target goes through the adaptive low-pass (IkCursorFilter, shared with
    // the IK harness so the app and the tests run the identical loop) before the solve.
    return scene().dragBoneIkTo(m_ik.filter.update(m_ik.lastTarget));
}

bool VulkanWindow::beginJointGesture(const QPointF& localPos, bool scoped) {
    if (boneAt(localPos) < 0) {
        return false;
    }
    // IK: drag the grabbed point through a camera-parallel plane anchored at it — the whole body
    // following (a plain press), or with Ctrl the grabbed CHAIN alone (a limb up to the body, the
    // head and neck to the chest, the spine over a still pelvis), nothing else moving — or, by the
    // hips, the whole figure as she is posed. (Turning ONE joint is the Transform dials' job, and
    // the B / S / T mouse mode's.)
    beginIkDrag(scoped); // (takes the undo snapshot itself; committed on release)
    return true;
}

bool VulkanWindow::beginGroupGesture(const QPointF& localPos) {
    if (!m_renderer) {
        return false;
    }
    bool      wasMember = false;
    const int bone = scene().shiftPressBoneAt(static_cast<float>(localPos.x()), static_cast<float>(localPos.y()),
                                              static_cast<float>(width()), static_cast<float>(height()),
                                              m_renderer->camera(), wasMember);
    if (bone < 0) {
        return false;
    }
    // THE GROUP: the pressed joint is the primary, the rest ride with it (Armature::beginIkDrag).
    // Released without a move it is a Shift+CLICK: a new joint stays added, a member is removed
    // (mouseReleaseEvent, through m_ik.groupClickBone).
    m_ik.groupClickBone = wasMember ? bone : -1;
    if (!beginIkDrag(false) && wasMember) {
        scene().removeGroupBone(bone); // (no drag could begin: the click's removal, now)
        m_ik.groupClickBone = -1;
    }
    return true;
}

bool VulkanWindow::beginIkDrag(bool scoped) {
    // (The plane passes through the point of the bone the user took hold of — the joint itself
    // for a click on the joint — and the targets are where that point should go.)
    // (Ctrl asks for IkScope::Part, which the armature resolves by what was grabbed: the hips
    // -> the whole figure moved as she is posed, off the floor's contacts; a limb, the head, the
    // spine -> its chain alone; a finger or a toe -> its digit.)
    // THE UNDO SNAPSHOT IS TAKEN HERE, BEFORE THE ARMATURE BEGINS — its begin can itself pose: a
    // figure found hovering just over the floor on feet a lift left hanging is SET DOWN at the
    // press (Armature::beginIkDrag). Taken after it, as every caller used to, the drag's undo
    // entry returned to the pose after the set-down, never to the one the user saw; and a press
    // released without a move left her set down with no entry at all. So the pose before the
    // begin is the bracket's, and whether the begin posed is remembered for a drag that ends
    // without a settle (abortIkDrag).
    PoseSnapshot before = scene().capturePose();
    m_ik.byMouse = false; // (the mouse's press says so itself, once the drag has begun)
    m_ik.dragging = scene().beginBoneIkDrag(scoped ? IkScope::Part : IkScope::Body) &&
                    scene().ikGrabPointWorld(m_ik.planePoint);
    if (m_ik.dragging) {
        m_ik.hasTarget = false;
        m_ik.poseChanged = false;
        m_ik.posedAtPress = scene().capturePose() != before;
        m_preEditPose = std::move(before);
        if (m_diag) {
            m_diag->dragBegan();
        }
        m_ikTimer->start();
    } else if (scene().capturePose() != before) {
        // The armature's begin POSED and then could not begin: its set-down of a figure hovering
        // on hanging feet runs before the rig is asked, and the rig refuses a joint that is no
        // part of the body it solves (IkRig::beginDrag: a bone above the solve root, a merged
        // follower's own node). The figure has moved with no drag to commit it — one pose edit,
        // here, or it had no undo entry and the document did not know it had changed.
        m_preEditPose = std::move(before);
        scene().finalizePose();
        commitPoseUndo();
        requestUpdate();
    }
    return m_ik.dragging;
}

void VulkanWindow::beginIkRelease() {
    m_ik.hasTarget = false;
    m_ik.dragging = false;
    m_ik.settling = true; // the timer keeps ticking through the animated settle
}

void VulkanWindow::releaseIkDrag() {
    if (!m_ik.dragging) {
        return;
    }
    if (!m_ik.poseChanged) {
        // A CLICK on a joint: it was selected but no solve ever moved the pose — end the
        // drag with no settle and no undo (the settle would still walk a hovering
        // figure onto its ground-healed pins, turning a mere selection into an edit).
        abortIkDrag();
        if (m_ik.groupClickBone >= 0) {
            // A Shift+CLICK on a member of THE GROUP removes it (the press had made it the
            // primary, for the drag that never came).
            scene().removeGroupBone(m_ik.groupClickBone);
            m_ik.groupClickBone = -1;
        }
    } else {
        // IK release: hand off to the ANIMATED settle — the timer keeps ticking, each
        // tick relaxing the body onto its pins so hovering feet visibly land instead of
        // popping in one frame. The settled-pose hook + the undo commit run when it
        // finishes (finishIkSettle).
        beginIkRelease();
    }
}

void VulkanWindow::abortIkDrag() {
    if (!m_ik.dragging) {
        return;
    }
    scene().endBoneIkDrag();
    continueSoftBody(scene().activeFigureIndex()); // (THE SOFT BODY RUNS ON: what the drag set bouncing bounces on)
    m_ik.dragging = false;
    m_ik.hasTarget = false;
    m_ikTimer->stop();
    forgetVrDrag(); // (a controller that was carrying this drag carries nothing now)
    // The drag DID move the pose — by a solve, or already by its begin (posedAtPress) — and no
    // settle will run: the edit stays, so it must be undoable (a stale drag used to lose its
    // entry; a click that set a hovering figure down had none). NOT for a press that changed
    // nothing: a solve tick under a jittering cursor may write the channels by less than the
    // "changed" it reports, and committing whatever differs would turn such a click into an entry.
    const bool edited = m_ik.poseChanged || m_ik.posedAtPress;
    m_ik.poseChanged = false;
    m_ik.posedAtPress = false;
    if (edited) {
        scene().finalizePose();
        commitPoseUndo();
    }
}

void VulkanWindow::finishIkSettle() {
    if (!m_ik.settling) {
        return;
    }
    m_ik.settling = false;
    m_ikTimer->stop();
    forgetVrDrag(); // (… nor one whose drag the MOUSE's release sent to its settle)
    if (m_renderer) {
        scene().endBoneIkDrag();
        // THE SOFT BODY RUNS ON: the settle ended with the POSE, and a breast still bouncing — or
        // a press that cut the settle short — hands it to the soft tail, not to a snap to rest.
        continueSoftBody(scene().activeFigureIndex());
        scene().finalizePose(); // the settled-pose hook, deferred through drag AND settle
        commitPoseUndo();
        requestUpdate(); // the landed pose must show — several callers reach here on paths with
                         // no request of their own
    }
}

// --- The camera-parallel drag plane ------------------------------------------------------------
// What a drag in the viewport moves its object in: the plane through a point of the object,
// parallel to the screen — so the object stays under the pointer — which the wheel moves along
// the view. The joint drag uses the two functions below through dragPlaneHit / stepIkDepth.

bool VulkanWindow::cameraPlaneHit(const QPointF& localPos, const glm::vec3& planePoint, glm::vec3& outWorld) const {
    if (!m_renderer) {
        return false; // (a drag implies a renderer; the guard keeps the invariant explicit)
    }
    const glm::mat4 view = m_renderer->camera().view();
    const glm::vec3 planeNormal(view[0][2], view[1][2], view[2][2]); // toward the camera
    const Ray       ray = cursorRay(localPos);
    const float     denom = glm::dot(ray.direction, planeNormal);
    if (std::abs(denom) <= 1e-4f) {
        return false; // the ray runs along the plane
    }
    const float t = glm::dot(planePoint - ray.origin, planeNormal) / denom;
    if (t <= 0.0f) {
        return false; // the plane is behind the camera
    }
    outWorld = ray.origin + ray.direction * t;
    return true;
}

glm::vec3 VulkanWindow::steppedPlanePoint(const glm::vec3& planePoint, float notches) const {
    Camera&         camera = m_renderer->camera();
    const glm::mat4 view = camera.view();
    const glm::vec3 towardCamera(view[0][2], view[1][2], view[2][2]);
    const float     distance = glm::dot(planePoint - camera.position(), -towardCamera);
    // The plane may never come closer than 10cm to WHERE THE CURSOR'S RAY BEGINS: pulled through
    // (or behind) it, the cursor ray could no longer hit it and the drag would go dead. The step
    // is scaled by the CURRENT distance from the eye (floored at the same 10cm so a plane already
    // at the limit can still be pushed away), and a pull is clamped so the plane stops exactly at
    // the limit.
    // The ray begins at the eye — except in an orthographic view zoomed in past the camera's
    // near reach, where it begins Camera::orthoBehind() BEHIND the eye plane, so that what stands
    // there is seen and can be grabbed (Camera::kOrthoNearReach). The limit is measured from
    // there: measured from the eye, the first notch — either way — threw a joint grabbed behind
    // the eye plane to 10cm in front of it (the near hand 21cm into the body, in a side view
    // zoomed onto the abdomen), and no notch brought it back. Everywhere else orthoBehind() is 0.
    constexpr float kMinPlaneDistance = 0.10f;
    const float     fromRayOrigin = distance + camera.orthoBehind();
    float push = notches * kIkDepthPerWheelNotch * std::max(distance, kMinPlaneDistance);
    push = std::max(push, kMinPlaneDistance - fromRayOrigin);
    return planePoint - towardCamera * push;
}

bool VulkanWindow::dragPlaneHit(const QPointF& localPos, glm::vec3& outWorld) const {
    return cameraPlaneHit(localPos, m_ik.planePoint, outWorld);
}

void VulkanWindow::setIkTarget(const glm::vec3& target) {
    m_ik.lastTarget = target;
    if (!m_ik.hasTarget) {
        m_ik.filter.seed(m_ik.planePoint); // seed the filter at the grab point
        m_ik.hasTarget = true;
    }
}

bool VulkanWindow::stepIkDepth(float notches, const QPointF& cursorPos) {
    if (!m_renderer) {
        return false;
    }
    m_ik.planePoint = steppedPlanePoint(m_ik.planePoint, notches);
    glm::vec3 target;
    if (!dragPlaneHit(cursorPos, target)) {
        return false;
    }
    setIkTarget(target); // a wheel before any move seeds the filter at the grab point, like a move
    return true;
}

// --- Ground fall -------------------------------------------------------------------------------

void VulkanWindow::groundFigure() {
    if (!m_renderer || m_ik.dragging || m_fall.timer->isActive()) {
        return; // no renderer yet, a drag owns the pose, or a fall is already in flight
    }
    // Ground the LANDED pose, not a transient mid-settle frame — and close an open dial edit (or
    // the joint mouse mode) first: the drop takes m_preEditPose for its own bracket below, and
    // would have overwritten the snapshot under an edit still open.
    closeSettlingEdits();
    // A PROP is the selection — an OBJ, a Gaussian splat scene: IT is set on the floor, its
    // lowest point (its bounds') on y = 0, in one step. Until 2026-12-01 the button did nothing
    // here, silently: it asked for the active FIGURE, which there is none of while a static model
    // is selected. A static model has no pose, so this is its model transform — no fall, and no
    // undo entry, like its rows on the Properties tab — but it is saved with the project.
    // (jointTransform().figure.isStatic is the Properties tab's own test for it: a static model is
    // the selection and no figure is the posing target.)
    if (jointTransform().figure.isStatic) {
        const int sel = scene().selectedModelIndex();
        Model*    prop = sel >= 0 ? scene().modelAt(static_cast<std::size_t>(sel)) : nullptr;
        float     low = 0.0f;
        if (prop != nullptr && prop->groundGap(low) && std::abs(low) > 1e-4f) {
            prop->translateY(-low);
            markProjectDirty();
            requestUpdate();
        }
        return;
    }
    float lowestY = 0.0f;
    if (!scene().figureGroundGap(lowestY)) {
        return; // nothing to ground
    }
    const int figure = scene().activeFigureIndex(); // the figure figureGroundGap measured
    // THE HANGING FEET COME DOWN FLAT (Armature::beginHangFeetLanding): a figure lifted off the
    // floor and let go of in the air hangs her feet — rolled onto their balls, pointed — and
    // dropped as she hangs she landed standing on the tips of her toes. Feet still as the lift left
    // them go flat through the fall; so the drop is measured to where she will STAND: on her soles.
    const bool hangFeet = scene().beginHangFeetLanding(figure);
    PoseSnapshot hangingPose;
    if (hangFeet) {
        hangingPose = scene().capturePose();
        scene().poseHangFeet(figure, 0.0f);
        scene().figureGroundGap(lowestY);
    }
    if (std::abs(lowestY) < 1e-4f) {
        if (hangFeet) {
            // (Her soles are on the floor already — set down on her toes by a Ctrl carry: the feet
            // go flat where she is, one pose edit.)
            scene().endHangFeetLanding(figure);
            m_preEditPose = hangingPose;
            scene().finalizePose();
            commitPoseUndo();
            requestUpdate();
        }
        return; // already resting on the floor
    }
    // The drop goes into her POSE (the root's pose translation: Armature::shiftPoseY), so grounding
    // is a pose edit: one undo step, committed when she has landed (and her landing's bounce is
    // over) — or at once, below.
    m_preEditPose = hangFeet ? hangingPose : scene().capturePose();
    if (lowestY < 0.0f) {
        // Sunk into the floor: nothing falls upward — lift it out in one step.
        scene().endHangFeetLanding(figure);
        scene().translateModelY(figure, -lowestY);
        scene().finalizePose();
        commitPoseUndo();
        requestUpdate();
        return;
    }
    if (hangFeet) {
        scene().poseHangFeet(figure, 1.0f); // (as they hang again: the fall brings them flat, onFallTick)
    }
    // Hovering: FALL. The timer applies the free-fall curve's increments (onFallTick) to THIS
    // figure: the drop lands on the one that started falling.
    m_fall.figure = figure;
    m_fall.height = lowestY;
    m_fall.dropped = 0.0f;
    m_fall.lastT = 0.0f;
    m_fall.hangFeet = hangFeet;
    m_fall.clock.start();
    m_fall.timer->start();
}

void VulkanWindow::onFallTick() {
    if (!m_renderer) {
        m_fall.timer->stop();
        return;
    }
    if (m_script && sender() == m_fall.timer) {
        // Under a SCRIPTED run the script's `wait` ticks drive the fall (scriptWaitTick), so the
        // fall and the wait count the same ticks; the timer only says a fall is in flight.
        return;
    }
    // Under a SCRIPTED run the fall and the landing bounce keep script time — a sixtieth a tick —
    // instead of the wall clock: a `shot` reads the frame back off the GPU and stalls a frame,
    // the dip ran on meanwhile, and the landing gallery's knee reading at a fixed tick differed
    // every run (2026-11-07: 6, 14, 19 degrees against a gate of 20 where the dip reaches 47).
    const float t = m_script ? m_fall.lastT + 1.0f / 60.0f : static_cast<float>(m_fall.clock.nsecsElapsed()) * 1e-9f;
    const float dt = t > m_fall.lastT ? t - m_fall.lastT : 1.0f / 60.0f;
    m_fall.lastT = t;
    if (m_fall.bouncing) {
        // The landing bounce: the pose for this moment, until the bounce is over — then the
        // pose she landed in, exactly (and the soft body, still moving, on in the soft tail).
        if (!scene().landingBounceTick(m_fall.figure, t - m_fall.landedAt)) {
            scene().endLandingBounce(m_fall.figure);
            continueSoftBody(m_fall.figure);
            m_fall.timer->stop();
            m_fall.bouncing = false;
            m_fall.figure = -1;
            commitGroundDrop();
        }
        requestUpdate();
        return;
    }
    if (m_fall.height <= 0.0f) {
        m_fall.timer->stop();
        return;
    }
    constexpr float kGravity = 9.81f; // m/s², world units are metres
    const float dropped = std::min(m_fall.height, 0.5f * kGravity * t * t);
    const float dy = dropped - m_fall.dropped;
    if (dy > 0.0f) {
        scene().translateModelY(m_fall.figure, -dy);
        if (m_fall.hangFeet) {
            // (THE HANGING FEET: flat over the last of the fall, never through the floor.)
            scene().poseHangFeetForFall(m_fall.figure, m_fall.height - dropped, m_fall.height);
        }
        m_fall.dropped = dropped;
        scene().tickSoftBody(m_fall.figure, dt); // (THE SOFT BREASTS: weightless on the way down)
        requestUpdate();
    }
    if (dropped >= m_fall.height) {
        // Landed — at sqrt(2 g h), which is what the legs now absorb if she came down on her
        // feet (the bounce runs on from here, on this timer and clock); else the fall is over.
        const float height = m_fall.height;
        m_fall.height = 0.0f;
        m_fall.dropped = 0.0f;
        if (m_fall.hangFeet) {
            scene().poseHangFeet(m_fall.figure, 0.0f); // (landed: on her soles, exactly)
            scene().endHangFeetLanding(m_fall.figure);
            m_fall.hangFeet = false;
        }
        if (scene().beginLandingBounce(m_fall.figure, std::sqrt(2.0f * kGravity * height))) {
            m_fall.bouncing = true;
            // (The bounce's clock starts at THIS tick, which landed her: the fall has ticked her —
            // the soft body with her — up to now. From sqrt(2h/g), the instant the fall's curve
            // met the floor, the bounce's first tick also integrated the time between that and
            // this tick, up to two ticks' worth.)
            m_fall.landedAt = t;
        } else {
            // (Landed with nothing to absorb — not on her feet: the breasts' spring settles on in
            // the soft tail. It had a timer of its own here, of one second.)
            continueSoftBody(m_fall.figure);
            m_fall.timer->stop();
            m_fall.figure = -1;
            commitGroundDrop();
        }
    }
}

// --- THE SOFT TAIL ------------------------------------------------------------------------------
// THE SOFT BODY RUNS ON (2026-12-08). The breasts', buttocks' and thighs' springs used to belong to
// whatever moved them: a drag ticked them to rest in its settle and snapped them there at its end,
// so a press during that settle — or during a landing's bounce — ended the bounce at once, and
// nothing that was not a drag (a Transform dial, B / S / T, the Figure group) ever set them moving.
// Here they tick on by themselves until they rest; a drag of the figure takes them over where they
// are (its ticks go on from the springs' state), and a dial's change is primed before it is made,
// so the next tick reads it as motion.

namespace {
/// The most ticks a figure stays in the soft tail (five seconds): a spring that never comes to rest
/// (a breast a limb holds as it hunts) is settled then. The drag's settle stopped at 120 ticks for
/// pose and springs together.
constexpr int kSoftTailMostTicks = 300;
/// POSESTUDIO_SOFTBODY_TAIL_IN_DRAG=1: the A/B — the soft body is the drag's again (Model sets no
/// tail outside), a dial does not prime it, and a press during a landing's bounce settles it.
const bool kSoftTailInDrag = qEnvironmentVariableIsSet("POSESTUDIO_SOFTBODY_TAIL_IN_DRAG");
} // namespace

bool VulkanWindow::softBodyTickedElsewhere(int index) const {
    if (!m_renderer) {
        return false;
    }
    // (A drag ticks the soft body from its first solve on: a press held before the mouse moves
    // has no target and no tick, and the tail goes on meanwhile — handed over, a bounce froze
    // for as long as the button was held still.)
    const bool drag = ((m_ik.dragging && m_ik.hasTarget) || m_ik.settling) &&
                      index == scene().activeFigureIndex();
    const bool fall = m_fall.timer != nullptr && m_fall.timer->isActive() && index == m_fall.figure;
    return drag || fall;
}

void VulkanWindow::continueSoftBody(int index, int minTicks) {
    if (!m_renderer || index < 0) {
        return;
    }
    auto it = std::find_if(m_softTail.figures.begin(), m_softTail.figures.end(),
                           [index](const SoftTailEntry& e) { return e.figure == index; });
    if (minTicks <= 0 && !scene().softBodyMoving(index) && (it == m_softTail.figures.end() || it->ticks >= it->minTicks)) {
        // (Nothing moves: at rest exactly, as the drag's own end left it.)
        scene().settleSoftBody(index);
        if (it != m_softTail.figures.end()) {
            m_softTail.figures.erase(it);
        }
        return;
    }
    if (it == m_softTail.figures.end()) {
        m_softTail.figures.push_back(SoftTailEntry{index, 0, minTicks});
    } else {
        it->minTicks = std::max(it->minTicks - it->ticks, minTicks); // (what was left of the least, or the new least)
        it->ticks = 0;
    }
    if (!m_softTail.timer->isActive()) {
        m_softTail.timer->start();
    }
}

void VulkanWindow::onSoftTailTick() {
    if (m_script) {
        return; // (under a script the script's own ticks drive the tail: scriptWaitTick, scriptStep)
    }
    softTailStep();
}

bool VulkanWindow::softTailStep() {
    bool ticked = false;
    if (!m_renderer) {
        m_softTail.figures.clear();
    }
    for (std::size_t i = 0; i < m_softTail.figures.size();) {
        SoftTailEntry& e = m_softTail.figures[i];
        if (softBodyTickedElsewhere(e.figure)) {
            ++i; // (its drag or its fall ticks it meanwhile; handed back at their end)
            continue;
        }
        const bool moving = scene().tickSoftBody(e.figure, 1.0f / 60.0f);
        ticked = true;
        ++e.ticks;
        if ((moving || e.ticks < e.minTicks) && e.ticks < kSoftTailMostTicks) {
            ++i;
            continue;
        }
        scene().settleSoftBody(e.figure);
        m_softTail.figures.erase(m_softTail.figures.begin() + static_cast<std::ptrdiff_t>(i));
    }
    if (m_softTail.figures.empty()) {
        m_softTail.timer->stop();
    }
    if (ticked) {
        requestUpdate();
    }
    return ticked;
}

void VulkanWindow::primeDialSoftBody() {
    if (!m_renderer || m_editStaticModel >= 0 || kSoftTailInDrag) {
        return; // (a static model's rows: no soft body)
    }
    scene().primeSoftBody(scene().activeFigureIndex());
}

void VulkanWindow::continueDialSoftBody() {
    if (!m_renderer || m_editStaticModel >= 0 || kSoftTailInDrag) {
        return;
    }
    continueSoftBody(scene().activeFigureIndex(), 3); // (the change is felt at the next tick: ticked at least that far)
}

void VulkanWindow::softTailModelRemoved(int index) {
    for (std::size_t i = 0; i < m_softTail.figures.size();) {
        SoftTailEntry& e = m_softTail.figures[i];
        if (e.figure == index) {
            m_softTail.figures.erase(m_softTail.figures.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (e.figure > index) {
            --e.figure;
        }
        ++i;
    }
    if (m_softTail.figures.empty()) {
        m_softTail.timer->stop();
    }
}

void VulkanWindow::softTailModelInserted(int index) {
    for (SoftTailEntry& e : m_softTail.figures) {
        if (e.figure >= index) {
            ++e.figure;
        }
    }
}

void VulkanWindow::commitGroundDrop() {
    // The drop is in her pose: the settled-pose hook, and one undo entry (against the snapshot
    // groundFigure took; a no-op when nothing moved).
    scene().finalizePose();
    commitPoseUndo();
}

void VulkanWindow::finishGroundFall() {
    if (!m_fall.timer->isActive()) { // (the timer is made in the constructor: never null)
        return;
    }
    m_fall.timer->stop();
    if (m_renderer && m_fall.hangFeet) {
        // (Cut short in the air: the feet land flat all the same — the drop was measured to her soles.)
        scene().poseHangFeet(m_fall.figure, 0.0f);
        scene().endHangFeetLanding(m_fall.figure);
    }
    m_fall.hangFeet = false;
    if (m_renderer && m_fall.bouncing) {
        scene().endLandingBounce(m_fall.figure); // (the pose she landed in: the bounce changes nothing)
        requestUpdate();
    } else if (m_renderer && m_fall.height > m_fall.dropped) {
        // (Completed at once, the fall has no landing to absorb: no bounce.)
        scene().translateModelY(m_fall.figure, -(m_fall.height - m_fall.dropped));
        requestUpdate();
    }
    if (m_renderer && m_fall.figure >= 0) {
        // (Whatever ended the fall — a press mid-air or mid-bounce included: the soft body goes on
        // from where it was, in the soft tail or in the drag the press begins. Settled here, as it
        // was from 2026-11-07, a press cut a landing's bounce short and the breasts snapped to rest.)
        if (kSoftTailInDrag) {
            scene().settleSoftBody(m_fall.figure);
        } else {
            continueSoftBody(m_fall.figure);
        }
        requestUpdate();
    }
    m_fall.height = 0.0f;
    m_fall.dropped = 0.0f;
    m_fall.bouncing = false;
    m_fall.figure = -1;
    if (m_renderer) {
        commitGroundDrop();
    }
}

} // namespace pose
