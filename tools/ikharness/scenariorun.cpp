// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file scenariorun.cpp
 * @brief ScenarioRun (see scenariorun.h): one scenario run on the real Armature and measured. The
 *        scripted cursor mirrors VulkanWindow::benchAdvance, and every per-tick measurement is
 *        taken from the Armature's world positions exactly as the viewport would render them.
 *
 * The file reads in the run's order: the constructor, run() (the whole sequence on one screen),
 * what happens before the measured drag, one tick of it, mouse-up and the end, and last the
 * measures the steps share. The trace probes (IK_HARNESS_*) are listed first.
 */

#include "scenariorun.h"

#include "simulator_detail.h"

#include "armature.h"
#include "balancecontroller.h"
#include "bodyvolume.h"
#include "cursorfilter.h"
#include "ikmath.h"
#include "ikrig.h"
#include "softbodysettings.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace pose;

namespace ikharness {

// --- The trace probes of the scenario runner (the environment, read once: it does not change
// while the harness runs). Each prints from inside the measured drag; none changes a measurement.
namespace {

/// IK_HARNESS_POSE_TRACE=1: the pose at the first ticks any joint jumps (below), and the joints the
/// drag rotated most, at mouse-up.
const bool kJumpTrace = std::getenv("IK_HARNESS_POSE_TRACE") != nullptr;
/// IK_HARNESS_POSE_TRACE=<n> > 1: that many ticks instead of the first six.
const int kJumpDumpLimit = std::max(6, std::atoi(std::getenv("IK_HARNESS_POSE_TRACE") ? std::getenv("IK_HARNESS_POSE_TRACE") : "0"));
/// IK_HARNESS_POSE_TRACE_MM=<mm> lowers the dump's threshold from 30mm: a hold-still gate of 25
/// that fails at 27 names its joint that way.
const double kJumpDumpM = std::getenv("IK_HARNESS_POSE_TRACE_MM") != nullptr
                              ? std::atof(std::getenv("IK_HARNESS_POSE_TRACE_MM")) * 0.001
                              : 0.03;
/// The jump dumps printed so far — ONE counter for the whole process: the limit is on the first
/// dumps of a harness run, not of a scenario.
int g_jumpDumps = 0;
/// IK_HARNESS_PENETRATION_TRACE=1: every joint that goes over 1cm through the floor, as it does.
const bool kPenTrace = std::getenv("IK_HARNESS_PENETRATION_TRACE") != nullptr;
/// IK_HARNESS_ASYMMETRY_TRACE=2: the worst left/right pair, per tick, once it passes 5mm.
const bool kAsymTick = std::getenv("IK_HARNESS_ASYMMETRY_TRACE") != nullptr &&
                       std::getenv("IK_HARNESS_ASYMMETRY_TRACE")[0] == '2';
/// IK_HARNESS_VOLUME_TRACE=1: the applied pose's deepest joint in a body volume, per tick.
const bool kVolTrace = std::getenv("IK_HARNESS_VOLUME_TRACE") != nullptr;
/// IK_HARNESS_ARM_TRACE=1: the left arm's channels and the hand's place, per tick.
const bool kArmTrace = std::getenv("IK_HARNESS_ARM_TRACE") != nullptr;
/// IK_HARNESS_TRUNK_TRACE=1: the cursor, the grab, the hip, a knee, the pins and the spine, per tick.
const bool kTrunkTrace = std::getenv("IK_HARNESS_TRUNK_TRACE") != nullptr;
/// IK_HARNESS_SOFT_BREASTS=1: EVERY scenario runs with the soft body's breasts on, as the
/// application ships (a lever: what a full bust does to a gesture when it gives, beside what it
/// does rigid — the harness's own default, the engine as it was).
const bool kSoftBreastsEverywhere = std::getenv("IK_HARNESS_SOFT_BREASTS") != nullptr;
/// IK_HARNESS_LEG_TRACE=1: the leg diagnostics per tick (and IK_HARNESS_EULER_TICKS's channels).
const bool kLegTrace = std::getenv("IK_HARNESS_LEG_TRACE") != nullptr;

/// An angle (degrees) wrapped into (-180, 180].
float wrapDeg(float d) {
    while (d > 180.0f) d -= 360.0f;
    while (d <= -180.0f) d += 360.0f;
    return d;
}

} // namespace

ScenarioRun::SoftBreasts::SoftBreasts(bool want)
    : on(want),
      wasEnabled(softbody::g_enabled),
      wasMotion(softbody::g_breastMotion),
      wasStrength(softbody::g_breastStrength),
      wasBounce(softbody::g_breastBounce) {
    if (on) {
        softbody::setEnabled(true);
        softbody::setBreastMotion(true, 1.0f, 1.0f);
    }
}

ScenarioRun::SoftBreasts::~SoftBreasts() {
    if (on) {
        softbody::setEnabled(wasEnabled);
        softbody::setBreastMotion(wasMotion, wasStrength, wasBounce);
    }
}

ScenarioRun::ScenarioRun(const std::vector<ArmatureBone>& baseBones_, const Scenario& sc_, bool verbose_)
    : baseBones(baseBones_),
      sc(sc_),
      verbose(verbose_),
      softBreasts(sc_.softBreasts || kSoftBreastsEverywhere),
      // One scaled copy for the whole run (a child-scale scenario); the base list otherwise.
      scaled(sc_.scale == 1.0f ? std::vector<ArmatureBone>{} : scaledBones(baseBones_, sc_.scale)),
      bones(sc_.scale == 1.0f ? baseBones_ : scaled) {
    // (Sized first: a phase that indexes r.phases[0] on a run that failed early — a bone the rig
    // lacks — must read an empty PhaseStats, not an empty vector's end.)
    r.phases.resize(sc.path.size() > 1 ? sc.path.size() - 1 : 0);
    for (std::size_t s = 0; s + 1 < sc.path.size(); ++s) {
        r.phases[s].label = sc.path[s + 1].label;
    }
    arm.build(bones);
    applyBodyMesh(arm, sc.scale);
    // The rig from the start, as the app has it from the import on (Model::Model): a canonical
    // name a pin or a pre-pose speaks that is none of this rig's names resolves through the rig
    // standard's roles, which the rig holds (bonealiases.h) — and the alias layer would build the
    // rig itself for such a name, behind a lookup that looks const. Built here, so that no lookup
    // has that side effect, and after the mesh: it is the rig the first drag would have built.
    arm.prepareIkRig();
    n = arm.boneCount();
    // (... and the per-bone results likewise, before the first early return: a failed run hands
    // them back zeroed at their full size, so a phase that indexes one for a bone its own probe
    // resolved reads a zero and not past an empty vector's end.)
    r.startPos.assign(n, glm::vec3(0.0f));
    r.dragEndPos.assign(n, glm::vec3(0.0f));
    r.endPos.assign(n, glm::vec3(0.0f));
    r.restPos.assign(n, glm::vec3(0.0f));
    r.startEuler.assign(n, glm::vec3(0.0f));
    r.endEuler.assign(n, glm::vec3(0.0f));
    r.endPalm.assign(n, glm::vec3(0.0f));
}

RunResult ScenarioRun::run() {
    // (Read before anything is posed: the armature stands at its bind here, with its rig.)
    asymmetryRest = restAsymmetry(arm);
    // --- Before the measured drag: the pose it starts from
    if (!applyPrePose()) {
        return r;
    }
    applyHover();
    if (!sc.pinsAfterBefore && !applyUserPins()) {
        return r;
    }
    captureRest();
    if (!runPreludes()) {
        return r;
    }
    if (sc.resetAfterBefore) {
        arm.resetPose(); // (Reset Pose: every channel to zero, the pose translation too)
        if (!applyPrePose()) {
            return r;
        }
    }
    for (const auto& [bone, euler] : sc.fkAfterBefore) { // (a dial turned between two drags)
        if (!arm.setBoneRotation(resolveBoneName(arm, bone), euler)) {
            r.error = "fk bone not found: " + bone;
            return r;
        }
    }
    if (sc.pinsAfterBefore && !applyUserPins()) {
        return r;
    }
    // --- The measured drag: press, one solve per 60 Hz tick, mouse-up, the settle, the end
    if (!takeGrab() || !beginDrag()) {
        return r;
    }
    captureDragStart();
    seedTickState();
    while (dragTick()) {
    }
    if (!r.error.empty()) { // (the pose went non-finite mid-drag: a failed run, not a measured one)
        arm.endIkDrag();
        return r;
    }
    atMouseUp();
    if (sc.release) {
        runSettle();
        if (!r.error.empty()) {
            arm.endIkDrag();
            return r;
        }
    }
    measureEnd(); // (what is read BEFORE the drag ends)
    arm.endIkDrag();
    traceEulers();
    assembleResult(); // (... and what is read after)
    r.ok = true;
    if (verbose) {
        printProfile();
    }
    return std::move(r);
}

// --- Before the measured drag

bool ScenarioRun::applyPrePose() {
    for (const auto& [bone, euler] : sc.prePose) {
        if (!arm.setBoneRotation(resolveBoneName(arm, bone), euler)) {
            r.error = "pre-pose bone not found: " + bone;
            return false;
        }
    }
    return true;
}

void ScenarioRun::applyHover() {
    if (sc.hover != 0.0f) {
        auto pose = arm.capturePose();
        // The rig root is the first multi-child descendant of the anatomical root (the hip on
        // real figures); the hover goes on the hip's pose translation like the engine writes it.
        int root = resolveBone(arm, "hip");
        if (root < 0) {
            root = 0;
        }
        pose.emplace_back("@trans:" + arm.boneName(static_cast<std::size_t>(root)),
                          glm::vec3(0.0f, sc.hover, 0.0f));
        arm.applyPose(pose);
    }
}

bool ScenarioRun::applyUserPins() {
    for (const std::string& pin : sc.userPins) {
        const int idx = resolveBone(arm, pin);
        if (idx < 0) {
            r.error = "pin bone not found: " + pin;
            return false;
        }
        arm.setSelectedBone(idx);
        arm.togglePinSelectedBone();
    }
    for (std::size_t k = 0; k < sc.joined.size(); ++k) {
        const auto& [first, second] = sc.joined[k];
        const int a = resolveBone(arm, first);
        const int b = resolveBone(arm, second);
        if (a < 0 || b < 0) {
            r.error = "joined-pin bone not found: " + (a < 0 ? first : second);
            return false;
        }
        if (!arm.pinBonesTogether(a, b)) {
            r.error = "the joints cannot be pinned together: " + first + " + " + second;
            return false;
        }
        // Its PIN POINTS, where the scenario moves them (Scenario::joinedPoints).
        if (k >= sc.joinedPoints.size()) {
            continue;
        }
        const int pin = arm.findJoinedPin(a, b);
        const Scenario::JoinedPoints& points = sc.joinedPoints[k];
        const std::string* const      onto[2] = {&points.boneA, &points.boneB};
        const float                   shares[2] = {points.shareA, points.shareB};
        const int                     joints[2] = {a, b};
        for (int side = 0; side < 2; ++side) {
            if (onto[side]->empty()) {
                continue;
            }
            const int bone = resolveBone(arm, *onto[side]);
            const int end = arm.joinedPins()[static_cast<std::size_t>(pin)].a == joints[side] ? 0 : 1;
            if (bone < 0 || !arm.setJoinedPinPointOnSegment(static_cast<std::size_t>(pin), end, bone, shares[side])) {
                r.error = "the pin point cannot be moved onto: " + *onto[side];
                return false;
            }
        }
    }
    return true;
}

void ScenarioRun::captureRest() {
    // Where every joint sits before the preludes (Scenario::toRest).
    restPos.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        restPos[i] = arm.boneWorldPosition(i);
    }
}

bool ScenarioRun::runPreludes() {
    // The drags made and released before the measured one (the window's sequence: press, the
    // 60 Hz ticks through the cursor filter, mouse-up, the settle, the end).
    for (const PreludeDrag& pre : sc.before) {
        const int g = resolveBone(arm, pre.grab);
        if (g < 0) {
            r.error = "prelude grab bone not found: " + pre.grab;
            return false;
        }
        arm.setSelectedBone(g);
        if (!arm.beginIkDrag()) {
            r.error = "prelude beginIkDrag failed";
            return false;
        }
        const glm::vec3 start = arm.boneWorldPosition(static_cast<std::size_t>(g));
        IkCursorFilter preFilter;
        preFilter.seed(start);
        const int total = pre.moveTicks + pre.holdTicks;
        for (int t = 1; t <= total; ++t) {
            const float f = pre.moveTicks > 0
                                ? std::min(1.0f, static_cast<float>(t) / static_cast<float>(pre.moveTicks))
                                : 1.0f;
            arm.dragIkTo(preFilter.update(start + pre.offset * f));
        }
        for (int k = 0; k < 600 && arm.settleIkTick(); ++k) {
        }
        arm.endIkDrag();
    }
    return true;
}

bool ScenarioRun::takeGrab() {
    r.grabIndex = resolveBone(arm, sc.grab);
    if (r.grabIndex >= 0) {
        arm.setSelectedBone(r.grabIndex);
        if (sc.grabShare >= 0.0f) {
            arm.setIkGrabOnSegment(r.grabIndex, sc.grabShare);
        } else if (glm::length(sc.grabOffset) > 0.0f) {
            arm.setIkGrabPoint(r.grabIndex, arm.boneWorldPosition(static_cast<std::size_t>(r.grabIndex)) + sc.grabOffset);
        } else if (arm.selectedBone() != r.grabIndex) {
            // (A bone of the FACE RIG selects the head — Armature::posingBone: what the user has
            // hold of is then the point where the named bone is, as a click on the face leaves it.)
            arm.setIkGrabPoint(r.grabIndex, arm.boneWorldPosition(static_cast<std::size_t>(r.grabIndex)));
        }
    }
    if (r.grabIndex < 0) {
        r.error = "grab bone not found: " + sc.grab;
        return false;
    }
    for (const std::string& name : sc.alsoGrab) { // (THE GROUP: after the selection, which clears it)
        const int member = resolveBone(arm, name);
        if (member < 0) {
            r.error = "group bone not found: " + name;
            return false;
        }
        arm.toggleGroupBone(member);
    }
    return true;
}

bool ScenarioRun::beginDrag() {
    grabPointStart = arm.ikGrabPointWorld();
    r.startEuler.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        r.startEuler[i] = arm.boneEuler(i);
    }
    if (!arm.beginIkDrag(sc.scoped ? pose::IkScope::Part : pose::IkScope::Body)) {
        r.error = "beginIkDrag failed";
        return false;
    }
    rig = arm.ikRig();
    // (What the pose brings with it — the drag's own is what it adds. The drag has just allowed
    // each overlap it found, so the measure itself reads nothing of them: the deepest allowance is
    // how deep the pose stood.)
    r.skinPenetrationStart = std::max(skinPenetration(arm), static_cast<double>(rig->skinDeepestAllowance()));
    // The STANDING contacts (the feet): a floor contact the pose made — a kneeling knee, a hand
    // on the floor, seeded as a live pin — may lift off, which is not a foot drifting.
    for (std::size_t p = 0; p < rig->pins().size(); ++p) {
        if (!rig->pinIsUser(p) && !rig->pinIsLive(p)) {
            r.contactPins.push_back(rig->pins()[p].node);
        }
    }
    r.startPos.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        r.startPos[i] = arm.boneWorldPosition(i);
    }
    r.grabStart = grabPointStart;
    r.grabEulerStart = arm.boneEuler(static_cast<std::size_t>(r.grabIndex));
    path = sc.path;
    r.restPos = restPos;
    if (sc.toRest) {
        const glm::vec3 home = restPos[static_cast<std::size_t>(r.grabIndex)] - r.grabStart;
        for (Waypoint& w : path) {
            if (glm::length(w.offset) > 0.0f) {
                w.offset = home;
            }
        }
    }
    return true;
}

void ScenarioRun::captureDragStart() {
    startEuler.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        startEuler[i] = arm.boneEuler(i);
    }
    for (const int c : r.contactPins) {
        contactStart.push_back(r.startPos[static_cast<std::size_t>(c)]);
        // Bind height: the local translations summed (the armature's transform is identity).
        float y = 0.0f;
        for (int cur = c; cur >= 0; cur = arm.boneParent(static_cast<std::size_t>(cur))) {
            y += bones[static_cast<std::size_t>(cur)].localBindTranslation.y;
        }
        r.contactBindMinY = std::min(r.contactBindMinY, static_cast<double>(y));
    }
    // User-pin state (world position + rotation at drag start).
    for (const std::string& pin : sc.userPins) {
        const int idx = resolveBone(arm, pin);
        userPinIdx.push_back(idx);
        userPinPos.push_back(arm.boneWorldPosition(static_cast<std::size_t>(idx)));
        userPinRot.push_back(glm::mat3(arm.poseGlobal(static_cast<std::size_t>(idx))));
    }
    // Joined-pin state: each pair's bones and how far apart they stand at the press — its two PIN
    // POINTS where the scenario moved them (joinedPin: the Armature's pin, -1 for a pair whose
    // points are its joints, measured off the joints themselves as ever).
    for (std::size_t k = 0; k < sc.joined.size(); ++k) {
        const int a = resolveBone(arm, sc.joined[k].first);
        const int b = resolveBone(arm, sc.joined[k].second);
        joinedIdx.emplace_back(a, b);
        joinedPin.push_back(k < sc.joinedPoints.size() ? arm.findJoinedPin(a, b) : -1);
        joinedDist.push_back(joinedDistanceNow(k));
    }
    hip = resolveBone(arm, "hip");
    head = resolveBone(arm, "head");
    r.gazeStartDeg = headAxisElevation(glm::vec3(0.0f, 0.0f, 1.0f));
    noteSymmetry();
    chest = resolveBone(arm, "chest");
    // The feet, for the suspension / floor checks; the hands, for the live-contact phases.
    for (const char* f : {"lFoot", "rFoot"}) {
        const int idx = resolveBone(arm, f);
        if (idx >= 0) {
            feet.push_back(idx);
        }
    }
    for (const char* h : {"lHand", "rHand"}) {
        const int idx = resolveBone(arm, h);
        if (idx >= 0) {
            hands.push_back(idx);
        }
    }
    // Bind heights of every joint (penetration check).
    bindY.assign(n, 0.0f);
    {
        for (std::size_t i = 0; i < n; ++i) {
            const int p = bones[i].parent;
            bindY[i] = bones[i].localBindTranslation.y + (p >= 0 ? bindY[static_cast<std::size_t>(p)] : 0.0f);
        }
    }

    for (const int f : feet) {
        r.feetBindMinY = std::min(r.feetBindMinY, static_cast<double>(bindY[static_cast<std::size_t>(f)]));
    }

    // Body joints (below the rig root) — the floor rule applies to these only.
    bodyNode.assign(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        for (int cur = static_cast<int>(i); cur >= 0; cur = arm.boneParent(static_cast<std::size_t>(cur))) {
            if (cur == rig->rootNode()) {
                bodyNode[i] = 1;
                break;
            }
        }
    }
    findLegs();
    for (const int c : r.contactPins) {
        contactStartRot.push_back(glm::mat3(arm.poseGlobal(static_cast<std::size_t>(c))));
    }
}

void ScenarioRun::noteSymmetry() {
    // (Only the bones BELOW the hips: the figure's and a follower's scene nodes stand at the origin
    // whatever the body does.)
    belowHips.assign(arm.boneCount(), hip < 0 ? 1 : 0);
    for (std::size_t i = 0; i < arm.boneCount() && hip >= 0; ++i) {
        const int parent = arm.boneParent(i);
        belowHips[i] = static_cast<int>(i) == hip || (parent >= 0 && belowHips[static_cast<std::size_t>(parent)]);
    }
    r.asymmetryStart = asymmetryNow();
    // (What the RIG itself is lopsided by, at rest - a character's morphs need not be symmetric -
    // is asymmetryRest, read by run() off this armature at its bind. Until 2026-12-01 it was read
    // here off a SECOND armature built from the bones alone, with no rig: Armature::pairMirrorsByRole
    // runs when the rig is built, so on a rig whose sides pair only by role - an imported one in
    // another naming convention - every such bone read as a centre bone centimetres off the plane,
    // the rig as lopsided, and the gate below could not fire on any run, with nothing to say so.)
    {
        const auto centreBone = [&](const std::string& name) {
            const int idx = resolveBone(arm, name);
            return idx >= 0 && arm.mirrorBone(static_cast<std::size_t>(idx)) == idx;
        };
        bool symmetric = centreBone(sc.grab) && sc.cursorNoise == 0.0f;
        for (const Waypoint& w : sc.path) {
            symmetric = symmetric && std::abs(w.offset.x) < 1.0e-6f;
        }
        for (const PreludeDrag& pre : sc.before) {
            symmetric = symmetric && centreBone(pre.grab) && std::abs(pre.offset.x) < 1.0e-6f;
        }
        for (const std::string& pin : sc.userPins) {
            symmetric = symmetric && centreBone(pin);
        }
        // (The pose the measured drag FOUND says whether the pre-pose and the preludes were.)
        // ... and only on a rig that is ITSELF symmetric (every base figure is, to 0.0002mm): a
        // character's is not quite, and a body's own asymmetry is amplified, rightly — a leg a
        // millimetre longer stands 4 degrees more bent at the knee under a level pelvis (its length
        // goes as the SQUARE of the knee's angle near straight: 18mm at the knee), and skin that
        // differs left to right kneels 9mm askew on a perfectly symmetric skeleton.
        r.symmetricGesture = symmetric && asymmetryRest < kSymmetricRig && r.asymmetryStart < 0.005;
        r.asymmetryGateMm = sc.asymmetryGateMm;
    }
    if (std::getenv("IK_HARNESS_ASYMMETRY_TRACE") != nullptr) {
        for (std::size_t i = 0; i < arm.boneCount(); ++i) {
            if (belowHips[i] && arm.mirrorBone(i) >= static_cast<int>(i) && asymmetryOf(i) > 0.02) {
                std::printf("  [asymmetry] %s | %s: %.1f mm at the start\n", arm.boneName(i).c_str(),
                            arm.boneName(static_cast<std::size_t>(arm.mirrorBone(i))).c_str(), asymmetryOf(i) * 1000.0);
            }
        }
    }
}

void ScenarioRun::findLegs() {
    // Leg diagnostics (see RunResult): each leg's hip socket, thigh twist bone (its one free
    // channel = the widest authored range), knee and ankle. (Each contact-pinned foot's
    // drag-start rotation is read right after, in captureDragStart.)
    for (const char* side : {"l", "r"}) {
        Leg leg;
        const std::string s(side);
        leg.socket = resolveBone(arm, s + "Thigh");
        leg.twist = resolveBone(arm, s + "ThighTwist");
        leg.knee = resolveBone(arm, s + "Shin");
        leg.ankle = resolveBone(arm, s + "Foot");
        if (leg.socket < 0 || leg.knee < 0 || leg.ankle < 0) {
            continue;
        }
        if (leg.twist >= 0) {
            const ArmatureBone& tb = bones[static_cast<std::size_t>(leg.twist)];
            float widest = -1.0f;
            for (int a = 0; a < 3; ++a) {
                const float range = tb.rotationLimited[a] ? tb.rotationMax[a] - tb.rotationMin[a] : 360.0f;
                if (range > widest) {
                    widest = range;
                    leg.twistAxis = a;
                }
            }
            leg.twistStart = arm.boneEuler(static_cast<std::size_t>(leg.twist))[leg.twistAxis];
        }
        leg.prevKnee = arm.boneWorldPosition(static_cast<std::size_t>(leg.knee));
        legs.push_back(leg);
    }
}

void ScenarioRun::seedTickState() {
    filter.seed(r.grabStart);
    prev.resize(n);
    prevPrev.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        prev[i] = arm.boneWorldPosition(i);
    }
    prevEff = r.grabStart;
    prevEffStep = glm::vec3(0.0f);
    prevEffSpeed = 0.0;
    prevCursor = r.grabStart;
    prevCursorSpeed = 0.0;
    raw = r.grabStart;
    tick = 0;
    livePrev = -1;
    haveStanceBookStart = false;
}

// --- One tick of the measured drag

bool ScenarioRun::dragTick() {
    ++tick;
    std::size_t seg = 0;
    if (!advanceCursor(seg)) {
        return false;
    }
    PhaseStats& ph = r.phases[seg];
    const auto tickBegan = std::chrono::steady_clock::now();
    const bool moved = arm.dragIkTo(filter.update(raw));
    {
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - tickBegan).count();
        r.tickSeconds += took;
        r.tickSecondsMax = std::max(r.tickSecondsMax, took);
        ++r.tickCount;
        // (IK_HARNESS_TICK_TIME=2: every tick's own time, on stderr — between two of these lines
        // lies whatever the engine's traces printed for that tick, so a slow tick can be read.)
        static const char* const everyTick = std::getenv("IK_HARNESS_TICK_TIME");
        if (everyTick != nullptr && everyTick[0] == '2') {
            std::fprintf(stderr, "[tick] %d took %.2f ms\n", tick, took * 1000.0);
        }
    }
    ++ph.ticks;
    if (moved) {
        ++ph.movedTicks;
    }
    {
        const int work = arm.ikTickWork(); // (the solver's passes and trials this tick: every descent's)
        ph.workSum += work;
        ph.workMax = std::max(ph.workMax, work);
        ph.idleRun = work == 0 ? ph.idleRun + 1 : 0;
    }
    const glm::vec3 eff = arm.ikGrabPointWorld();
    measureEffector(ph, eff);
    measureJoints(ph, eff);
    if (!r.error.empty()) {
        return false; // (the pose went non-finite: nothing after this tick is a measurement)
    }
    measureContacts();
    measureVolumes();
    measureUserPins();
    measurePins();
    r.handsMinY = std::min(r.handsMinY, handsNow());
    traceArm();
    traceTrunk(eff);
    measureLegs();
    r.footRotMaxDeg = std::max(r.footRotMaxDeg, footRotNow());
    return true;
}

bool ScenarioRun::advanceCursor(std::size_t& seg) {
    // (The timing is the scenario's; the offsets are `path`, which Scenario::toRest has rewritten.)
    if (!scriptedCursor(sc.path, path, tick, r.grabStart, raw, seg)) {
        return false; // past the last waypoint: release
    }
    if (sc.cursorNoise > 0.0f) {
        addCursorNoise(raw, rng, noise, sc.cursorNoise);
    }
    return true;
}

void ScenarioRun::measureEffector(PhaseStats& ph, const glm::vec3& eff) {
    const double lag = glm::length(eff - servable(raw));
    ph.lagSum += lag;
    ph.lagMax = std::max(ph.lagMax, lag);
    // Motion profile of the grabbed joint and of the cursor.
    const glm::vec3 effStep = eff - prevEff;
    const double effSpeed = glm::length(effStep);
    ph.effSpeedUpMax = std::max(ph.effSpeedUpMax, effSpeed - prevEffSpeed);
    ph.effSpeedDownMax = std::max(ph.effSpeedDownMax, prevEffSpeed - effSpeed);
    const double cursorSpeed = glm::length(raw - prevCursor);
    ph.cursorSpeedUpMax = std::max(ph.cursorSpeedUpMax, cursorSpeed - prevCursorSpeed);
    ph.cursorSpeedDownMax = std::max(ph.cursorSpeedDownMax, prevCursorSpeed - cursorSpeed);
    prevCursorSpeed = cursorSpeed;
    prevCursor = raw;
    // Oscillation (the app's [ikperf] osc): reversal overlap of the grabbed joint's steps.
    ph.effOsc += reversalOverlap(effStep, prevEffStep, effSpeed > 1e-6); // (the DOUBLE speed's test)
    prevEffStep = effStep;
    prevEff = eff;
    prevEffSpeed = effSpeed;
}

void ScenarioRun::measureJoints(PhaseStats& ph, const glm::vec3& eff) {
    // Per-joint steps: jumps, idle oscillation, contact drift, pin fidelity, floor.
    // IK_HARNESS_POSE_TRACE=1 also dumps the pose at the first few ticks any joint jumps
    // more than 3cm — a basin flip caught in the act (kJumpTrace, g_jumpDumps).
    double tickJump = 0.0;
    std::size_t tickJumpJoint = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const glm::vec3 p = arm.boneWorldPosition(i);
        if (!std::isfinite(p.x + p.y + p.z)) {
            notePoseBroke(i);
        }
        const double step = glm::length(p - prev[i]);
        if (step > tickJump) {
            tickJumpJoint = i;
        }
        tickJump = std::max(tickJump, step);
        ph.maxJump = std::max(ph.maxJump, step);
        if (static_cast<int>(i) == head) {
            r.headJumpMax = std::max(r.headJumpMax, step);
        }
        r.minJointY = std::min(r.minJointY, static_cast<double>(p.y - bindY[i]));
        if (bodyNode[i] && !arm.footLyingExempt(static_cast<int>(i))) { // (a lying foot's ankle and mid-foot: their clearances are the standing foot's)
            const double pen = rig->floorClearance(static_cast<int>(i)) - p.y;
            if (pen > r.penetrationMax) {
                r.penetrationMax = pen;
                r.penetrationNode = static_cast<int>(i);
                if (kPenTrace && pen > 0.01) {
                    std::printf("[penetration] tick %d: %s %.1f mm through the floor (clearance %.1f)\n", tick, arm.boneName(i).c_str(), pen * 1000.0,
                                rig->floorClearance(static_cast<int>(i)) * 1000.0);
                }
            }
        }
        prevPrev[i] = prev[i];
        prev[i] = p;
    }
    if (kJumpTrace && tickJump > kJumpDumpM && g_jumpDumps < kJumpDumpLimit) {
        dumpJump(tickJump, tickJumpJoint, eff);
    }
    // (PhaseStats::quietRun: a tick in which no joint moved more than a twentieth of a millimetre
    // is a quiet one — what a hold that has come to rest ends in a run of.)
    constexpr double kQuietJoint = 5.0e-5;
    ph.quietRun = tickJump < kQuietJoint ? ph.quietRun + 1 : 0;
}

void ScenarioRun::dumpJump(double tickJump, std::size_t tickJumpJoint, const glm::vec3& eff) {
    ++g_jumpDumps;
    std::printf("[pose] the joint that jumped farthest: %s\n", arm.boneName(tickJumpJoint).c_str());
    std::printf("[pose] tick %d: a joint jumped %.1f mm; cursor(%.3f %.3f %.3f) grab(%.3f %.3f %.3f)\n",
                tick, tickJump * 1000.0, raw.x, raw.y, raw.z, eff.x, eff.y, eff.z);
    for (std::size_t i = 0; i < n; ++i) {
        const glm::vec3& e = arm.boneEuler(i);
        if (std::max({std::abs(e.x), std::abs(e.y), std::abs(e.z)}) > 3.0f) {
            std::printf("[pose]   %-18s euler(%7.1f %7.1f %7.1f) step %.1f mm\n",
                        arm.boneName(i).c_str(), e.x, e.y, e.z,
                        glm::length(arm.boneWorldPosition(i) - prevPrev[i]) * 1000.0);
        }
    }
}

void ScenarioRun::measureContacts() {
    for (std::size_t c = 0; c < r.contactPins.size(); ++c) {
        const glm::vec3 p = arm.boneWorldPosition(static_cast<std::size_t>(r.contactPins[c]));
        r.contactDriftMaxDrag = std::max(r.contactDriftMaxDrag, static_cast<double>(glm::length(p - contactStart[c])));
        r.contactMinY = std::min(r.contactMinY, static_cast<double>(p.y));
        r.contactRiseMax = std::max(r.contactRiseMax,
                                    static_cast<double>(p.y - bindY[static_cast<std::size_t>(r.contactPins[c])]));
    }
}

void ScenarioRun::measureVolumes() {
    const double depth = volumeDepth();
    if (depth > r.volumePenetrationMax) {
        r.volumePenetrationMax = depth;
        r.volumePenetrationNode = volumeWorstNode;
        r.volumePenetrationTick = tick;
    }
    measureSkin(tick);
    {
        const double rd = riderDepth();
        if (rd > r.riderPenetrationMax) {
            r.riderPenetrationMax = rd;
            r.riderPenetrationNode = riderWorstNode;
        }
    }
    // IK_HARNESS_VOLUME_TRACE=1: the applied pose's deepest joint in a body volume, per tick.
    // IK_HARNESS_ASYMMETRY_TRACE=2: the worst left/right pair, per tick, once it passes 5mm.
    if (kAsymTick) {
        traceAsymmetry();
    }
    if (kVolTrace && depth > 0.0005) {
        const IkRig* rigT = arm.ikRig();
        const int va = (rigT != nullptr && volumeWorstVolume >= 0) ? rigT->bodyVolumes()[static_cast<std::size_t>(volumeWorstVolume)].a : -1;
        const int vb = (rigT != nullptr && volumeWorstVolume >= 0) ? rigT->bodyVolumes()[static_cast<std::size_t>(volumeWorstVolume)].b : -1;
        std::printf("[vol] tick %d applied %.1f mm at %s in %s-%s#%d\n", tick, depth * 1000.0,
                    volumeWorstNode >= 0 ? arm.boneName(static_cast<std::size_t>(volumeWorstNode)).c_str() : "?",
                    va >= 0 ? arm.boneName(static_cast<std::size_t>(va)).c_str() : "?",
                    vb >= 0 ? arm.boneName(static_cast<std::size_t>(vb)).c_str() : "?", volumeWorstVolume);
    }
}

void ScenarioRun::traceAsymmetry() const {
    std::size_t worstBone = 0;
    double      worst = 0.0;
    for (std::size_t i = 0; i < arm.boneCount(); ++i) {
        if (belowHips[i] && asymmetryOf(i) > worst) {
            worst = asymmetryOf(i);
            worstBone = i;
        }
    }
    if (worst > 0.005) {
        std::printf("[asym] tick %d: %.1f mm at %s\n", tick, worst * 1000.0, arm.boneName(worstBone).c_str());
    }
}

void ScenarioRun::measureUserPins() {
    for (std::size_t k = 0; k < userPinIdx.size(); ++k) {
        const std::size_t j = static_cast<std::size_t>(userPinIdx[k]);
        const glm::vec3 p = arm.boneWorldPosition(j);
        r.userPinDistMax = std::max(r.userPinDistMax, static_cast<double>(glm::length(p - userPinPos[k])));
        r.userPinRotMaxDeg = std::max(r.userPinRotMaxDeg, rotationAngleDeg(userPinRot[k], glm::mat3(arm.poseGlobal(j))));
    }
    measureJoinedPins();
}

float ScenarioRun::joinedDistanceNow(std::size_t k) const {
    if (joinedPin[k] >= 0) {
        const std::size_t pin = static_cast<std::size_t>(joinedPin[k]);
        return glm::length(arm.joinedPinPointWorld(pin, 0) - arm.joinedPinPointWorld(pin, 1));
    }
    return glm::length(arm.boneWorldPosition(static_cast<std::size_t>(joinedIdx[k].first)) -
                       arm.boneWorldPosition(static_cast<std::size_t>(joinedIdx[k].second)));
}

void ScenarioRun::measureJoinedPins() {
    for (std::size_t k = 0; k < joinedIdx.size(); ++k) {
        const float now = joinedDistanceNow(k);
        r.joinedDevMax = std::max(r.joinedDevMax, static_cast<double>(std::abs(now - joinedDist[k])));
    }
}

void ScenarioRun::measurePins() {
    if (rig->pins().empty() && !r.contactPins.empty()) {
        r.suspended = true;
    }
    r.stepsTaken = rig->stepsTaken();
    {
        // (The stance's bookkeeping, RunResult::stanceBookErrMax: where the drag began, as the rig's
        // own two records of it say — a const read of the rig, after the tick's solve.)
        const glm::vec3 began = rig->referenceRoot() - rig->stanceShift();
        if (!haveStanceBookStart) {
            stanceBookStart = began;
            haveStanceBookStart = true;
        }
        r.stanceBookErrMax = std::max(r.stanceBookErrMax,
                                      static_cast<double>(glm::length(glm::vec2(began.x - stanceBookStart.x, began.z - stanceBookStart.z))));
    }
    {
        const std::vector<IkEffector>& pins = rig->pins();
        r.pinsMax = std::max(r.pinsMax, static_cast<int>(pins.size()));
        int live = 0;
        for (std::size_t p = 0; p < pins.size(); ++p) {
            if (!rig->pinIsLive(p)) {
                continue;
            }
            ++live;
            const glm::vec3 pos(arm.poseGlobal(static_cast<std::size_t>(pins[p].node))[3]);
            r.livePinSlideMax = std::max(
                r.livePinSlideMax,
                static_cast<double>(glm::length(
                    glm::vec2(pos.x - pins[p].target.x, pos.z - pins[p].target.z))));
        }
        r.livePinsMax = std::max(r.livePinsMax, live);
        // Live contacts LOST since the last tick: a lift-off (the rig's release of a taut,
        // risen contact), whatever lands afterwards.
        if (livePrev >= 0 && live < livePrev) {
            r.liveLiftOffs += livePrev - live;
        }
        livePrev = live;
    }
}

void ScenarioRun::traceArm() const {
    // IK_HARNESS_ARM_TRACE=1: the left arm's shoulder / twist / elbow Euler and the hand's
    // position per drag tick — which joints an arm gesture is served by, tick by tick.
    if (kArmTrace) {
        const int sh = resolveBone(arm, "lShldr");
        const int tw = resolveBone(arm, "lShldrTwist");
        const int el = resolveBone(arm, "lForeArm");
        const int hd = resolveBone(arm, "lHand");
        const auto eul = [&](int b) { return b >= 0 ? arm.boneEuler(static_cast<std::size_t>(b)) : glm::vec3(0.0f); };
        const glm::vec3 s = eul(sh), t = eul(tw), e = eul(el);
        const glm::vec3 h = hd >= 0 ? arm.boneWorldPosition(static_cast<std::size_t>(hd)) : glm::vec3(0.0f);
        std::printf("[arm] tick %d shldr(%.1f %.1f %.1f) twist(%.1f %.1f %.1f) elbow(%.1f %.1f %.1f) hand(%.3f %.3f %.3f)\n",
                    tick, s.x, s.y, s.z, t.x, t.y, t.z, e.x, e.y, e.z, h.x, h.y, h.z);
    }
}

void ScenarioRun::traceTrunk(const glm::vec3& eff) const {
    // IK_HARNESS_TRUNK_TRACE=1: per tick, the cursor, the grabbed joint, the hip, the left
    // knee, the pin counts and the spine's channels — where the trunk's motion comes from.
    if (kTrunkTrace) {
        const auto eul = [&](const char* name) {
            const int b = resolveBone(arm, name);
            return b >= 0 ? arm.boneEuler(static_cast<std::size_t>(b)) : glm::vec3(0.0f);
        };
        const auto at = [&](const char* name) {
            const int b = resolveBone(arm, name);
            return b >= 0 ? arm.boneWorldPosition(static_cast<std::size_t>(b)) : glm::vec3(0.0f);
        };
        int live = 0;
        for (std::size_t p = 0; p < rig->pins().size(); ++p) {
            live += rig->pinIsLive(p) ? 1 : 0;
        }
        const glm::vec3 hp = at("hip"), kn = at("lShin"), rt = eul("hip");
        const glm::vec3 a1 = eul("abdomenLower"), a2 = eul("abdomen2"), c1 = eul("chest"), c2 = eul("chest_2");
        std::printf("[trunk] tick %3d cur(%.3f %.3f) grab(%.3f %.3f) hip(%.3f %.3f) rootX %.1f knee(%.3f %.3f)"
                    " pins %zu live %d | abdLo(%.0f %.0f %.0f) abd2(%.0f %.0f %.0f) chest(%.0f %.0f %.0f)"
                    " chest2(%.0f %.0f %.0f)\n",
                    tick, raw.y, raw.z, eff.y, eff.z, hp.y, hp.z, rt.x, kn.y, kn.z, rig->pins().size(), live,
                    a1.x, a1.y, a1.z, a2.x, a2.y, a2.z, c1.x, c1.y, c1.z, c2.x, c2.y, c2.z);
    }
}

void ScenarioRun::measureLegs() {
    // Leg diagnostics per drag tick (IK_HARNESS_LEG_TRACE=1 prints them).
    for (Leg& leg : legs) {
        r.kneeTwistMaxDeg = std::max(r.kneeTwistMaxDeg, kneeTwist(leg));
        r.kneeInwardMax = std::max(r.kneeInwardMax, kneeInward(leg));
        const glm::vec3 knee = arm.boneWorldPosition(static_cast<std::size_t>(leg.knee));
        if (kLegTrace) {
            traceLeg(leg, knee);
        }
        const glm::vec3 kneeStep = knee - leg.prevKnee;
        const float kl = glm::length(kneeStep);
        r.kneeStepMax = std::max(r.kneeStepMax, static_cast<double>(kl));
        leg.osc += reversalOverlap(kneeStep, leg.prevKneeStep, kl > 1e-6f);
        leg.prevKneeStep = kneeStep;
        leg.prevKnee = knee;
    }
}

void ScenarioRun::traceLeg(const Leg& leg, const glm::vec3& knee) const {
    // ... plus the pelvis bone's Euler and the hip's world position, so a knee
    // alternation can be traced to the pelvis tilt or to the leg itself.
    const int pelvisBone = resolveBone(arm, "pelvis");
    const glm::vec3 pe = pelvisBone >= 0 ? arm.boneEuler(static_cast<std::size_t>(pelvisBone))
                                          : glm::vec3(0.0f);
    const glm::vec3 hipPos = hip >= 0 ? arm.boneWorldPosition(static_cast<std::size_t>(hip))
                                      : glm::vec3(0.0f);
    // ... and the ankle: its height, its pin target's height (if pinned), and how far
    // the foot subtree's lowest riding part sits below its clearance (the toe dip).
    float ankleY = 0.0f, ankleTargetY = 0.0f, toeDip = 0.0f;
    bool anklePinned = false;
    if (leg.ankle >= 0) {
        ankleY = arm.boneWorldPosition(static_cast<std::size_t>(leg.ankle)).y;
        for (const IkEffector& pin : rig->pins()) {
            if (pin.node == leg.ankle) {
                anklePinned = true;
                ankleTargetY = pin.target.y;
            }
        }
        std::vector<int> stack{leg.ankle};
        while (!stack.empty()) {
            const int c = stack.back();
            stack.pop_back();
            for (std::size_t j = 0; j < n; ++j) {
                if (bones[j].parent == c) {
                    stack.push_back(static_cast<int>(j));
                    if (bodyNode[j]) {
                        toeDip = std::max(toeDip, rig->floorClearance(static_cast<int>(j)) -
                                                      arm.boneWorldPosition(j).y);
                    }
                }
            }
        }
    }
    std::printf("[leg] tick %d %s knee(%.4f %.4f %.4f) twist %.2f inward %.4f pelvis(%.2f %.2f %.2f) hip(%.4f %.4f %.4f) ankleY %.4f pin %s%.4f toeDip %.4f\n",
                tick, arm.boneName(static_cast<std::size_t>(leg.knee)).c_str(), knee.x,
                knee.y, knee.z, kneeTwist(leg), kneeInward(leg), pe.x, pe.y, pe.z, hipPos.x,
                hipPos.y, hipPos.z, ankleY, anklePinned ? "" : "(none)", ankleTargetY, toeDip);
    // IK_HARNESS_EULER_TICKS="lThigh,lShin,...": those bones' channels EVERY tick (degrees).
    if (const char* list = std::getenv("IK_HARNESS_EULER_TICKS")) {
        const std::vector<int> traced = resolveBoneList(arm, list); // (a trace: per tick is fine)
        std::printf("[euler-tick] %d", tick);
        for (const int idx : traced) {
            const std::size_t b = static_cast<std::size_t>(idx);
            const glm::vec3   e = arm.boneEuler(b);
            std::printf(" %s(%.1f %.1f %.1f)", arm.boneName(b).c_str(), e.x, e.y, e.z);
        }
        std::printf("\n");
    }
}

// --- Mouse-up, the settle, the end

void ScenarioRun::atMouseUp() {
    for (const Leg& leg : legs) {
        r.kneeOscMax = std::max(r.kneeOscMax, leg.osc);
    }
    // (Idle-joint tremble metrics come from runIdleMetrics — a second run of the plain drag that
    // keeps the per-joint step history; the tick stays a plain mirror of the viewport's.)
    r.grabEnd = arm.ikGrabPointWorld();
    r.pinsAtRelease = static_cast<int>(rig->pins().size());
    // IK_HARNESS_POSE_TRACE=1: the joints the drag rotated most (Euler degrees) and any pose
    // translation, at mouse-up — which part of the body served the gesture.
    if (kJumpTrace) {
        std::vector<std::pair<float, std::size_t>> byMagnitude;
        for (std::size_t i = 0; i < n; ++i) {
            const glm::vec3& e = arm.boneEuler(i);
            const float mag = std::max({std::abs(e.x), std::abs(e.y), std::abs(e.z)});
            if (mag > 3.0f || glm::length(arm.boneTranslation(i)) > 0.005f) {
                byMagnitude.emplace_back(mag, i);
            }
        }
        std::sort(byMagnitude.begin(), byMagnitude.end(), std::greater<>());
        std::printf("[pose] at mouse-up, %zu joints past 3 deg:\n", byMagnitude.size());
        for (std::size_t k = 0; k < byMagnitude.size() && k < 24; ++k) {
            const std::size_t i = byMagnitude[k].second;
            const glm::vec3& e = arm.boneEuler(i);
            const glm::vec3& t = arm.boneTranslation(i);
            std::printf("[pose]   %-18s euler(%7.1f %7.1f %7.1f) trans(%.3f %.3f %.3f)\n",
                        arm.boneName(i).c_str(), e.x, e.y, e.z, t.x, t.y, t.z);
        }
    }
    r.gazeDragEndDeg = headAxisElevation(glm::vec3(0.0f, 0.0f, 1.0f));
    r.dragEndPos.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        r.dragEndPos[i] = arm.boneWorldPosition(i);
    }
    if (hip >= 0) {
        r.hipDropAtRelease = r.startPos[static_cast<std::size_t>(hip)].y -
                             r.dragEndPos[static_cast<std::size_t>(hip)].y;
    }
    r.restingMiss = glm::length(r.grabEnd - servable(raw));
    r.targetHeldBack = glm::length(servable(raw) - raw);
}

void ScenarioRun::runSettle() {
    std::vector<glm::vec3> before(n);
    int guard = 0;
    while (true) {
        for (std::size_t i = 0; i < n; ++i) {
            before[i] = arm.boneWorldPosition(i);
        }
        const bool more = arm.settleIkTick();
        if (!more) {
            break;
        }
        ++r.settleTicks;
        {
            const double depth = volumeDepth();
            if (depth > r.volumePenetrationMax) {
                r.volumePenetrationMax = depth;
                r.volumePenetrationNode = volumeWorstNode;
                r.volumePenetrationTick = -1 - r.settleTicks;
            }
            measureSkin(-1 - r.settleTicks);
            const double rd = riderDepth();
            if (rd > r.riderPenetrationMax) {
                r.riderPenetrationMax = rd;
                r.riderPenetrationNode = riderWorstNode;
            }
        }
        for (std::size_t i = 0; i < n; ++i) {
            const glm::vec3 now = arm.boneWorldPosition(i);
            if (!std::isfinite(now.x + now.y + now.z)) {
                notePoseBroke(i);
            }
            r.settleMaxStep = std::max(r.settleMaxStep, static_cast<double>(glm::length(arm.boneWorldPosition(i) - before[i])));
            if (bodyNode[i] && !arm.footLyingExempt(static_cast<int>(i))) {
                // (... and WHICH joint, as the drag's ticks note it: the settle raised the depth and
                // left the drag's joint named for it.)
                const double pen = static_cast<double>(rig->floorClearance(static_cast<int>(i)) -
                                                       arm.boneWorldPosition(i).y);
                if (pen > r.penetrationMax) {
                    r.penetrationMax = pen;
                    r.penetrationNode = static_cast<int>(i);
                }
            }
        }
        for (std::size_t k = 0; k < userPinIdx.size(); ++k) {
            const std::size_t j = static_cast<std::size_t>(userPinIdx[k]);
            r.userPinStepMax = std::max(r.userPinStepMax, static_cast<double>(glm::length(arm.boneWorldPosition(j) - before[j])));
            r.userPinDistMax = std::max(r.userPinDistMax, static_cast<double>(glm::length(arm.boneWorldPosition(j) - userPinPos[k])));
        }
        measureJoinedPins();
        r.footRotMaxDeg = std::max(r.footRotMaxDeg, footRotNow());
        r.handsMinY = std::min(r.handsMinY, handsNow());
        if (++guard > 200) { // (never reached: the Armature ends a settle within 120 ticks)
            break;
        }
    }
    const std::vector<IkEffector>& pins = rig->pins();
    for (std::size_t p = 0; p < pins.size(); ++p) {
        if (rig->pinIsUser(p)) {
            continue;
        }
        const glm::vec3 pos(arm.poseGlobal(static_cast<std::size_t>(pins[p].node))[3]);
        r.settleWorstPinErr = std::max(r.settleWorstPinErr, static_cast<double>(glm::length(pos - pins[p].target)));
    }
}

void ScenarioRun::measureEnd() {
    r.holdDrift = glm::length(arm.ikGrabPointWorld() - r.grabEnd);
    r.grabEulerEnd = arm.boneEuler(static_cast<std::size_t>(r.grabIndex));
    {
        std::vector<std::pair<std::string, double>> deltas;
        for (std::size_t i = 0; i < n; ++i) {
            const glm::vec3 e = arm.boneEuler(i);
            double d = 0.0;
            for (int a = 0; a < 3; ++a) {
                d = std::max(d, static_cast<double>(std::abs(wrapDeg(e[a] - startEuler[i][a]))));
            }
            deltas.emplace_back(arm.boneName(i), d);
        }
        std::sort(deltas.begin(), deltas.end(),
                  [](const auto& a, const auto& b) { return a.second > b.second; });
        deltas.resize(std::min<std::size_t>(deltas.size(), 6));
        r.topEulerDeltas = deltas;
        r.gazeEndDeg = headAxisElevation(glm::vec3(0.0f, 0.0f, 1.0f));
        r.headRollEndDeg = headAxisElevation(glm::vec3(1.0f, 0.0f, 0.0f));
        r.asymmetryEnd = asymmetryNow();
        r.endEuler.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            r.endEuler[i] = arm.boneEuler(i);
        }
    }
    for (const Leg& leg : legs) {
        r.kneeTwistEndDeg = std::max(r.kneeTwistEndDeg, kneeTwist(leg));
        r.kneeInwardEnd = std::max(r.kneeInwardEnd, kneeInward(leg));
        r.kneeSplayEnd = std::max(r.kneeSplayEnd, kneeSplay(leg));
        r.kneeOverFootEnd = std::max(r.kneeOverFootEnd, kneeOverFoot(leg));
    }
    if (r.kneeInwardMax < -1e8) {
        r.kneeInwardMax = 0.0;
    }
    r.footRotEndDeg = footRotNow();
}

void ScenarioRun::traceEulers() const {
    // IK_HARNESS_EULER_TRACE="lFoot,lToe,...": those bones' Euler pose (degrees) at the drag's
    // start and at its end, with their authored limits — which joint is stuck against what.
    if (const char* list = std::getenv("IK_HARNESS_EULER_TRACE")) {
        for (const int idx : resolveBoneList(arm, list)) {
            const std::size_t b = static_cast<std::size_t>(idx);
            const glm::vec3 e = arm.boneEuler(b);
            const glm::vec3 w = arm.boneWorldPosition(b);
            std::printf("         [euler] %-16s start(%7.2f %7.2f %7.2f) end(%7.2f %7.2f %7.2f) min(%6.1f %6.1f %6.1f) max(%6.1f %6.1f %6.1f) at(%.3f %.3f %.3f)\n",
                        arm.boneName(b).c_str(), startEuler[b].x, startEuler[b].y, startEuler[b].z, e.x, e.y, e.z,
                        bones[b].rotationMin.x, bones[b].rotationMin.y, bones[b].rotationMin.z,
                        bones[b].rotationMax.x, bones[b].rotationMax.y, bones[b].rotationMax.z, w.x, w.y, w.z);
        }
    }
}

void ScenarioRun::assembleResult() {
    r.endPos.resize(n);
    r.endPalm.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        r.endPos[i] = arm.boneWorldPosition(i);
        r.endPalm[i] = arm.handPalmNormal(static_cast<int>(i));
    }
    if (const IkRig* rigEnd = arm.ikRig(); rigEnd != nullptr && rigEnd->masses().size() == n) {
        std::vector<int> parents(n);
        for (std::size_t i = 0; i < n; ++i) {
            parents[i] = bones[i].parent;
        }
        r.comEnd = BalanceController::centerOfMass(r.endPos, parents, rigEnd->masses());
    }
    r.volumePenetrationEnd = volumeDepth();
    r.riderPenetrationEnd = riderDepth();
    r.skinPenetrationEnd = skinPenetration(arm);
    r.skinHeldEnd = skinHeldPenetration(arm);
    r.skinLegsEnd = skinLegsPenetration(arm);
    {
        const int lShin = resolveBone(arm, "lShin"), rShin = resolveBone(arm, "rShin");
        const int lHand = resolveBone(arm, "lHand"), rHand = resolveBone(arm, "rHand");
        if (lShin >= 0 && rShin >= 0) {
            r.kneesApartEnd = static_cast<double>(arm.skinGapBetween(lShin, rShin, nullptr, nullptr, true));
            r.legsApartEnd = static_cast<double>(arm.skinGapBetween(lShin, rShin));
        }
        if (lHand >= 0 && rHand >= 0) {
            r.armsApartEnd = static_cast<double>(arm.skinGapBetween(lHand, rHand));
        }
        for (const Scenario::GapPair& pair : sc.gapPairs) {
            const int a = resolveBone(arm, pair.a), b = resolveBone(arm, pair.b);
            int       probeBone = -1, fieldBone = -1;
            r.gapPairsEnd.push_back(a >= 0 && b >= 0 ? static_cast<double>(arm.skinGapOfParts(a, b, &probeBone, &fieldBone, pair.partsOnly, pair.clearOfA, pair.fingers))
                                                     : 1.0e9);
            r.gapPairsWho.push_back(probeBone >= 0 && fieldBone >= 0
                                        ? bones[static_cast<std::size_t>(probeBone)].name + " / " + bones[static_cast<std::size_t>(fieldBone)].name
                                        : std::string());
        }
    }
    {
        // The arms against the trunk's skin, and the breasts under a limb (RunResult has what each is).
        const char* const handNames[2] = {"lHand", "rHand"};
        const char* const forearmNames[2] = {"lForeArm", "rForeArm"};
        for (int s = 0; s < 2; ++s) {
            const int parts[2] = {resolveBone(arm, handNames[s]), resolveBone(arm, forearmNames[s])};
            for (int p = 0; p < 2; ++p) {
                if (parts[p] >= 0) {
                    const float gap = arm.skinGapToTrunk(parts[p]);
                    r.trunkGapEnd[s][p] = gap < 1.0e8f ? static_cast<double>(gap) : RunResult::kNoTrunkGap;
                }
            }
            if (parts[0] >= 0) {
                float           distance = 0.0f;
                glm::vec3       outward(0.0f);
                const glm::vec3 palm = arm.handPalmNormal(parts[0]);
                if (glm::length(palm) > 0.5f && arm.trunkSkinAt(arm.boneWorldPosition(static_cast<std::size_t>(parts[0])), distance, outward) &&
                    distance < 0.12f) {
                    r.palmOffSkinEndDeg[s] = static_cast<double>(glm::degrees(std::acos(glm::clamp(glm::dot(palm, -outward), -1.0f, 1.0f))));
                }
                if (glm::length(palm) > 0.5f &&
                    arm.trunkSkinAt(arm.boneWorldPosition(static_cast<std::size_t>(parts[0])), distance, outward, true) && distance < 0.12f) {
                    r.palmOffBodySkinEndDeg[s] = static_cast<double>(glm::degrees(std::acos(glm::clamp(glm::dot(palm, -outward), -1.0f, 1.0f))));
                }
            }
            r.breastFullness[s] = static_cast<double>(arm.breastFullnessOf(s));
            r.breastPushEnd[s] = static_cast<double>(arm.breastContactPushMm(s));
            r.breastResidualEnd[s] = static_cast<double>(arm.breastContactResidualMm(s));
            r.breastTouchesEnd[s] = arm.breastContactTouches(s);
            r.breastUpEnd[s] = static_cast<double>(arm.breastUpMm(s));
        }
    }
    r.fingerPenetrationEnd = skinPenetration(arm, nullptr, nullptr, true);
    if (verbose && r.skinPenetrationMax > 0.001) {
        std::printf("  skin penetration: %.1f mm as the drag began, worst %.1f mm (%s's skin in %s's, tick %d), %.1f mm at the end\n",
                    r.skinPenetrationStart * 1000.0, r.skinPenetrationMax * 1000.0,
                    r.skinPenetrationProbe >= 0 ? arm.boneName(static_cast<std::size_t>(r.skinPenetrationProbe)).c_str() : "?",
                    r.skinPenetrationField >= 0 ? arm.boneName(static_cast<std::size_t>(r.skinPenetrationField)).c_str() : "?",
                    r.skinPenetrationTick, r.skinPenetrationEnd * 1000.0);
    }
    if (verbose && r.riderPenetrationMax > 0.001) {
        std::printf("  rider penetration: worst %.1f mm at %s, %.1f mm at the end\n", r.riderPenetrationMax * 1000.0,
                    r.riderPenetrationNode >= 0 ? arm.boneName(static_cast<std::size_t>(r.riderPenetrationNode)).c_str() : "?",
                    r.riderPenetrationEnd * 1000.0);
    }
    if (verbose && r.volumePenetrationMax > 0.001) {
        std::printf("  body-volume penetration: worst %.1f mm at %s (tick %d)\n", r.volumePenetrationMax * 1000.0,
                    r.volumePenetrationNode >= 0 ? arm.boneName(static_cast<std::size_t>(r.volumePenetrationNode)).c_str() : "?",
                    r.volumePenetrationTick);
    }
    for (std::size_t c = 0; c < r.contactPins.size(); ++c) {
        r.contactDriftMax = std::max(r.contactDriftMax, static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(r.contactPins[c])] - contactStart[c])));
    }
    if (hip >= 0) {
        r.hipDisp = glm::length(r.endPos[static_cast<std::size_t>(hip)] - r.startPos[static_cast<std::size_t>(hip)]);
        r.hipDispY = r.endPos[static_cast<std::size_t>(hip)].y - r.startPos[static_cast<std::size_t>(hip)].y;
    }
    if (head >= 0) {
        r.headDisp = glm::length(r.endPos[static_cast<std::size_t>(head)] - r.startPos[static_cast<std::size_t>(head)]);
    }
    if (chest >= 0) {
        r.chestDisp = glm::length(r.endPos[static_cast<std::size_t>(chest)] - r.startPos[static_cast<std::size_t>(chest)]);
    }
    for (const int f : feet) {
        r.feetMinY = std::min(r.feetMinY, static_cast<double>(r.endPos[static_cast<std::size_t>(f)].y));
    }
    r.handsEndY = handsNow();
    for (const Leg& leg : legs) {
        r.kneesEndY = std::min(r.kneesEndY, static_cast<double>(r.endPos[static_cast<std::size_t>(leg.knee)].y));
    }
}

void ScenarioRun::printProfile() const {
    for (const PhaseStats& ph : r.phases) {
        std::printf("         %-10s ticks %3d moved %3d | lag mean %6.1f max %6.1f mm | osc %6.1f mm | jump %5.1f mm | eff dv +%5.1f -%5.1f (cursor +%5.1f -%5.1f) mm/tick\n",
                    ph.label.c_str(), ph.ticks, ph.movedTicks, ph.lagMean() * 1000.0, ph.lagMax * 1000.0,
                    ph.effOsc * 1000.0, ph.maxJump * 1000.0, ph.effSpeedUpMax * 1000.0,
                    ph.effSpeedDownMax * 1000.0, ph.cursorSpeedUpMax * 1000.0, ph.cursorSpeedDownMax * 1000.0);
    }
    std::printf("         settle %d ticks, max step %.1f mm, worst pin %.1f mm; steps %d; suspended %d\n",
                r.settleTicks, r.settleMaxStep * 1000.0, r.settleWorstPinErr * 1000.0, r.stepsTaken,
                r.suspended ? 1 : 0);
    // IK_HARNESS_TICK_TIME: the engine's own time a tick of the measured drag (never in a compared report).
    static const bool tickTime = std::getenv("IK_HARNESS_TICK_TIME") != nullptr;
    if (tickTime && r.tickCount > 0) {
        std::printf("         tick work: mean %.2f ms, worst %.2f ms over %d ticks\n", r.tickSeconds * 1000.0 / r.tickCount,
                    r.tickSecondsMax * 1000.0, r.tickCount);
    }
}

// --- The measurements (each reads the armature's current pose)

void ScenarioRun::notePoseBroke(std::size_t bone) {
    if (r.error.empty()) { // (the first joint and tick: the rest follows from it)
        r.error = "the pose went non-finite at tick " + std::to_string(tick) + " (" + arm.boneName(bone) +
                  (r.settleTicks > 0 ? ", in the settle)" : ")");
    }
}

// (Every bind is translation-only, so a bone's posed rotation is its rotation away from the
// bind: the head's +Z is where it looks, its +X its lateral axis.)
double ScenarioRun::headAxisElevation(const glm::vec3& local) const {
    if (head < 0) {
        return -999.0;
    }
    const glm::vec3 axis = glm::normalize(glm::mat3(arm.poseGlobal(static_cast<std::size_t>(head))) * local);
    return static_cast<double>(glm::degrees(std::asin(glm::clamp(axis.y, -1.0f, 1.0f))));
}

// (Left/right asymmetry: see RunResult::asymmetryStart. About the plane through the HIPS: a
// figure that has walked or side-stepped is not lopsided for standing somewhere else.)
double ScenarioRun::asymmetryOf(std::size_t i) const { return mirrorAsymmetry(arm, i, hip); }

double ScenarioRun::asymmetryNow() const {
    double worst = 0.0;
    for (std::size_t i = 0; i < arm.boneCount(); ++i) {
        if (belowHips[i]) {
            worst = std::max(worst, asymmetryOf(i));
        }
    }
    return worst;
}

double ScenarioRun::handsNow() const {
    double y = 1e9;
    for (const int h : hands) {
        y = std::min(y, static_cast<double>(arm.boneWorldPosition(static_cast<std::size_t>(h)).y));
    }
    return y;
}

// From @p socket toward the OTHER leg's socket (zero with one leg).
glm::vec3 ScenarioRun::towardOtherSocket(const Leg& leg, const glm::vec3& socket) const {
    glm::vec3 inward(0.0f);
    for (const Leg& other : legs) {
        if (other.socket != leg.socket) {
            inward = arm.boneWorldPosition(static_cast<std::size_t>(other.socket)) - socket;
        }
    }
    return inward;
}

double ScenarioRun::kneeTwist(const Leg& leg) const {
    if (leg.twist < 0) {
        return 0.0; // a generation without thigh twist bones: no twist channel to read
    }
    return static_cast<double>(std::abs(wrapDeg(
        arm.boneEuler(static_cast<std::size_t>(leg.twist))[leg.twistAxis] - leg.twistStart)));
}

double ScenarioRun::kneeInward(const Leg& leg) const {
    const glm::vec3 socket = arm.boneWorldPosition(static_cast<std::size_t>(leg.socket));
    const glm::vec3 ankle = arm.boneWorldPosition(static_cast<std::size_t>(leg.ankle));
    const glm::vec3 knee = arm.boneWorldPosition(static_cast<std::size_t>(leg.knee));
    glm::vec3 axis = ankle - socket;
    const float len = glm::length(axis);
    if (len < 1e-4f) {
        return 0.0;
    }
    axis /= len;
    const glm::vec3 off = (knee - socket) - axis * glm::dot(knee - socket, axis);
    glm::vec3 inward = towardOtherSocket(leg, socket); // ... perpendicular to the line
    inward -= axis * glm::dot(inward, axis);
    const float il = glm::length(inward);
    return il > 1e-4f ? static_cast<double>(glm::dot(off, inward / il)) : 0.0;
}

// The knee's OUTBOARD offset from its socket along the socket-to-socket line (the splay).
double ScenarioRun::kneeSplay(const Leg& leg) const {
    const glm::vec3 socket = arm.boneWorldPosition(static_cast<std::size_t>(leg.socket));
    const glm::vec3 knee = arm.boneWorldPosition(static_cast<std::size_t>(leg.knee));
    glm::vec3 inward = towardOtherSocket(leg, socket);
    inward.y = 0.0f;
    const float il = glm::length(inward);
    return il > 1e-4f ? -static_cast<double>(glm::dot(knee - socket, inward / il)) : 0.0;
}

double ScenarioRun::kneeOverFoot(const Leg& leg) const {
    const glm::vec3 socket = arm.boneWorldPosition(static_cast<std::size_t>(leg.socket));
    const glm::vec3 knee = arm.boneWorldPosition(static_cast<std::size_t>(leg.knee));
    const glm::vec3 ankle = arm.boneWorldPosition(static_cast<std::size_t>(leg.ankle));
    glm::vec3 inward = towardOtherSocket(leg, socket);
    inward.y = 0.0f;
    const float il = glm::length(inward);
    return il > 1e-4f ? -static_cast<double>(glm::dot(knee - ankle, inward / il)) : 0.0;
}

// The cursor the app can SERVE: pushed out of the body volumes the way the Armature clamps
// its drag goal (IkRig::clampOutOfVolumes) — a cursor inside the chest asks for the hand at
// the chest's surface, and the lag / resting-miss metrics measure against that (the bench
// path's flick lands 6cm from the spine on the T-pose rigs, whose pre-posed hand rests
// closer to the body; refusing to enter the body is the contract, not a miss). Only when
// the grabbed joint IS the effector (a promoted grab's clamp acts on the hand, not the
// finger).
glm::vec3 ScenarioRun::servable(const glm::vec3& cursor) const {
    if (!rig->dragActive() || rig->dragEffector() != r.grabIndex || rig->bodyVolumes().empty()) {
        return cursor;
    }
    std::vector<glm::vec3> current(n);
    for (std::size_t i = 0; i < n; ++i) {
        current[i] = arm.boneWorldPosition(i);
    }
    // ... and out of the SKIN of the parts the capsules do not cover (IkRig::clampOutOfSkin: a
    // hand brought to a thigh rests ON it), as Armature::dragIkTo does after the volumes' clamp.
    // (Both WALKED, from where the engine's own target last stood and without moving it on: what
    // the body can be asked for is the place on the surface the target has reached, not the
    // nearest way out of the body from the cursor.)
    return rig->clampOutOfSkin(r.grabIndex, rig->walkOutOfVolumes(r.grabIndex, cursor, current, false), current, false);
}

// Body-volume penetration (see RunResult::volumePenetrationMax): the deepest tested joint
// inside any volume, from the rig's own volumes at the current world positions (a rigid
// transform preserves distances, so world and model space agree).
double ScenarioRun::volumeDepth() {
    // The shared measure (joints AND the segments into them), see volumePenetration.
    return volumePenetration(arm, &volumeWorstNode, &volumeWorstVolume);
}

double ScenarioRun::riderDepth() {
    return volumePenetration(arm, &riderWorstNode, nullptr, true);
}

void ScenarioRun::measureSkin(int atTick) {
    int          probeBone = -1, fieldBone = -1;
    const double depth = skinPenetration(arm, &probeBone, &fieldBone);
    if (depth > r.skinPenetrationMax) {
        r.skinPenetrationMax = depth;
        r.skinPenetrationProbe = probeBone;
        r.skinPenetrationField = fieldBone;
        r.skinPenetrationTick = atTick;
    }
    r.fingerPenetrationMax = std::max(r.fingerPenetrationMax, skinPenetration(arm, nullptr, nullptr, true));
    const double held = skinHeldPenetration(arm, &probeBone, &fieldBone);
    if (held > r.skinHeldMax) {
        r.skinHeldMax = held;
        r.skinHeldProbe = probeBone;
        r.skinHeldField = fieldBone;
        r.skinHeldTick = atTick;
    }
    r.skinLegsMax = std::max(r.skinLegsMax, skinLegsPenetration(arm));
}

double ScenarioRun::footRotNow() const {
    double worst = 0.0;
    for (std::size_t c = 0; c < r.contactPins.size(); ++c) {
        worst = std::max(worst, rotationAngleDeg(contactStartRot[c],
                                                 glm::mat3(arm.poseGlobal(static_cast<std::size_t>(r.contactPins[c])))));
    }
    return worst;
}

} // namespace ikharness
