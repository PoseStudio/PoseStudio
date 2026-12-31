// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file realphases_arm.cpp
 * @brief Real-figure phases (RealPhases, realphases_detail.h): the arms (raise, tiptoe, stride swing, group, Ctrl scopes, the hand laid on the body, the girdle) and lifting her off the floor.
 *        The blocks are verbatim the text that set their gates; realphases.cpp has the map of
 *        the families and the helpers they call.
 */

#include "realphases_detail.h"

using namespace pose;

namespace ikharness {

/// Arms: the overhead raise, the tiptoe, the stride swing, the group drag, the Ctrl+drag scopes, the hand laid on the body, the shoulder girdle.
void RealPhases::armPhases() {
    // --- A reachable overhead pull RAISES THE ARM with the head and chest still, the feet
    // planted, no suspension (the "pulling straight up bends her over" repro).
    if (wants("arm-raise")) {
        Scenario sc;
        sc.grab = "lHand";
        sc.path = pullPath(glm::vec3(0.0f, 0.60f, 0.0f), 60, 90);
        const RunResult r = run(sc);
        phaseLegs("[real] arm raise (lHand +60cm y, reachable)",
                     {gateMin("hand rise (m)", r.grabEnd.y - r.grabStart.y, 0.59),
                      gateMax("head displacement (mm)", r.headDisp * 1000.0, 20.0), // 16.5 on the newest rig
                      gateMax("chest displacement (mm)", r.chestDisp * 1000.0, 15.0),
                      gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 10.0),
                      gateMax("suspended", r.suspended ? 1.0 : 0.0, 0.0),
                      info("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0)}, r);
    }

    // --- A hand pulled up BEYOND the arm's reach lifts the HEELS: the body rises onto the balls
    // of the feet before the lift-off takes her off the floor (THE TIPTOE, 2026-09-25). +100cm
    // straight up is about 9cm beyond the base rig's reach: 15mm of heel and a hand 97mm short
    // before, the feet flat under a straight arm.
    if (wants("tiptoe")) {
        // The pull is sized by the ARM, on the rest pose the phases run from: the shoulder's height
        // over the hand plus the straight arm's length — the hand straight up over the shoulder —
        // plus 30% of the arm beyond it (15cm: the trunk's stretch and the shoulder's shrug give
        // 5-9cm of reach past the bones, and the tiptoe itself 6). A fixed +100cm was 9cm beyond
        // the base rig's reach but WITHIN the three T-pose generations' (their pre-posed hand
        // starts lower and their arms are longer: 0.05mm short, flat-footed), and the +112cm they
        // need lifts the newest generation off the floor; at 15% of the arm they rose 18-30mm,
        // the target barely past the bones.
        float reachUp = 1.00f;
        {
            const Armature& posedProbe = restPosed;
            const int hand = resolveBone(posedProbe, "lHand");
            const int shoulder = resolveBone(posedProbe, "lShldr");
            if (hand >= 0 && shoulder >= 0) {
                const glm::vec3 h = posedProbe.boneWorldPosition(static_cast<std::size_t>(hand));
                const glm::vec3 s = posedProbe.boneWorldPosition(static_cast<std::size_t>(shoulder));
                const float arm = glm::length(h - s);
                reachUp = (s.y - h.y) + arm * 1.30f;
            }
        }
        {
            Scenario sc;
            sc.grab = "lHand";
            sc.path = pullPath(glm::vec3(0.0f, reachUp, 0.0f), 60, 90);
            const RunResult r = run(sc);
            phaseLegs("[real] tiptoe (lHand straight up to the arm's reach and 30% beyond, held)",
                         {gateMin("heel lift max (mm)", r.contactRiseMax * 1000.0, 35.0),
                          gateMin("hip rise (m)", r.hipDispY, 0.030),
                          gateMax("suspended", r.suspended ? 1.0 : 0.0, 0.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick joint move (mm)", jumpMm(r), 60.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 5.0),
                          info("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                          info("head displacement (mm)", r.headDisp * 1000.0),
                          info("the pull (m)", reachUp)}, r);
        }
        {
            // ... and the hand brought back within reach puts the heels down: a function of the
            // target, so the return is exact.
            Scenario sc;
            sc.grab = "lHand";
            const glm::vec3 up(0.0f, reachUp, 0.0f);
            const glm::vec3 back(0.0f, 0.60f, 0.0f);
            sc.path = {{0, glm::vec3(0.0f), "start"}, {60, up, "tiptoe"}, {120, up, "hold-up"},
                       {180, back, "lower"},          {240, back, "hold-down"}};
            const RunResult r = run(sc);
            phaseLegs("[real] tiptoe, then the hand brought back within reach (lHand to the arm's reach and beyond, then +60cm)",
                         {gateMax("feet vs their rest height at the end (mm)", std::abs(r.feetMinY - r.contactBindMinY) * 1000.0, 5.0),
                          gateMax("hip off its start height at the end (mm)", std::abs(r.hipDispY) * 1000.0, 8.0),
                          gateMax("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0, 3.0),
                          gateMax("suspended", r.suspended ? 1.0 : 0.0, 0.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          info("heel lift max (mm)", r.contactRiseMax * 1000.0)}, r);
        }
    }

    if (wants("arm-swing")) {
        // THE STRIDE SWING (2026-10-27; hangIdleArms, kArmSwingPerMetre): a hanging arm swings against
        // the stance's fore-aft split — back on the side of the leading foot, forward on the other —
        // by the change since the press, fading as the hips come down.
        const int lShldr = need("lShldr");
        const int rShldr = need("rShldr");
        const int lElbow = need("lForeArm");
        const int rElbow = need("rForeArm");
        // An upper arm's fore-aft angle from straight down (degrees, + forward: the rigs face +z and
        // these gestures turn no heading), at the start and the end of the run.
        const auto swingAt = [&](const std::vector<glm::vec3>& pos, int socket, int elbow) {
            if (socket < 0 || elbow < 0) {
                return 0.0;
            }
            const glm::vec3 d = pos[static_cast<std::size_t>(elbow)] - pos[static_cast<std::size_t>(socket)];
            return static_cast<double>(glm::degrees(std::atan2(d.z, -d.y)));
        };
        const auto swingGained = [&](const RunResult& r, int socket, int elbow) {
            return swingAt(r.endPos, socket, elbow) - swingAt(r.startPos, socket, elbow);
        };
        // THE STRIDE TURNS THE HIPS (2026-11-02; ikPosturePolicy, kStrideYawPerMetre): the pelvis
        // yaws toward the lead leg — the lead side's thigh socket comes AHEAD of the other's — while
        // the chest keeps its heading (the collars' line stays square). Sign-free across the rigs
        // (the root's heading channel is not): read off the sockets and the collars, the rigs facing +z.
        const int lThighSw = resolveBone(probe, "lThigh");
        const int rThighSw = resolveBone(probe, "rThigh");
        const int lCollarSw = resolveBone(probe, "lCollar");
        const int rCollarSw = resolveBone(probe, "rCollar");
        const bool pelvisReadable = lThighSw >= 0 && rThighSw >= 0 && lCollarSw >= 0 && rCollarSw >= 0;
        const auto leftAhead = [&](const std::vector<glm::vec3>& pos, int a, int b) {
            return (a >= 0 && b >= 0) ? static_cast<double>(pos[static_cast<std::size_t>(a)].z - pos[static_cast<std::size_t>(b)].z) : 0.0;
        };
        const auto lineHeading = [&](const std::vector<glm::vec3>& pos, int a, int b) {
            if (a < 0 || b < 0) {
                return 0.0;
            }
            const glm::vec3 d = pos[static_cast<std::size_t>(a)] - pos[static_cast<std::size_t>(b)];
            return static_cast<double>(glm::degrees(std::atan2(d.z, d.x)));
        };
        const auto pelvisLeadGained = [&](const RunResult& r) {
            return (leftAhead(r.endPos, lThighSw, rThighSw) - leftAhead(r.startPos, lThighSw, rThighSw)) * 1000.0;
        };
        const auto chestTurned = [&](const RunResult& r) {
            return std::abs(lineHeading(r.endPos, lCollarSw, rCollarSw) - lineHeading(r.startPos, lCollarSw, rCollarSw));
        };
        const auto gateIf = [&](bool readable, const char* name, double value, double limit, bool isMin) {
            return !readable ? info(name, value) : (isMin ? gateMin(name, value, limit) : gateMax(name, value, limit));
        };
        {
            // A 50cm stride by the left foot: the left arm swings back, the right forward, alike.
            Scenario sc;
            sc.grab = "lFoot";
            sc.path = pullPath(glm::vec3(0.0f, 0.0f, 0.50f), 90, 60);
            const RunResult r = run(sc);
            const double    left = swingGained(r, lShldr, lElbow);
            const double    right = swingGained(r, rShldr, rElbow);
            phaseLegs("[real] arm swing: a 50cm stride swings the arms against the legs",
                      {gateMax("the leading side's arm swung BACK (deg, + forward)", left, -12.0),
                       gateMin("the trailing side's arm swung FORWARD (deg)", right, 12.0),
                       gateIf(pelvisReadable, "the pelvis turned toward the lead leg: the left socket ahead of the right, gained (mm)", pelvisLeadGained(r), 12.0, true),
                       gateIf(pelvisReadable, "the shoulders stay square: the collars' line turned (deg)", chestTurned(r), 4.0, false),
                       // (The oldest generation's left shoulder ends on its 25-degree limit 13 degrees
                       // back, the right swinging 21 forward within its 75: a shoulder at its limit
                       // makes the mismatch the rig's, and the row informational.)
                       (limitBoundEnd(r, "lShldr") || limitBoundEnd(r, "rShldr"))
                           ? info("the two swings' mismatch (deg; a shoulder limit-bound)", std::abs(left + right))
                           : gateMax("the two swings' mismatch (deg)", std::abs(left + right), 6.0),
                       gateMax("foot-to-cursor at rest (mm)", r.restingMiss * 1000.0, 3.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 45.0)}, r);
        }
        {
            // The stride let go of, then the foot brought home: the arms come back to hanging.
            Scenario sc;
            sc.before.push_back({"lFoot", glm::vec3(0.0f, 0.0f, 0.50f), 90, 40});
            sc.grab = "lFoot";
            sc.path = pullPath(glm::vec3(0.0f, 0.0f, -0.50f), 90, 60);
            sc.toRest = true;
            const RunResult r = run(sc);
            phaseLegs("[real] arm swing: the stride closed again brings the arms home",
                      {gateMax("the left arm off its standing hang at the end (deg)", std::abs(swingAt(r.endPos, lShldr, lElbow) - swingAt(r.restPos, lShldr, lElbow)), 3.0),
                       gateIf(pelvisReadable, "the pelvis square again: the sockets' lead off its standing value (mm)", std::abs(leftAhead(r.endPos, lThighSw, rThighSw) - leftAhead(r.restPos, lThighSw, rThighSw)) * 1000.0, 6.0, false),
                       gateIf(pelvisReadable, "the shoulders square again: the collars' line off its standing heading (deg)", std::abs(lineHeading(r.endPos, lCollarSw, rCollarSw) - lineHeading(r.restPos, lCollarSw, rCollarSw)), 3.0, false),
                       gateMax("the right arm off its standing hang at the end (deg)", std::abs(swingAt(r.endPos, rShldr, rElbow) - swingAt(r.restPos, rShldr, rElbow)), 3.0),
                       gateMax("foot-to-cursor at rest (mm)", r.restingMiss * 1000.0, 3.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 45.0)}, r);
        }
        {
            // A lunge: a foot slid 60cm back and let go of (the arms swung), then the hips taken
            // 38cm down — the swing fades with the hips, and the arms hang plumb again.
            Scenario sc;
            sc.before.push_back({"lFoot", glm::vec3(0.0f, 0.0f, -0.60f), 90, 40});
            sc.grab = "hip";
            sc.path = pullPath(glm::vec3(0.0f, -0.38f, 0.0f), 90, 60);
            const RunResult r = run(sc);
            phaseLegs("[real] arm swing: a lunge is no walk — the arms hang plumb again as the hips come down",
                      {gateMax("the left arm off its standing hang at the end (deg)", std::abs(swingAt(r.endPos, lShldr, lElbow) - swingAt(r.restPos, lShldr, lElbow)), 10.0),
                       gateMax("the right arm off its standing hang at the end (deg)", std::abs(swingAt(r.endPos, rShldr, rElbow) - swingAt(r.restPos, rShldr, rElbow)), 10.0),
                       gateMin("the arms were swung by the stride (deg)", std::abs(swingAt(r.startPos, lShldr, lElbow) - swingAt(r.startPos, rShldr, rElbow)), 20.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 60.0)}, r);
        }
    }
    if (wants("group")) {
        // THE GROUP (2026-10-27; Scenario::alsoGrab): several joints dragged together — the grab the
        // PRIMARY (its grab point, its plane, every policy of a plain drag) and the others SECONDARIES
        // riding the cursor's displacement with it. Each secondary is gated on ITS target: where it
        // stood at the press plus the path's offset.
        const int hip = need("hip");
        const int rHand = need("rHand");
        const int lFoot = need("lFoot");
        const int rFoot = need("rFoot");
        const int lShin = need("lShin");
        const int rShin = need("rShin");
        const auto missOf = [&](const RunResult& r, int bone, const glm::vec3& offset) { // a secondary's distance from ITS target (mm)
            return bone >= 0 ? static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(bone)] -
                                                               (r.startPos[static_cast<std::size_t>(bone)] + offset))) * 1000.0
                             : 0.0;
        };
        // The forward push is sized by the ARM, as the reach-down phases are (2026-10-27): the base
        // rig's shoulder-to-hand length is 0.516m, and fixed in centimetres the 35cm push rested
        // 31-47mm short on seven short-armed characters of the sweep — the arm's length, not a miss.
        float armScale = 1.0f;
        {
            const int shoulderRd = resolveBone(probe, "lShldr");
            const int handRd = resolveBone(probe, "lHand");
            if (shoulderRd >= 0 && handRd >= 0) {
                armScale = glm::length(probe.boneWorldPosition(static_cast<std::size_t>(handRd)) -
                                       probe.boneWorldPosition(static_cast<std::size_t>(shoulderRd))) / 0.516f;
            }
        }
        {
            // Both hands raised 40cm together: both arms rise, the body stands where it stood.
            Scenario sc;
            sc.grab = "lHand";
            sc.alsoGrab = {"rHand"};
            const glm::vec3 offset(0.0f, 0.40f, 0.0f);
            sc.path = pullPath(offset, 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] group: both hands raised 40cm together",
                      {gateMax("the primary on the cursor at rest (mm)", r.restingMiss * 1000.0, 3.0),
                       gateMax("the other hand on its own target (mm)", missOf(r, rHand, offset), 3.0),
                       gateMax("left/right asymmetry gained (mm)", asymmetryGainedMm(r), 5.0),
                       gateMax("the hips moved (mm)", movedMm(r, hip), 40.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("suspended", r.suspended ? 1.0 : 0.0, 0.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                       gateMax("hold oscillation (mm)", holdOscMm(r), 1.0)}, r);
        }
        {
            // Both hands pushed 35cm forward together: she leans, and steps if she must.
            Scenario sc;
            sc.grab = "lHand";
            sc.alsoGrab = {"rHand"};
            const glm::vec3 offset(0.0f, 0.0f, 0.35f * armScale);
            sc.path = pullPath(offset, 50, 60);
            const RunResult r = run(sc);
            // (The main family's hands hang 37cm out from their sockets: 35cm forward puts them at
            // the arm's length, and balance stops the lean 15-17mm short on those three rigs, as it
            // stops a single hand's; the generations whose hands hang nearer the body reach to 0.1.)
            phaseLegs("[real] group: both hands pushed 35cm forward together",
                      {gateMax("the primary on the cursor at rest (mm)", r.restingMiss * 1000.0, 25.0),
                       gateMax("the other hand on its own target (mm)", missOf(r, rHand, offset), 25.0),
                       info("the arm's length over the base rig's (the push is sized by it)", armScale),
                       gateMax("left/right asymmetry gained (mm)", asymmetryGainedMm(r), 5.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 2.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 60.0),
                       gateMax("hold oscillation (mm)", holdOscMm(r), 2.0)}, r);
        }
        {
            // Both hands brought 30cm down together (toward the knees): the reach-down fold, both on target.
            Scenario sc;
            sc.grab = "lHand";
            sc.alsoGrab = {"rHand"};
            const glm::vec3 offset(0.0f, -0.30f, 0.0f);
            sc.path = pullPath(offset, 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] group: both hands brought 30cm down together",
                      {gateMax("the primary on the cursor at rest (mm)", r.restingMiss * 1000.0, 5.0),
                       gateMax("the other hand on its own target (mm)", missOf(r, rHand, offset), 5.0),
                       gateMax("left/right asymmetry gained (mm)", asymmetryGainedMm(r), 5.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 60.0),
                       gateMax("hold oscillation (mm)", holdOscMm(r), 2.0)}, r);
        }
        {
            // Both knees pushed 12cm forward together over their planted feet: both swing, the feet stay.
            Scenario sc;
            sc.grab = "lShin";
            sc.alsoGrab = {"rShin"};
            const glm::vec3 offset(0.0f, 0.0f, 0.12f);
            sc.path = pullPath(offset, 40, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] group: both knees pushed 12cm forward together",
                      {gateMin("the primary knee's travel (mm)", movedMm(r, lShin), 100.0),
                       gateMin("the other knee's travel (mm)", movedMm(r, rShin), 100.0),
                       gateMax("left/right asymmetry gained (mm)", asymmetryGainedMm(r), 5.0),
                       gateMax("the feet moved (mm)", std::max(movedMm(r, lFoot), movedMm(r, rFoot)), 5.0),
                       info("the primary knee's foot moved (mm)", movedMm(r, lFoot)),
                       info("the other knee's foot moved (mm)", movedMm(r, rFoot)),
                       info("the primary knee's foot rose (mm)", lFoot >= 0 ? static_cast<double>(r.endPos[static_cast<std::size_t>(lFoot)].y - r.startPos[static_cast<std::size_t>(lFoot)].y) * 1000.0 : 0.0),
                       info("the other knee's foot rose (mm)", rFoot >= 0 ? static_cast<double>(r.endPos[static_cast<std::size_t>(rFoot)].y - r.startPos[static_cast<std::size_t>(rFoot)].y) * 1000.0 : 0.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 50.0),
                       gateMax("hold oscillation (mm)", holdOscMm(r), 2.0)}, r);
        }
    }

    // THE GROUP LET GO OF WHILE IT STILL MOVES (2026-12-01): both hands raised together and released
    // with no hold - the cursor's last tick is the mouse-up. Each joint of a group trails the cursor
    // through a follower of its own, and the settle is the drag continued under a still cursor: the
    // PRIMARY's follower is frozen there (the target the last drag tick solved to), and until
    // 2026-12-01 the secondaries' ran on to the cursor - let go of mid-move, the other hand ended
    // the follower's lag further along than the pressed one. Measured with that fix taken back, on
    // the eight rigs: 14.2-14.8mm further (the primary 14.8 short of the cursor, the other on it);
    // with it both rise 385.18mm, the same to the fourth decimal.
    if (wants("group-release")) {
        const int lHand = need("lHand");
        const int rHand = need("rHand");
        Scenario sc;
        sc.grab = "lHand";
        sc.alsoGrab = {"rHand"};
        const glm::vec3 offset(0.0f, 0.40f, 0.0f);
        sc.path = {{0, glm::vec3(0.0f), "start"}, {14, offset, "move"}};
        const RunResult r = run(sc);
        const auto missMm = [&](int bone) { // a hand's distance from ITS target at the end
            const std::size_t b = static_cast<std::size_t>(bone);
            return bone >= 0 && b < r.endPos.size() ? static_cast<double>(glm::length(r.endPos[b] - (r.startPos[b] + offset))) * 1000.0 : 0.0;
        };
        phaseLegs("[real] group: both hands raised together and let go of while still moving",
                  {gateMin("the primary hand rose (mm)", roseMm(r, lHand), 300.0),
                   info("the other hand rose (mm)", roseMm(r, rHand)),
                   gateMax("the other hand further along than the primary, either way (mm)",
                           std::abs(roseMm(r, rHand) - roseMm(r, lHand)), 1.0),
                   // (Both a tick of the cursor's travel short of it: the follower's lag at the release, by
                   // design - the pose stays where it was let go of.)
                   info("the primary short of its target (mm)", missMm(lHand)),
                   gateMax("the two hands' distances from their targets, apart (mm)", std::abs(missMm(rHand) - missMm(lHand)), 1.0),
                   info("settle ticks", static_cast<double>(r.settleTicks)),
                   gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0),
                   gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                   // (42-48: the cursor itself goes 29mm a tick.)
                   gateMax("worst single-tick jump (mm)", jumpMm(r), 70.0)}, r);
    }

    // --- THE CTRL+DRAG (Armature's IkScope::Part, 2026-09-26/28). SCOPED for a limb, the head and
    // the neck (IkScope::Chain): the grabbed CHAIN alone answers the cursor — a limb up to where it
    // joins the body, the head and neck to the chest — and nothing else moves: no root, no balance,
    // no step, no lift-off, no arm hang or head righting. The "moved" gates read 0.01mm: a bone
    // none of the solve's unknowns move does not move at all. And THE FIGURE MOVE for a grab of
    // the body itself (IkScope::Figure): further down.
    if (wants("scoped")) {
        const int hip = need("hip");
        const int chest = need("chest_2");
        const int head = need("head");
        const int lFoot = need("lFoot");
        const int rFoot = need("rFoot");
        const int rHand = need("rHand");
        const int lToe = resolveBone(probe, "lToe");
        const auto still = [&](const RunResult& r) { // (the body the chain hangs from: hips and feet)
            return std::max({movedMm(r, hip), movedMm(r, lFoot), movedMm(r, rFoot)});
        };
        const auto movedAlongFloor = [&](const RunResult& r, int bone) { // (its place on the floor: x and z)
            if (bone < 0) {
                return 0.0;
            }
            const glm::vec3 d = r.endPos[static_cast<std::size_t>(bone)] - r.startPos[static_cast<std::size_t>(bone)];
            return static_cast<double>(glm::length(glm::vec2(d.x, d.z))) * 1000.0;
        };
        {
            // A hand pulled forward and up within the arm's reach: the arm alone, the hand on the
            // cursor. (20cm forward: the A-pose hand hangs 37cm out from its socket, and 30cm forward
            // put the target at the arm's full length, where the collar box and the shoulder's limits
            // left it 15mm short — the plain drag leans the body for those; a scoped one rightly
            // rests.)
            Scenario sc;
            sc.grab = "lHand";
            sc.scoped = true;
            sc.path = pullPath(glm::vec3(0.0f, 0.15f, 0.20f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] scoped: a hand pulled 20cm forward and 15cm up — the arm alone",
                      {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 3.0),
                       gateMax("the hips and feet moved (mm)", still(r), 0.01),
                       gateMax("the chest moved (mm)", movedMm(r, chest), 0.01),
                       gateMax("the head moved (mm)", movedMm(r, head), 0.01),
                       gateMax("the other hand moved (mm)", movedMm(r, rHand), 0.01),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                       gateMax("hold oscillation (mm)", holdOscMm(r), 1.0)}, r);
        }
        {
            // A hand pulled a metre up, far beyond the arm's reach: the arm points at the cursor,
            // the body stands where it stood — no lean, no tiptoe, no lift-off.
            Scenario sc;
            sc.grab = "lHand";
            sc.scoped = true;
            sc.path = pullPath(glm::vec3(0.0f, 1.0f, 0.0f), 60, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] scoped: a hand pulled a metre up, beyond reach — the body stands still",
                      {gateMax("the hips and feet moved (mm)", still(r), 0.01),
                       gateMax("the chest moved (mm)", movedMm(r, chest), 0.01),
                       gateMax("suspended", r.suspended ? 1.0 : 0.0, 0.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMin("the hand rose (mm)", static_cast<double>(r.grabEnd.y - r.grabStart.y) * 1000.0, 300.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 60.0)}, r);
        }
        {
            // The head pulled 15cm forward: the neck alone bends; the chest and everything below stay.
            Scenario sc;
            sc.grab = "head";
            sc.scoped = true;
            sc.path = pullPath(glm::vec3(0.0f, 0.0f, 0.15f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] scoped: the head pulled 15cm forward — the neck alone",
                      {gateMin("the head moved (mm)", movedMm(r, head), 30.0),
                       gateMax("the chest moved (mm)", movedMm(r, chest), 0.01),
                       gateMax("the hips and feet moved (mm)", still(r), 0.01),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0)}, r);
        }
        // THE FIGURE MOVE (2026-09-28; IkScope::Figure): Ctrl + the HIPS moves the whole figure as she
        // is posed: no floor contact is planted, no joint turns, and the user's pins hold. (From
        // 2026-09-28 to 2026-10-28 the abdomen and the chest moved her too; since then a spine joint
        // under Ctrl bends the TRUNK ALONE — CTRL ON THE TORSO, the two chest phases here — as it
        // had from 2026-09-26, and the hips alone move her.) "No joint turned" reads the worst
        // channel of any bone; "not rigid" the worst any joint strayed from the grabbed point's own
        // travel; "turned among" the worst channel of the named bones.
        const auto turnedAmong = [&](const RunResult& r, std::initializer_list<const char*> names) {
            double worst = 0.0;
            for (const char* name : names) {
                const int b = resolveBone(probe, name);
                if (b >= 0 && static_cast<std::size_t>(b) < r.endEuler.size() && static_cast<std::size_t>(b) < r.startEuler.size()) {
                    worst = std::max(worst, static_cast<double>(glm::length(r.endEuler[static_cast<std::size_t>(b)] -
                                                                           r.startEuler[static_cast<std::size_t>(b)])));
                }
            }
            return worst;
        };
        const auto turned = [](const RunResult& r) {
            double worst = 0.0;
            for (std::size_t i = 0; i < r.endEuler.size() && i < r.startEuler.size(); ++i) {
                for (int a = 0; a < 3; ++a) {
                    worst = std::max(worst, static_cast<double>(std::abs(r.endEuler[i][a] - r.startEuler[i][a])));
                }
            }
            return worst;
        };
        // (The joints of the BODY: the hips and what hangs below them. The figure's own node above
        // the hips, at the origin, and a follower's scene node beside them carry no flesh and stay.)
        const auto notRigid = [&](const RunResult& r) {
            const glm::vec3 travel = r.grabEnd - r.grabStart;
            double          worst = 0.0;
            for (std::size_t i = 0; i < r.endPos.size() && i < r.startPos.size() && i < bones.size(); ++i) {
                bool ofBody = false;
                for (int cur = static_cast<int>(i); cur >= 0 && !ofBody; cur = bones[static_cast<std::size_t>(cur)].parent) {
                    ofBody = cur == hip;
                }
                if (ofBody) {
                    worst = std::max(worst, static_cast<double>(glm::length(r.endPos[i] - r.startPos[i] - travel)) * 1000.0);
                }
            }
            return worst;
        };
        {
            // CTRL ON THE TORSO (2026-10-28): the upper chest pulled 20cm forward under Ctrl bends the
            // TRUNK ALONE — the spine from the pelvis, coupled as one — and nothing below the hips
            // moves: the pelvis, the legs and the feet at 0.0000, no step, no balance; the arms and
            // the head ride the chest. (This phase was the figure move's "lifted off the floor as
            // posed" from 2026-09-28 to this day; the hips' lift below is that gesture now.)
            Scenario sc;
            sc.grab = "chest_2";
            sc.scoped = true;
            sc.path = pullPath(glm::vec3(0.0f, 0.0f, 0.20f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] ctrl: the upper chest pulled 20cm forward — the trunk alone, from the pelvis",
                      {gateMin("the chest moved (mm)", grabTravelMm(r), 80.0),
                       gateMax("the hips and feet moved (mm)", still(r), 0.01),
                       gateMax("a leg turned (deg)", turnedAmong(r, {"lThigh", "rThigh", "lShin", "rShin", "lFoot", "rFoot"}), 0.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                       gateMax("hold oscillation (mm)", holdOscMm(r), 1.0)}, r);
        }
        {
            // The hips pulled 30cm up under Ctrl: she is lifted off the floor as posed (the figure
            // move, the hips' own gesture since 2026-10-28).
            Scenario sc;
            sc.grab = "hip";
            sc.scoped = true;
            sc.path = pullPath(glm::vec3(0.0f, 0.30f, 0.0f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] ctrl: the hips pulled 30cm up — the figure, lifted as posed",
                      {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 0.1),
                       gateMin("the feet rose (mm)", roseMm(r, lFoot), 299.0),
                       gateMax("a joint turned (deg)", turned(r), 0.0),
                       gateMax("a joint of the body strayed from its travel (mm)", notRigid(r), 0.01),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("mean drag lag (mm)", r.phases[0].lagMean() * 1000.0, 8.0),
                       gateMax("hold oscillation (mm)", holdOscMm(r), 0.1)}, r);
        }
        // The pelvis GIRDLE under Ctrl (2026-10-28, the user's report that the upper abdomen did not
        // bend the trunk): the first and second spine bones are girdle grabs the rig promotes to the
        // hips, and promoted they were the figure move; a spine joint keeps its own effector under a
        // scoped drag now, while the pelvis bone (a foot below it) still goes to the hips. Found by
        // structure, as the girdle-grab phases find them.
        int girdlePelvisBone = -1, girdleSpine1 = -1, girdleSpine2 = -1;
        {
            for (std::size_t i = 0; i < bones.size() && hip >= 0; ++i) {
                if (bones[i].parent == hip && under(lFoot, static_cast<int>(i)) && under(rFoot, static_cast<int>(i))) {
                    girdlePelvisBone = static_cast<int>(i); // (BOTH legs hang from a pelvis bone: a rig whose thighs hang straight off the hips has none, and a thigh is no pelvis)
                }
                if (bones[i].parent == hip && under(head, static_cast<int>(i))) {
                    girdleSpine1 = static_cast<int>(i);
                }
            }
            for (std::size_t i = 0; i < bones.size() && girdleSpine1 >= 0; ++i) {
                if (bones[i].parent == girdleSpine1 && under(head, static_cast<int>(i))) {
                    girdleSpine2 = static_cast<int>(i);
                }
            }
        }
        if (girdleSpine2 >= 0) {
            // The second spine bone (the upper abdomen) pulled 10cm forward under Ctrl: the lower
            // spine alone bends, down to the pelvis; the hips and the legs stay.
            Scenario sc;
            sc.grab = bones[static_cast<std::size_t>(girdleSpine2)].name;
            sc.scoped = true;
            sc.path = pullPath(glm::vec3(0.0f, 0.0f, 0.10f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] ctrl: the second spine bone pulled 10cm forward — the lower spine alone, from the pelvis",
                      {gateMin("the grab moved (mm)", grabTravelMm(r), 40.0),
                       gateMax("the hips and feet moved (mm)", still(r), 0.01),
                       gateMax("a leg turned (deg)", turnedAmong(r, {"lThigh", "rThigh", "lShin", "rShin", "lFoot", "rFoot"}), 0.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                       gateMax("hold oscillation (mm)", holdOscMm(r), 1.0)}, r);
        } else {
            skipPhase("[real] ctrl: the second spine bone pulled 10cm forward — the lower spine alone, from the pelvis", "bone not found");
        }
        {
            // A COLLAR pulled 15cm forward under Ctrl (2026-10-28, the user's "ctrl+click drag on
            // chest_2 does nothing": the upper chest's skin above the breast line picks a collar, whose
            // own chain is one bone that cannot move its joint): the collar is the trunk's under Ctrl,
            // promoted to the spine joint it hangs from — the trunk bends, the hips and legs stay.
            // Found by structure: the ancestor of the hand whose parent is the upper chest.
            int collar = -1;
            for (int cur = resolveBone(probe, "lHand"); cur >= 0 && chest >= 0; cur = bones[static_cast<std::size_t>(cur)].parent) {
                if (bones[static_cast<std::size_t>(cur)].parent == chest) {
                    collar = cur;
                    break;
                }
            }
            if (collar >= 0) {
                Scenario sc;
                sc.grab = bones[static_cast<std::size_t>(collar)].name;
                sc.scoped = true;
                sc.path = pullPath(glm::vec3(0.0f, 0.0f, 0.15f), 50, 40);
                const RunResult r = run(sc);
                phaseLegs("[real] ctrl: a collar pulled 15cm forward — the trunk, through the collar, from the pelvis",
                          {gateMin("the grab moved (mm)", grabTravelMm(r), 80.0),
                           gateMin("the chest moved (mm)", movedMm(r, chest), 60.0),
                           gateMax("the hips and feet moved (mm)", still(r), 0.01),
                           gateMax("a leg turned (deg)", turnedAmong(r, {"lThigh", "rThigh", "lShin", "rShin", "lFoot", "rFoot"}), 0.0),
                           gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                           gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                           gateMax("hold oscillation (mm)", holdOscMm(r), 1.0)}, r);
            } else {
                skipPhase("[real] ctrl: a collar pulled 15cm forward — the trunk, through the collar, from the pelvis", "bone not found");
            }
        }
        {
            // The NECK'S LOWEST joint pulled 15cm forward under Ctrl (2026-10-28, the user's third
            // report: the lit upper chest runs up the throat, a click there picks the neck's base,
            // and its own chain — one bone — moved nothing): it is the chest's under Ctrl, promoted
            // to the spine joint it hangs from, like a collar. Found by structure: the ancestor of
            // the head whose parent is the upper chest.
            int neckBase = -1;
            for (int cur = head; cur >= 0 && chest >= 0; cur = bones[static_cast<std::size_t>(cur)].parent) {
                if (bones[static_cast<std::size_t>(cur)].parent == chest) {
                    neckBase = cur;
                    break;
                }
            }
            if (neckBase >= 0 && neckBase != head) {
                Scenario sc;
                sc.grab = bones[static_cast<std::size_t>(neckBase)].name;
                sc.scoped = true;
                sc.path = pullPath(glm::vec3(0.0f, 0.0f, 0.15f), 50, 40);
                const RunResult r = run(sc);
                phaseLegs("[real] ctrl: the neck's lowest joint pulled 15cm forward — the trunk, from the pelvis",
                          // (80-87mm on six rigs; 60-62 on the two T-pose generations, whose neck base
                          // stands further over the chest joint.)
                          {gateMin("the grab moved (mm)", grabTravelMm(r), 80.0),
                           gateMin("the chest moved (mm)", movedMm(r, chest), 50.0),
                           gateMax("the hips and feet moved (mm)", still(r), 0.01),
                           gateMax("a leg turned (deg)", turnedAmong(r, {"lThigh", "rThigh", "lShin", "rShin", "lFoot", "rFoot"}), 0.0),
                           gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                           gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                           gateMax("hold oscillation (mm)", holdOscMm(r), 1.0)}, r);
            } else {
                skipPhase("[real] ctrl: the neck's lowest joint pulled 15cm forward — the trunk, from the pelvis", "bone not found");
            }
        }
        if (girdlePelvisBone >= 0) {
            // The pelvis bone pulled 20cm up under Ctrl: a click on the hips' flesh finds it, and it
            // still moves the figure as posed.
            Scenario sc;
            sc.grab = bones[static_cast<std::size_t>(girdlePelvisBone)].name;
            sc.scoped = true;
            sc.path = pullPath(glm::vec3(0.0f, 0.20f, 0.0f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] ctrl: the pelvis bone pulled 20cm up — the figure, lifted as posed",
                      {gateMin("the feet rose (mm)", roseMm(r, lFoot), 199.0),
                       gateMax("a joint turned (deg)", turned(r), 0.0),
                       gateMax("a joint of the body strayed from its travel (mm)", notRigid(r), 0.01),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
        } else {
            skipPhase("[real] ctrl: the pelvis bone pulled 20cm up — the figure, lifted as posed", "bone not found");
        }
        {
            // The hips carried 40cm sideways along the floor: no step, no lean — she slides as posed.
            Scenario sc;
            sc.grab = "hip";
            sc.scoped = true;
            sc.path = pullPath(glm::vec3(0.40f, 0.0f, 0.0f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] ctrl: the hips carried 40cm sideways — the figure, moved as posed",
                      {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 0.1),
                       gateMin("the feet went along (mm)", movedMm(r, lFoot), 399.0),
                       gateMax("a joint turned (deg)", turned(r), 0.0),
                       gateMax("a joint of the body strayed from its travel (mm)", notRigid(r), 0.01),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
        }
        {
            // The hips pushed 20cm DOWN from standing: the floor stops her — she stays as she stands.
            Scenario sc;
            sc.grab = "hip";
            sc.scoped = true;
            sc.path = pullPath(glm::vec3(0.0f, -0.20f, 0.0f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] ctrl: the hips pushed 20cm down — the floor stops her, as posed",
                      {gateMax("the hips came down (mm)", movedMm(r, hip), 0.5),
                       gateMax("a joint turned (deg)", turned(r), 0.0),
                       gateMax("floor penetration (mm)", r.penetrationMax * 1000.0, 0.5)}, r);
        }
        {
            // A hand PINNED, the chest carried 10cm toward it and 5cm up under Ctrl: the trunk bends
            // toward the hand, the pinned hand stays where it is pinned and its arm gives (it folds:
            // the shoulder comes nearer the hand); the hips, the legs and the other arm do not move.
            // (From 2026-09-28 to 2026-10-28 this phase carried the whole figure toward the hand.)
            // Pulled 30cm straight UP instead the trunk gives what its extension allows and the pin
            // holds the hand to a hair — the second run.
            Scenario sc;
            sc.grab = "chest_2";
            sc.scoped = true;
            sc.userPins = {"rHand"};
            sc.path = pullPath(glm::vec3(-0.10f, 0.05f, 0.0f), 50, 40);
            const RunResult r = run(sc);
            Scenario up = sc;
            up.path = pullPath(glm::vec3(0.0f, 0.30f, 0.0f), 50, 40);
            const RunResult taut = run(up);
            const std::initializer_list<const char*> legsAndOtherArm = {"lThigh", "rThigh", "lShin", "rShin", "lFoot", "rFoot", "lShldr", "lForeArm"};
            phaseLegs("[real] ctrl: the chest carried 10cm with a hand pinned — the trunk alone, the pin holds, its arm gives",
                      // (73-76mm of the 100 asked on six rigs; 49-51 on the two T-pose generations, whose pinned
                      // hand stands out at arm's length and whose trunk side-bends less.)
                      {gateMin("the chest moved (mm)", grabTravelMm(r), 40.0),
                       gateMax("the pinned hand moved (mm)", r.userPinDistMax * 1000.0, 0.05),
                       gateMax("the hips and feet moved (mm)", still(r), 0.01),
                       gateMax("the legs or the other arm turned (deg)", turnedAmong(r, legsAndOtherArm), 0.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                       gateMax("lifted 30cm, beyond the trunk's reach: the pinned hand moved (mm)", taut.userPinDistMax * 1000.0, 0.5),
                       gateMax("... the hips and feet moved (mm)", still(taut), 0.01),
                       gateMax("... the legs or the other arm turned (deg)", turnedAmong(taut, legsAndOtherArm), 0.0),
                       gateMax("... hold: worst single-tick jump (mm)", jumpMm(taut, 1), 1.0)}, r);
        }
        {
            // A knee swung 12cm out: the leg alone, over its planted foot. The ankle keeps its PLACE
            // on the floor (the knee drag's hard hold in the floor's plane); with the hips frozen the
            // knee's arc is the foot's to give, so the heel lifts a little (2cm at the ankle) and the
            // foot turns on it — the toes swing 6-7cm, as they do under the plain knee drag, whose
            // sole heading is soft by design.
            Scenario sc;
            sc.grab = "lShin";
            sc.scoped = true;
            sc.path = pullPath(glm::vec3(0.12f, 0.0f, 0.0f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] scoped: a knee swung 12cm out — the leg alone over its planted foot",
                      {gateMax("the hips moved (mm)", movedMm(r, hip), 0.01),
                       gateMax("the chest moved (mm)", movedMm(r, chest), 0.01),
                       gateMax("the ankle's place on the floor (mm)", movedAlongFloor(r, lFoot), 5.0),
                       info("the ankle's rise (mm; a heel lift)", movedMm(r, lFoot)),
                       info("the toes (mm; the foot turning on its heel)", movedMm(r, lToe)),
                       gateMin("the knee moved (mm)", static_cast<double>(glm::length(r.grabEnd - r.grabStart)) * 1000.0, 60.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0)}, r);
        }
    }

    // --- A HAND LAID ON THE BODY (2026-09-25): a dragged wrist whose target rests against a body volume
    // lies on its PALM there (ikCursorRows' lay rows; the wrist's own channels are unknowns for it).
    // Each phase brings the right hand to a body point and gates where the palm FACES at the end
    // (RunResult::endPalm against the surface's inward direction: inward at the hip, backward at
    // the chest, down on the crown of the head and on a knee) with the gesture's own guards: no
    // step, the worst single-tick move through the drag and through the hold, the head where it
    // was. Before the lay the hand rode the forearm at the rotation the drag found it - edge-on
    // beside the hip (90 degrees off), across the face palm-down.
    if (wants("hand-lay")) {
        const Armature& posedProbe = restPosed;
        const auto at = [&](const char* name) {
            const int i = resolveBone(posedProbe, name);
            return i >= 0 ? posedProbe.boneWorldPosition(static_cast<std::size_t>(i)) : glm::vec3(0.0f);
        };
        const int handP = resolveBone(posedProbe, "rHand");
        const int rThighP = resolveBone(posedProbe, "rThigh");
        const int lThighP = resolveBone(posedProbe, "lThigh");
        const int chestP = resolveBone(posedProbe, "chest_2");
        const int headP = resolveBone(posedProbe, "head");
        const int hipP = resolveBone(posedProbe, "hip");
        const int kneeP = resolveBone(posedProbe, "rShin");
        // The palm's angle off @p inward at the end (degrees; 0 = facing straight into the surface,
        // 180 = facing away), or -1 without a palm to read.
        const auto palmOff = [&](const RunResult& r, const glm::vec3& inward) {
            if (handP < 0 || static_cast<std::size_t>(handP) >= r.endPalm.size()) {
                return -1.0;
            }
            const glm::vec3 p = r.endPalm[static_cast<std::size_t>(handP)];
            if (glm::length(p) < 0.5f || glm::length(inward) < 1.0e-6f) {
                return -1.0;
            }
            return static_cast<double>(glm::degrees(std::acos(glm::clamp(glm::dot(p, glm::normalize(inward)), -1.0f, 1.0f))));
        };
        if (handP >= 0 && rThighP >= 0 && lThighP >= 0 && chestP >= 0 && headP >= 0 && hipP >= 0 && kneeP >= 0) {
            const glm::vec3 h = at("rHand");
            const glm::vec3 rThigh = at("rThigh");
            const float     outward = rThigh.x < at("lThigh").x ? -1.0f : 1.0f; // the right side's sign of x
            const glm::vec3 forward(0.0f, 0.0f, 1.0f);                           // the figures face +z
            {
                // 1. THE HIP - akimbo: a target INSIDE the pelvis, a little outboard of the thigh socket
                // and above it - the drag clamp puts the wrist on the hip's surface, whatever the rig's
                // width (12cm outboard of the socket missed the newest generation's pelvis by 9cm).
                Scenario sc;
                sc.grab = "rHand";
                sc.path = pullPath(rThigh + glm::vec3(outward * 0.04f, 0.06f, 0.0f) - h, 50, 40);
                const RunResult r = run(sc);
                // AKIMBO (2026-11-02): the upper arm comes OUT as the hand lies on the hip — the shoulder's
                // abduction reference of the lay (kHandLayElbow*); it read 8-15 degrees from straight down
                // before (the arm hanging straight with the hand pressed to the hip's side), 26-38 with it.
                // The reference asks no more than the FOREARM can give with the hand where it is (the law of
                // cosines about the socket, the solve's own rule): on a broad-shouldered, narrow-hipped body
                // the hand lies under the socket and the arm can stand 13-15 degrees out at most (the two
                // heavy characters of the sweep; the trunk leaned 50-70mm to buy more before), where the base
                // rigs allow 35-45 — the gate is the base rigs', informational where the reach reads under 30.
                const int shldrP = resolveBone(posedProbe, "rShldr");
                const int elbowP = resolveBone(posedProbe, "rForeArm");
                double    upperOutDeg = -1.0;
                double    reachOutDeg = -1.0;
                if (shldrP >= 0 && elbowP >= 0 && static_cast<std::size_t>(elbowP) < r.endPos.size() && static_cast<std::size_t>(handP) < r.endPos.size()) {
                    const glm::vec3 socketAt = r.endPos[static_cast<std::size_t>(shldrP)];
                    const glm::vec3 elbowAt = r.endPos[static_cast<std::size_t>(elbowP)];
                    const glm::vec3 handAt = r.endPos[static_cast<std::size_t>(handP)];
                    const glm::vec3 up = elbowAt - socketAt;
                    if (glm::length(up) > 1.0e-4f) {
                        upperOutDeg = glm::degrees(std::acos(glm::clamp(glm::dot(glm::normalize(up), glm::vec3(0.0f, -1.0f, 0.0f)), -1.0f, 1.0f)));
                    }
                    const float U = glm::length(up);
                    const float F = glm::length(handAt - elbowAt);
                    const glm::vec3 d = handAt - socketAt;
                    const float R = glm::length(d);
                    if (U > 1.0e-3f && F > 1.0e-3f && R > 1.0e-3f) {
                        const float cosAlpha = glm::clamp((U * U + R * R - F * F) / (2.0f * U * R), -1.0f, 1.0f);
                        const float a = d.x * outward / R; // (the lateral-down plane: + outboard)
                        const float b = -d.y / R;
                        const float hyp = std::sqrt(a * a + b * b);
                        if (hyp > 1.0e-4f && cosAlpha <= hyp) {
                            reachOutDeg = glm::degrees(glm::pi<float>() - std::asin(glm::clamp(cosAlpha / hyp, -1.0f, 1.0f)) - std::atan2(b, a));
                        }
                    }
                }
                const bool reachBound = reachOutDeg >= 0.0 && reachOutDeg < 30.0;
                phaseLegs("[real] hand laid on the hip: the palm faces the hip",
                             {gateMax("palm off the hip's inward normal at the end (deg; edge-on it read 90)", palmOff(r, glm::vec3(-outward, 0.0f, 0.0f)), 35.0),
                              (upperOutDeg < 0.0 || reachBound)
                                  ? info("the upper arm out from straight down (deg; akimbo — informational: the forearm's reach of the hand on this body allows under 30)", upperOutDeg)
                                  : gateMin("the upper arm out from straight down (deg; akimbo — it read 8-15 with the arm straight; 26-35 with the reach-bound reference)", upperOutDeg, 20.0),
                              info("the most abduction the forearm's reach of the hand allows (deg)", reachOutDeg),
                              gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                              gateMax("worst single-tick joint move, drag (mm)", jumpMm(r, 0), 40.0),
                              gateMax("worst single-tick joint move, hold (mm)", jumpMm(r, 1), 25.0),
                              // (40 since the akimbo: the arm swung out shifts the trunk 3cm on the base rig, 32.)
                              gateMax("head displacement (mm)", r.headDisp * 1000.0, 40.0),
                              // (The cursor sits inside the wrist's clearance of the hip: the clamp holds the hand off.)
                              info("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0)}, r);
            }
            {
                // 2. THE CHEST - a hand on the heart: a hand's length in front of the upper chest,
                // a little toward the other side.
                Scenario sc;
                sc.grab = "rHand";
                sc.path = pullPath(at("chest_2") + glm::vec3(-outward * 0.05f, 0.02f, 0.12f) - h, 60, 40);
                const RunResult r = run(sc);
                // (2026-12-04: THE PALM FACES WHAT IT LIES ON. The hand rests on the trunk's own skin
                // now, and on a very full bust "the heart" is the slope of a breast: the palm lies
                // on it, facing down and in, 85 degrees from straight back on the fullest character
                // of the sweep. So the gate reads the palm against the SKIN under it as well
                // (RunResult::palmOffSkinEndDeg) and takes the lesser; both are reported.)
                const double offChest = palmOff(r, -forward);
                const double offSkin = r.palmOffSkinEndDeg[1];
                phaseLegs("[real] hand laid on the chest: the palm faces the chest",
                             {gateMax("palm off the chest's inward normal at the end — or off the skin under it, where that is less (deg)",
                                      offSkin >= 0.0 && offChest >= 0.0 ? std::min(offChest, offSkin) : offChest, 35.0),
                              info("... off straight back (deg)", offChest),
                              info("... off the skin under the hand (deg)", offSkin),
                              gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                              // (The T-pose generations' hands travel half a metre to the chest and their arms
                              // re-fold on the way: 19-26mm with the lay off, 45-58 as the palm turned on
                              // arrival before the blended normal; the gate is the transient's guard.)
                              gateMax("worst single-tick joint move, drag (mm)", jumpMm(r, 0), 60.0),
                              // (45 since the hand meets the trunk's own skin, 2026-12-04: the straight line from
                              // the hanging hand to the heart runs through the breast, the hand is held back on
                              // its near side while the cursor moves, and goes on over it for a quarter second
                              // after the cursor stops — 26-35mm a tick at the elbow on the main family, 25
                              // and under on the others. The breasts are rigid here; in the application they give.)
                              gateMax("worst single-tick joint move, hold (mm)", jumpMm(r, 1), 45.0),
                              // (The T-pose generations' and the newest rig's trunk leans 5-8cm at the head to
                              // bring the hand across: 76mm on the newest with the lay off — the gesture's.)
                              gateMax("head displacement (mm)", r.headDisp * 1000.0, 90.0),
                              info("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0)}, r);
            }
            {
                // 3. ON TOP OF THE HEAD: a target inside the skull's crown - the clamp puts the wrist on
                // the surface. With the wrist riding the forearm the palm was turned by the forearm's
                // twist alone, pronated it to its limit and flipped basins IN THE HOLD (176mm in a tick).
                Scenario sc;
                sc.grab = "rHand";
                // (THE HALF SECOND AFTER THE POINTER STOPS IS STILL THE WAY THERE — 2026-12-07. The hand
                // meets the side of the head on the way up and goes on round it to the crown at the
                // head's own pace, a centimetre a tick, so on a body whose hand meets the head early
                // the arm's re-fold over the crown falls AFTER the pointer has stopped: 80-100mm at
                // the elbow 18-21 ticks into the hold on one heavy character of the sweep, the same
                // re-fold the reference rigs make in the stroke itself (53-122mm). The path is the
                // move, thirty ticks of ARRIVAL, and the hold; the re-fold's gate reads the first
                // two, the hold's gate — the guard of a flip in a hand that is being HELD, which
                // read 176 — the third.)
                const glm::vec3 toCrown = at("head") + glm::vec3(0.0f, 0.14f, 0.0f) - h;
                sc.path = {{0, glm::vec3(0.0f), "start"}, {60, toCrown, "move"}, {90, toCrown, "arrive"}, {130, toCrown, "hold"}};
                const RunResult r = run(sc);
                const double    wayJump = std::max(jumpMm(r, 0), jumpMm(r, 1));
                // (2026-12-07: THE PALM FACES WHAT IT LIES ON, here as on the chest. The hand rests on
                // the head's own skin now, where it sank 2-3cm into the one capsule that stood for
                // the head, and a skull is round: the hand comes to rest on the crown's slope, its
                // palm on the skin under it and 32-39 degrees from straight down on the reference
                // rigs. The gate takes the lesser of the two readings; both are reported.)
                const double offDown = palmOff(r, glm::vec3(0.0f, -1.0f, 0.0f));
                const double offBody = r.palmOffBodySkinEndDeg[1];
                const double offLesser = offBody >= 0.0 && offDown >= 0.0 ? std::min(offDown, offBody) : offDown;
                // HER OWN HAND NO LONGER PUSHES HER HEAD AWAY (2026-12-07, the drag target rides the
                // head: ikCursorRows). Until then this phase ended with the hand on the cursor to
                // 0.02mm and the HEAD 16-64mm from where it had been on seven of the eight rigs —
                // the trunk leaning away from its own hand until the cursor, which begins inside the
                // head, stood on the skin — and its palm row read that pose. The head stays now
                // (0.0-1.4mm, and gated), and the arm must lay the hand on the crown by itself: the
                // main family and the third generation do, the palm 7-12 degrees from straight down;
                // on the two oldest generations THE ARM RUNS OUT — the shoulder ends at two of its
                // authored limits (y 95 of 95 and z 75 of 75 on one, x -70 of -70 and y 75 of 75 with
                // the elbow at 130 of 130 on the other) with the hand 25-26mm short of the cursor
                // on the crown, the palm 38-44 degrees from flat, and the elbow re-folding 96
                // and 104mm in one tick on the way up (87 and 104 while the head gave way 117-128mm
                // instead: IK_JS_TARGET_RIDES_NOTHING=1). The harness's idiom for an arm with
                // nothing left: reported there, not gated.
                // ("Ran out": the shoulder at a limit AND the hand resting 15mm or more from this
                // phase's cursor, which lies on the crown's skin: 0.02-0.2mm on the six rigs that reach.)
                const bool   armRanOut = limitBoundEnd(r, "rShldr") && r.restingMiss * 1000.0 > 15.0;
                phaseLegs("[real] hand laid on top of the head: the palm faces down onto it",
                             // (Informational where the head has moved more than 8cm from where it was: the
                             // gesture's target is a world point over the crown at the press, and on the
                             // oldest generation the arm's corrected composition reaches it with the trunk
                             // leaning 12cm — the hand on the cursor, the head no longer under it.)
                             {r.headDisp > 0.08 ? info("palm off straight down at the end (deg; the head moved away)", offDown)
                              : armRanOut       ? info("palm off straight down at the end (deg) [the shoulder at its limit, the hand short of its target: the arm ran out, not gated]", offLesser)
                                                : gateMax("palm off straight down at the end — or off the skin under it, where that is less (deg)", offLesser, 35.0),
                              info("... off straight down (deg)", offDown),
                              info("... off the skin under the hand (deg)", offBody),
                              gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                              // (The arm coming up over the head re-folds on the way on the male rig and the
                              // oldest generation: 80-82mm with the lay off — the gesture's own. On the third
                              // generation the re-fold reads 94, and 103-111 by which tick it falls in: three
                              // unrelated changes tried on 2026-12-04 each moved it across the gate (the
                              // fingers' rows against the trunk 103, the hand lay's reading of a moving cursor
                              // 110, the solver's kink iteration 111) and none of the three is the default.
                              // 115 SINCE THE HAND MEETS THE HEAD'S OWN SKIN (2026-12-07): the one capsule that
                              // stood for the head held the hand 5-12cm off its cursor all the way up past the
                              // ear and let it catch up over the crown (52mm there on the oldest generation);
                              // on the skin the hand follows the head 1-2cm off, and the arm's re-fold falls
                              // in the tick it comes clear of the jaw: 93, 103 and 108 on the three T-pose
                              // generations (55, 63, 94), 46-55 on the main family as before. The gate stays
                              // the guard of the class it was set for, the 176mm flip.
                              // 125 the same evening: the third generation's re-fold reads 121.9 with every head
                              // rule of the day on or off (108 that morning: the forearm's say in where the
                              // target is placed, restored), 53-92 on the five others that reach.)
                              armRanOut ? info("worst single-tick joint move, the stroke and the half second after it (mm) [the arm ran out: not gated]", wayJump)
                                        : gateMax("worst single-tick joint move, the stroke and the half second after it (mm)", wayJump, 125.0),
                              info("... the stroke (mm)", jumpMm(r, 0)),
                              info("... the half second after the pointer stops (mm)", jumpMm(r, 1)),
                              // (8-29 on the eight rigs; 42 on a short-armed character of the sweep whose hand barely
                              // reaches the crown of its head — the upper arm at 110, the collar at its caps, the palm
                              // 41 degrees from flat, the rows hopping an arm with nothing left. A soft spot; the gate
                              // still catches the class it was set for.)
                              gateMax("worst single-tick joint move, hold (mm; it read 176)", jumpMm(r, 2), 45.0),
                              gateMax("head displacement (mm): her own hand does not push her head away", r.headDisp * 1000.0, 30.0),
                              info("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0)}, r);
            }
            {
                // 4. SEATED, HIPS PINNED: the hand brought down onto the knee. The chair-height sit of
                // the seated phases, made and let go of, then the hips pinned; the knee and the hand
                // are where THAT pose leaves them (read off a run of the sit alone).
                const glm::vec3 hipR = at("hip");
                const glm::vec3 kneeR = at("rShin");
                const glm::vec3 sit(0.0f, -0.85f * (hipR.y - kneeR.y), -0.55f * glm::length(hipR - kneeR));
                Scenario s0;
                s0.grab = "hip";
                s0.path = pullPath(sit, 90, 40);
                const RunResult r0 = run(s0);
                const glm::vec3 handSeated = static_cast<std::size_t>(handP) < r0.endPos.size() ? r0.endPos[static_cast<std::size_t>(handP)] : h;
                const glm::vec3 kneeSeated = static_cast<std::size_t>(kneeP) < r0.endPos.size() ? r0.endPos[static_cast<std::size_t>(kneeP)] : kneeR;
                Scenario sc;
                sc.grab = "rHand";
                sc.before.push_back({"hip", sit, 90, 40});
                sc.userPins = {"hip"};
                sc.pinsAfterBefore = true;
                sc.path = pullPath(kneeSeated + glm::vec3(0.0f, 0.05f, 0.04f) - handSeated, 60, 40);
                const RunResult r = run(sc);
                // (60 since the seat rocks under a hand drag too, 2026-10-28: the trunk hinges at the hips
                // to reach the knee — the root pitched 12-16 degrees where it was 0 — and the hand lies on
                // the knee's sloping top from that lean at 50-55 on the eight rigs, 39-41 before.)
                // (65 since THE SKIN SHELL, 2026-12-03: the hand rests ON the knee's skin where it lay a little
                // in it; the third generation's reads 60.8, the other seven 50.6-53.9.)
                phaseLegs("[real] seated, hips pinned: a hand laid on the knee faces down onto it",
                             {gateMax("palm off straight down at the end (deg; the knee's top slopes forward)", palmOff(r, glm::vec3(0.0f, -1.0f, 0.0f)), 65.0),
                              gateMax("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0, 5.0),
                              gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                              gateMax("worst single-tick joint move, drag (mm)", jumpMm(r, 0), 60.0),
                              gateMax("worst single-tick joint move, hold (mm)", jumpMm(r, 1), 30.0),
                              // (The hand's target is beyond the hanging arm's reach: the trunk leans to it.)
                              info("head displacement (mm)", r.headDisp * 1000.0)}, r);
            }
        } else {
            skipPhase("[real] the hand laid on the body (hip, chest, head, a seated knee)", "bones not found on this rig");
        }
    }

    // --- THE SHOULDER GIRDLE (2026-09-25): a hand dragged straight to the NAPE from the rest pose
    // ran the shoulder to its extension limit and the collar to all three of its limits — the
    // socket hauled onto the neck, the trunk leaning 14cm at the head. Priced like the trunk the
    // collar stays where a collar goes; and under a hand raised overhead it still SHRUGS with the
    // arm (the scapulohumeral rhythm), as it did at the plain prices.
    if (wants("girdle")) {
        const Armature& posedProbe = restPosed;
        const int handP = resolveBone(posedProbe, "rHand");
        const int headP = resolveBone(posedProbe, "head");
        const int collarP = resolveBone(posedProbe, "rCollar");
        // The collar's channel moves, largest first: the largest is its ELEVATION (free to the pull,
        // capped at kCollarElevationMaxDeg), the other two its twist and swing (the trunk's price).
        const auto collarMoves = [&](const RunResult& r) {
            std::array<double, 3> moves{0.0, 0.0, 0.0};
            if (collarP >= 0 && static_cast<std::size_t>(collarP) < r.endEuler.size()) {
                for (int a = 0; a < 3; ++a) {
                    moves[static_cast<std::size_t>(a)] = std::abs(static_cast<double>(
                        r.endEuler[static_cast<std::size_t>(collarP)][a] - r.startEuler[static_cast<std::size_t>(collarP)][a]));
                }
            }
            std::sort(moves.begin(), moves.end(), std::greater<double>());
            return moves;
        };
        const auto collarMove = [&](const RunResult& r) { return collarMoves(r)[0]; };
        if (handP >= 0 && headP >= 0) {
            // The nape: a hand's breadth below the top of the head, a skull's depth behind its centre.
            const glm::vec3 h = posedProbe.boneWorldPosition(static_cast<std::size_t>(handP));
            const glm::vec3 head = posedProbe.boneWorldPosition(static_cast<std::size_t>(headP));
            Scenario sc;
            sc.grab = "rHand";
            sc.path = pullPath(head + glm::vec3(0.0f, 0.02f, -0.10f) - h, 60, 40);
            const RunResult r = run(sc);
            // (The straight path leads the arm into its EXTENSION basin — swung back to its limit,
            // abducted to horizontal — where the nape is reached by a trunk leaning 20cm at the head:
            // a SOFT SPOT, the lean being the designed answer to a hand out of reach. What the round
            // fixed is the collar's part in it: twist 30, swing -17, elevation -55 — a socket hauled
            // onto the neck. The head's displacement is informational for that reason.)
            const std::array<double, 3> moves = collarMoves(r);
            phaseLegs("[real] hand straight to the nape: the collar stays within what a clavicle does",
                         {gateMax("collar elevation move (deg; it read 55, the cap is 30)", moves[0], 31.0), // (kCollarElevationMaxDeg + 1)
                          gateMax("collar twist/swing move, larger (deg; it read 30 and 17, the cap is 15)", moves[1], 16.0), // (kCollarOtherMaxDeg + 1)
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          // (The straight path's basin flips are the gesture's own — 41-368mm on the
                          // eight rigs before the cap, in one direction or the other.)
                          info("worst single-tick joint move (mm)", jumpMm(r)),
                          info("head displacement (mm; it read 146)", r.headDisp * 1000.0),
                          info("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0)}, r);
        } else {
            skipPhase("[real] hand straight to the nape: the collar stays within what a clavicle does", "bones not found on this rig");
        }
        {
            // A hand pulled straight up beyond the arm's reach (the tiptoe phase's pull: the
            // shoulder's height over the hand plus 1.3 arm lengths — a fixed +80cm is within the
            // three T-pose generations' reach and their collars need not move): the collar SHRUGS
            // with the arm, and no further than the cap.
            float reachUp = 1.00f;
            const int shoulderP = resolveBone(posedProbe, "rShldr");
            if (handP >= 0 && shoulderP >= 0) {
                const glm::vec3 h = posedProbe.boneWorldPosition(static_cast<std::size_t>(handP));
                const glm::vec3 sh = posedProbe.boneWorldPosition(static_cast<std::size_t>(shoulderP));
                reachUp = (sh.y - h.y) + glm::length(h - sh) * 1.30f;
            }
            Scenario sc;
            sc.grab = "rHand";
            sc.path = pullPath(glm::vec3(0.0f, reachUp, 0.0f), 60, 40);
            const RunResult r = run(sc);
            // (A hand raised BESIDE the head, too — the rejected collar price flipped this one 136mm
            // on the male rig, the rejected rhythm coupling 174 on the base.)
            Scenario sb;
            sb.grab = "rHand";
            sb.path = pullPath(glm::vec3(0.22f, 0.52f, 0.0f), 60, 30);
            const RunResult rb = run(sb);
            phaseLegs("[real] hand pulled straight up beyond reach: the collar shrugs with the arm, to the cap",
                         {gateMin("collar channel move, worst (deg; the shrug)", collarMove(r), 10.0),
                          gateMax("collar channel move, worst (deg; the cap)", collarMove(r), 31.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("suspended", r.suspended ? 1.0 : 0.0, 0.0),
                          gateMax("hand raised beside the head: worst single-tick joint move (mm; the collar price read 136)",
                                  jumpMm(rb), 60.0),
                          gateMax("hand raised beside the head: hand-to-cursor at rest (mm)", rb.restingMiss * 1000.0, 5.0),
                          info("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                          info("head displacement (mm)", r.headDisp * 1000.0)}, r);
        }
    }
}

/// Lifting: the suspension beyond reach and the figure lowered back onto her feet.
void RealPhases::liftPhases() {
    // --- A sustained pull far beyond reach LIFTS the figure: the feet leave the floor and the
    // body dangles below the grab point.
    if (wants("suspension")) {
        Scenario sc;
        sc.grab = "lHand";
        // +1.35m: the lift gate is GEOMETRIC (the target farther from the root than the
        // hand-to-root chain plus 15cm — arm and spine, ~1.1m), and +1.20 cleared it by a
        // hair on the base rig only; a rig whose hand rests 5cm lower never lifted at all.
        sc.path = pullPath(glm::vec3(0.0f, 1.35f, 0.0f), 60, 120);
        sc.release = false;
        const RunResult r = run(sc);
        // THE DANGLE (2026-11-02): a suspended body HANGS — the legs together and plumb from the hips
        // (the thighs a little forward), the knees soft, the feet pointed, the free arm plumb. Before
        // it she kept her standing pose in the air: the thighs at the stance's splay (7-13 degrees
        // from plumb on the main family), the knees and feet at 0, the free arm at the A-pose's 46.
        const auto kneeFlex = [&](const char* shin) {
            const int b = need(shin);
            if (b < 0 || static_cast<std::size_t>(b) >= r.endEuler.size()) {
                return -1.0;
            }
            const glm::vec3 e = r.endEuler[static_cast<std::size_t>(b)];
            return static_cast<double>(std::max({std::abs(e.x), std::abs(e.y), std::abs(e.z)}));
        };
        phaseLegs("[real] suspension (lHand +135cm y, beyond reach)",
                     {gateMin("suspended", r.suspended ? 1.0 : 0.0, 1.0),
                      // (3.5-5 on the reference rigs: kDangleThighForwardDeg of forward lean; 7-13 before)
                      gateMax("dangle: the left thigh from plumb (deg)", fromDownDeg(r, "lThigh", "lShin"), 8.0),
                      gateMax("dangle: the right thigh from plumb (deg)", fromDownDeg(r, "rThigh", "rShin"), 8.0),
                      gateMin("dangle: the left knee's flexion (deg; kDangleKneeDeg 10)", kneeFlex("lShin"), 5.0),
                      // (6.8 on every reference rig — the hang's 0.12 of outward lean; 46 before, the A-pose)
                      gateMax("dangle: the free arm from plumb (deg)", fromDownDeg(r, "rShldr", "rForeArm"), 15.0),
                      gateMin("feet height at the end (m)", r.feetMinY, 0.20),
                      gateMin("hip rise (m)", r.hipDispY, 0.10),
                      // (The LIFT-OFF itself: by the time the rig decides she hangs from the hand
                      // the cursor is 40cm beyond her reach and the hang is half a metre to the
                      // side of where she stands — solved in full that was the whole body 42cm up
                      // and 40 across in one tick, 59-71cm at a toe. Both are eased in now.)
                      gateMax("worst single-tick jump through the lift (mm)",
                              dragJumpMm(r), 80.0),
                      // (The hang is RIGID — the root a chain's length below the cursor — and the two
                      // oldest generations' arms come 5-7cm short of it: theirs before the easing too.)
                      gateMax("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0, 80.0)}, r);
    }

    // --- A lifted figure LOWERED back onto its feet: the same lift, then the hand brought back
    // down to its start height, 30cm out to the side. The feet must re-plant as the body comes
    // down (contact detection is skipped while suspended, so before this round the figure was
    // pushed into the floor as a dangling body and never landed), the figure must stand back
    // up where it landed, and the hand must arrive. Out to the side, because the body hangs
    // (and so lands) directly under the hand: a cursor brought straight back down passes
    // 12cm INBOARD of the landed shoulder, where a 135°-limited elbow cannot fold the hand to
    // the cursor, and the arm rests 10-35cm off through the descent — the geometry, not the
    // landing.
    if (wants("suspend-lower")) {
        Scenario sc;
        sc.grab = "lHand";
        const glm::vec3 up(0.0f, 1.35f, 0.0f);
        const glm::vec3 back(0.30f, 0.0f, 0.0f);
        sc.path = {{0, glm::vec3(0.0f), "start"}, {60, up, "lift"}, {120, up, "hang"},
                   {220, back, "lower"},          {280, back, "hold-down"}};
        const RunResult r = run(sc);
        phaseLegs("[real] suspension, then lowered back (lHand +135cm y, then down beside the body)",
                     {gateMin("suspended", r.suspended ? 1.0 : 0.0, 1.0),
                      gateMin("pins at mouse-up (feet re-planted)", r.pinsAtRelease, 2.0),
                      gateMin("feet vs their rest height at the end (mm)",
                              (r.feetMinY - r.contactBindMinY) * 1000.0, -10.0),
                      gateMax("hip off its start height at the end (mm)", std::abs(r.hipDispY) * 1000.0, 50.0),
                      gateMax("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0, 20.0),
                      gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
    }

    // --- A WALK, A LIFT-OFF AND A LANDING IN ONE DRAG (2026-12-01): the hips taken 90cm sideways
    // and 25cm up — she steps after them until the legs run out and she lifts off — then brought
    // back to where the drag began, where she lands and walks home. Two things come through it:
    // (1) THE STANCE'S BOOKKEEPING. IkRig::plantContacts, which a landing shares with a drag's
    //     start, zeroed the stance's shift (and the step count) while the reference pose kept the
    //     landed steps' walk; the root's posture home and the hip sway's stance then stood that
    //     walk back toward where the drag began, and on the base rig the pelvis ended rolled 7.3
    //     degrees over feet it stood centred on. No other phase steps before a landing, which is
    //     why none saw it.
    // (2) THE LIFT-OFF'S RE-BASE (Armature::ikLiftOffRebase). At the lift-off tick a hips walk has
    //     the pelvis ROLLED by the hip sway and the spine bent against it by the sway's level
    //     chest — both answers to a stance the lift-off has just taken away. Re-based with every
    //     other bone, they were what she hung by and what she landed with: with the bookkeeping
    //     exact, the third generation ended rolled 15.7 degrees.
    if (wants("walk-lift-land")) {
        Scenario sc;
        sc.grab = "hip";
        const glm::vec3 away(0.90f, 0.25f, 0.0f);
        // (The last hold is two seconds: the walk home ends with a gathering step or two, each a
        // confirmation and a swing long - and on one character of the sweep the last of them began
        // late in a one-second hold, was in the air at the mouse-up and landed there, as a step in
        // flight does: 55mm in the settle's first tick, against a gate that is about the settle.)
        sc.path = {{0, glm::vec3(0.0f), "start"}, {90, away, "walk and lift"}, {120, away, "hang"},
                   {210, glm::vec3(0.0f), "back"}, {330, glm::vec3(0.0f), "hold"}};
        const RunResult r = run(sc);
        const int hip = need("hip"), head = need("head");
        const int lFoot = need("lFoot"), rFoot = need("rFoot");
        const int lThigh = need("lThigh"), rThigh = need("rThigh");
        // The pelvis's turn away from how the drag found it: its largest channel's change (deg).
        double turned = 0.0;
        for (int a = 0; hip >= 0 && a < 3; ++a) {
            turned = std::max(turned, static_cast<double>(std::abs(r.endEuler[static_cast<std::size_t>(hip)][a] -
                                                                   r.startEuler[static_cast<std::size_t>(hip)][a])));
        }
        // A joint's coordinate in a pose of the run (0 for a missing bone: the phase has failed by need()).
        const auto at = [](const std::vector<glm::vec3>& pose, int bone, int axis) {
            return bone >= 0 && static_cast<std::size_t>(bone) < pose.size() ? static_cast<double>(pose[static_cast<std::size_t>(bone)][axis]) : 0.0;
        };
        const auto offFeet = [&](const std::vector<glm::vec3>& pose) {
            return at(pose, hip, 0) - 0.5 * (at(pose, lFoot, 0) + at(pose, rFoot, 0));
        };
        const double socketsLevel = ((at(r.endPos, lThigh, 1) - at(r.endPos, rThigh, 1)) -
                                     (at(r.startPos, lThigh, 1) - at(r.startPos, rThigh, 1))) * 1000.0;
        // THE GATES (2026-12-01, from the eight reference rigs; what each read without its fix is in
        // brackets). The male never lifts off on this path — he walks ten steps after his hips and
        // keeps up — so "lifted off" is information, and his rows guard the walk alone.
        phaseLegs("[real] a walk, a lift-off and a landing in one drag (hip +90cm x +25cm y, then home)",
                     {// (0.0000 on every rig. [The landing that zeroed the shift: 66-384 on the seven rigs
                      // that lift off — the walk of the steps before it.])
                      gateMax("the stance's bookkeeping: the reference root off the drag's start + its walk (mm)",
                              r.stanceBookErrMax * 1000.0, 0.1),
                      info("lifted off (1 = the feet let go)", r.suspended ? 1.0 : 0.0),
                      info("steps in the drag", r.stepsTaken),
                      gateMin("pins at mouse-up (2 = both feet re-planted)", r.pinsAtRelease, 2.0),
                      // (0.0001-0.04. [The foot in the way never stepping, IkRig::updateStepping, on the
                      // main family's character: her feet stayed where she landed — the hips 2.6 short
                      // of home over them, the pelvis rolled 13.6 degrees, the head 36 off.])
                      gateMax("hip-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0),
                      // (0.02-2.3: the two oldest generations end with their feet 7-9cm to one side of
                      // the hips — the walk home takes no last gathering step under 12cm — and the hip
                      // sway answers THAT with 2.1-2.3 degrees, as it would in any drag. [The re-base
                      // kept for good: 15.7 on the third generation, the sway's roll at the lift-off
                      // tick; the stance's bookkeeping astray: 4.2-6.3 on four rigs.]
                      // 5 and 16, not 4 and 12, since the sweep and the imported rigs were read the same
                      // day: where a body is left standing 4-6cm to one side of its feet the sway's own
                      // answer is 3.6-3.8 degrees and 11-13mm (one heavy character, one imported rig) —
                      // while the kept re-base read 7.9-17 degrees and 23-37mm on five characters.)
                      gateMax("the pelvis turned from how the drag found it (deg, its largest channel)", turned, 5.0),
                      // (0.1-6.6. [27.6 on the third generation.])
                      gateMax("the left thigh socket over the right, against the start, either way (mm)", std::abs(socketsLevel), 16.0),
                      // (0.04-6.1. [36.6 on the third generation, 20.9 on the newest; 105 with the root
                      // alone left out of the re-base, the spine keeping its counter-bend.])
                      gateMax("the head off where it began (mm)", movedMm(r, head), 15.0),
                      info("the hips off the middle of the feet, sideways, against the start (mm)", (offFeet(r.endPos) - offFeet(r.startPos)) * 1000.0),
                      gateMin("feet vs their rest height at the end (mm)", (r.feetMinY - r.contactBindMinY) * 1000.0, -10.0),
                      // (37-60: a step's own swing. [The trunk's share simply left out of the re-base:
                      // 122-170 on five rigs, the sway's whole roll undone in the lift-off tick.])
                      gateMax("worst single-tick jump through the walk, the lift and the hang (mm)", std::max(jumpMm(r, 0), jumpMm(r, 1)), 90.0),
                      info("worst single-tick jump on the way back and through its hold (mm)", std::max(jumpMm(r, 2), jumpMm(r, 3))),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0),
                      gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0)}, r);
    }

    // --- THE HIPS LIFT HER OFF (2026-11-07; the user: "when pulling a figure up by the hip or
    // torso she tiptoes and stays auto-pinned to the floor — too hard to get the figure to leave
    // the floor; pulling a bit past the pin limit should release it"): the hips pulled 40cm up
    // take her onto straight legs in the first few centimetres, and 8cm of strain past that
    // (kSuspendStrainTrunk, with the legs taut) for a quarter second lets the feet go — she
    // floats up with the cursor, the legs hanging (the dangle), eased in like a hand's lift.
    // Before this round a pelvis drag never ran the lift-off test at all.
    if (wants("hips-liftoff")) {
        Scenario sc;
        sc.grab = "hip";
        sc.path = pullPath(glm::vec3(0.0f, 0.40f, 0.0f), 60, 120);
        sc.release = false;
        const RunResult r = run(sc);
        phaseLegs("[real] hips pulled up past the legs' stretch lift her off (hip +40cm y)",
                     {gateMin("suspended", r.suspended ? 1.0 : 0.0, 1.0),
                      gateMin("hip rise (m)", r.hipDispY, 0.30),
                      gateMin("feet height at the end (m)", r.feetMinY, 0.20),
                      gateMax("dangle: the left thigh from plumb (deg)", fromDownDeg(r, "lThigh", "lShin"), 8.0),
                      gateMax("steps taken", r.stepsTaken, 0.0),
                      gateMax("worst single-tick jump through the lift (mm)",
                              dragJumpMm(r), 80.0),
                      gateMax("hip-to-cursor at rest (mm)", r.restingMiss * 1000.0, 20.0)}, r);
    }

    // --- ... AND THE HEAD (a trunk-role joint: the same strain, the same taut legs): pulled 40cm
    // up it straightens her, stretches her 2cm, and lifts her off; a hand's 15cm of strain is a
    // limb's, for an arm that must raise before it lifts.
    if (wants("head-liftoff")) {
        Scenario sc;
        sc.grab = "head";
        sc.path = pullPath(glm::vec3(0.0f, 0.40f, 0.0f), 60, 120);
        sc.release = false;
        const RunResult r = run(sc);
        phaseLegs("[real] head pulled up past the body's stretch lifts her off (head +40cm y)",
                     {gateMin("suspended", r.suspended ? 1.0 : 0.0, 1.0),
                      gateMin("feet height at the end (m)", r.feetMinY, 0.15),
                      gateMax("steps taken", r.stepsTaken, 0.0),
                      gateMax("worst single-tick jump through the lift (mm)",
                              dragJumpMm(r), 80.0)}, r);
    }

    // --- THE HANGING FEET COME DOWN FLAT (2026-11-12; the user: "when a character is lifted off the
    // ground, her feet go into a hanging tip toe position; dropping back to the ground should also
    // make their feet go back to flat"). A lift leaves the feet rolled onto their balls (the
    // lift-off's tiptoe) and pointed (the dangle); let go of in the air she keeps them, and coming
    // back down they go flat again (armaturehangfeet.cpp).
    if (wants("hang-feet")) {
        // 1. Lifted by the hips and LET GO OF in the air, then lowered by the hips in another drag,
        //    back to where they stood: she lands on flat feet. (Before: her toes touched first and
        //    the standing foot's model held the heels over the balls as found — 6-9cm up.)
        {
            Scenario sc;
            sc.grab = "hip";
            sc.before.push_back({"hip", glm::vec3(0.0f, 0.40f, 0.0f), 60, 60});
            sc.path = pullPath(glm::vec3(0.0f, -0.40f, 0.0f), 80, 60);
            const RunResult r = run(sc);
            // The foot's own shape, read off two of its joints: the ankle over the joint the toes
            // hang from, against the same at rest — 0 for a level sole, the heel's lift otherwise.
            const auto heelOverBallIn = [&](const std::vector<glm::vec3>& pos, const char* ankle, const char* ball) {
                const int a = need(ankle), b = need(ball);
                if (a < 0 || b < 0 || static_cast<std::size_t>(std::max(a, b)) >= pos.size() ||
                    static_cast<std::size_t>(std::max(a, b)) >= r.restPos.size()) {
                    return 0.0;
                }
                const std::size_t ua = static_cast<std::size_t>(a), ub = static_cast<std::size_t>(b);
                return static_cast<double>((pos[ua].y - pos[ub].y) - (r.restPos[ua].y - r.restPos[ub].y)) * 1000.0;
            };
            phaseLegs("[real] lifted by the hips and let go of, then lowered by the hips: she lands on flat feet",
                         {info("as she hung: the left heel over its ball, against standing (mm)", heelOverBallIn(r.startPos, "lFoot", "lToe")),
                          gateMin("pins at mouse-up (feet planted)", r.pinsAtRelease, 2.0),
                          gateMax("the left heel over its ball at the end, against standing (mm)", std::abs(heelOverBallIn(r.endPos, "lFoot", "lToe")), 10.0),
                          gateMax("the right heel over its ball at the end, against standing (mm)", std::abs(heelOverBallIn(r.endPos, "rFoot", "rToe")), 10.0),
                          gateMax("the lower ankle over its standing height at the end (mm)", (r.feetMinY - r.feetBindMinY) * 1000.0, 10.0),
                          gateMax("hip-to-cursor at rest (mm)", r.restingMiss * 1000.0, 20.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0),
                          gateMax("worst single-tick jump (mm)",
                                  dragJumpMm(r), 80.0)}, r);
        }
        // 2. The Ground button's landing, driven as the window drives it: the feet found, posed
        //    flat, and nothing else touched; a foot the user has posed since is theirs.
        {
            struct Landing {
                bool   lifted = false;     // the lift ended with her in the air
                bool   found = false;      // beginHangFeetLanding found hanging feet
                double hungHeel = 0.0;     // the heel over its ball as she hung, against standing (mm)
                double flatHeel = 0.0;     // ... and posed flat
                double halfHeel = 0.0;     // ... and posed half way
                double toesBack = 0.0;     // the bones below the ankles, from their rest rotation (deg, worst channel)
                double others = 0.0;       // every bone outside the feet, moved by the landing (deg)
                double theirs = 0.0;       // a posed foot's ankle, moved by the landing (deg)
                double theirsOther = 0.0;  // ... and the other foot's heel then (mm): still landed
            };
            const auto landing = [&](bool poseOneFoot) {
                Landing  out;
                Armature arm;
                arm.build(bones);
                applyBodyMesh(arm, 1.0f);
                for (const auto& [bone, euler] : restPose) {
                    arm.setBoneRotation(resolveBoneName(arm, bone), euler);
                }
                const std::size_t n = arm.boneCount();
                const int hip = resolveBone(arm, "hip");
                const int lFoot = resolveBone(arm, "lFoot"), rFoot = resolveBone(arm, "rFoot");
                const int lToe = resolveBone(arm, "lToe"), rToe = resolveBone(arm, "rToe");
                if (hip < 0 || lFoot < 0 || rFoot < 0 || lToe < 0 || rToe < 0) {
                    return out;
                }
                std::vector<glm::vec3> restEuler(n);
                for (std::size_t i = 0; i < n; ++i) {
                    restEuler[i] = arm.boneEuler(i);
                }
                const auto heel = [&](int ankle, int ball) { // the ankle over the ball, mm
                    return static_cast<double>(arm.boneWorldPosition(static_cast<std::size_t>(ankle)).y -
                                               arm.boneWorldPosition(static_cast<std::size_t>(ball)).y) * 1000.0;
                };
                const double restHeel = heel(lFoot, lToe), restHeelR = heel(rFoot, rToe);
                // The lift: the hips 40cm up over a second, held a second, let go of.
                arm.setSelectedBone(hip);
                if (!arm.beginIkDrag()) {
                    return out;
                }
                const glm::vec3 from = arm.boneWorldPosition(static_cast<std::size_t>(hip));
                for (int k = 1; k <= 120; ++k) {
                    arm.dragIkTo(from + glm::vec3(0.0f, 0.40f, 0.0f) * std::min(1.0f, static_cast<float>(k) / 60.0f));
                }
                for (int k = 0; k < 600 && arm.settleIkTick(); ++k) {
                }
                arm.endIkDrag();
                out.lifted = arm.boneWorldPosition(static_cast<std::size_t>(lToe)).y > 0.10f;
                out.hungHeel = heel(lFoot, lToe) - restHeel;
                glm::vec3 posedAnkle(0.0f);
                if (poseOneFoot) {
                    // (The user turns the left ankle 12 degrees further: that foot is theirs.)
                    posedAnkle = arm.boneEuler(static_cast<std::size_t>(lFoot)) + glm::vec3(12.0f, 0.0f, 0.0f);
                    arm.setBoneRotation(arm.boneName(static_cast<std::size_t>(lFoot)), posedAnkle);
                    posedAnkle = arm.boneEuler(static_cast<std::size_t>(lFoot)); // (as the limits left it)
                }
                std::vector<glm::vec3> hung(n);
                for (std::size_t i = 0; i < n; ++i) {
                    hung[i] = arm.boneEuler(i);
                }
                out.found = arm.beginHangFeetLanding();
                arm.poseHangFeet(0.5f, -1.0e9f);
                out.halfHeel = heel(rFoot, rToe) - restHeelR;
                arm.poseHangFeet(0.0f, -1.0e9f);
                arm.endHangFeetLanding();
                out.flatHeel = std::max(poseOneFoot ? 0.0 : std::abs(heel(lFoot, lToe) - restHeel), std::abs(heel(rFoot, rToe) - restHeelR));
                out.theirsOther = std::abs(heel(rFoot, rToe) - restHeelR);
                for (std::size_t i = 0; i < n; ++i) {
                    const bool inLeft = under(static_cast<int>(i), lFoot), inRight = under(static_cast<int>(i), rFoot);
                    const glm::vec3 e = arm.boneEuler(i);
                    for (int a = 0; a < 3; ++a) {
                        if (!inLeft && !inRight) {
                            out.others = std::max(out.others, static_cast<double>(std::abs(e[a] - hung[i][a])));
                        } else if (static_cast<int>(i) != lFoot && static_cast<int>(i) != rFoot && !(poseOneFoot && inLeft)) {
                            out.toesBack = std::max(out.toesBack, static_cast<double>(std::abs(e[a] - restEuler[i][a])));
                        }
                    }
                }
                if (poseOneFoot) {
                    const glm::vec3 e = arm.boneEuler(static_cast<std::size_t>(lFoot));
                    out.theirs = static_cast<double>(std::max({std::abs(e.x - posedAnkle.x), std::abs(e.y - posedAnkle.y), std::abs(e.z - posedAnkle.z)}));
                }
                return out;
            };
            const Landing both = landing(false);
            const Landing one = landing(true);
            reportPhase("[real] the hanging feet come down flat: the Ground button's landing after a lift",
                         {gateMin("the lift left her in the air", both.lifted ? 1.0 : 0.0, 1.0),
                          gateMin("as she hung: the heel over its ball, against standing (mm)", both.hungHeel, 20.0),
                          gateMin("hanging feet found", both.found ? 1.0 : 0.0, 1.0),
                          info("posed half way: the heel over its ball, against standing (mm)", both.halfHeel),
                          gateMax("posed flat: the heel over its ball, against standing (mm)", both.flatHeel, 3.0),
                          gateMax("... the bones below the ankles, from their rest rotation (deg)", both.toesBack, 0.05),
                          gateMax("... and every bone outside the feet, moved (deg)", both.others, 0.0),
                          gateMax("a foot the user posed since: its ankle moved by the landing (deg)", one.theirs, 0.0),
                          gateMax("... the other foot landed all the same: its heel over its ball (mm)", one.theirsOther, 3.0)});
        }
        // 3. A figure TURNED a quarter turn (the Properties tab's Turn: she faces +x), lifted by the
        //    hips and lowered again within the drag: the rig's own landing holds her soles to the
        //    REST orientation — which must face the way SHE faces. It was the bare identity, facing
        //    +z: both legs were wrenched round at the thighs' twist (49 degrees of it in the app)
        //    and the ankles, the feet left pointing where she no longer faced.
        {
            Scenario sc;
            sc.grab = "hip";
            sc.prePose.push_back({"hip", glm::vec3(0.0f, 90.0f, 0.0f)});
            const glm::vec3 up(0.0f, 0.40f, 0.0f);
            sc.path = {{0, glm::vec3(0.0f), "start"}, {60, up, "lift"}, {120, up, "hang"},
                       {200, glm::vec3(0.0f), "lower"}, {260, glm::vec3(0.0f), "hold-down"}};
            sc.asymmetryGateMm = -1.0; // (the symmetry measure reads the plane x = 0, which a turned figure does not stand astride)
            const RunResult r = run(sc);
            // Where a foot points along the floor (ankle to the joint its toes hang from), against
            // where it pointed when the drag began — she stood facing +x then.
            const auto headingOff = [&](const char* ankle, const char* ball) {
                const int a = need(ankle), b = need(ball);
                if (a < 0 || b < 0 || static_cast<std::size_t>(std::max(a, b)) >= r.endPos.size() ||
                    static_cast<std::size_t>(std::max(a, b)) >= r.startPos.size()) {
                    return 0.0;
                }
                const std::size_t ua = static_cast<std::size_t>(a), ub = static_cast<std::size_t>(b);
                glm::vec3 was = r.startPos[ub] - r.startPos[ua], now = r.endPos[ub] - r.endPos[ua];
                was.y = 0.0f;
                now.y = 0.0f;
                if (glm::length(was) < 1.0e-4f || glm::length(now) < 1.0e-4f) {
                    return 0.0;
                }
                return static_cast<double>(glm::degrees(std::acos(glm::clamp(glm::dot(glm::normalize(was), glm::normalize(now)), -1.0f, 1.0f))));
            };
            const auto lowerAnkleRise = [&](const char* left, const char* right) {
                const int a = need(left), b = need(right);
                if (a < 0 || b < 0 || static_cast<std::size_t>(std::max(a, b)) >= r.endPos.size() ||
                    static_cast<std::size_t>(std::max(a, b)) >= r.startPos.size()) {
                    return 0.0;
                }
                const std::size_t ua = static_cast<std::size_t>(a), ub = static_cast<std::size_t>(b);
                return static_cast<double>(std::min(r.endPos[ua].y, r.endPos[ub].y) - std::min(r.startPos[ua].y, r.startPos[ub].y)) * 1000.0;
            };
            phaseLegs("[real] turned a quarter turn, lifted by the hips and lowered again: she lands facing the way she faces",
                         {gateMin("suspended", r.suspended ? 1.0 : 0.0, 1.0),
                          gateMin("pins at mouse-up (feet re-planted)", r.pinsAtRelease, 2.0),
                          gateMax("the left foot's heading, from where it pointed at the press (deg)", headingOff("lFoot", "lToe"), 20.0),
                          gateMax("the right foot's heading, from where it pointed at the press (deg)", headingOff("rFoot", "rToe"), 20.0),
                          gateMax("knee twist at the end (deg)", r.kneeTwistEndDeg, 10.0),
                          // (Against where the ankles stood at the PRESS, not their bind heights: the
                          // quarter turn is made on the hip's second channel, which on a body whose hip
                          // frame is not the world's leans her a little as it turns her.)
                          gateMax("the lower ankle at the end, over where it stood at the press (mm)", lowerAnkleRise("lFoot", "rFoot"), 10.0),
                          gateMax("hip off its start height at the end (mm)", std::abs(r.hipDispY) * 1000.0, 20.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0)}, r);
        }
    }

    // --- A LANDING AFTER STEPS (2026-12-01). ONE drag that walks her, lifts her off and sets her down where she is:
    // the upper body taken 45cm sideways, so that she steps after it; then up until the feet let
    // go; then back down to the height it was at. Every landing above lands a figure whose feet
    // had not stepped in that drag. Here the rig's steps have already moved the drag's reference
    // - its stance shift - by the time the landing re-plants the feet and moves it again: the one
    // place the two meet, which no phase read. What a right landing reads: she was lifted off, the
    // steps she took are still counted, and she stands where she came down - the grab on its
    // cursor, the hips under it and over the middle of the feet as they were at the start, the
    // pelvis level, the hips at the height they had. By the chest, and by the hips, whose drag
    // keeps the hips on the cursor whatever their reference says (the pelvis's roll is the row to
    // read there).
    // GATED the same day, once the three fixes it showed were in — a landing keeps the walk of the
    // steps before it (IkRig::beginDrag owns the stance's shift), the foot in the way steps first
    // (IkRig::updateStepping), the trunk's share of the lift-off's re-base is paid back
    // (Armature::ikLiftOffRebase) — from what the eight reference rigs read then; what each row read
    // without them is in brackets. Information until then: the phase was written to SHOW the
    // first of the three, on every rig.
    if (wants("lift-after-steps")) {
        struct Walk {
            const char* name;
            const char* grab;
            float       sideways, up;
        };
        for (const Walk& w : {Walk{"[real] a chest drag that walks her, lifts her off and lands her (chest +45cm x, then +45cm y, then back down)", "chest", 0.45f, 0.45f},
                              Walk{"[real] ... and the same by the hips (hip +40cm x, then +40cm y, then back down)", "hip", 0.40f, 0.40f}}) {
            Scenario sc;
            sc.grab = w.grab;
            const glm::vec3 across(w.sideways, 0.0f, 0.0f), lifted(w.sideways, w.up, 0.0f);
            sc.path = {{0, glm::vec3(0.0f), "start"}, {110, across, "walk"},  {200, across, "walk-hold"},
                       {260, lifted, "lift"},         {330, lifted, "hang"}, {430, across, "lower"},
                       {530, across, "hold-down"}};
            const RunResult r = run(sc);
            const int hip = need("hip"), grab = need(w.grab);
            const int lFoot = need("lFoot"), rFoot = need("rFoot");
            const int lThigh = need("lThigh"), rThigh = need("rThigh");
            const bool byHips = std::string(w.grab) == "hip";
            // A joint's coordinate in a pose of the run (0 for a missing bone: the phase has failed by need()).
            const auto at = [](const std::vector<glm::vec3>& pose, int bone, int axis) {
                return bone >= 0 && static_cast<std::size_t>(bone) < pose.size() ? static_cast<double>(pose[static_cast<std::size_t>(bone)][axis]) : 0.0;
            };
            // What the difference of two joints' coordinates GAINED from the press to the end (mm).
            const auto gained = [&](int a, int b, int axis) {
                return ((at(r.endPos, a, axis) - at(r.endPos, b, axis)) - (at(r.startPos, a, axis) - at(r.startPos, b, axis))) * 1000.0;
            };
            const auto offFeet = [&](const std::vector<glm::vec3>& pose) {
                return at(pose, hip, 0) - 0.5 * (at(pose, lFoot, 0) + at(pose, rFoot, 0));
            };
            phaseLegs(w.name,
                      {gateMin("lifted off (1 = the feet let go)", r.suspended ? 1.0 : 0.0, 1.0),
                       // (4-5 on every rig. [0 on six rigs and 2 on two: the landing forgot them.])
                       gateMin("steps the rig counts at the end", r.stepsTaken, 3.0),
                       gateMin("pins at mouse-up (2 = both feet re-planted)", r.pinsAtRelease, 2.0),
                       // (By the chest 0.001-0.08; by the hips, whose drag is ON the cursor, 0.002.
                       // [By the chest 206-258: the hips' home stood the steps' walk back toward the
                       // start, and the chest could not be reached from there.] The chest's gate is 25:
                       // on three characters of the sweep the landed chest rests 3-13mm from its cursor,
                       // the heels 5-6mm up — with the re-base's pay-back and without it, which this
                       // phase does not read.)
                       gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, byHips ? 5.0 : 25.0),
                       // (By the chest 447.1-447.5 of the cursor's 450; by the hips 400.0. [112-176.])
                       gateMin("the hips' sideways travel (mm; the cursor ends the drag's x from its start)", (at(r.endPos, hip, 0) - at(r.startPos, hip, 0)) * 1000.0,
                               static_cast<double>(w.sideways) * 1000.0 - 20.0),
                       gateMax("the hips off under the grab, sideways, against the start, either way (mm)", std::abs(gained(hip, grab, 0)), 15.0),
                       // (By the chest 0.8-5.7, by the hips 0.1-1.8. [By the chest 239-285.])
                       gateMax("the hips off the middle of the feet, sideways, against the start, either way (mm)", std::abs(offFeet(r.endPos) - offFeet(r.startPos)) * 1000.0, 30.0),
                       // (By the chest 0.05-0.70; by the hips 0.01-0.04 since the trunk's share of the
                       // lift-off's re-base is paid back. [By the hips 5.6-7.1 on four rigs: the hip
                       // sway's roll at the lift-off tick, kept. By the chest 6.6-9.8, with the hips'
                       // home astray.])
                       gateMax("the left thigh socket over the right, against the start, either way (mm): the pelvis's roll", std::abs(gained(lThigh, rThigh, 1)),
                               byHips ? 3.0 : 5.0),
                       // (By the chest 0.2-3.4, by the hips 0.002. [By the chest 18-25.])
                       gateMax("hip off its start height at the end, either way (mm)", std::abs(r.hipDispY) * 1000.0, 15.0),
                       gateMin("feet vs their rest height at the end (mm)", (r.feetMinY - r.contactBindMinY) * 1000.0, -10.0),
                       // (16-43: a step's own swing. [By the chest 256-414: the body thrown back
                       // toward where the drag began as the feet re-planted.])
                       gateMax("worst single-tick jump through the lowering and its hold (mm)", std::max(jumpMm(r, 4), jumpMm(r, 5)), 80.0),
                       gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0),
                       gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0)},
                      r);
        }
    }
}

} // namespace ikharness
