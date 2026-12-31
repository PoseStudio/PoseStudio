// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file realphases_basic.cpp
 * @brief Real-figure phases (RealPhases, realphases_detail.h): the rig standard's roles, the hand gestures, the pose utilities and the Transform dials, the user pins and the tremble, what a grab lands on, the tail, and the soft body's fields.
 *        The blocks are verbatim the text that set their gates; realphases.cpp has the map of
 *        the families and the helpers they call.
 */

#include "realphases_detail.h"

#include "softbodysettings.h"

using namespace pose;

namespace ikharness {

/// THE RIG STANDARD'S ROLES (rigroles.h, 2026-11-02): this rig conforms — every required role is
/// found, every side role has its twin, the roles agree with the names the tests speak for this
/// rig (the alias table's, name first), and no bone of the body is left without a role. The
/// chain lengths and the part counts are reported.
void RealPhases::rigPhases() {
    if (!wants("rig-roles")) {
        return;
    }
    Armature arm;
    arm.build(bones);
    applyBodyMesh(arm, 1.0f);
    (void)arm.boneClass(0); // (the public path that builds the rig: the bone classes need it)
    const pose::IkRig* rig = arm.ikRig();
    if (rig == nullptr || !rig->roles().built()) {
        skipPhase("[real] rig roles: the standard's roles on this rig", "no rig");
        return;
    }
    const pose::RigRoles& roles = rig->roles();
    // The canonical names whose role the standard knows, resolved by NAME (the alias table, which
    // never reaches the roles while a name or an alias fits) and by ROLE: they must agree.
    static const char* const kNamed[] = {"hip",      "pelvis",  "abdomenLower", "chest_2", "neck",    "head",     "lowerJaw",
                                         "lCollar",  "rCollar", "lShldr",       "rShldr",  "lForeArm", "rForeArm", "lHand",
                                         "rHand",    "lThigh",  "rThigh",       "lShin",   "rShin",    "lFoot",    "rFoot",
                                         "lEye",     "rEye",    "lPectoral",    "rPectoral", "lThighTwist", "rThighTwist",
                                         "lIndex3",  "lMid3",   "lThumb3",      "lBigToe"};
    int    named = 0;
    int    disagree = 0;
    for (const char* canonical : kNamed) {
        // (The alias table's own answer, name first — the roles never consulted while it fits.)
        const int byAlias = resolveBone(arm, canonical);
        const pose::RigRoleTag tag = roles.canonicalTag(canonical);
        if (byAlias < 0 || tag.role == pose::RigRole::None) {
            continue;
        }
        const int byRole = roles.find(tag.role, tag.side, tag.index, tag.joint);
        ++named;
        if (byRole != byAlias) {
            ++disagree;
            if (v) {
                std::printf("[rig-roles] %s: by name %s, by role %s\n", canonical,
                            arm.boneName(static_cast<std::size_t>(byAlias)).c_str(),
                            byRole >= 0 ? arm.boneName(static_cast<std::size_t>(byRole)).c_str() : "(none)");
            }
        }
    }
    int unpaired = 0;
    int bodyBones = 0;
    int standardNamed = 0;
    int roundTripFailed = 0;
    for (std::size_t i = 0; i < bones.size(); ++i) {
        const pose::RigRoleTag& t = roles.tag(static_cast<int>(i));
        if (t.role == pose::RigRole::None) {
            continue;
        }
        ++bodyBones;
        // THE STANDARD'S NAME of the bone reads back as the same tag (the two grammars agree).
        const std::string standard = pose::RigRoles::standardName(t);
        if (!standard.empty()) {
            ++standardNamed;
            const pose::RigRoleTag back = roles.canonicalTag(standard);
            if (back.role != t.role || back.side != t.side || back.index != t.index || back.joint != t.joint) {
                ++roundTripFailed;
                if (v) {
                    std::printf("[rig-roles] %s: standard name %s reads back as %s\n", bones[i].name.c_str(), standard.c_str(),
                                pose::RigRoles::roleName(back.role));
                }
            }
        }
        if (t.side != pose::RigSide::Centre && t.role != pose::RigRole::Face && t.role != pose::RigRole::Helper &&
            roles.find(t.role, pose::RigRoles::mirrored(t.side), t.index, t.joint) < 0) {
            ++unpaired;
            if (v) {
                std::printf("[rig-roles] %s (%s %s %d j%d) has no twin\n", bones[i].name.c_str(),
                            pose::RigRoles::roleName(t.role), pose::RigRoles::sideName(t.side), t.index, t.joint);
            }
        }
    }
    const auto count = [&](pose::RigRole role) { return static_cast<double>(roles.all(role).size()); };
    reportPhase("[real] rig roles: the standard's roles on this rig",
                 {gateMax("required roles missing", static_cast<double>(roles.missing().size()), 0.0),
                  gateMax("roles disagreeing with the rig's own names", static_cast<double>(disagree), 0.0),
                  gateMin("canonical names checked by name and by role", static_cast<double>(named), 15.0),
                  gateMax("side roles without a twin on the other side", static_cast<double>(unpaired), 0.0),
                  gateMax("bones of the body with no role", count(pose::RigRole::Other), 0.0),
                  gateMax("standard names that do not read back as their role", static_cast<double>(roundTripFailed), 0.0),
                  gateMin("bones with a standard name", static_cast<double>(standardNamed), 40.0),
                  info("bones of the body", static_cast<double>(bodyBones)),
                  info("spine links", static_cast<double>(roles.spineLinks())),
                  info("neck links", static_cast<double>(roles.neckLinks())),
                  info("twist helpers", count(pose::RigRole::UpperArmTwist) + count(pose::RigRole::ForearmTwist) +
                                            count(pose::RigRole::ThighTwist) + count(pose::RigRole::ShinTwist)),
                  info("carpals", count(pose::RigRole::Carpal)),
                  info("finger joints", count(pose::RigRole::Finger)),
                  info("metatarsals and heels", count(pose::RigRole::Metatarsal) + count(pose::RigRole::Heel)),
                  info("toe joints", count(pose::RigRole::Toe)),
                  info("pectorals", count(pose::RigRole::Pectoral)),
                  info("face bones", count(pose::RigRole::Face) + count(pose::RigRole::Eye) + count(pose::RigRole::Jaw)),
                  info("helpers", count(pose::RigRole::Helper))});
}

/// The hand gestures the bench path, a gentle pull and the wheel's depth notches measure.
void RealPhases::handPhases() {
    // --- The in-app benchmark path (POSESTUDIO_IK_BENCH=lHand): the same waypoints, so the
    // per-phase lag here must match the app's [ikperf] report tick for tick.
    if (wants("bench")) {
        Scenario sc;
        sc.grab = "lHand";
        sc.path = {{0, glm::vec3(0.0f), "start"},
                   {60, glm::vec3(0.25f, 0.15f, 0.05f), "move-med"},
                   {120, glm::vec3(0.25f, 0.15f, 0.05f), "hold-1"},
                   {180, glm::vec3(0.0f), "return"},
                   {240, glm::vec3(0.0f), "hold-2"},
                   {270, glm::vec3(-0.30f, 0.20f, 0.0f), "move-fast"},
                   {330, glm::vec3(-0.30f, 0.20f, 0.0f), "hold-3"}};
        sc.idleJoints = kIdleForHandDrag;
        const RunResult r = run(sc);
        const IdleMetrics idle = runIdle(sc);
        // (A run that failed is reported by phaseLegs, which drops these gates; r.phases is sized
        // to the path before a run can fail, so reading it is safe either way.)
        std::vector<Gate> gates;
        {
            // (2026-12-04: WHERE THE FLICK'S CURSOR ENDS INSIDE HER BODY — the body holds the
            // hand's target a centimetre and more from it — the miss from the cursor is the
            // body's, and is reported; the gate there is the hand's rest from where the body lets
            // its target go. A forearm and a hand rest on the trunk's own skin now, and with the
            // cursor at rest just under it the target is led on along the skin to the place
            // nearest the cursor, two and a half centimetres a tick (IkRig::clampOutOfSkin's
            // shallow rule): on two small-bodied characters of the sweep, whose belly the third
            // hold's cursor ends inside, the hand trails that walk by a tick of it — 29mm in the
            // hold's first ticks — and rests on its target to microns at the end.)
            const bool cursorInBody = r.targetHeldBack > 0.01;
            gates = {gateMax("move-med lag mean (mm)", r.phases[0].lagMean() * 1000.0, 5.0),
                     gateMax("hold-1 resting lag (mm)", r.phases[1].lagMax * 1000.0, 5.0),
                     gateMax("return lag mean (mm)", r.phases[2].lagMean() * 1000.0, 8.0),
                     gateMax("hold-2 return-to-rest miss (mm)", r.phases[3].lagMax * 1000.0, 3.0),
                     gateMax("move-fast lag mean (mm)", r.phases[4].lagMean() * 1000.0, 30.0),
                     // (The WORST lag over the hold: its first tick carries the damped follower's
                     // one-tick trail behind the 1.2 m/s flick — 1.4-6.1mm across the rigs; 9.2 on
                     // one generation since the other, idle arm hangs through the flick.)
                     // (20 since the hand lay: the third generation's third hold lands the cursor 3.4cm INSIDE the
                          // belly, the hand lies flat on it, and a flat hand's wrist rests its own thickness from a cursor
                          // inside the body - 17mm, 5 edge-on. The follower's trail this gate is for reads 8 on the base rig.)
                          cursorInBody ? info("hold-3 flick resting miss (mm) [the cursor ends inside her body: not gated]", r.phases[5].lagMax * 1000.0)
                                       : gateMax("hold-3 flick resting miss (mm)", r.phases[5].lagMax * 1000.0, 20.0),
                     gateMax("... the hand's rest from where the body lets its target go (mm)", r.restingMiss * 1000.0, 20.0),
                     info("... the body holds the hand's target from the cursor (mm)", r.targetHeldBack * 1000.0),
                     // 70: an elbow re-orienting its fold plane swings ~6cm in a tick on the oldest
                     // rigs (no twist bones). (Set under the position-space solver removed 2026-09-18,
                     // whose rotation extraction capped the twist at 12° a tick; kept as the guard.)
                     gateMax("worst single-tick jump (mm)", std::max({r.phases[0].maxJump, r.phases[2].maxJump, r.phases[4].maxJump}) * 1000.0, 70.0),
                     gateMax("grabbed-joint accel excess (mm/tick^2)", std::max(0.0, r.phases[4].effSpeedUpMax - r.phases[4].cursorSpeedUpMax) * 1000.0, 12.0),
                     gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 10.0),
                     gateMax("idle-joint tremble (mm)", idle.oscMax * 1000.0, 35.0),
                     gateMax("settle ticks", r.settleTicks, 45.0),
                     gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 20.0)};
            for (const PhaseStats& ph : r.phases) {
                gates.push_back(info((ph.label + " lag mean (mm)").c_str(), ph.lagMean() * 1000.0));
            }
        }
        phaseLegs("[real] bench path: lHand (the app's POSESTUDIO_IK_BENCH)", gates, r, kHandLegs);
    }

    // --- A single gentle side pull holds the feet and the hip; the hand lands near the cursor.
    if (wants("gentle")) {
        Scenario sc;
        sc.grab = "lHand";
        sc.path = pullPath(glm::vec3(0.10f, 0.0f, 0.0f), 30, 60);
        const RunResult r = run(sc);
        phaseLegs("[real] gentle side pull (lHand +10cm x)",
                     {gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 10.0),
                      // (9-10mm until the spine was coupled to bend as one: as a unit it gives a
                      // hand pull a millimetre less, and the hips a millimetre more — 10-11.)
                      gateMax("hip displacement (mm)", r.hipDisp * 1000.0, 12.0),
                      gateMax("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0, 5.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 20.0),
                      info("steps", r.stepsTaken)}, r, kHandLegs);
    }

    // --- Wheel DEPTH steps: the app moves the drag plane in discrete notches while the cursor
    // rests (a ~5cm target jump per notch at the default framing — VulkanWindow::wheelEvent), so
    // the raw target arrives as a staircase. Each step must read as a smooth push (the solve's
    // damped follower ramps the hand over a few ticks), the hand must land on the moved cursor, and the
    // feet must stay planted — a forward hand pull recruits the arm and trunk, not the legs.
    if (wants("depth")) {
        Scenario sc;
        sc.grab = "lHand";
        sc.path.push_back({0, glm::vec3(0.0f), "start"});
        int t = 0;
        for (int k = 1; k <= 6; ++k) {
            const glm::vec3 off(0.0f, 0.0f, 0.05f * static_cast<float>(k)); // toward a front camera
            sc.path.push_back({t + 1, off, "step"});
            sc.path.push_back({t + 11, off, "hold"});
            t += 11;
        }
        sc.path.push_back({t + 60, sc.path.back().offset, "rest"});
        sc.idleJoints = kIdleForHandDrag;
        const RunResult r = run(sc);
        const IdleMetrics idle = runIdle(sc);
        double stepJumpMax = 0.0;
        double stepSpeedUpMax = 0.0;
        for (const PhaseStats& ph : r.phases) {
            stepJumpMax = std::max(stepJumpMax, ph.maxJump);
            stepSpeedUpMax = std::max(stepSpeedUpMax, ph.effSpeedUpMax);
        }
        phaseLegs("[real] wheel depth steps (lHand 6 x 5cm z notches)",
                     {gateMax("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0, 5.0),
                      gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 10.0),
                      gateMax("hip displacement (mm)", r.hipDisp * 1000.0, 40.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 20.0),
                      gateMax("idle-joint tremble (mm)", idle.oscMax * 1000.0, 35.0),
                      info("worst single-tick joint jump (mm)", stepJumpMax * 1000.0),
                      info("worst hand speed-up per tick (mm)", stepSpeedUpMax * 1000.0),
                      info("steps", r.stepsTaken)}, r);
    }
}

/// The pose utilities (mirror, reset) and the Transform dials.
void RealPhases::utilityPhases() {
    // --- Pose utilities (Armature::mirrorPose / mirrorSubtreeToOpposite / resetBone /
    // resetPose). The mirror rule — (x, -y, -z) per Euler channel, a negated x translation — is
    // checked GEOMETRICALLY: after mirroring, the right hand and foot must sit exactly where the
    // reflection (x -> -x) of the left ones was, which only holds if the rule matches the rig's
    // real left/right orientation frames. Mirroring twice must be the identity, a limb copy must
    // be one-way, and the resets must return exactly to rest without touching pins.
    if (wants("utilities")) {
        Armature arm;
        arm.build(bones);
        const int lShin = resolveBone(arm, "lShin"), rShin = resolveBone(arm, "rShin");
        const int lFoot = resolveBone(arm, "lFoot"), rFoot = resolveBone(arm, "rFoot");
        const int lForeArm = resolveBone(arm, "lForeArm"), rForeArm = resolveBone(arm, "rForeArm");
        const int lHand = resolveBone(arm, "lHand"), rHand = resolveBone(arm, "rHand");
        const int abdomen = resolveBone(arm, "abdomenLower"), hip = resolveBone(arm, "hip");
        const int head = resolveBone(arm, "head");
        const bool named = lShin >= 0 && rShin >= 0 && lFoot >= 0 && rFoot >= 0 && lForeArm >= 0 &&
                           rForeArm >= 0 && lHand >= 0 && rHand >= 0 && abdomen >= 0 && hip >= 0 &&
                           head >= 0;
        double pairing = 0.0, geomErr = 1e9, ruleErr = 1e9, involutionErr = 1e9, copyErr = 1e9;
        double resetJointErr = 1e9, resetLimbErr = 1e9, resetPoseErr = 1e9;
        double pinKept = 0.0;
        auto err = [](const glm::vec3& a, const glm::vec3& b) {
            return static_cast<double>(glm::length(a - b));
        };
        if (named) {
            pairing = (arm.mirrorBone(static_cast<std::size_t>(lShin)) == rShin &&
                       arm.mirrorBone(static_cast<std::size_t>(rShin)) == lShin &&
                       arm.mirrorBone(static_cast<std::size_t>(lHand)) == rHand &&
                       arm.mirrorBone(static_cast<std::size_t>(hip)) == hip &&
                       arm.mirrorBone(static_cast<std::size_t>(head)) == head)
                          ? 1.0
                          : 0.0;
            // A one-sided pose well inside every limit on both sides (see the base rig's ranges).
            const std::vector<std::pair<std::string, glm::vec3>> pose = {
                {resolveBoneName(arm, "lShin"), glm::vec3(120.0f, -8.0f, 3.0f)},
                {resolveBoneName(arm, "lForeArm"), glm::vec3(0.0f, -100.0f, 0.0f)},
                {resolveBoneName(arm, "lHand"), glm::vec3(5.0f, -20.0f, 30.0f)},
                {resolveBoneName(arm, "abdomenLower"), glm::vec3(10.0f, 5.0f, -5.0f)},
                {resolveBoneName(arm, "head"), glm::vec3(-10.0f, 10.0f, 5.0f)},
                {"@trans:" + resolveBoneName(arm, "hip"), glm::vec3(0.05f, -0.10f, 0.02f)},
            };
            arm.applyPose(pose);
            const glm::vec3 lFootBefore = arm.boneWorldPosition(static_cast<std::size_t>(lFoot));
            const glm::vec3 lHandBefore = arm.boneWorldPosition(static_cast<std::size_t>(lHand));
            std::vector<glm::vec3> eulerBefore, transBefore;
            for (std::size_t i = 0; i < arm.boneCount(); ++i) {
                eulerBefore.push_back(arm.boneEuler(i));
                transBefore.push_back(arm.boneTranslation(i));
            }

            arm.mirrorPose();
            const glm::vec3 reflFoot(-lFootBefore.x, lFootBefore.y, lFootBefore.z);
            const glm::vec3 reflHand(-lHandBefore.x, lHandBefore.y, lHandBefore.z);
            geomErr = std::max(err(arm.boneWorldPosition(static_cast<std::size_t>(rFoot)), reflFoot),
                               err(arm.boneWorldPosition(static_cast<std::size_t>(rHand)), reflHand));
            ruleErr = 0.0;
            ruleErr = std::max(ruleErr, err(arm.boneEuler(static_cast<std::size_t>(rShin)), glm::vec3(120.0f, 8.0f, -3.0f)));
            ruleErr = std::max(ruleErr, err(arm.boneEuler(static_cast<std::size_t>(rForeArm)), glm::vec3(0.0f, 100.0f, 0.0f)));
            ruleErr = std::max(ruleErr, err(arm.boneEuler(static_cast<std::size_t>(rHand)), glm::vec3(5.0f, 20.0f, -30.0f)));
            ruleErr = std::max(ruleErr, err(arm.boneEuler(static_cast<std::size_t>(abdomen)), glm::vec3(10.0f, -5.0f, 5.0f)));
            ruleErr = std::max(ruleErr, err(arm.boneEuler(static_cast<std::size_t>(head)), glm::vec3(-10.0f, -10.0f, -5.0f)));
            ruleErr = std::max(ruleErr, err(arm.boneEuler(static_cast<std::size_t>(lShin)), glm::vec3(0.0f)));
            ruleErr = std::max(ruleErr, err(arm.boneTranslation(static_cast<std::size_t>(hip)), glm::vec3(-0.05f, -0.10f, 0.02f)));

            arm.mirrorPose(); // an involution: back to the original pose exactly
            involutionErr = 0.0;
            for (std::size_t i = 0; i < arm.boneCount(); ++i) {
                involutionErr = std::max(involutionErr, err(arm.boneEuler(i), eulerBefore[i]));
                involutionErr = std::max(involutionErr, err(arm.boneTranslation(i), transBefore[i]));
            }

            // One-way limb copy: the right arm takes the left's pose; the left keeps its own.
            arm.mirrorSubtreeToOpposite(lForeArm);
            copyErr = 0.0;
            copyErr = std::max(copyErr, err(arm.boneEuler(static_cast<std::size_t>(rForeArm)), glm::vec3(0.0f, 100.0f, 0.0f)));
            copyErr = std::max(copyErr, err(arm.boneEuler(static_cast<std::size_t>(rHand)), glm::vec3(5.0f, 20.0f, -30.0f)));
            copyErr = std::max(copyErr, err(arm.boneEuler(static_cast<std::size_t>(lForeArm)), glm::vec3(0.0f, -100.0f, 0.0f)));
            copyErr = std::max(copyErr, err(arm.boneEuler(static_cast<std::size_t>(lHand)), glm::vec3(5.0f, -20.0f, 30.0f)));
            copyErr = std::max(copyErr, err(arm.boneEuler(static_cast<std::size_t>(rShin)), glm::vec3(0.0f))); // outside the subtree: untouched

            // Reset one joint: the hand only, its parent keeps its bend.
            arm.resetBone(lHand, false);
            resetJointErr = std::max(err(arm.boneEuler(static_cast<std::size_t>(lHand)), glm::vec3(0.0f)),
                                     err(arm.boneEuler(static_cast<std::size_t>(lForeArm)), glm::vec3(0.0f, -100.0f, 0.0f)));
            // Reset a limb: the forearm and everything below it; the other arm is untouched.
            arm.resetBone(lForeArm, true);
            resetLimbErr = std::max(err(arm.boneEuler(static_cast<std::size_t>(lForeArm)), glm::vec3(0.0f)),
                                    err(arm.boneEuler(static_cast<std::size_t>(rForeArm)), glm::vec3(0.0f, 100.0f, 0.0f)));
            // Reset the pose: everything to rest, a pin survives.
            arm.setSelectedBone(rHand);
            arm.togglePinSelectedBone();
            arm.resetPose();
            resetPoseErr = 0.0;
            for (std::size_t i = 0; i < arm.boneCount(); ++i) {
                resetPoseErr = std::max(resetPoseErr, err(arm.boneEuler(i), glm::vec3(0.0f)));
                resetPoseErr = std::max(resetPoseErr, err(arm.boneTranslation(i), glm::vec3(0.0f)));
            }
            pinKept = arm.isBonePinned(static_cast<std::size_t>(rHand)) ? 1.0 : 0.0;
        }
        // (The mirror of a pose is exact only on a rig whose two sides are mirror images: a rig
        // that is itself lopsided at rest — an imported one, by millimetres — mirrors its poses as
        // well as its bind allows, and the geometric row is information there, 2026-11-03.)
        double restAsymmetry = 0.0;
        for (const int i : {lHand, lFoot, lShin, lForeArm}) { // (the joints the gate measures; a place-paired carpal is not)
            const int j = i >= 0 ? arm.mirrorBone(static_cast<std::size_t>(i)) : -1;
            if (i < 0 || j < 0 || j == i) {
                continue;
            }
            const glm::vec3 a = arm.boneWorldPosition(static_cast<std::size_t>(i));
            const glm::vec3 b = arm.boneWorldPosition(static_cast<std::size_t>(j));
            restAsymmetry = std::max(restAsymmetry, static_cast<double>(glm::length(glm::vec3(-a.x, a.y, a.z) - b)) * 1000.0);
        }
        reportPhase("[real] pose utilities: mirror + reset",
                     {gateMin("bone pairing (l<->r, centre = self)", pairing, 1.0),
                      restAsymmetry <= 1.0 ? gateMax("mirrored hand/foot vs reflected original (mm)", geomErr * 1000.0, 1.0)
                                           : info("mirrored hand/foot vs reflected original (mm; the rig is lopsided at rest)", geomErr * 1000.0),
                      info("the rig's own left/right asymmetry at rest (mm)", restAsymmetry),
                      gateMax("mirror rule error (deg / m)", ruleErr, 1e-3),
                      gateMax("mirror twice = identity (max error)", involutionErr, 1e-3),
                      gateMax("limb copy error (deg)", copyErr, 1e-3),
                      gateMax("reset joint error (deg)", resetJointErr, 1e-3),
                      gateMax("reset limb error (deg)", resetLimbErr, 1e-3),
                      gateMax("reset pose error", resetPoseErr, 1e-3),
                      gateMin("pin survives reset pose", pinKept, 1.0)});
    }

    // --- THE TRANSFORM DIALS (Armature::jointDial; the Properties tab's joint page): a joint's rotation as Bend
    // Forward / Bend Sideways / Twist on a 0-100 scale of its own limit. Which channel is which
    // dial and which way is positive is found by structure, so it is checked on every rig: a knee
    // and an elbow read 100 at their fold's limit and a negative value in proportion the other
    // way; the forward dials take what their joint carries forward (the trunk, a thigh, an upper
    // arm) and the side dials sideways; a limb whose twist is cut out into a twist bone has a twist
    // dial all the same; and — the rule's consistency — the SAME value on a left and a right joint
    // gives mirrored poses, for every dial of every paired joint of the body.
    if (wants("transform-dials")) {
        Armature arm;
        arm.build(bones);
        applyBodyMesh(arm, 1.0f); // (the application's rig is fitted to the mesh: the dials' collision stop and the bone classes read it)
        arm.boneClass(0); // builds the rig and the bone classes (the head is found by them)
        const auto at = [&](int bone) { return arm.boneWorldPosition(static_cast<std::size_t>(bone)); };
        const int knee = resolveBone(arm, "lShin"), foot = resolveBone(arm, "lFoot");
        const int elbow = resolveBone(arm, "lForeArm"), hand = resolveBone(arm, "lHand");
        const int thigh = resolveBone(arm, "lThigh"), shoulder = resolveBone(arm, "lShldr");
        const int abdomen = resolveBone(arm, "abdomenLower"), head = resolveBone(arm, "head");
        const bool named = knee >= 0 && foot >= 0 && elbow >= 0 && hand >= 0 && thigh >= 0 && shoulder >= 0 &&
                           abdomen >= 0 && head >= 0;
        double foldErr = 1e9, proportionErr = 1e9, roundTripErr = 1e9, stopErr = 1e9;
        double directions = 0.0, twistDials = 0.0, mirrorErr = 0.0, dialled = 0.0, noDial = 0.0;
        double frameAsymDeg = 0.0; // the worst paired joints' frames, left against right reflected (deg)
        double sweepCos = -1.0, sweepRatioErr = 1e9, sweepTwist = 0.0;
        double digitTwins = 0.0, digitJoints = 0.0, limbTwinsMissing = 0.0, limbTwins = 0.0;
        // A FINGER's Bend dial reaches its LONG limit at 100 — the flexion: the dial's low end then
        // reads -100 at most (the short side in proportion). Read the way a joint carries its limb
        // forward or down, a finger hanging in an A-pose was a coin toss, and a thumb's dial
        // extended it on one conformed rig (2026-11-03).
        double fingerDialsShort = 0.0; // finger joints whose Bend dial's 100 is the SHORT side
        double fingerDials = 0.0;
        if (arm.ikRig() != nullptr && arm.ikRig()->roles().built()) {
            for (std::size_t i = 0; i < arm.boneCount(); ++i) {
                if (arm.ikRig()->roles().role(static_cast<int>(i)) != RigRole::Finger) {
                    continue;
                }
                const JointDial d = arm.jointDial(static_cast<int>(i), JointDialKind::BendForward);
                if (!d.valid()) {
                    continue;
                }
                fingerDials += 1.0;
                fingerDialsShort += d.minValue < -100.0f - 1.0e-3f ? 1.0 : 0.0;
            }
        }
        // THE SELECTION HIGHLIGHT's twin (Armature::selectedHighlightTwin): a limb's TWIST bone
        // lights with its bend bone, so a grabbed thigh lights the whole thigh — and nothing else
        // is a twin. It was "any child with two locked axes", which a finger's or a toe's middle
        // joint is too (a hinge): the first two joints of every finger lit together whichever was
        // selected, and the user could not tell which joint a click had taken.
        for (std::size_t i = 0; i < arm.boneCount(); ++i) {
            if (arm.boneClass(static_cast<int>(i)) != BoneClass::Digit) {
                continue;
            }
            digitJoints += 1.0;
            arm.selectBoneByName(arm.boneName(i));
            if (arm.selectedHighlightTwin() >= 0) {
                digitTwins += 1.0;
                if (v) {
                    std::fprintf(stderr, "  [transform-dials] digit joint %s lights %s with it\n", arm.boneName(i).c_str(),
                                 arm.boneName(static_cast<std::size_t>(arm.selectedHighlightTwin())).c_str());
                }
            }
        }
        for (const char* limb : {"lThigh", "rThigh", "lShldr", "rShldr", "lForeArm", "rForeArm"}) {
            const int bone = resolveBone(arm, limb);
            if (bone < 0) {
                continue;
            }
            // (Where the limb's twist is cut out into a twist BONE, that bone is the twin.)
            const JointDial twist = arm.jointDial(bone, JointDialKind::Twist);
            if (twist.valid() && twist.bone != bone) {
                arm.selectBoneByName(arm.boneName(static_cast<std::size_t>(bone)));
                limbTwins += 1.0;
                limbTwinsMissing += arm.selectedHighlightTwin() == twist.bone ? 0.0 : 1.0;
            }
        }
        arm.setSelectedBone(-1);
        if (named) {
            // A fold: 100 is the long limit, the low end the short one in proportion.
            foldErr = 0.0;
            proportionErr = 0.0;
            for (const int fold : {knee, elbow}) {
                const JointDial d = arm.jointDial(fold, JointDialKind::BendForward);
                const ArmatureBone& b = bones[static_cast<std::size_t>(fold)];
                const float lo = d.valid() ? b.rotationMin[d.axis] : 0.0f;
                const float hi = d.valid() ? b.rotationMax[d.axis] : 0.0f;
                const float big = std::max(std::abs(lo), std::abs(hi));
                const float small = std::min(std::abs(lo), std::abs(hi));
                foldErr = std::max(foldErr, d.valid() && d.bone == fold ? static_cast<double>(std::abs(std::abs(d.fullDeg) - big)) : 1e9);
                proportionErr = std::max(proportionErr, d.valid() && big > 0.0f
                                                            ? static_cast<double>(std::abs(d.minValue + small / big * 100.0f)) +
                                                                  static_cast<double>(std::abs(d.maxValue - 100.0f))
                                                            : 1e9);
            }
            // A value set reads back; one beyond the range stops at the limit.
            const JointDial kneeDial = arm.jointDial(knee, JointDialKind::BendForward);
            arm.setJointDial(kneeDial, 50.0f);
            roundTripErr = std::abs(static_cast<double>(arm.jointDialValue(kneeDial)) - 50.0);
            arm.setJointDial(kneeDial, -1000.0f);
            const ArmatureBone& kb = bones[static_cast<std::size_t>(knee)];
            const float kneeEuler = arm.boneEuler(static_cast<std::size_t>(knee))[kneeDial.axis];
            stopErr = std::max(std::abs(static_cast<double>(arm.jointDialValue(kneeDial)) - static_cast<double>(kneeDial.minValue)),
                               static_cast<double>(std::min(std::abs(kneeEuler - kb.rotationMin[kneeDial.axis]),
                                                            std::abs(kneeEuler - kb.rotationMax[kneeDial.axis]))));
            arm.resetPose();

            // Which way a positive dial goes: a joint below the turned one, against where it rested.
            const auto moves = [&](int joint, JointDialKind kind, int carried, const glm::vec3& way) {
                const glm::vec3 rest = at(carried);
                const JointDial d = arm.jointDial(joint, kind);
                arm.setJointDial(d, 30.0f);
                const bool ok = d.valid() && glm::dot(at(carried) - rest, way) > 0.01f;
                arm.resetPose();
                if (v && !ok) {
                    std::fprintf(stderr, "  [transform-dials] %s dial %d does not move %s along (%.0f %.0f %.0f)\n",
                                 arm.boneName(static_cast<std::size_t>(joint)).c_str(), static_cast<int>(kind),
                                 arm.boneName(static_cast<std::size_t>(carried)).c_str(), way.x, way.y, way.z);
                }
                return ok ? 1.0 : 0.0;
            };
            const glm::vec3 fore(0.0f, 0.0f, 1.0f), aft(0.0f, 0.0f, -1.0f), left(1.0f, 0.0f, 0.0f);
            directions = moves(abdomen, JointDialKind::BendForward, head, fore) +    // the trunk bends forward
                         moves(abdomen, JointDialKind::BendSideways, head, left) +   // ... and to her left
                         moves(thigh, JointDialKind::BendForward, knee, fore) +      // a thigh flexes forward
                         moves(thigh, JointDialKind::BendSideways, knee, left) +     // ... and abducts (the left: outward)
                         moves(shoulder, JointDialKind::BendForward, hand, fore) +   // an arm swings forward
                         moves(knee, JointDialKind::BendForward, foot, aft) +        // a knee folds its foot back
                         moves(elbow, JointDialKind::BendForward, hand, fore);       // an elbow folds its hand forward
            // A limb's twist has a dial whether the rig keeps it on the bend bone or on a twist bone.
            for (const int limb : {thigh, shoulder, elbow}) {
                twistDials += arm.jointDial(limb, JointDialKind::Twist).valid() ? 1.0 : 0.0;
            }

            // THE SWEEP (Armature::jointDialSweep — what the viewport's B / S / T mouse mode follows:
            // the limb goes the way the mouse goes): where a bend dial says its limb's far end goes
            // per degree, against where the limb's next joint DOES go when the dial is turned a
            // unit. From a pose with every dial of the joint already turned, so the channels
            // composed outside the dial's own carry its axis (the rotation-order prefix), and on
            // the positive side, so the sign is the dial's.
            sweepCos = 1.0;
            sweepRatioErr = 0.0;
            const auto sweepOf = [&](int joint, int farJoint) {
                for (int k = 0; k < kJointDialCount; ++k) {
                    const JointDial d = arm.jointDial(joint, static_cast<JointDialKind>(k));
                    if (d.valid()) {
                        arm.setJointDial(d, 0.3f * d.maxValue);
                    }
                }
                for (const JointDialKind kind : {JointDialKind::BendForward, JointDialKind::BendSideways}) {
                    const JointDial d = arm.jointDial(joint, kind);
                    if (!d.valid()) {
                        continue; // (a hinge elbow has no side bend)
                    }
                    JointDialSweep s;
                    if (!arm.jointDialSweep(d, s) || glm::length(s.tipPerDegree) < 1e-7f) {
                        sweepCos = -1.0;
                        continue;
                    }
                    const glm::vec3 before = at(farJoint);
                    const float     value = arm.jointDialValue(d);
                    arm.setJointDial(d, value + 1.0f);
                    const float turned = (arm.jointDialValue(d) - value) * s.degreesPerUnit;
                    const glm::vec3 moved = at(farJoint) - before;
                    arm.setJointDial(d, value);
                    if (turned < 1e-3f || glm::length(moved) < 1e-7f) {
                        sweepCos = -1.0; // the dial did not turn, or its limb did not move
                        continue;
                    }
                    const double cosine = glm::dot(glm::normalize(moved), glm::normalize(s.tipPerDegree));
                    const double ratio = glm::length(moved) / turned / glm::length(s.tipPerDegree);
                    if (v && (cosine < 0.95 || std::abs(ratio - 1.0) > 0.25)) {
                        std::fprintf(stderr, "  [transform-dials] %s dial %d sweep: cosine %.3f, measured / predicted %.2f\n",
                                     arm.boneName(static_cast<std::size_t>(joint)).c_str(), static_cast<int>(kind), cosine, ratio);
                    }
                    sweepCos = std::min(sweepCos, cosine);
                    sweepRatioErr = std::max(sweepRatioErr, std::abs(ratio - 1.0));
                }
                const JointDial twist = arm.jointDial(joint, JointDialKind::Twist);
                JointDialSweep  ts;
                if (twist.valid() && arm.jointDialSweep(twist, ts)) {
                    sweepTwist = std::max(sweepTwist, static_cast<double>(glm::length(ts.tipPerDegree)) * 1000.0);
                }
                arm.resetPose();
            };
            sweepOf(thigh, knee);
            sweepOf(knee, foot);
            sweepOf(shoulder, elbow);
            sweepOf(elbow, hand);

            // MIRROR: the same value on a left joint and on its right twin, each posed alone from
            // rest (posed together, the FK collision stop of the second would meet the first).
            std::vector<glm::vec3> rest(arm.boneCount());
            for (std::size_t i = 0; i < rest.size(); ++i) {
                rest[i] = arm.boneWorldPosition(i);
            }
            // What each dial TURNED, left against right reflected (2026-11-03): every bone's world
            // rotation away from the bind, the left's against the right twin's mirrored across the
            // sagittal plane, the worst angle between them. A dial is a rotation: measured by
            // POSITIONS (less the rig's worst rest asymmetry) a rig lopsided at rest read its own
            // bind as a dial mismatch (a Blender export's clavicles 1mm apart: 2.2mm at a gate of
            // 1), and measured by DISPLACEMENTS a character whose knee stands 6mm further from its
            // socket on one side read 4.8mm for the same 46 degrees — the lever's, not the dial's.
            // A limit or a frame authored asymmetrically still shows: the sides turn by different
            // angles or about different axes. The reference rigs mirror exactly.
            const glm::mat3 sagittal(-1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
            const auto lopsided = [&](const std::vector<glm::mat3>& one, const std::vector<glm::mat3>& other) {
                double worst = 0.0;
                for (std::size_t k = 0; k < one.size(); ++k) {
                    const std::size_t m = static_cast<std::size_t>(arm.mirrorBone(k));
                    worst = std::max(worst, rotationAngleDeg(one[k], sagittal * other[m] * sagittal));
                }
                return worst;
            };
            const auto posedBy = [&](int bone, JointDialKind kind, float share, bool& valid) {
                const JointDial d = arm.jointDial(bone, kind);
                valid = d.valid();
                arm.setJointDial(d, share >= 0.0f ? share * d.maxValue : -share * d.minValue);
                std::vector<glm::mat3> out(arm.boneCount());
                for (std::size_t i = 0; i < out.size(); ++i) {
                    out[i] = glm::mat3(arm.poseGlobal(i)); // (the bind is translation-only: this is the turn away from it)
                }
                arm.resetPose();
                return out;
            };
            for (std::size_t i = 0; i < arm.boneCount(); ++i) {
                const int j = arm.mirrorBone(i);
                if (arm.boneClass(static_cast<int>(i)) == BoneClass::Face || arm.dialJoint(static_cast<int>(i)) != static_cast<int>(i)) {
                    continue; // (the face rig is not posed; a twist bone presents its bend joint)
                }
                int dials = 0;
                for (int k = 0; k < kJointDialCount; ++k) {
                    dials += arm.jointDial(static_cast<int>(i), static_cast<JointDialKind>(k)).valid() ? 1 : 0;
                }
                dialled += dials > 0 ? 1.0 : 0.0;
                noDial += dials == 0 ? 1.0 : 0.0;
                if (j <= static_cast<int>(i)) {
                    continue; // (a centre bone, or the pair's second)
                }
                {
                    // The pair's FRAMES, left against right reflected: a rig conformed from an
                    // asymmetric bind (an imported character's thighs 2.7mm apart in depth) turns
                    // its two sides about axes a quarter of a degree apart, and the same dial value
                    // then lands 2mm apart at the knee — the rig's own, not the dials'.
                    const glm::mat3 frameL(eulerMatrix(bones[i].orientation, "ZYX"));
                    const glm::mat3 frameR(eulerMatrix(bones[static_cast<std::size_t>(j)].orientation, "ZYX"));
                    const glm::mat3 mirror(-1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
                    frameAsymDeg = std::max(frameAsymDeg, rotationAngleDeg(frameL, mirror * frameR * mirror));
                }
                for (int k = 0; k < kJointDialCount; ++k) {
                    for (const float share : {0.4f, -0.5f}) {
                        bool validL = false, validR = false;
                        const std::vector<glm::mat3> posedL = posedBy(static_cast<int>(i), static_cast<JointDialKind>(k), share, validL);
                        const std::vector<glm::mat3> posedR = posedBy(j, static_cast<JointDialKind>(k), share, validR);
                        const double err = validL != validR ? 90.0 : lopsided(posedL, posedR);
                        if (v && err > 0.1) { // (the gate; a float frame's noise floor reads 0.03-0.05)
                            const JointDial dl = arm.jointDial(static_cast<int>(i), static_cast<JointDialKind>(k));
                            const JointDial dr = arm.jointDial(j, static_cast<JointDialKind>(k));
                            std::fprintf(stderr, "  [transform-dials] %s / %s dial %d at share %.1f: %.2f deg from mirrored"
                                                 " (L axis %d full %.1f range %.1f..%.1f on %s | R axis %d full %.1f range %.1f..%.1f on %s)\n",
                                         arm.boneName(i).c_str(), arm.boneName(static_cast<std::size_t>(j)).c_str(), k, share, err,
                                         dl.axis, dl.fullDeg, dl.minValue, dl.maxValue, dl.bone >= 0 ? arm.boneName(static_cast<std::size_t>(dl.bone)).c_str() : "-",
                                         dr.axis, dr.fullDeg, dr.minValue, dr.maxValue, dr.bone >= 0 ? arm.boneName(static_cast<std::size_t>(dr.bone)).c_str() : "-");
                        }
                        mirrorErr = std::max(mirrorErr, err);
                    }
                }
            }
        }
        const bool mirrorGated = frameAsymDeg <= 0.05;
        char mirrorInfo[200];
        std::snprintf(mirrorInfo, sizeof(mirrorInfo),
                      "left and right joints at the same value: off mirrored (deg; the rig's own frames differ %.2f deg between the sides)", frameAsymDeg);
        reportPhase("[real] transform dials: bend forward / bend sideways / twist",
                     {gateMax("a fold's 100 is its long limit (deg off)", foldErr, 1e-3),
                      gateMax("... and its low end the short limit in proportion (dial units off)", proportionErr, 1e-2),
                      gateMax("a value set reads back (dial units off)", roundTripErr, 1e-2),
                      gateMax("a value beyond the range stops at the limit (off)", stopErr, 1e-2),
                      gateMin("positive dials go the way they say (of 7)", directions, 7.0),
                      gateMin("limb twist dials (thigh, upper arm, forearm)", twistDials, 3.0),
                      // (The error is what the dials TURNED, so the gate holds on a rig lopsided at rest too — and
                      // it is a gate where the pairs' FRAMES mirror, information where the rig's own frames do not.)
                      mirrorGated ? gateMax("left and right joints at the same value: off mirrored (deg)", mirrorErr, 0.1)
                                  : info(mirrorInfo, mirrorErr),
                      gateMax("finger and toe joints lit together with another joint (each lights alone)", digitTwins, 0.0),
                      gateMax("finger joints whose Bend dial's 100 is the short side (it is the flexion, the long side)", fingerDialsShort, 0.0),
                      info("finger joints with a Bend dial", fingerDials),
                      info("finger and toe joints", digitJoints),
                      gateMax("limbs whose twist bone does not light with them", limbTwinsMissing, 0.0),
                      info("limbs with a twist bone", limbTwins),
                      gateMin("a bend dial's sweep points where its limb goes (worst cosine)", sweepCos, 0.95),
                      gateMax("... at the pace it goes (measured / predicted, off 1)", sweepRatioErr, 0.25),
                      info("a bent limb's twist dial moves its far end (mm per degree, most)", sweepTwist),
                      info("body joints with a dial", dialled),
                      info("body joints with none (every channel locked)", noDial)});
    }
}

/// User pins held under far drags, and the tremble under cursor noise.
void RealPhases::pinPhases() {
    // --- Pinned joints hold EXACTLY while other things are dragged.
    if (wants("pin-hand-drag")) {
        Scenario sc;
        sc.grab = "rHand";
        sc.userPins = {"lHand"};
        sc.path = pullPath(glm::vec3(-0.45f, 0.10f, 0.0f), 80, 80);
        const RunResult r = run(sc);
        phaseLegs("[real] pinned lHand under a 45cm rHand drag",
                     {gateMax("pinned joint max distance (mm)", r.userPinDistMax * 1000.0, 10.0),
                      gateMax("pinned joint rotation (deg)", r.userPinRotMaxDeg, 1.0),
                      gateMax("pinned joint settle step (mm)", r.userPinStepMax * 1000.0, 1.0)}, r);
    }
    if (wants("pin-hand-crouch")) {
        Scenario sc;
        sc.grab = "hip";
        sc.userPins = {"lHand"};
        sc.path = pullPath(glm::vec3(0.0f, -0.12f, 0.0f), 40, 100);
        const RunResult r = run(sc);
        phaseLegs("[real] pinned lHand through a 12cm hip crouch",
                     {gateMax("pinned joint max distance (mm)", r.userPinDistMax * 1000.0, 10.0),
                      gateMax("pinned joint rotation (deg)", r.userPinRotMaxDeg, 1.0),
                      // 0.09: the base rig reaches 0.107-0.114, the character dump 0.092-0.098
                      // — both must pass (the character-dump calibration gap, see CLAUDE.md).
                      gateMin("hip drop at release (m)", r.hipDropAtRelease, 0.09)}, r, kCrouchLegs);
    }
    if (wants("pin-foot-chest")) {
        Scenario sc;
        sc.grab = "chest_2";
        sc.userPins = {"lFoot"};
        sc.path = pullPath(glm::vec3(0.45f, 0.0f, 0.0f), 110, 150);
        const RunResult r = run(sc);
        phaseLegs("[real] pinned lFoot under a 45cm chest drag",
                     {gateMax("pinned joint max distance (mm)", r.userPinDistMax * 1000.0, 15.0),
                      gateMax("steps taken", r.stepsTaken, 0.0)}, r, kLeanLegs);
    }

    // --- PINNED HANDS HOLD UNDER A TRUNK DRAG (2026-12-03; the user: "When I pin the hands and
    // select the chest, dragging the chest causes the hands to ignore the pinning. Pinned joints
    // should never move regardless of what other body part is being pulled on"). Until then a pin
    // below a dragged trunk joint — every pinned hand under a dragged chest or upper chest — sat the
    // drag out (the rig's user-pin rule, written for limb drags and kept for the trunk so that the
    // body could follow the chest freely): both hands pinned and the chest taken 15cm sideways and
    // 10 forward moved them 26-33cm on the eight rigs, 20cm back 20-24. The pinned limb's own bones
    // give instead, and when they run out the pin stops the chest. IK_TRUNK_DRAG_DROPS_PINS is the
    // A/B (with it this phase fails on every rig). The head's drag is the guard beside it: the arms
    // do not hang below the head, so its pins always held.
    if (wants("pin-hands-trunk")) {
        const int   head = need("head");
        const int   lFoot = need("lFoot"), rFoot = need("rFoot");
        const auto  headRoseMm = [&](const RunResult& r) {
            return head >= 0 ? static_cast<double>(r.endPos[static_cast<std::size_t>(head)].y - r.startPos[static_cast<std::size_t>(head)].y) * 1000.0 : 0.0;
        };
        const auto  feetUpMm = [&](const RunResult& r) { return (r.feetMinY - r.feetBindMinY) * 1000.0; };
        (void)lFoot;
        (void)rFoot;
        {
            Scenario sc;
            sc.grab = "chest_2";
            sc.userPins = {"lHand", "rHand"};
            sc.path = pullPath(glm::vec3(0.15f, 0.0f, 0.10f), 40, 60);
            const RunResult r = run(sc);
            Scenario back = sc;
            back.path = pullPath(glm::vec3(0.0f, 0.0f, -0.20f), 40, 60);
            const RunResult rb = run(back);
            Scenario byHead = sc;
            byHead.grab = "head";
            byHead.path = pullPath(glm::vec3(0.0f, 0.0f, 0.20f), 40, 60);
            const RunResult rh = run(byHead);
            phaseLegs("[real] both hands pinned: the chest and the head dragged — the pins hold, the arms give",
                      {gateMax("chest 15cm sideways and 10 forward: a pinned hand moved (mm)", r.userPinDistMax * 1000.0, 0.05),
                       gateMax("... turned (deg)", r.userPinRotMaxDeg, 1.0),
                       gateMin("... the chest still went (mm)", grabTravelMm(r), 40.0),
                       gateMax("... worst single-tick jump (mm)", jumpMm(r), 40.0),
                       gateMax("... hold: worst single-tick jump (mm)", jumpMm(r, 1), 15.0),
                       gateMax("chest 20cm back: a pinned hand moved (mm)", rb.userPinDistMax * 1000.0, 0.05),
                       gateMin("... the chest still went (mm)", grabTravelMm(rb), 40.0),
                       gateMax("... worst single-tick jump (mm)", std::max(jumpMm(rb), jumpMm(rb, 1)), 60.0),
                       gateMax("the head 20cm forward: a pinned hand moved (mm)", rh.userPinDistMax * 1000.0, 0.05),
                       gateMin("... the head still went (mm)", grabTravelMm(rh), 60.0),
                       gateMax("... worst single-tick jump (mm)", std::max(jumpMm(rh), jumpMm(rh, 1)), 40.0)}, r);
        }
        {
            // PULLED UP PAST WHAT THE PINNED ARMS GIVE, SHE STAYS ON THE FLOOR (IkRig::updateSuspension:
            // no lift-off where the body, lifted by the strain, would leave a pinned limb stretched past
            // its length). Lifted off against the pins she folded: the hang's root row hauled the hips
            // up to the chest's height under a chest the arms held where it was — the feet 33cm up, the
            // head 30cm DOWN, 195mm in one tick. And the rule was older than the trunk's pins: a hand
            // pulled up past its reach with the OTHER hand pinned at her side did the same (the second
            // run). IK_LIFT_PAST_USER_PINS is the A/B.
            Scenario sc;
            sc.grab = "chest_2";
            sc.userPins = {"lHand", "rHand"};
            sc.path = pullPath(glm::vec3(0.0f, 0.40f, 0.0f), 40, 60);
            const RunResult r = run(sc);
            Scenario hand;
            hand.grab = "lHand";
            hand.userPins = {"rHand"};
            hand.path = pullPath(glm::vec3(0.0f, 1.30f, 0.0f), 60, 60);
            const RunResult rh = run(hand);
            phaseLegs("[real] pinned hands: pulled up past what their arms give, she stays on the floor",
                      {gateMax("chest 40cm up, both hands pinned: a pinned hand moved (mm)", r.userPinDistMax * 1000.0, 0.05),
                       gateMax("... the feet over their standing height at the end (mm)", feetUpMm(r), 40.0),
                       gateMin("... the head's rise (mm): never down", headRoseMm(r), -5.0),
                       gateMax("... worst single-tick jump (mm)", std::max(jumpMm(r), jumpMm(r, 1)), 40.0),
                       gateMax("a hand 1.3m up, the other pinned: the pinned hand moved (mm)", rh.userPinDistMax * 1000.0, 0.05),
                       gateMax("... the feet over their standing height at the end (mm)", feetUpMm(rh), 40.0),
                       gateMin("... the head's rise (mm): never down", headRoseMm(rh), -5.0),
                       gateMax("... hold: worst single-tick jump (mm)", jumpMm(rh, 1), 15.0)}, r);
        }
        {
            // A PINNED TOE UNDER ITS OWN FOOT'S DRAG, A PINNED FINGERTIP UNDER ITS HAND'S: the last
            // pins that sat a drag out (the rig's "near" rule: a pin close below the dragged joint in
            // its own limb "fights the drag itself"). They hold: the foot turns about its pinned toe —
            // the heel comes up — and the hand about its fingertip. IK_PIN_NEAR_SITS_OUT is the A/B
            // (the toe rode 14cm along, the fingertip 21).
            const int nBones = static_cast<int>(bones.size());
            const auto under = [&](int node, int ancestor) { // strictly below
                for (int cur = node >= 0 ? bones[static_cast<std::size_t>(node)].parent : -1; cur >= 0;
                     cur = bones[static_cast<std::size_t>(cur)].parent) {
                    if (cur == ancestor) {
                        return true;
                    }
                }
                return false;
            };
            const auto digitChild = [&](int bone) {
                for (int c = 0; c < nBones; ++c) {
                    if (bones[static_cast<std::size_t>(c)].parent == bone && probe.boneClass(c) == pose::BoneClass::Digit) {
                        return true;
                    }
                }
                return false;
            };
            // A digit's LAST joint under the limb end: the big toe's where the rig names one, else
            // the first toe found; the index finger's.
            const auto lastJointUnder = [&](const char* limbEnd, const char* preferred) {
                const int end = resolveBone(probe, limbEnd);
                const int named = resolveBone(probe, preferred);
                if (named >= 0 && end >= 0 && under(named, end) && probe.boneClass(named) == pose::BoneClass::Digit) {
                    int tip = named; // (down the digit to its last joint)
                    for (bool went = true; went;) {
                        went = false;
                        for (int c = 0; c < nBones && !went; ++c) {
                            if (bones[static_cast<std::size_t>(c)].parent == tip && probe.boneClass(c) == pose::BoneClass::Digit) {
                                tip = c;
                                went = true;
                            }
                        }
                    }
                    return tip;
                }
                for (int i = 0; i < nBones && end >= 0; ++i) {
                    if (probe.boneClass(i) == pose::BoneClass::Digit && under(i, end) && !digitChild(i)) {
                        return i;
                    }
                }
                return -1;
            };
            const int toe = lastJointUnder("lFoot", "lBigToe");
            const int finger = lastJointUnder("lHand", "lIndex1");
            if (toe < 0 || finger < 0) {
                skipPhase("[real] a pinned toe under its foot's drag, a pinned fingertip under its hand's: they hold", "no toe or finger joint found on this rig");
            } else {
                Scenario foot;
                foot.grab = "lFoot";
                foot.userPins = {probe.boneName(static_cast<std::size_t>(toe))};
                foot.path = pullPath(glm::vec3(0.0f, 0.10f, 0.10f), 40, 40);
                const RunResult rf = run(foot);
                Scenario hand;
                hand.grab = "lHand";
                hand.userPins = {probe.boneName(static_cast<std::size_t>(finger))};
                hand.path = pullPath(glm::vec3(0.0f, 0.10f, 0.10f), 40, 40);
                const RunResult rh = run(hand);
                phaseLegs("[real] a pinned toe under its foot's drag, a pinned fingertip under its hand's: they hold",
                          {gateMax("the foot pulled 10cm up and forward: its pinned toe moved (mm)", rf.userPinDistMax * 1000.0, 0.05),
                           gateMin("... the foot still went (mm)", grabTravelMm(rf), 15.0),
                           gateMax("... steps", static_cast<double>(rf.stepsTaken), 0.0),
                           gateMax("... worst single-tick jump (mm)", jumpMm(rf), 40.0),
                           gateMax("... hold: worst single-tick jump (mm)", jumpMm(rf, 1), 10.0),
                           gateMax("the hand pulled 10cm up and forward: its pinned fingertip moved (mm)", rh.userPinDistMax * 1000.0, 0.05),
                           gateMin("... the hand still went (mm)", grabTravelMm(rh), 10.0),
                           gateMax("... worst single-tick jump (mm)", jumpMm(rh), 40.0),
                           gateMax("... hold: worst single-tick jump (mm)", jumpMm(rh, 1), 10.0)}, rf);
            }
        }
    }

    // --- JOINED PINS (2026-12-03; armaturejoinedpins.cpp; the user: "pin joints to each other ...
    // this could simulate the wrists being tied together. This means if I pull on one of the elbows
    // it will drag the arm, but the wrist will stay pinned to the other wrist dragging it in the
    // chain"). Two joints pinned TO EACH OTHER keep the distance a drag finds them at, and hold
    // nothing in the world: the partner's limb follows. The wrists are brought together in front of
    // her by two hand drags (sized by the rig's own hands and arm), joined, and then an elbow, a
    // hand, the hips and — under Ctrl — a hand are dragged. IK_JS_NO_JOINED_PINS is the A/B (with
    // it the first phase fails on every rig: the other arm stays and the pair parts).
    if (wants("joined-pins")) {
        const int lHand = need("lHand"), rHand = need("rHand");
        const int lElbow = need("lForearmBend"), rElbow = need("rForearmBend");
        const int hip = need("hip");
        float     armScale = 1.0f;
        {
            const int shoulderRd = resolveBone(probe, "lShldr");
            if (shoulderRd >= 0 && lHand >= 0) {
                armScale = glm::length(probe.boneWorldPosition(static_cast<std::size_t>(lHand)) -
                                       probe.boneWorldPosition(static_cast<std::size_t>(shoulderRd))) / 0.516f;
            }
        }
        if (lHand < 0 || rHand < 0 || lElbow < 0 || rElbow < 0 || hip < 0) {
            skipPhase("[real] wrists pinned together: an elbow, a hand, the hips, a Ctrl-drag — the pair holds, the other arm follows",
                      "a hand, an elbow or the hips not found on this rig");
        } else {
            // Where the wrists go: 5cm either side of a point a hand's reach in front of her, a
            // little over the height they hang at.
            const glm::vec3 pL = probe.boneWorldPosition(static_cast<std::size_t>(lHand));
            const glm::vec3 pR = probe.boneWorldPosition(static_cast<std::size_t>(rHand));
            const glm::vec3 meet = 0.5f * (pL + pR) + glm::vec3(0.0f, 0.10f, 0.22f) * armScale;
            const float     gap = 0.05f * armScale;
            const auto travelMm = [](const RunResult& r, int bone) {
                return static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(bone)] - r.startPos[static_cast<std::size_t>(bone)])) * 1000.0;
            };
            Scenario base;
            base.before = {PreludeDrag{"lHand", meet + glm::vec3(gap, 0.0f, 0.0f) - pL, 60, 30},
                           PreludeDrag{"rHand", meet - glm::vec3(gap, 0.0f, 0.0f) - pR, 60, 30}};
            base.pinsAfterBefore = true;
            base.joined = {{"lHand", "rHand"}};

            Scenario elbow = base;
            elbow.grab = "lForearmBend";
            elbow.path = pullPath(glm::vec3(0.15f, 0.10f, 0.0f) * armScale, 40, 60);
            const RunResult re = run(elbow);

            Scenario hand = base;
            hand.grab = "lHand";
            hand.path = pullPath(glm::vec3(0.12f, 0.32f, 0.05f) * armScale, 40, 60);
            const RunResult rh = run(hand);

            Scenario crouch = base;
            crouch.grab = "hip";
            crouch.path = pullPath(glm::vec3(0.0f, -0.25f, 0.0f), 40, 60);
            const RunResult rc = run(crouch);

            Scenario ctrl = base;
            ctrl.grab = "rHand";
            ctrl.scoped = true;
            ctrl.path = pullPath(glm::vec3(-0.10f, 0.12f, 0.04f) * armScale, 40, 60);
            const RunResult rs = run(ctrl);

            // (The jumps are gated where the arms have ROOM. The two oldest generations bring their
            // wrists together with a shoulder at its authored limits — 75 degrees on two channels —
            // and a tied pair pulled from there has one way to go, found in a tick or two: 41-65mm
            // where the other rigs read 5-20. The rig's own range, reported there, not gated. And a
            // crouch's worst tick is the crouch's own — a straight knee unlocking, 33-50mm with the
            // wrists tied or not.)
            const auto shoulderBound = [&](const RunResult& r) { return limitBoundEnd(r, "lShldr") || limitBoundEnd(r, "rShldr"); };
            const auto jumpGate = [&](const char* label, double value, double limit, bool bound) {
                return bound ? info((std::string(label) + " [a shoulder ends at its limit: not gated]").c_str(), value)
                             : gateMax(label, value, limit);
            };
            // AN ARM THAT ENDS AGAINST THE BODY (2026-12-04): how far the nearest of the two hands'
            // and forearms' skin stands from the trunk's at the end (RunResult::trunkGapEnd) — and
            // where it is under three millimetres, the tied arms have come to rest on the belly
            // or the bust, and how far the hand got and the partner followed is that body's, not
            // the tie's. On the reference rigs and on 22 characters of the sweep the tied hands
            // travel clear of the trunk in these drags; on the fullest-figured one they are
            // stopped by it, the hand 36mm from its target. Reported there — the pair's distance,
            // which is what a tie promises, is gated on every body.
            const auto armsFromBody = [](const RunResult& r) {
                return std::min({r.trunkGapEnd[0][0], r.trunkGapEnd[0][1], r.trunkGapEnd[1][0], r.trunkGapEnd[1][1]}) * 1000.0;
            };
            const auto onBody = [&](const RunResult& r) { return armsFromBody(r) < 3.0; };
            const auto reachMax = [&](const char* label, double value, double limit, const RunResult& r) {
                return onBody(r) ? info((std::string(label) + " [an arm ends against her body: not gated]").c_str(), value) : gateMax(label, value, limit);
            };
            const auto reachMin = [&](const char* label, double value, double limit, const RunResult& r) {
                return onBody(r) ? info((std::string(label) + " [an arm ends against her body: not gated]").c_str(), value) : gateMin(label, value, limit);
            };
            phaseLegs("[real] wrists pinned together: an elbow, a hand, the hips, a Ctrl-drag — the pair holds, the other arm follows",
                      {info("the wrists' distance when joined (mm)", static_cast<double>(2.0f * gap) * 1000.0),
                       gateMax("an elbow pulled out and up: the pair's distance changed (mm)", re.joinedDevMax * 1000.0, 0.05),
                       // (The other HAND is what the tie takes along, and is the gate since THE SKIN
                       // SHELL, 2026-12-03: two tied hands no longer pass through each other, so the
                       // partner follows by its wrist and its shoulder as the hands turn about the tie,
                       // and the elbow behind it by as little as 5.5mm on the newest generation — 49
                       // when hands went through hands, 13-132 on the other rigs. Reported.)
                       gateMin("... the OTHER hand came along (mm)", travelMm(re, rHand), 20.0 * static_cast<double>(armScale)),
                       info("... the other elbow came along (mm)", travelMm(re, rElbow)),
                       gateMin("... the pulled elbow went (mm)", grabTravelMm(re), 60.0),
                       gateMax("... the head moved (mm)", re.headDisp * 1000.0, 40.0),
                       gateMax("... steps", static_cast<double>(re.stepsTaken), 0.0),
                       jumpGate("... worst single-tick jump (mm)", jumpMm(re), 40.0, shoulderBound(re)),
                       jumpGate("... hold: worst single-tick jump (mm)", jumpMm(re, 1), 30.0, shoulderBound(re)),
                       gateMax("a hand taken up and across: the pair's distance changed (mm)", rh.joinedDevMax * 1000.0, 0.05),
                       reachMax("... the hand's rest from its cursor (mm)", rh.restingMiss * 1000.0, 5.0, rh),
                       reachMin("... the other hand went with it (mm)", travelMm(rh, rHand), 100.0 * static_cast<double>(armScale), rh),
                       info("... the arms' skin from the trunk's at the end (mm; the nearest)", armsFromBody(rh)),
                       gateMax("... worst single-tick jump (mm)", jumpMm(rh), 50.0),
                       // (25, 2026-12-03: a tied hand whose skin has touched the other's has its WRIST
                       // among the unknowns — it turns to let the hands lie against each other — and as
                       // the pull stops the wrist comes back by half a tick: 4.6 degrees in the hold's
                       // second tick on the newest generation, 21mm at a fingertip; 2-4 on the others.)
                       gateMax("... hold: worst single-tick jump (mm)", jumpMm(rh, 1), 25.0),
                       gateMax("a 25cm crouch by the hips: the pair's distance changed (mm)", rc.joinedDevMax * 1000.0, 0.05),
                       gateMin("... the hips still went (mm)", grabTravelMm(rc), 150.0),
                       gateMax("... worst single-tick jump (mm): the crouch's own", std::max(jumpMm(rc), jumpMm(rc, 1)), 60.0),
                       gateMax("Ctrl + a hand: the pair's distance changed (mm)", rs.joinedDevMax * 1000.0, 0.05),
                       gateMin("... the other hand went with it (mm)", travelMm(rs, lHand), 50.0),
                       gateMax("... the hips moved (mm)", rs.hipDisp * 1000.0, 0.01),
                       jumpGate("... worst single-tick jump (mm)", std::max(jumpMm(rs), jumpMm(rs, 1)), 40.0, shoulderBound(rs))}, re);

            // A WRIST PINNED TO THE WORLD AND TO THE OTHER WRIST: both hold — the pinned hand where
            // it is, the other on its sphere about it — whichever elbow is pulled.
            Scenario both = base;
            both.userPins = {"lHand"};
            both.grab = "rForearmBend";
            both.path = pullPath(glm::vec3(-0.12f, 0.10f, 0.0f) * armScale, 40, 60);
            const RunResult rb = run(both);
            Scenario own = both;
            own.grab = "lForearmBend";
            own.path = pullPath(glm::vec3(0.12f, 0.10f, 0.0f) * armScale, 40, 60);
            const RunResult ro = run(own);
            phaseLegs("[real] a wrist pinned to the world AND to the other wrist: both pins hold under either elbow's drag",
                      {gateMax("the free arm's elbow pulled: the pinned hand moved (mm)", rb.userPinDistMax * 1000.0, 0.05),
                       gateMax("... the pair's distance changed (mm)", rb.joinedDevMax * 1000.0, 0.05),
                       gateMin("... the elbow still went (mm)", grabTravelMm(rb), 20.0),
                       jumpGate("... worst single-tick jump (mm)", std::max(jumpMm(rb), jumpMm(rb, 1)), 40.0, shoulderBound(rb)),
                       gateMax("the pinned arm's elbow pulled: the pinned hand moved (mm)", ro.userPinDistMax * 1000.0, 0.05),
                       gateMax("... the pair's distance changed (mm)", ro.joinedDevMax * 1000.0, 0.05),
                       jumpGate("... worst single-tick jump (mm)", std::max(jumpMm(ro), jumpMm(ro, 1)), 40.0, shoulderBound(ro))}, rb);

            // THE PIN POINTS MOVED (2026-12-03; the user, with a picture of joined hands: "the idea is
            // [for the pin to sit] around the wrists ... we
            // should be able to move the pin point to other places in the body"). What a link holds
            // is a POINT at each end, and the points need not be the joints the pin was made on:
            // WRIST POINTS — each point four fifths of the way down its forearm, on the forearm's own bone
            // — and a link between the two PALMS (a point out in each hand, which the wrist's own
            // channels turn). The same drags as the wrists': the two POINTS keep their distance
            // (the harness reads the points here, Armature::joinedPinPointWorld), and the other arm
            // follows as it did.
            Scenario wristPoints = base;
            wristPoints.joinedPoints = {{"lForearmBend", 0.8f, "rForearmBend", 0.8f}};
            Scenario wristElbow = wristPoints;
            wristElbow.grab = "lForearmBend";
            wristElbow.path = elbow.path;
            const RunResult ce = run(wristElbow);
            Scenario wristHand = wristPoints;
            wristHand.grab = "lHand";
            wristHand.path = hand.path;
            const RunResult ch = run(wristHand);
            Scenario wristCtrl = wristPoints;
            wristCtrl.grab = "rHand";
            wristCtrl.scoped = true;
            wristCtrl.path = ctrl.path;
            const RunResult cs = run(wristCtrl);
            Scenario palms = base;
            palms.joinedPoints = {{"lHand", 0.6f, "rHand", 0.6f}};
            palms.grab = "lForearmBend";
            palms.path = elbow.path;
            const RunResult pe = run(palms);
            // (How far the HAND JOINTS' own distance moved under the elbow's drag with the points at the wrists: free now —
            // the link is up the forearms, and the hands turn about it. Information.)
            const double wristsNow = static_cast<double>(glm::length(ce.endPos[static_cast<std::size_t>(lHand)] - ce.endPos[static_cast<std::size_t>(rHand)])) * 1000.0;
            const double wristsThen = static_cast<double>(glm::length(ce.startPos[static_cast<std::size_t>(lHand)] - ce.startPos[static_cast<std::size_t>(rHand)])) * 1000.0;
            phaseLegs("[real] pin points moved off their joints: points up the forearms at the wrists, a link between the palms — the POINTS keep their distance",
                      {gateMax("points at the wrists, an elbow pulled out and up: the points' distance changed (mm)", ce.joinedDevMax * 1000.0, 0.05),
                       // (2026-12-04: reported where a shoulder ends at its limit, as the jumps below are.
                       // On the one generation that does, the forearm turns about its wrist point and
                       // the other arm hardly follows — the other hand 21-27mm where the other rigs'
                       // goes 118-180, its elbow 9.3mm against this gate before the segment rows stood
                       // at their deepest point and 4.1 since: which way the wrists share a turn that
                       // the shoulder cannot take, not whether the link pulls.)
                       shoulderBound(ce) ? info("... the OTHER elbow came along (mm) [a shoulder ends at its limit: not gated]", travelMm(ce, rElbow))
                                         : gateMin("... the OTHER elbow came along (mm)", travelMm(ce, rElbow), 8.0),
                       info("... the other hand came along (mm)", travelMm(ce, rHand)),
                       gateMin("... the pulled elbow went (mm)", grabTravelMm(ce), 60.0),
                       reachMax("... the head moved (mm)", ce.headDisp * 1000.0, 40.0, ce),
                       info("... the arms' skin from the trunk's at the end (mm; the nearest)", armsFromBody(ce)),
                       gateMax("... steps", static_cast<double>(ce.stepsTaken), 0.0),
                       info("... the hand joints' own distance changed (mm): theirs to change", std::abs(wristsNow - wristsThen)),
                       jumpGate("... worst single-tick jump (mm)", jumpMm(ce), 40.0, shoulderBound(ce)),
                       jumpGate("... hold: worst single-tick jump (mm)", jumpMm(ce, 1), 30.0, shoulderBound(ce)),
                       gateMax("points at the wrists, a hand taken up and across: the points' distance changed (mm)", ch.joinedDevMax * 1000.0, 0.05),
                       reachMax("... the hand's rest from its cursor (mm)", ch.restingMiss * 1000.0, 5.0, ch),
                       reachMin("... the other hand went with it (mm)", travelMm(ch, rHand), 100.0 * static_cast<double>(armScale), ch),
                       info("... the arms' skin from the trunk's at the end (mm; the nearest)", armsFromBody(ch)),
                       jumpGate("... worst single-tick jump (mm)", jumpMm(ch), 50.0, shoulderBound(ch)),
                       // (25, 2026-12-03, as the same drag's with the pin points at the joints, above: the
                       // partner hand, its wrist an unknown since the two skins touched, is still
                       // finishing its turn as the pull stops — 13-20mm at a fingertip in the hold's
                       // first tick on four characters of the sweep, where the hand had travelled 13mm
                       // a tick through the move; 2-9 on the reference rigs.)
                       jumpGate("... hold: worst single-tick jump (mm)", jumpMm(ch, 1), 25.0, shoulderBound(ch)),
                       gateMax("points at the wrists, Ctrl + a hand: the points' distance changed (mm)", cs.joinedDevMax * 1000.0, 0.05),
                       gateMin("... the other hand went with it (mm)", travelMm(cs, lHand), 50.0),
                       gateMax("... the hips moved (mm)", cs.hipDisp * 1000.0, 0.01),
                       jumpGate("... worst single-tick jump (mm)", std::max(jumpMm(cs), jumpMm(cs, 1)), 40.0, shoulderBound(cs)),
                       gateMax("palms joined, an elbow pulled: the points' distance changed (mm)", pe.joinedDevMax * 1000.0, 0.05),
                       // (The other HAND is what a link between the palms takes along: the wrists turn to
                       // keep it (it travels 110-320mm), so the elbow behind follows by as little as 6mm — and is
                       // reported. Sized by the arm, as the pull is.)
                       gateMin("... the other hand came along (mm)", travelMm(pe, rHand), 60.0 * static_cast<double>(armScale)),
                       info("... the other elbow came along (mm)", travelMm(pe, rElbow)),
                       jumpGate("... worst single-tick jump (mm)", std::max(jumpMm(pe), jumpMm(pe, 1)), 40.0, shoulderBound(pe))}, ce);
        }

        // THE PAIRS' BOOKKEEPING, on an armature of its own: what can be joined, the selection's
        // toggle, and the pose snapshot's rows.
        {
            Armature arm;
            arm.build(bones);
            applyBodyMesh(arm, 1.0f);
            arm.prepareIkRig();
            const int a = resolveBone(arm, "lHand"), b = resolveBone(arm, "rHand"), c = resolveBone(arm, "head");
            int       digit = -1;
            for (std::size_t i = 0; i < arm.boneCount() && digit < 0; ++i) {
                if (arm.boneClass(static_cast<int>(i)) == pose::BoneClass::Digit) {
                    digit = static_cast<int>(i);
                }
            }
            if (a < 0 || b < 0 || c < 0) {
                skipPhase("[real] joined pins: the pairs, the selection's toggle and the snapshot's rows", "a hand or the head not found on this rig");
            } else {
                const bool made = arm.pinBonesTogether(a, b);
                const bool again = arm.pinBonesTogether(b, a);      // the same pair, the other way round
                const bool self = arm.pinBonesTogether(a, a);
                const bool withDigit = digit >= 0 && arm.pinBonesTogether(a, digit);
                const std::size_t afterOne = arm.joinedPins().size();
                // A PIN POINT moved off its joint — down the forearm: the tie is simply as long as
                // its two points are apart; the point rides the pose snapshot; and it goes back.
                const int forearm = resolveBone(arm, "lForearmBend");
                const int pinAB = arm.findJoinedPin(a, b);
                bool      pointMoved = false, tieFollows = false, pointRestored = false, pointReset = false, throughBody = false;
                if (pinAB >= 0 && forearm >= 0) {
                    const std::size_t pin = static_cast<std::size_t>(pinAB);
                    const int         endA = arm.joinedPins()[pin].a == a ? 0 : 1;
                    const float       tieBefore = glm::length(arm.joinedPinPointWorld(pin, 0) - arm.joinedPinPointWorld(pin, 1));
                    pointMoved = arm.joinedPins()[pin].atJoint(endA) && arm.setJoinedPinPointOnSegment(pin, endA, forearm, 0.8f) &&
                                 !arm.joinedPins()[pin].atJoint(endA) && arm.joinedPins()[pin].atJoint(1 - endA);
                    const glm::vec3 where = arm.joinedPinPointWorld(pin, endA);
                    tieFollows = std::abs(glm::length(arm.joinedPinPointWorld(pin, 0) - arm.joinedPinPointWorld(pin, 1)) - tieBefore) > 0.005f;
                    const auto withPoint = arm.capturePose();
                    pointReset = arm.resetJoinedPinPoint(pin, endA) && arm.joinedPins()[pin].atJoint(endA) && !arm.resetJoinedPinPoint(pin, endA) &&
                                 glm::length(arm.joinedPinPointWorld(pin, endA) - arm.boneWorldPosition(static_cast<std::size_t>(a))) < 1.0e-6f;
                    arm.applyPose(withPoint);
                    const int back = arm.findJoinedPin(a, b);
                    pointRestored = back >= 0 && arm.joinedPins().size() == 1 &&
                                    glm::length(arm.joinedPinPointWorld(static_cast<std::size_t>(back), endA) - where) < 1.0e-6f;
                    // A point found by a ray THROUGH the body (the marker's drag: in by one part's skin,
                    // out by another's — a forearm seen end-on, the pointer over the hand): it is
                    // rigid with the part it lies IN — the forearm's segment for a point on the
                    // forearm, the hand for one in the hand — whichever skin the ray went in by.
                    int nearJoint = -1, farJoint = -1;
                    if (back >= 0 && arm.segmentJoints(forearm, nearJoint, farJoint)) {
                        const std::size_t pinNow = static_cast<std::size_t>(back);
                        const glm::vec3   elbowAt = arm.boneWorldPosition(static_cast<std::size_t>(nearJoint));
                        const glm::vec3   wristAt = arm.boneWorldPosition(static_cast<std::size_t>(farJoint));
                        const bool        placed = arm.setJoinedPinPointIn(pinNow, endA, a, forearm, glm::mix(elbowAt, wristAt, 0.7f));
                        const int         carrier = arm.joinedPins()[pinNow].point(endA).bone;
                        int               carrierNear = -1, carrierFar = -1;
                        const bool        onForearm = carrier != a && arm.segmentJoints(carrier, carrierNear, carrierFar) &&
                                                      carrierNear == nearJoint && carrierFar == farJoint;
                        const bool        placedInHand = arm.setJoinedPinPointIn(pinNow, endA, forearm, a, wristAt + glm::normalize(wristAt - elbowAt) * 0.04f);
                        throughBody = placed && onForearm && placedInHand && arm.joinedPins()[pinNow].point(endA).bone == a;
                    }
                    if (back >= 0) {
                        arm.resetJoinedPinPoint(static_cast<std::size_t>(back), endA); // (the rest of the phase is the joints')
                    }
                }
                // The selection's toggle: three joints are joined pair by pair (the one that is
                // there already left), pressed again they are all released.
                arm.restoreSelection(a, {b, c});
                const int stateBefore = arm.selectionJoinState();
                const int joined = arm.togglePinSelectionTogether();
                const std::size_t afterThree = arm.joinedPins().size();
                const auto snapshot = arm.capturePose();
                const int stateAll = arm.selectionJoinState();
                const int released = arm.togglePinSelectionTogether();
                const std::size_t afterRelease = arm.joinedPins().size();
                // ... and the snapshot brings the three pairs back (an undo; a pose file).
                arm.applyPose(snapshot);
                const std::size_t restored = arm.joinedPins().size();
                const bool pairsBack = arm.bonesPinnedTogether(a, b) && arm.bonesPinnedTogether(a, c) && arm.bonesPinnedTogether(b, c);
                // One joint selected: its pairs go, the third stays.
                arm.restoreSelection(a, {});
                const int oneState = arm.selectionJoinState();
                const int oneReleased = arm.togglePinSelectionTogether();
                const bool otherStays = arm.bonesPinnedTogether(b, c) && arm.joinedPins().size() == 1;
                arm.unpinAllBones();
                const bool cleared = !arm.hasJoinedPins() && !arm.hasPinnedBones();
                reportPhase("[real] joined pins: the pairs, the selection's toggle and the snapshot's rows",
                          {gateMin("two joints are pinned together", made ? 1.0 : 0.0, 1.0),
                           gateMax("... not twice, not a joint to itself, not a finger's joint", (again ? 1.0 : 0.0) + (self ? 1.0 : 0.0) + (withDigit ? 1.0 : 0.0), 0.0),
                           gateMax("... one pair then", std::abs(static_cast<double>(afterOne) - 1.0), 0.0),
                           gateMin("a pin point moves down the forearm, the other end staying at its joint", pointMoved ? 1.0 : 0.0, 1.0),
                           gateMin("... and the tie is as long as the two points are apart", tieFollows ? 1.0 : 0.0, 1.0),
                           gateMin("... it goes back to its joint, once", pointReset ? 1.0 : 0.0, 1.0),
                           gateMin("... and the pose snapshot brings the moved point back where it was", pointRestored ? 1.0 : 0.0, 1.0),
                           gateMin("a point found THROUGH the body is rigid with the part it lies in (forearm, then hand)", throughBody ? 1.0 : 0.0, 1.0),
                           gateMin("three joints selected, one pair there: the toggle would join", static_cast<double>(stateBefore), 1.0),
                           gateMax("... it makes the two missing pairs", std::abs(static_cast<double>(joined) - 2.0) + std::abs(static_cast<double>(afterThree) - 3.0), 0.0),
                           gateMax("all three joined: the toggle would release", static_cast<double>(stateAll), -1.0),
                           gateMax("... and releases the three", std::abs(static_cast<double>(released) + 3.0) + static_cast<double>(afterRelease), 0.0),
                           gateMax("the pose snapshot brings the three pairs back", std::abs(static_cast<double>(restored) - 3.0) + (pairsBack ? 0.0 : 1.0), 0.0),
                           gateMax("one joint selected: its two pairs are released, the third stays",
                                   std::abs(static_cast<double>(oneState) + 1.0) + std::abs(static_cast<double>(oneReleased) + 2.0) + (otherStays ? 0.0 : 1.0), 0.0),
                           gateMin("Unpin All takes the joined pins too", cleared ? 1.0 : 0.0, 1.0)});
            }
        }
    }

    // --- Trembling: slow and medium pulls with cursor noise must not shake idle joints.
    if (wants("tremble-slow")) {
        Scenario sc;
        sc.grab = "lHand";
        sc.path = pullPath(glm::vec3(0.06f, 0.0f, 0.0f), 180, 60); // ~2 cm/s
        sc.cursorNoise = 0.002f;
        sc.idleJoints = kIdleForHandDrag;
        const RunResult r = run(sc);
        const IdleMetrics idle = runIdle(sc);
        phaseLegs("[real] tremble: slow noisy pull (lHand 2cm/s, +-2mm noise)",
                     // (ACCUMULATED reversal travel over the path's 240 noisy ticks: the solve passes cursor
                     // noise on in proportion — 0.03mm a tick on the worst idle joint — where a
                     // damped loop swallowed it. The per-tick step below is the visible measure.)
                     {gateMax("idle-joint tremble (mm)", idle.oscMax * 1000.0, 30.0),
                      gateMax("idle-joint worst step (mm)", idle.stepMax * 1000.0, 10.0),
                      gateMax("grabbed-joint osc (mm)", (r.phases[0].effOsc + r.phases[1].effOsc) * 1000.0, 60.0)}, r);
    }
    if (wants("tremble-med")) {
        Scenario sc;
        sc.grab = "head";
        sc.path = pullPath(glm::vec3(0.10f, 0.0f, 0.05f), 60, 60);
        sc.cursorNoise = 0.002f;
        sc.idleJoints = kIdleForHeadDrag;
        const RunResult r = run(sc);
        const IdleMetrics idle = runIdle(sc);
        phaseLegs("[real] tremble: medium noisy head pull (+-2mm noise)",
                     {gateMax("idle-joint tremble (mm)", idle.oscMax * 1000.0, 35.0),
                      gateMax("grabbed-joint osc (mm)", (r.phases[0].effOsc + r.phases[1].effOsc) * 1000.0, 80.0)}, r);
    }
}

/// What a grab lands on: the face rig (the head's), a pectoral (the chest's), a digit (its own).
void RealPhases::grabPhases() {
    // --- The FACE RIG is not posed (2026-09-28): its bones are for expressions — a bone of it
    // selects the HEAD (Armature::posingBone), and a grab on the face is the head's drag, the
    // grabbed point on the cursor, without trembling; the face bone's own channels are never touched.
    // (Until then the grab was the face bone's, promoted to the head by the rig.)
    if (wants("eye-grab")) {
        Armature posedProbe;
        posedProbe.build(bones);
        applyBodyMesh(posedProbe, 1.0f);
        const int eye = resolveBone(posedProbe, "lEye");
        const int head = resolveBone(posedProbe, "head");
        if (eye >= 0) {
            posedProbe.setSelectedBone(eye);
        }
        const bool selectsHead = eye >= 0 && head >= 0 && posedProbe.selectedBone() == head;
        Scenario sc;
        sc.grab = "lEye";
        sc.path = pullPath(glm::vec3(0.10f, 0.0f, 0.05f), 60, 90);
        sc.cursorNoise = 0.002f;
        const RunResult r = run(sc);
        phaseLegs("[real] a grab on the face is the head's (lEye selects the head, +-2mm noise)",
                     {gateMin("a face-rig bone selects the head", selectsHead ? 1.0 : 0.0, 1.0),
                      gateMax("the face bone's own rotation (deg)", static_cast<double>(glm::length(r.grabEulerEnd - r.grabEulerStart)), 0.0),
                      gateMax("grabbed-joint osc (mm)", (r.phases[0].effOsc + r.phases[1].effOsc) * 1000.0, 80.0),
                      // (Its offset from the head is MEASURED off the pose every tick since 2026-09-21:
                      // it rested 9.9mm off and trailed 9.7 under the fixed offset.)
                      gateMax("head-to-cursor at rest (mm)", r.restingMiss * 1000.0, 5.0)}, r);
    }

    // --- A click on a figure's CHEST finds a PECTORAL bone as often as the chest (its joint stands
    // in front of the spine, nearest the pixel; on custom characters with a fuller bust, always):
    // a small bone promoted to the chest, which must follow the cursor as the chest itself does.
    // Under a FIXED offset the grabbed point ended 40-47mm from the cursor and trailed it by
    // 32-44mm, the chest leaning under an offset that did not lean with it (found by running the
    // in-app galleries on custom characters: two of six grabbed a pectoral where the script meant
    // the chest). What is left is the sideways lean's own: a point beside the spine drops as the
    // chest rolls, and a standing body cannot be asked up.
    if (wants("pectoral-grab")) {
        int pectoral = -1;
        for (const char* name : {"lPectoral", "l_pectoral"}) {
            if (pectoral < 0) {
                pectoral = probe.boneIndex(name);
            }
        }
        // (... and, since 2026-12-01, what the rig standard's roles call the left pectoral: the two
        // literal names are the reference generations', and a rig that names the bone otherwise -
        // a conformed import's `pectoral_l` - skipped the phase. The names first: on a reference
        // rig the name is right where a role and a name disagree, bonealiases.cpp.)
        if (pectoral < 0) {
            pectoral = indexOf("lPectoral");
        }
        if (pectoral < 0) {
            skipPhase("[real] the chest pulled 12cm sideways by a pectoral bone", "no pectoral bone on this rig");
        } else {
            Scenario sc;
            sc.grab = probe.boneName(static_cast<std::size_t>(pectoral));
            sc.path = pullPath(glm::vec3(0.12f, 0.0f, 0.0f), 60, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] the chest pulled 12cm sideways by a pectoral bone",
                      {gateMax("grab-to-cursor at rest (mm; it read 23-52)", r.restingMiss * 1000.0, 25.0),
                       gateMax("mean drag lag (mm; it read 14-38)", r.phases[0].lagMean() * 1000.0, 12.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 1.0),
                       gateMax("worst single-tick jump (mm)", dragJumpMm(r), 40.0)}, r);
        }
    }

    // --- THE DIGIT DRAG (2026-09-28): a finger or a toe dragged moves ITS OWN DIGIT alone, up to
    // where it joins the hand or the foot (Armature's digit drag; the rig has no part in it). Until
    // then a finger grab was an arm gesture — pulled 60cm up it raised the arm overhead — and a toe
    // grab a foot drag. The "outside" gates read 0.001mm: a bone none of the solve's unknowns move
    // does not move at all.
    if (wants("digit")) {
        if (std::getenv("IK_HARNESS_NO_PROBE_RIG") != nullptr) {
            applyBodyMesh(probe, 1.0f); // (the constructor's, withheld under the A/B lever: the bone classes need the mesh)
        }
        const int nBones = static_cast<int>(bones.size());
        const auto strictlyUnder = [&](int node, int ancestor) { // strictly below
            for (int cur = node >= 0 ? bones[static_cast<std::size_t>(node)].parent : -1; cur >= 0;
                 cur = bones[static_cast<std::size_t>(cur)].parent) {
                if (cur == ancestor) {
                    return true;
                }
            }
            return false;
        };
        const auto digitsBelow = [&](int bone) {
            int count = 0;
            for (int c = 0; c < nBones; ++c) {
                count += bones[static_cast<std::size_t>(c)].parent == bone && probe.boneClass(c) == pose::BoneClass::Digit ? 1 : 0;
            }
            return count;
        };
        // The digit's TOP bone: the highest bone of the digit the grabbed one belongs to.
        const auto digitTop = [&](int bone) {
            int top = bone;
            for (int p = bones[static_cast<std::size_t>(top)].parent;
                 p >= 0 && probe.boneClass(p) == pose::BoneClass::Digit && digitsBelow(p) <= 1;
                 p = bones[static_cast<std::size_t>(p)].parent) {
                top = p;
            }
            return top;
        };
        // Everything that is not the digit's: every joint but those strictly below its top bone.
        const auto outsideMoved = [&](const RunResult& r, int top) {
            double worst = 0.0;
            for (int i = 0; i < nBones && static_cast<std::size_t>(i) < r.endPos.size(); ++i) {
                if (!strictlyUnder(i, top)) {
                    worst = std::max(worst, static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(i)] -
                                                                           r.startPos[static_cast<std::size_t>(i)])) * 1000.0);
                }
            }
            return worst;
        };
        const int lHand = resolveBone(probe, "lHand");
        const int finger = resolveBone(probe, "lIndex3");
        const bool fingerIsDigit = finger >= 0 && probe.boneClass(finger) == pose::BoneClass::Digit;
        if (!fingerIsDigit) {
            skipPhase("[real] digit: a finger pulled 60cm up — the finger alone", "no finger joint found on this rig");
        } else {
            const int top = digitTop(finger);
            {
                // The old finger-grab raise, by the fingertip's joint: the arm stays where it is.
                Scenario sc;
                sc.grab = probe.boneName(static_cast<std::size_t>(finger));
                sc.path = pullPath(glm::vec3(0.0f, 0.60f, 0.0f), 60, 90);
                const RunResult r = run(sc);
                phaseLegs("[real] digit: a finger pulled 60cm up — the finger alone",
                          {gateMin("the finger's joint is a digit's, its hand is not", lHand >= 0 && probe.boneClass(lHand) == pose::BoneClass::Body ? 1.0 : 0.0, 1.0),
                           // (A CARPAL SELECTS THE HAND, 2026-10-28: every bone below the wrist that is
                           // neither the wrist nor a digit is a Carpal, and its selection is the hand's.)
                           // (A rig whose fingers hang straight off the hand has no carpal to test: the
                           // count is information there, 2026-11-03.)
                           [&] {
                               int count = 0;
                               bool allHand = true;
                               for (int i = 0; i < nBones; ++i) {
                                   if (strictlyUnder(i, lHand) && probe.boneClass(i) == pose::BoneClass::Carpal) {
                                       allHand = allHand && probe.posingBone(i) == lHand;
                                       ++count;
                                   }
                               }
                               return count > 0 ? gateMin("carpals under the hand (each selecting the hand)", allHand ? static_cast<double>(count) : 0.0, 1.0)
                                                : info("carpals under the hand (none on this rig)", 0.0);
                           }(),
                           gateMax("everything outside the finger moved (mm)", outsideMoved(r, top), 0.001),
                           // (27-58mm on the eight rigs: the finger turns to its limits after the cursor.)
                           gateMin("the grabbed joint travelled (mm)", grabTravelMm(r), 20.0),
                           gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                           gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                           gateMax("hold: worst single-tick jump (mm)", jumpMm(r, 1), 1.0)}, r);
            }
            {
                // The fingertip's pad curled toward the palm — within the finger's reach: the
                // grabbed point rests on the cursor, every joint of the finger bending for it.
                Scenario still; // (the pose the drag begins in: where the palm faces, how the finger lies)
                still.grab = probe.boneName(static_cast<std::size_t>(finger));
                still.path = pullPath(glm::vec3(0.0f), 2, 2);
                const RunResult r0 = run(still);
                glm::vec3 palm = lHand >= 0 && static_cast<std::size_t>(lHand) < r0.endPalm.size() ? r0.endPalm[static_cast<std::size_t>(lHand)]
                                                                                                   : glm::vec3(0.0f);
                glm::vec3 along = r0.startPos[static_cast<std::size_t>(finger)] - r0.startPos[static_cast<std::size_t>(top)];
                if (glm::length(palm) < 0.5f || glm::length(along) < 1.0e-4f) {
                    skipPhase("[real] digit: a fingertip curled toward the palm", "no palm found on this rig");
                } else {
                    along = glm::normalize(along);
                    palm = glm::normalize(palm - along * glm::dot(palm, along));
                    // (The pad: 1.5cm beyond the last joint, along the last phalanx as it lies.)
                    const int       before = bones[static_cast<std::size_t>(finger)].parent;
                    const glm::vec3 phalanx = r0.startPos[static_cast<std::size_t>(finger)] - r0.startPos[static_cast<std::size_t>(before)];
                    Scenario sc;
                    sc.grab = still.grab;
                    sc.grabOffset = glm::normalize(phalanx) * 0.015f;
                    sc.path = pullPath(palm * 0.030f - along * 0.015f, 40, 40);
                    const RunResult r = run(sc);
                    const auto bent = [&](int bone) { // (a joint's turn over the drag, degrees)
                        return static_cast<std::size_t>(bone) < r.endEuler.size()
                                   ? static_cast<double>(glm::length(r.endEuler[static_cast<std::size_t>(bone)] -
                                                                     r.startEuler[static_cast<std::size_t>(bone)]))
                                   : 0.0;
                    };
                    phaseLegs("[real] digit: a fingertip curled toward the palm",
                              {gateMax("grab-to-cursor at rest (mm; it reads 0.005-0.013)", r.restingMiss * 1000.0, 1.0),
                               gateMax("everything outside the finger moved (mm)", outsideMoved(r, top), 0.001),
                               gateMin("the fingertip's own joint bent (deg)", bent(finger), 1.0),
                               gateMin("the finger's top joint bent (deg)", bent(top), 1.0),
                               gateMax("mean drag lag (mm)", r.phases[0].lagMean() * 1000.0, 5.0),
                               gateMax("worst single-tick jump (mm; it reads 0.7-1.7)", jumpMm(r), 5.0),
                               // (0.46: the follower's last tick of travel, the hold's first.)
                               gateMax("hold: worst single-tick jump (mm)", jumpMm(r, 1), 1.0)}, r);
                }
            }
        }
        // A TOE: a digit's joint below the left foot with no digit's joint below it.
        const int lFoot = resolveBone(probe, "lFoot");
        int toe = -1;
        for (int i = 0; i < nBones && toe < 0 && lFoot >= 0; ++i) {
            if (probe.boneClass(i) == pose::BoneClass::Digit && strictlyUnder(i, lFoot) && digitsBelow(i) == 0) {
                toe = i;
            }
        }
        if (toe < 0) {
            skipPhase("[real] digit: a toe's tip raised 2cm — the toe alone", "no toe joint found on this rig");
        } else {
            // (The tip: 1.5cm ahead of the toe's joint, the way the figure faces — a toe that is one
            // bone hangs SIDEWAYS off the ball on the oldest generations, so its parent's joint does
            // not say which way it points.)
            Scenario sc;
            sc.grab = probe.boneName(static_cast<std::size_t>(toe));
            sc.grabOffset = glm::vec3(0.0f, 0.0f, 0.015f);
            sc.path = pullPath(glm::vec3(0.0f, 0.020f, 0.0f), 40, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] digit: a toe's tip raised 2cm — the toe alone",
                      {gateMax("everything outside the toe moved (mm)", outsideMoved(r, digitTop(toe)), 0.001),
                       // (10-19mm: a toe that is one bone turns on a 1.5cm lever and gives the least.)
                       gateMin("the grabbed point rose (mm)", static_cast<double>(r.grabEnd.y - r.grabStart.y) * 1000.0, 8.0),
                       gateMax("floor penetration (mm)", r.penetrationMax * 1000.0, 1.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm; it reads 0-0.7)", jumpMm(r), 5.0),
                       gateMax("hold: worst single-tick jump (mm)", jumpMm(r, 1), 1.0)}, r);
        }
    }
}

/// The slouched head pulled up, the child-scale figure, the landing bounce, and holding still.
void RealPhases::tailPhases() {
    // --- Pulling a slouched figure's head up straightens the back.
    if (wants("head-straighten")) {
        Scenario sc;
        sc.grab = "head";
        // A forward slouch (positive X on this figure's spine bends forward — the head's z
        // goes from -0.02 to +0.35 in front of the hip); pulling the head up straightens it.
        // (A deeper slouch — 30/20/12 — puts the CoM so far forward that the pull-up
        // triggers a balance step; this one straightens on planted feet.)
        sc.prePose = {{"abdomenLower", glm::vec3(20.0f, 0.0f, 0.0f)},
                      {"chest", glm::vec3(15.0f, 0.0f, 0.0f)},
                      {"neck", glm::vec3(10.0f, 0.0f, 0.0f)}};
        // +10cm, not 15 (2026-11-07): the body gives 5 of them — the slouch straightened, a 2cm
        // stretch — and a head pulled 8cm past what the body gives now LIFTS HER OFF (the trunk's
        // lift-off; the head-liftoff phase gates it); this phase is the straightening on planted
        // feet, so it pulls no further than the body can go.
        sc.path = pullPath(glm::vec3(0.0f, 0.10f, 0.0f), 40, 90);
        const RunResult r = run(sc);
        phaseLegs("[real] slouched head pull-up (head +10cm y)",
                     {gateMin("head rise (m)", r.grabEnd.y - r.grabStart.y, 0.035),
                      // (Heel RISE counts as drift here: past the spine's straightening reserve a
                      // head pulled up takes the figure onto the balls of its feet, 11-15mm.)
                      gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 20.0),
                      gateMax("steps taken", r.stepsTaken, 0.0)}, r, kLeanLegs);
    }

    // --- A child-scale figure (0.54) crouches and walks with its feet planted.
    if (wants("child")) {
        {
            Scenario sc;
            sc.grab = "hip";
            sc.scale = 0.54f;
            sc.path = pullPath(glm::vec3(0.0f, -0.07f, 0.0f), 40, 80);
            const RunResult r = run(sc);
            phaseLegs("[real] child crouch (0.54 scale, hip -7cm)",
                         {gateMin("hip drop (m)", -r.hipDispY, 0.05),
                          gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 20.0)}, r, kCrouchLegs);
        }
        {
            Scenario sc;
            sc.grab = "hip";
            sc.scale = 0.54f;
            sc.path = pullPath(glm::vec3(0.25f, 0.0f, 0.0f), 80, 150);
            const RunResult r = run(sc);
            phaseLegs("[real] child walk (0.54 scale, hip +25cm x)",
                         {gateMin("steps taken", r.stepsTaken, 2.0),
                          gateMax("hip-to-target at rest (mm)", r.restingMiss * 1000.0, 15.0)}, r, kLeanLegs);
        }
    }

    // --- THE LANDING BOUNCE (2026-09-28): a figure the Ground button dropped onto her feet absorbs
    // the landing — the hips dip over the planted feet, the knees folding, and come back up —
    // deeper the faster she came down, and the pose it ends in is the pose it began in, exactly
    // (purely aesthetic: no pose edit). Driven here as the window's fall timer drives it: begin at
    // the impact speed sqrt(2 g h), a tick every sixtieth of a second, end.
    if (wants("landing")) {
        struct Bounce {
            bool   began = false;
            double given = 0.0;     // the dip the bounce was given (mm)
            double deepest = 0.0;   // the hips' deepest dip (mm)
            double kneeMost = 0.0;  // the most a knee folded over the landing pose (deg)
            double feet = 0.0;      // the worst a TOE's joint moved: the foot's place on the floor (mm)
            double heels = 0.0;     // the worst an ankle moved: the heel is held softly and may lift (mm)
            double jump = 0.0;      // worst single-tick move of any joint (mm)
            double lastTick = 0.0;  // the pose at the bounce's last tick from the landing pose (mm)
            double endEuler = 0.0;  // the pose after the bounce from the landing pose (deg, worst channel)
            double endPlace = 0.0;  // ... and its joints (mm)
            double armSwing = 0.0;  // the most a hanging hand came FORWARD of the hips over the landing pose (mm)
            bool   selectionKept = false;
            int    ticks = 0;
        };
        const auto bounce = [&](float dropHeight, bool pinHips) {
            Bounce out;
            Armature arm;
            arm.build(bones);
            applyBodyMesh(arm, 1.0f);
            for (const auto& [bone, euler] : restPose) {
                arm.setBoneRotation(resolveBoneName(arm, bone), euler);
            }
            const std::size_t n = arm.boneCount();
            const int hip = resolveBone(arm, "hip");
            const int lFoot = resolveBone(arm, "lFoot");
            const int rFoot = resolveBone(arm, "rFoot");
            const int lShin = resolveBone(arm, "lShin");
            const int lHand = resolveBone(arm, "lHand");
            if (hip < 0 || lFoot < 0 || rFoot < 0) {
                return out;
            }
            if (pinHips) {
                arm.setSelectedBone(hip);
                arm.togglePinSelectedBone();
            }
            arm.setSelectedBone(lHand); // (the user's selection: the bounce must give it back)
            std::vector<glm::vec3> start(n);
            std::vector<glm::vec3> startEuler(n);
            for (std::size_t i = 0; i < n; ++i) {
                start[i] = arm.boneWorldPosition(i);
                startEuler[i] = arm.boneEuler(i);
            }
            out.began = arm.beginLandingBounce(std::sqrt(2.0f * 9.81f * dropHeight));
            out.given = static_cast<double>(arm.landingBounceDip()) * 1000.0;
            std::vector<glm::vec3> prev = start;
            for (int k = 1; out.began && k < 600 && arm.landingBounceTick(static_cast<float>(k) / 60.0f); ++k) {
                ++out.ticks;
                out.lastTick = 0.0;
                if (v) { // (--verbose: the tick's worst joint, the hips' dip and the knee)
                    std::size_t worst = 0;
                    for (std::size_t i = 0; i < n; ++i) {
                        if (glm::length(arm.boneWorldPosition(i) - prev[i]) > glm::length(arm.boneWorldPosition(worst) - prev[worst])) {
                            worst = i;
                        }
                    }
                    std::printf("       [landing] tick %2d: hips -%.1fmm, knee %.1f deg, worst move %s %.1fmm\n", k,
                                (start[static_cast<std::size_t>(hip)].y - arm.boneWorldPosition(static_cast<std::size_t>(hip)).y) * 1000.0f,
                                lShin >= 0 ? glm::length(arm.boneEuler(static_cast<std::size_t>(lShin)) - startEuler[static_cast<std::size_t>(lShin)]) : 0.0f,
                                arm.boneName(worst).c_str(), glm::length(arm.boneWorldPosition(worst) - prev[worst]) * 1000.0f);
                }
                for (std::size_t i = 0; i < n; ++i) {
                    const glm::vec3& at = arm.boneWorldPosition(i);
                    out.jump = std::max(out.jump, static_cast<double>(glm::length(at - prev[i])) * 1000.0);
                    out.lastTick = std::max(out.lastTick, static_cast<double>(glm::length(at - start[i])) * 1000.0);
                    if (static_cast<int>(i) == lFoot || static_cast<int>(i) == rFoot) {
                        out.heels = std::max(out.heels, static_cast<double>(glm::length(at - start[i])) * 1000.0);
                    } else if ((under(static_cast<int>(i), lFoot) || under(static_cast<int>(i), rFoot)) && start[i].y < 0.035f) {
                        out.feet = std::max(out.feet, static_cast<double>(glm::length(at - start[i])) * 1000.0);
                    }
                    prev[i] = at;
                }
                out.deepest = std::max(out.deepest, static_cast<double>(start[static_cast<std::size_t>(hip)].y -
                                                                        arm.boneWorldPosition(static_cast<std::size_t>(hip)).y) * 1000.0);
                if (lHand >= 0) {
                    // (The figure faces +z: a hand's forward travel, less the hips' own.)
                    const auto hand = static_cast<std::size_t>(lHand);
                    const auto hips = static_cast<std::size_t>(hip);
                    out.armSwing = std::max(out.armSwing,
                                            static_cast<double>((arm.boneWorldPosition(hand).z - start[hand].z) -
                                                                (arm.boneWorldPosition(hips).z - start[hips].z)) * 1000.0);
                }
                if (lShin >= 0) {
                    out.kneeMost = std::max(out.kneeMost, static_cast<double>(glm::length(arm.boneEuler(static_cast<std::size_t>(lShin)) -
                                                                                        startEuler[static_cast<std::size_t>(lShin)])));
                }
            }
            arm.endLandingBounce();
            for (std::size_t i = 0; i < n; ++i) {
                out.endPlace = std::max(out.endPlace, static_cast<double>(glm::length(arm.boneWorldPosition(i) - start[i])) * 1000.0);
                for (int a = 0; a < 3; ++a) {
                    out.endEuler = std::max(out.endEuler, static_cast<double>(std::abs(arm.boneEuler(i)[a] - startEuler[i][a])));
                }
            }
            out.selectionKept = arm.selectedBone() == lHand && !arm.landingBounceActive();
            return out;
        };
        const Bounce low = bounce(0.05f, false);
        const Bounce mid = bounce(0.50f, false);
        const Bounce high = bounce(2.00f, false);
        reportPhase("[real] landing bounce: dropped 50cm onto her feet",
                     {gateMin("a bounce began", mid.began ? 1.0 : 0.0, 1.0),
                      info("the dip given (mm)", mid.given),
                      gateMin("the hips' deepest dip, share of the dip given", mid.given > 0.0 ? mid.deepest / mid.given : 0.0, 0.85),
                      gateMax("the hips' deepest dip, share of the dip given (no deeper)", mid.given > 0.0 ? mid.deepest / mid.given : 0.0, 1.02),
                      // (38-42 degrees on the eight rigs for 6cm of dip: near straight a leg's height
                      // goes as the square of the knee's angle.)
                      gateMin("a knee folded (deg)", mid.kneeMost, 25.0),
                      // (0.4-0.8mm; 3.5-4.0 while the tail's blend ran from 0.6 of the duration.)
                      gateMax("the toes moved on the floor (mm)", mid.feet, 2.0),
                      gateMax("an ankle moved (mm)", mid.heels, 4.0),
                      // (27-34mm, the knee's: 62-81 under the spring's half wave, which starts at full speed.)
                      gateMax("worst single-tick jump (mm)", mid.jump, 45.0),
                      // (1.4-2.6mm: what the end's exact restore has left to do, in its one frame.)
                      gateMax("the pose at the bounce's last tick, from the landing pose (mm)", mid.lastTick, 4.0),
                      gateMax("the pose after the bounce, from the landing pose (deg)", mid.endEuler, 0.0),
                      gateMax("... and its joints (mm)", mid.endPlace, 0.0),
                      gateMin("the user's selection given back", mid.selectionKept ? 1.0 : 0.0, 1.0),
                      // (THE ARMS' BOUNCE. Written with the landing and dead until 2026-11-18: the
                      // landing built its list of hanging arms after its own drag had emptied it,
                      // no arm ever swung, and no row of this phase could tell. A hanging arm
                      // swings forward with the landing — some 9 degrees at the shoulder for this
                      // drop on the base rig, the elbow giving with it.)
                      gateMin("the hanging arms swing with the landing: a hand forward of the hips, at most (mm)", mid.armSwing, 20.0),
                      info("ticks", static_cast<double>(mid.ticks))});
        reportPhase("[real] landing bounce: the higher the drop, the deeper the dip (5cm, 50cm, 2m)",
                     {gateMin("dropped 5cm: a bounce began", low.began ? 1.0 : 0.0, 1.0),
                      gateMin("dropped 5cm: the hips' deepest dip (mm)", low.deepest, 15.0),
                      gateMin("dropped 50cm, over 5cm (mm)", mid.deepest - low.deepest, 30.0),
                      gateMin("dropped 2m, over 50cm (mm)", high.deepest - mid.deepest, 30.0),
                      gateMax("dropped 2m: the toes moved on the floor (mm)", high.feet, 3.0),
                      info("dropped 2m: an ankle moved (mm)", high.heels),
                      gateMax("dropped 2m: the pose after the bounce, from the landing pose (deg)", high.endEuler, 0.0),
                      info("dropped 2m: the hips' deepest dip (mm)", high.deepest),
                      info("dropped 2m: a knee folded (deg)", high.kneeMost),
                      info("dropped 2m: worst single-tick jump (mm)", high.jump)});
        const Bounce seated = bounce(0.50f, true);
        const Bounce slight = bounce(0.0005f, false);
        reportPhase("[real] landing bounce: none with the hips pinned (a seat), none for a drop of half a millimetre",
                     {gateMax("hips pinned: a bounce began", seated.began ? 1.0 : 0.0, 0.0),
                      gateMax("hips pinned: the pose moved (mm)", seated.endPlace, 0.0),
                      gateMin("hips pinned: the user's selection kept", seated.selectionKept ? 1.0 : 0.0, 1.0),
                      gateMax("half a millimetre: a bounce began", slight.began ? 1.0 : 0.0, 0.0),
                      gateMax("half a millimetre: the pose moved (mm)", slight.endPlace, 0.0)});
    }

    // --- Hold still: a drag that never moves must never move the pose.
    if (wants("hold-still")) {
        Scenario sc;
        sc.grab = "lHand";
        sc.path = {{0, glm::vec3(0.0f), "start"}, {120, glm::vec3(0.0f), "hold"}};
        sc.release = false;
        const RunResult r = run(sc);
        // (The REAL-MASS joints: an idle hand's fingers RELAX under any drag — IDLE HANDS RELAX in
        // hangIdleArms, 2026-09-25 — and that is motion by design, 39mm at a fingertip; it is
        // reported apart. The rig's masses say which bones are token: below 0.005 of the body.)
        // (Read off the rest probe's rig, which is fitted to the body mesh as the run's own is. A
        // probe built here without the mesh gave the masses of a rig the run never had: a leaf
        // twist helper is only recognised - and clamped to a token mass - with the mesh.)
        std::vector<float> masses;
        if (const IkRig* rigHs = probe.ikRig(); rigHs != nullptr) {
            masses = rigHs->masses();
        } else { // (IK_HARNESS_NO_PROBE_RIG: the probe has no rig - one built for the purpose)
            Armature probeHs;
            probeHs.build(bones);
            applyBodyMesh(probeHs, 1.0f);
            const int hs = resolveBone(probeHs, "lHand");
            if (hs >= 0) {
                probeHs.selectBoneByName(probeHs.boneName(static_cast<std::size_t>(hs)));
                if (probeHs.beginIkDrag() && probeHs.ikRig() != nullptr) {
                    masses = probeHs.ikRig()->masses();
                }
                probeHs.endIkDrag();
            }
        }
        // (... and the IDLE ARM's ELBOW SOFTENS under any drag too — IDLE ELBOWS SOFTEN, 2026-11-02 —
        // so what hangs below the idle arm's elbow (the forearm, the hand, its fingers) is motion by
        // design as well, and is read apart from the real-mass drift: the right arm idles here.)
        const int idleElbow = indexOf("rForeArm");
        double worst = 0.0;
        double worstToken = 0.0;
        double worstIdleArm = 0.0;
        for (std::size_t i = 0; i < r.endPos.size(); ++i) {
            const double d = static_cast<double>(glm::length(r.endPos[i] - r.startPos[i]));
            const bool idleArm = idleElbow >= 0 && static_cast<int>(i) != idleElbow && under(static_cast<int>(i), idleElbow);
            const bool token = i < masses.size() && masses[i] < 0.005f;
            double& slot = idleArm ? worstIdleArm : (token ? worstToken : worst);
            slot = std::max(slot, d);
        }
        phaseLegs("[real] hold still (no cursor motion)",
                     {gateMax("worst joint drift (mm; the real-mass joints outside the idle arm)", worst * 1000.0, 2.0),
                      gateMax("worst token-joint drift outside the idle arm (mm)", worstToken * 1000.0, 2.0),
                      // (The idle arm RELAXES under any drag — its elbow softens 12 degrees and its hand's
                      // fingers curl, hangIdleArms: 39mm at a fingertip from the fingers alone on the base
                      // rig, ~9cm with the elbow. Gated low, as "the relax happened".)
                      gateMin("the idle arm relaxed: worst move below its elbow (mm)", worstIdleArm * 1000.0, 15.0)}, r);
    }
}

/// THE SOFT BODY'S ARMATURE HALF (2026-12-01). The fold contact's and the thighs' fields are baked
/// by the Model and blended by the GPU; what the Armature owns of them is WHICH joints fold, each
/// rung's weight in the pose as it stands, where the thighs' field lies, and the index arithmetic
/// that hands each field its weight (Armature::softBodyWeight) - and none of it was reached by any
/// automated test: the application's own scripts for it need a figure and a window. No drag is
/// made here: a probe is posed with FK and the weights are read. The soft body is a process-wide
/// switch, off in this harness; each phase puts it back as it found it.
void RealPhases::softBodyPhases() {
    if (wants("fold-weights")) {
        const char* name = "[real] fold contact: the rungs' weights, and the soft-body corrective indices";
        Armature posedProbe;
        posedProbe.build(bones);
        applyBodyMesh(posedProbe, 1.0f);
        posedProbe.prepareIkRig();
        posedProbe.setupSoftBodyFields();
        const bool complete = posedProbe.ikRig() != nullptr && posedProbe.ikRig()->roles().complete();
        if (g_bodyMesh.empty()) {
            skipPhase(name, "the dump has no body mesh sample: the soft-body fields are not set up");
        } else if (posedProbe.foldCount() == 0 && !complete) {
            skipPhase(name, "the rig has no knee or elbow the roles name");
        } else {
            const bool  wasOn = softbody::g_foldContact;
            const float wasAmount = softbody::g_foldStrength;
            const int   folds = posedProbe.foldCount();
            constexpr int kRungs = Armature::kFoldSamples;
            // The ladder each fold is given (the Model's bake, stood in for): rungs `step` degrees
            // apart, the deepest 6 degrees short of the fold's limit (so "past the deepest" can be
            // posed), the onset a step under the first; eight rungs, and the LAST fold all twelve -
            // its last rung's swell is the last index of the folds' block.
            const auto poseFold = [&](const armaturestate::FoldJoint& f, float deg) {
                glm::vec3 e(0.0f);
                e[f.axis] = f.sign * deg;
                posedProbe.setBoneRotation(posedProbe.boneName(static_cast<std::size_t>(f.bone)), e);
            };
            double atOnset = 0.0, fadeIn = 0.0, pressSum = 0.0, swellSum = 0.0, atRung = 0.0, held = 0.0, most = 0.0;
            double readBack = 0.0, off = 0.0, pressSum2 = 0.0, swellSum2 = 0.0, indices = 0.0, lastIndex = -1.0, firstIndex = -1.0;
            double beforeBlock = -1.0;
            for (int f = 0; f < folds; ++f) {
                const armaturestate::FoldJoint joint = posedProbe.fold(f); // (a copy: setFoldSamples writes the ladder)
                const int   count = f == folds - 1 ? kRungs : 8;
                const float step = std::min(8.0f, (joint.mostDeg - 16.0f) / static_cast<float>(count));
                const float deepest = joint.mostDeg - 6.0f;
                float       rung[Armature::kFoldSamples] = {};
                for (int k = 0; k < count; ++k) {
                    rung[k] = deepest - step * static_cast<float>(count - 1 - k);
                }
                const float onset = rung[0] - step;
                posedProbe.setFoldSamples(f, rung, count, onset);
                const auto weights = [&](bool swell, float w[Armature::kFoldSamples]) {
                    double sum = 0.0;
                    for (int k = 0; k < kRungs; ++k) {
                        w[k] = posedProbe.foldContactWeight(f, k, swell);
                        sum += static_cast<double>(w[k]);
                    }
                    return sum;
                };
                float w[Armature::kFoldSamples] = {};
                // --- Amount 100 %
                softbody::setFoldContact(true, 1.0f);
                for (float deg = onset - 5.0f; deg <= joint.mostDeg + 0.001f; deg += 1.0f) {
                    poseFold(joint, deg);
                    readBack = std::max(readBack, static_cast<double>(std::abs(posedProbe.foldDeg(f) - deg)));
                    const double press = weights(false, w);
                    int          nonzero = 0;
                    for (int k = 0; k < kRungs; ++k) {
                        nonzero += w[k] != 0.0f ? 1 : 0;
                    }
                    most = std::max(most, static_cast<double>(nonzero));
                    const double swell = weights(true, w);
                    if (deg <= onset) {
                        atOnset = std::max(atOnset, std::max(press, swell));
                    } else if (deg < rung[0]) {
                        fadeIn = std::max(fadeIn, std::abs(press - static_cast<double>((deg - onset) / (rung[0] - onset))));
                    } else {
                        pressSum = std::max(pressSum, std::abs(press - 1.0));
                        swellSum = std::max(swellSum, std::abs(swell - 1.0));
                    }
                    if (deg > deepest) { // past the deepest rung: it alone, whole
                        weights(false, w);
                        held = std::max(held, static_cast<double>(std::abs(w[count - 1] - 1.0f)));
                    }
                }
                for (int k = 0; k < count; ++k) { // exactly AT a rung: that rung whole, no other
                    poseFold(joint, rung[k]);
                    weights(false, w);
                    double other = 0.0;
                    for (int j = 0; j < kRungs; ++j) {
                        other += j == k ? static_cast<double>(std::abs(w[j] - 1.0f)) : static_cast<double>(std::abs(w[j]));
                    }
                    atRung = std::max(atRung, other);
                }
                // --- Amount 200 %: the press stays whole, the swell goes on at half the dial's pace
                softbody::setFoldContact(true, 2.0f);
                for (float deg = rung[0]; deg <= joint.mostDeg + 0.001f; deg += 1.0f) {
                    poseFold(joint, deg + 0.37f > joint.mostDeg ? deg : deg + 0.37f); // (between the rungs too)
                    pressSum2 = std::max(pressSum2, std::abs(weights(false, w) - 1.0));
                    swellSum2 = std::max(swellSum2, std::abs(weights(true, w) - 1.5));
                    // ... and THE INDEX ARITHMETIC: fold x kFoldFields + the rung for the press,
                    // kFoldSamples further on for the swell (1 and 1.5 here: the two cannot be mistaken).
                    for (int k = 0; k < kRungs; ++k) {
                        const int base = Armature::kSoftBodyFoldBase + f * Armature::kFoldFields + k;
                        indices = std::max(indices, static_cast<double>(std::abs(posedProbe.softBodyWeight(base) - posedProbe.foldContactWeight(f, k, false))));
                        indices = std::max(indices, static_cast<double>(std::abs(posedProbe.softBodyWeight(base + Armature::kFoldSamples) -
                                                                                 posedProbe.foldContactWeight(f, k, true))));
                    }
                }
                if (f == 0) { // the block's FIRST index, and the one before it (a boneless breast's: no fold's)
                    poseFold(joint, rung[0]);
                    firstIndex = static_cast<double>(posedProbe.softBodyWeight(Armature::kSoftBodyFoldBase));
                    beforeBlock = static_cast<double>(posedProbe.softBodyWeight(Armature::kSoftBodyFoldBase - 1));
                }
                if (f == Armature::kMaxFolds - 1) { // the block's LAST index: the last fold's last rung's swell, held at its limit
                    poseFold(joint, joint.mostDeg);
                    lastIndex = static_cast<double>(posedProbe.softBodyWeight(Armature::kSoftBodyThighBase - 1));
                }
                // --- Off: nothing, however far she is folded
                softbody::setFoldContact(false, 1.0f);
                poseFold(joint, joint.mostDeg);
                off = std::max(off, std::max(weights(false, w), weights(true, w)));
                poseFold(joint, 0.0f);
            }
            softbody::setFoldContact(wasOn, wasAmount);
            reportPhase(name,
                        {complete ? gateMax("folds the rig has, off four (two knees, two elbows)", std::abs(static_cast<double>(folds) - 4.0), 0.0)
                                  : info("folds the rig has (its roles are incomplete: not gated)", static_cast<double>(folds)),
                         gateMax("the fold read back off the pose, off the angle posed (deg)", readBack, 1.0e-3),
                         gateMax("at and under the onset: any weight", atOnset, 0.0),
                         gateMax("from the onset to the first rung: the press off its ramp", fadeIn, 1.0e-4),
                         gateMax("from the first rung to the limit: the press weights' sum off 1", pressSum, 1.0e-5),
                         gateMax("... and the swell weights' sum off 1", swellSum, 1.0e-5),
                         gateMax("exactly at a rung: its weight off 1, plus every other rung's", atRung, 1.0e-6),
                         gateMax("past the deepest rung: its weight off 1 (held)", held, 0.0),
                         gateMax("rungs with any weight at one angle, the most (a hat: two)", most, 2.0),
                         gateMax("at an Amount of 200 %: the press weights' sum off 1", pressSum2, 1.0e-5),
                         gateMax("... and the swell weights' sum off 1.5", swellSum2, 1.0e-5),
                         gateMax("softBodyWeight(the fold's press / swell index) off foldContactWeight", indices, 0.0),
                         gateMax("the folds' first index at fold 0's first rung, off 1", std::abs(firstIndex - 1.0), 0.0),
                         gateMax("the index before the folds' block there (a breast field's: no fold's)", std::abs(beforeBlock), 0.0),
                         folds == Armature::kMaxFolds
                             ? gateMax("the folds' last index with the last fold at its limit, off 1.5 (its last rung's swell)", std::abs(lastIndex - 1.5), 0.0)
                             : info("the folds' last index (the rig has fewer than four folds: not read)", lastIndex),
                         gateMax("switched off: any weight at the limit", off, 0.0)});
        }
    }

    if (wants("thigh-field")) {
        const char* name = "[real] the thighs' field: where it lies, whose skin carries it, and its indices";
        Armature posedProbe;
        posedProbe.build(bones);
        applyBodyMesh(posedProbe, 1.0f);
        posedProbe.prepareIkRig();
        posedProbe.setupSoftBodyFields();
        const RigRoles* roles = posedProbe.ikRig() != nullptr ? &posedProbe.ikRig()->roles() : nullptr;
        const int       thighs[2] = {roles != nullptr ? roles->find(RigRole::Thigh, RigSide::Left) : -1,
                                     roles != nullptr ? roles->find(RigRole::Thigh, RigSide::Right) : -1};
        const int       shins[2] = {roles != nullptr ? roles->find(RigRole::Shin, RigSide::Left) : -1,
                                    roles != nullptr ? roles->find(RigRole::Shin, RigSide::Right) : -1};
        if (g_bodyMesh.empty()) {
            skipPhase(name, "the dump has no body mesh sample: the soft-body fields are not set up");
        } else if (thighs[0] < 0 || thighs[1] < 0 || shins[0] < 0 || shins[1] < 0) {
            failures.push_back("bone not found: a thigh or a shin (the rig standard's roles)");
            reportFailure(name);
        } else {
            // A vertex at @p at whose skin is wholly @p bone's.
            const auto weightOf = [&](const glm::vec3& at, int bone, int& side) {
                return static_cast<double>(posedProbe.thighFieldWeight(at, glm::uvec4(static_cast<unsigned>(bone), 0u, 0u, 0u), glm::vec4(1.0f, 0.0f, 0.0f, 0.0f), side));
            };
            double atHip = 0.0, atKnee = 0.0, middle = 1.0e9, sideWrong = 0.0, shinSkin = 0.0, softSide = 0.0, firmSide = 1.0e9;
            double mirror = 0.0, halfShare = 0.0, helperSkin = -1.0;
            double along[2][9] = {};
            for (int s = 0; s < 2; ++s) {
                const glm::vec3 hip = posedProbe.boneWorldPosition(static_cast<std::size_t>(thighs[s]));
                const glm::vec3 knee = posedProbe.boneWorldPosition(static_cast<std::size_t>(shins[s]));
                int             side = -2;
                atHip = std::max(atHip, weightOf(hip, thighs[s], side));
                atKnee = std::max(atKnee, weightOf(knee, thighs[s], side));
                const glm::vec3 mid = 0.5f * (hip + knee);
                middle = std::min(middle, weightOf(mid, thighs[s], side)); // (on the bone itself: the whole field)
                sideWrong += side == s ? 0.0 : 1.0;
                shinSkin = std::max(shinSkin, weightOf(mid, shins[s], side)); // (the same place, the shin's skin: none)
                sideWrong += side == -1 ? 0.0 : 1.0;
                // Half the thigh's, half the shin's: part of the field.
                halfShare = std::max(halfShare, std::abs(static_cast<double>(posedProbe.thighFieldWeight(
                                                             mid, glm::uvec4(static_cast<unsigned>(thighs[s]), static_cast<unsigned>(shins[s]), 0u, 0u),
                                                             glm::vec4(0.5f, 0.5f, 0.0f, 0.0f), side)) - 0.7407407));
                // Round the limb at its middle, 5cm off the bone: whole on the soft side, half on the firm one.
                const glm::vec3 axis = glm::normalize(knee - hip);
                const glm::vec3 u = glm::normalize(glm::cross(axis, glm::vec3(0.0f, 0.0f, 1.0f)));
                const glm::vec3 w = glm::cross(axis, u);
                double          round[2] = {0.0, 1.0e9};
                for (int k = 0; k < 36; ++k) {
                    const float  a = glm::radians(10.0f * static_cast<float>(k));
                    const double here = weightOf(mid + 0.05f * (std::cos(a) * u + std::sin(a) * w), thighs[s], side);
                    round[0] = std::max(round[0], here);
                    round[1] = std::min(round[1], here);
                }
                softSide = std::max(softSide, std::abs(round[0] - 1.0));
                firmSide = std::min(firmSide, round[1]);
                for (int k = 0; k < 9; ++k) { // along the bone, for the mirror row
                    along[s][k] = weightOf(hip + (knee - hip) * (0.1f * static_cast<float>(k + 1)) + 0.03f * w, thighs[s], side);
                }
                // A twist helper's skin is the thigh's (where the rig has one).
                const std::vector<int> helpers = roles->all(RigRole::ThighTwist, s == 0 ? RigSide::Left : RigSide::Right);
                if (!helpers.empty()) {
                    helperSkin = std::max(helperSkin, std::abs(weightOf(mid, helpers.front(), side) - weightOf(mid, thighs[s], side)));
                }
            }
            for (int k = 0; k < 9; ++k) {
                mirror = std::max(mirror, std::abs(along[0][k] - along[1][k]));
            }
            // THE THIGHS' INDICES: thigh x 3 + the axis, from kSoftBodyThighBase - right after the
            // folds' block. A thigh swung with the part on: the three weights of each side are its
            // mass's displacement (thighMoveMm reads its length), and the index before them is still
            // the last fold's.
            const bool  thighsWere = softbody::g_thighMotion;
            const float thighsStrength = softbody::g_thighStrength;
            const bool  foldsWere = softbody::g_foldContact;
            const float foldsAmount = softbody::g_foldStrength;
            softbody::setThighMotion(true, 1.0f);
            softbody::setFoldContact(false, 1.0f);
            double moved[2] = {0.0, 0.0}, indexOff = 0.0, beforeThighs = -1.0;
            const std::string leftThigh = posedProbe.boneName(static_cast<std::size_t>(thighs[0]));
            for (int t = 0; t < 24; ++t) {
                // (the left thigh swung forward 6 degrees a tick for six ticks, then held: a jolt)
                posedProbe.setBoneRotation(leftThigh, glm::vec3(-6.0f * static_cast<float>(std::min(t, 6)), 0.0f, 0.0f));
                posedProbe.tickSoftBody(1.0f / 60.0f);
                for (int s = 0; s < 2; ++s) {
                    glm::vec3 disp(0.0f);
                    for (int a = 0; a < 3; ++a) {
                        disp[a] = posedProbe.softBodyWeight(Armature::kSoftBodyThighBase + s * 3 + a);
                    }
                    const double mm = static_cast<double>(posedProbe.thighMoveMm(s));
                    moved[s] = std::max(moved[s], mm);
                    indexOff = std::max(indexOff, std::abs(static_cast<double>(glm::length(disp)) * 1000.0 - mm));
                }
                beforeThighs = std::max(beforeThighs, static_cast<double>(std::abs(posedProbe.softBodyWeight(Armature::kSoftBodyThighBase - 1))));
            }
            const double pastThighs = static_cast<double>(std::abs(posedProbe.softBodyWeight(Armature::kSoftBodyThighBase + Armature::kSoftBodyThighFields)));
            posedProbe.settleSoftBody();
            softbody::setThighMotion(thighsWere, thighsStrength);
            softbody::setFoldContact(foldsWere, foldsAmount);
            reportPhase(name,
                        {gateMax("at the hip joint (the buttocks' field's, not the thigh's)", atHip, 0.0),
                         gateMax("at the knee (a knee does not wobble)", atKnee, 0.0),
                         gateMin("at the thigh's middle, on the bone, for skin wholly the thigh's", middle, 0.999),
                         gateMax("... the side it names, wrong (0 left, 1 right; -1 off the field)", sideWrong, 0.0),
                         gateMax("the same place for skin wholly the shin's", shinSkin, 0.0),
                         gateMax("skin half the thigh's and half the shin's, off its share's ramp (0.741)", halfShare, 1.0e-3),
                         helperSkin < 0.0 ? info("a thigh twist helper's skin, off the thigh's own (-1: the rig has none)", helperSkin)
                                          : gateMax("a thigh twist helper's skin, off the thigh's own", helperSkin, 0.0),
                         gateMax("round the limb at its middle: the soft side off 1", softSide, 0.02),
                         gateMin("... and the firm side (half the field)", firmSide, 0.5),
                         gateMax("... no more than 0.55", firmSide, 0.55),
                         gateMax("the two sides, nine places along the bone, apart", mirror, 0.02),
                         gateMin("a thigh swung: its flesh moved (mm)", moved[0], 0.5),
                         info("... and the other thigh's (mm)", moved[1]),
                         gateMax("the thighs' three indices as a length, off thighMoveMm (mm)", indexOff, 1.0e-3),
                         gateMax("the index before the thighs' (the last fold's: no thigh's)", beforeThighs, 0.0),
                         gateMax("the index past the thighs' six", pastThighs, 0.0)});
        }
    }
}

} // namespace ikharness
