// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file realphases_trunk.cpp
 * @brief Real-figure phases (RealPhases, realphases_detail.h): the trunk (reaching down, the lifted foot, limb grabs, the crouching lean, posed starts, the seat, the bow, the head kept up, the trunk follow).
 *        The blocks are verbatim the text that set their gates; realphases.cpp has the map of
 *        the families and the helpers they call.
 */

#include "realphases_detail.h"

using namespace pose;

namespace ikharness {

/// The trunk: reaching down, a lifted foot kept, a limb grabbed by its body, a crouching lean, a posed start, the seat, the bow, the head kept up, the trunk follow.
void RealPhases::trunkPhases() {
    // --- REACHING DOWN with a HAND (the reach hinge in Armature::ikTrunkPolicy, 2026-09-25): the
    // trunk folds at the hips as the hand goes down — a bow over softened knees to the knee, the
    // toe-touch's fold to the floor — where before the body was a squat with the trunk bolt
    // upright and the gaze level: a hand's push down yielded the hips exactly as a chest's, and the
    // pelvis never pitched. The fold is a REFERENCE (kReachFoldPerMetre of the hand's downward
    // travel), so a hand brought back up brings her back up exactly.
    if (wants("reach-down")) {
        const int hipRd = resolveBone(probe, "hip");
        const int headRd = resolveBone(probe, "head");
        const int lShinRd = resolveBone(probe, "lShin");
        const int rShinRd = resolveBone(probe, "rShin");
        // The reaches are sized by the ARM (2026-09-25): the base rig's shoulder-to-hand length is
        // 0.516m, and a character whose arm is 8% shorter reaches 8% less — with the targets fixed in
        // centimetres three small characters' floor reach rested 7-25mm short once the collar was boxed
        // to a clavicle's motion (its 55-degree hoist had bought them the last centimetres).
        float armScale = 1.0f;
        {
            const int shoulderRd = resolveBone(probe, "rShldr");
            const int handRd = resolveBone(probe, "rHand");
            if (shoulderRd >= 0 && handRd >= 0) {
                armScale = glm::length(probe.boneWorldPosition(static_cast<std::size_t>(handRd)) -
                                       probe.boneWorldPosition(static_cast<std::size_t>(shoulderRd))) / 0.516f;
            }
        }
        const auto at = [&](const std::vector<glm::vec3>& pose, int bone) {
            return bone >= 0 && static_cast<std::size_t>(bone) < pose.size() ? pose[static_cast<std::size_t>(bone)] : glm::vec3(0.0f);
        };
        // The fold, sign-free across the rigs: how far the head stands AHEAD of the hips (the figure
        // faces +z) at the end, less what it stood at the start.
        const auto headAhead = [&](const RunResult& r) {
            return static_cast<double>((at(r.endPos, headRd).z - at(r.endPos, hipRd).z) -
                                       (at(r.startPos, headRd).z - at(r.startPos, hipRd).z)) * 1000.0;
        };
        // (The knee's fold read off its PITCH channel alone - not endBendDeg, the largest channel.)
        const auto kneePitch = [&](const RunResult& r, int shin) { return std::abs(endPitchDeg(r, shin)); };
        struct Reach {
            const char* name;
            glm::vec3   offset;
            double      aheadMin; // the head ahead of the hips, at least (mm)
            double      kneeMax;  // either knee's bend, at most (deg)
        };
        for (const Reach& rc : {Reach{"[real] a hand brought to the knee (rHand -30cm y): a bow over softened knees", glm::vec3(0.0f, -0.30f, -0.02f), 150.0, 70.0},
                                // (72cm, not 78: on two custom characters with shorter arms the deeper
                                // target lay 2cm under the floor, and the clamp read as a miss.)
                                Reach{"[real] a hand taken to the floor ahead (rHand -72cm y, +45cm z): a fold at the hips and the knees", glm::vec3(0.0f, -0.72f, 0.45f), 350.0, 80.0}}) {
            Scenario sc;
            sc.grab = "rHand";
            sc.path = pullPath(rc.offset * armScale, 70, 60);
            const RunResult r = run(sc);
            phaseLegs(rc.name,
                         // (Informational where the shoulder ends limit-bound: with the rotation order
                         // composed the format's way the third generation's shoulder reaches the floor
                         // ahead on its swing limit, 2cm short — the rig's range, not the fold's.)
                         {limitBoundEnd(r, "rShldr") ? info("hand-to-cursor at rest (mm; a shoulder limit-bound)", r.restingMiss * 1000.0)
                                                     : gateMax("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0, 3.0),
                          info("the arm's length over the base rig's (the reach is sized by it)", armScale),
                          gateMin("the head ahead of the hips, gained (mm): the fold", headAhead(r), rc.aheadMin),
                          info("the pelvis's pitch at the end (deg)", endPitchDeg(r, hipRd)),
                          info("left knee bend (deg)", kneePitch(r, lShinRd)),
                          info("right knee bend (deg)", kneePitch(r, rShinRd)),
                          gateMax("the deeper knee's bend (deg)", std::max(kneePitch(r, lShinRd), kneePitch(r, rShinRd)), rc.kneeMax),
                          info("gaze over the horizon at the end (deg)", r.gazeEndDeg),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("lifted off the floor (0 = no)", r.suspended ? 1.0 : 0.0, 0.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 5.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 80.0),
                          // (2.0 since the collar box, 2026-09-25: the hand resting against the collar's
                          // bound converges in small reversing steps — 1.3-1.5mm ACCUMULATED over the
                          // 60-tick hold on three large characters, 0.2-0.8 on the base rig, no step
                          // over 0.5mm; the old solver's tremble was 11mm a tick.)
                          gateMax("hold oscillation (mm)", holdOscMm(r), 2.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
        }
        {
            // ... and brought back up in the same drag: she stands as she stood.
            Scenario sc;
            sc.grab = "rHand";
            sc.path = {{0, glm::vec3(0.0f), "start"},
                       {70, glm::vec3(0.0f, -0.30f, -0.02f) * armScale, "down"},
                       {100, glm::vec3(0.0f, -0.30f, -0.02f) * armScale, "hold"},
                       {170, glm::vec3(0.0f), "up"},
                       {230, glm::vec3(0.0f), "hold"}};
            const RunResult r = run(sc);
            double jump = 0.0;
            for (const PhaseStats& ph : r.phases) {
                jump = std::max(jump, ph.maxJump);
            }
            phaseLegs("[real] a hand brought to the knee and back up (rHand -30cm y, then home)",
                         {gateMax("the head off where it began (mm)", static_cast<double>(glm::length(at(r.endPos, headRd) - at(r.startPos, headRd))) * 1000.0, 3.0),
                          gateMax("hip displacement (mm)", r.hipDisp * 1000.0, 3.0),
                          gateMax("the pelvis's pitch at the end (deg)", std::abs(endPitchDeg(r, hipRd)), 0.5),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jump * 1000.0, 80.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
        }
    }

    // --- A foot the user LIFTED stays lifted. The contact band is 15cm deep and the ground healing
    // reaches 12, so a foot raised 5-10cm by one drag (a step being posed) was planted by the
    // NEXT drag of anything — a hand — and hauled back down to the floor.
    if (wants("lifted-foot")) {
        const int lFoot = need("lFoot");
        const int rFoot = need("rFoot");
        PreludeDrag lift;
        lift.grab = "lFoot";
        lift.offset = glm::vec3(0.0f, 0.10f, 0.10f);
        {
            Scenario sc;
            sc.grab = "rHand";
            sc.before = {lift};
            sc.path = pullPath(glm::vec3(0.05f, 0.0f, 0.10f), 40, 40);
            const RunResult r = run(sc);
            const auto at = [&](const std::vector<glm::vec3>& pose, int bone) {
                return bone >= 0 ? pose[static_cast<std::size_t>(bone)] : glm::vec3(0.0f);
            };
            phaseLegs("[real] a lifted foot stays lifted under a hand drag",
                         {gateMin("the lifted foot's height when the drag began (mm over its floor height)",
                                  static_cast<double>(at(r.startPos, lFoot).y - at(r.restPos, lFoot).y) * 1000.0, 80.0),
                          gateMax("the lifted foot moved (mm)",
                                  static_cast<double>(glm::length(at(r.endPos, lFoot) - at(r.startPos, lFoot))) * 1000.0, 5.0),
                          gateMax("the standing foot moved (mm)",
                                  static_cast<double>(glm::length(at(r.endPos, rFoot) - at(r.startPos, rFoot))) * 1000.0, 5.0),
                          gateMax("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0)}, r);
        }
        {
            // ... and comes DOWN when the body does: a crouch lands it as a contact.
            Scenario sc;
            sc.grab = "hip";
            sc.before = {lift};
            sc.path = pullPath(glm::vec3(0.0f, -0.25f, 0.0f), 60, 40);
            const RunResult r = run(sc);
            const double footOver =
                lFoot >= 0 ? static_cast<double>(r.endPos[static_cast<std::size_t>(lFoot)].y - r.restPos[static_cast<std::size_t>(lFoot)].y) * 1000.0
                           : 0.0;
            phaseLegs("[real] a lifted foot lands under a 25cm crouch",
                         {gateMax("hip-to-cursor at rest (mm)", r.restingMiss * 1000.0, 5.0),
                          gateMin("pins at mouse-up (both feet)", r.pinsAtRelease, 2.0),
                          gateMax("the landed ankle over its standing height (mm; a heel may be up)", footOver, 60.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 10.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 45.0)}, r);
        }
    }

    // --- A limb grabbed by its BODY: a click picks a bone by its flesh as readily as by its joint,
    // and what the user has hold of is the point under the cursor (Armature::setIkGrabPoint).
    // Before, the bone's JOINT was asked to the cursor — a mid-thigh click hauled the hip socket
    // (the pelvis, since it became a pelvis drag) a thigh's length down to the pointer. Now the
    // point follows and the nearest real joint of its rigid segment is what the solve drags.
    if (wants("limb-grab")) {
        const int hip = need("hip");
        const int lFoot = need("lFoot");
        const int lShldr = need("lShldr");
        const int lHand = need("lHand");
        {
            // High on the thigh, by the socket: the hips', by the cursor's own travel.
            Scenario sc;
            sc.grab = "lThigh";
            sc.grabShare = 0.15f;
            sc.path = pullPath(glm::vec3(0.08f, 0.0f, 0.0f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] thigh grabbed by the socket, 8cm sideways",
                         {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 1.0),
                          gateMin("the hips went along (mm)", movedMm(r, hip), 60.0),
                          gateMax("the hips went along (mm), no further", movedMm(r, hip), 100.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 30.0)}, r);
        }
        {
            // Mid-thigh, raised in a side view: the knee's drag, the point at the cursor's height
            // (the cursor is inside the point's sphere: the swing forward is the knee's answer).
            Scenario sc;
            sc.grab = "lThigh";
            sc.grabShare = 0.7f;
            sc.path = pullPath(glm::vec3(0.0f, 0.15f, 0.10f), 50, 40);
            const RunResult r = run(sc);
            const double rise = static_cast<double>(r.grabEnd.y - r.grabStart.y) * 1000.0;
            phaseLegs("[real] mid-thigh grabbed and raised 15cm",
                         {gateMin("the grabbed point rose (mm)", rise, 140.0),
                          // (170: the point rose 161 once the weight shift moved the socket the
                          // dilation is measured about; 150-158 before it.)
                          // (180 since the rotation order was composed the format's way, 2026-10-27: a
                          // thigh that truly abducts swings its knee further out, and the dilated knee
                          // target leaves the mid-thigh point 20mm over its cursor on the main family,
                          // 10 before — the dilation's own miss, the same gesture.)
                          gateMax("the grabbed point rose (mm), no further", rise, 180.0),
                          // (The weight shift: a knee drag that lifts the foot takes the hips over
                          // the standing foot — see the knee raise.)
                          gateMax("the weight over the standing foot: centre of mass outside its footprint (mm)",
                                  comOutsideFootMm(r, resolveBone(probe, "rFoot"), bones), 25.0),
                          info("the hips (mm)", movedMm(r, hip)),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 70.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.0)}, r);
        }
        {
            // Mid-thigh, swung 8cm outward: the knee over its planted foot.
            Scenario sc;
            sc.grab = "lThigh";
            sc.grabShare = 0.7f;
            sc.path = pullPath(glm::vec3(0.08f, 0.0f, 0.0f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] mid-thigh grabbed and swung 8cm out",
                         {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 20.0),
                          gateMax("the foot under it (mm)", movedMm(r, lFoot), 10.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 45.0)}, r);
        }
        {
            // The upper arm, raised beside the body: the elbow's drag — no shrug.
            Scenario sc;
            sc.grab = "lShldr";
            sc.grabShare = 0.6f;
            sc.path = pullPath(glm::vec3(0.0f, 0.15f, 0.0f), 50, 40);
            const RunResult r = run(sc);
            const double rise = static_cast<double>(r.grabEnd.y - r.grabStart.y) * 1000.0;
            phaseLegs("[real] upper arm grabbed and raised 15cm",
                         {gateMin("the grabbed point rose (mm)", rise, 135.0),
                          gateMax("the grabbed point rose (mm), no further", rise, 165.0),
                          gateMax("the shoulder socket (mm)", movedMm(r, lShldr), 30.0),
                          gateMax("the hips (mm)", movedMm(r, hip), 10.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 45.0)}, r);
        }
        {
            // The forearm, raised: the hand's drag, the point on the cursor.
            Scenario sc;
            sc.grab = "lForeArm";
            sc.grabShare = 0.5f;
            sc.path = pullPath(glm::vec3(0.0f, 0.12f, 0.06f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] forearm grabbed and raised 12cm",
                         {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0),
                          gateMin("the hand went (mm)", movedMm(r, lHand), 120.0),
                          gateMax("the hips (mm)", movedMm(r, hip), 10.0),
                          gateMax("drag lag, mean (mm)", r.phases.empty() ? 0.0 : r.phases[0].lagMean() * 1000.0, 12.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.0)}, r);
        }
        {
            // The belly, between two spine joints: the nearer one's drag, the point on the cursor.
            Scenario sc;
            sc.grab = "abdomenLower";
            sc.grabShare = 0.5f;
            sc.path = pullPath(glm::vec3(0.06f, 0.0f, 0.04f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] spine grabbed between its joints, 7cm across",
                         {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.0)}, r);
        }
    }

    // --- A CROUCHING figure's chest taken across the floor. The stance takes no step while the body
    // is low, so what answers a lean that runs out of balance room is a HINGE — the hips back and
    // up as the trunk folds — and the spine bends as ONE. Before: the pelvis held to its place, the
    // lower spine flexed 27 degrees with the chest bone extended to its limit against it (an
    // S-curve, to keep the chest's height), 4cm short, then 47 degrees of spine twist for 7mm more.
    if (wants("crouch-lean")) {
        const int hip = indexOf("hip");
        const int head = indexOf("head");
        // The spine's bones BELOW the grabbed one, by structure: the hip's child under the head,
        // and up (the grabbed bone's own rotation does not move its joint).
        const int grabbed = indexOf("chest_2");
        std::vector<int> spine;
        for (int cur = hip; cur >= 0 && spine.size() < 3;) {
            int next = -1;
            for (std::size_t i = 0; i < bones.size(); ++i) {
                if (bones[i].parent == cur && under(head, static_cast<int>(i))) {
                    next = static_cast<int>(i);
                }
            }
            if (next < 0 || next == grabbed) {
                break;
            }
            spine.push_back(next);
            cur = next;
        }
        // (Sized by the grab's height over the hips, its lever: the generations with a three-bone
        // spine carry their top chest joint 21cm up, the others 29 — the same 15cm is half of one
        // lever and most of the other's reach.)
        const float lever = (grabbed >= 0 && hip >= 0)
                                ? probe.boneWorldPosition(static_cast<std::size_t>(grabbed)).y -
                                      probe.boneWorldPosition(static_cast<std::size_t>(hip)).y
                                : 0.29f;
        struct Lean {
            const char* name;
            float       share;
            bool        reachable;
        };
        for (const Lean& lean : {Lean{"[real] crouching, the upper chest dragged forward by half its lever", 0.5f, true},
                                 Lean{"[real] crouching, the upper chest dragged forward by its whole lever (beyond reach)", 1.0f, false}}) {
            Scenario sc;
            sc.before.push_back({"hip", glm::vec3(0.0f, -0.30f, 0.0f), 60, 40});
            sc.grab = "chest_2";
            sc.path = pullPath(glm::vec3(0.0f, 0.0f, lean.share * lever), 60, 50);
            const RunResult r = run(sc);
            double twist = 0.0, leastFlexion = 1.0e9, mostFlexion = -1.0e9;
            for (const int b : spine) {
                if (static_cast<std::size_t>(b) < r.endEuler.size()) {
                    const glm::vec3 e = r.endEuler[static_cast<std::size_t>(b)];
                    twist = std::max(twist, static_cast<double>(std::max(std::abs(e.y), std::abs(e.z))));
                    leastFlexion = std::min(leastFlexion, static_cast<double>(e.x));
                    mostFlexion = std::max(mostFlexion, static_cast<double>(e.x));
                }
            }
            phaseLegs(lean.name,
                         {lean.reachable ? gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 3.0)
                                         : info("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                          gateMax("spine twist or side bend, the worst channel (deg)", twist, 3.0),
                          gateMin("the least-flexed spine joint (deg; an S-curve has one extended)", leastFlexion, 3.0),
                          info("the most-flexed spine joint (deg)", mostFlexion),
                          // (The hinge RAISES the hips — 14cm — and on one generation that takes the
                          // pelvis back within the height a step is allowed at: she may step after
                          // her chest, the last one landing in the hold.)
                          gateMax("steps", static_cast<double>(r.stepsTaken), 2.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 70.0),
                          gateMax("hold: worst single-tick jump (mm)", jumpMm(r, 1), 70.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 5.0)}, r);
        }
    }

    // --- THE POSE A DRAG BEGINS WITH IS THE USER'S — for the rig's step policy as for the solve.
    // The solve's balance row never asks back the imbalance a drag starts with; the step trigger
    // did: a pose that leans (loaded from a file, made with FK, or a bow let go of — the follow
    // leaves the weight 6cm out by the row's measure) read as 6cm of balance EFFORT from the first
    // tick, and grabbing her HAND with the cursor held still walked her three steps, the head 29cm.
    if (wants("posed-start")) {
        const int hip = need("hip");
        const int head = need("head");
        const int chest = indexOf("chest_2");
        const float lever = (chest >= 0 && hip >= 0)
                                ? probe.boneWorldPosition(static_cast<std::size_t>(chest)).y -
                                      probe.boneWorldPosition(static_cast<std::size_t>(hip)).y
                                : 0.30f;
        // A pose that LEANS: the spine flexed forward with FK, the pelvis and the feet as they stand.
        const std::vector<std::pair<std::string, glm::vec3>> leaning{{"abdomenLower", glm::vec3(32.0f, 0.0f, 0.0f)},
                                                                     {"chest", glm::vec3(32.0f, 0.0f, 0.0f)}};
        {
            Scenario sc;
            sc.prePose = leaning;
            sc.grab = "lHand";
            sc.path = pullPath(glm::vec3(0.0f), 5, 100);
            const RunResult r = run(sc);
            phaseLegs("[real] a leaning pose, a hand grabbed and held still",
                         {gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("the head moved (mm)", movedMm(r, head), 2.0),
                          gateMax("the hips moved (mm)", movedMm(r, hip), 2.0),
                          gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 1.0)}, r);
        }
        {
            Scenario sc;
            sc.before.push_back({"chest_2", glm::vec3(0.0f, -0.33f * lever, 0.80f * lever), 50, 30});
            sc.grab = "lHand";
            sc.path = pullPath(glm::vec3(-0.20f, 0.30f, 0.20f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] a bow let go of, then a hand raised",
                         {gateMax("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          // (It read 352: three steps after a hand.)
                          gateMax("the head moved (mm)", movedMm(r, head), 90.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0)}, r);
        }
        {
            // ... and a drag that takes the body FURTHER still steps: the rule forgives the start,
            // not the drag.
            Scenario sc;
            sc.prePose = leaning;
            sc.grab = "chest_2";
            sc.path = pullPath(glm::vec3(0.0f, 0.0f, 0.25f), 60, 50);
            const RunResult r = run(sc);
            phaseLegs("[real] a leaning pose, the chest taken 25cm further forward: she steps",
                         {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 5.0),
                          gateMin("steps", static_cast<double>(r.stepsTaken), 1.0)}, r);
        }
    }

    // --- THE SEAT: a figure sat at chair height with her hips PINNED — the one way to say "a
    // chair holds her here", the app knowing nothing of props. Held as any user pin is (six
    // degrees) and balanced over her feet as any body is, she could not be posed: the chest
    // pulled 10cm back along its own arc went 2 (every centimetre took her weight further behind
    // her feet, where the row already had it as posed), and leaned forward the fold was the
    // spine's alone, the pelvis bolt upright. A pinned pelvis now keeps no balance, takes no
    // step, does not "get up", and ROCKS — it pitches under a chest or head drag.
    if (wants("seated")) {
        const int hip = indexOf("hip");
        const int head = need("head");
        const int chest = indexOf("chest_2");
        const int knee = indexOf("lShin");
        const int lHand = indexOf("lHand");
        // The pelvis BONE, by structure: the hip's child that the legs hang from (what a click on
        // the hips finds — the root's own body is two 2cm segments).
        const int pelvisBone = findPelvisBone();
        if (hip >= 0 && chest >= 0 && knee >= 0 && lHand >= 0) {
            const glm::vec3 hipP = probe.boneWorldPosition(static_cast<std::size_t>(hip));
            const glm::vec3 kneeP = probe.boneWorldPosition(static_cast<std::size_t>(knee));
            const glm::vec3 rod = probe.boneWorldPosition(static_cast<std::size_t>(chest)) - hipP;
            // A chair-height sit: the hips most of the way down to the knees' height and half a
            // thigh back.
            const glm::vec3 sit(0.0f, -0.85f * (hipP.y - kneeP.y), -0.55f * glm::length(hipP - kneeP));
            // The chest's own ARC about the hips (the figures face +z): where a trunk hinged that
            // many degrees at the hips carries it. A cursor cannot ask for more of a seated trunk —
            // and a target even 3% INSIDE the arc rests 5-8mm short: the trunk shortens only by
            // curling, a centimetre costs 50 degrees of it, and the bounded pull does not buy that.
            const auto arc = [&](float degrees) {
                const float a = glm::radians(degrees);
                const glm::vec3 turned(rod.x, rod.y * std::cos(a) - rod.z * std::sin(a),
                                       rod.y * std::sin(a) + rod.z * std::cos(a));
                return turned - rod;
            };
            struct Lean {
                const char* name;
                const char* pin;
                float       degrees;
                double      missMax;
            };
            const std::string pelvisName = pelvisBone >= 0 ? bones[static_cast<std::size_t>(pelvisBone)].name : "hip";
            for (const Lean& lean : {Lean{"[real] seated, hips pinned: the chest leaned 30 degrees forward along its arc", "hip", 30.0f, 7.0},
                                     Lean{"[real] seated, hips pinned: the chest reclined 20 degrees along its arc", "hip", -20.0f, 4.0},
                                     Lean{"[real] seated, the PELVIS BONE pinned (what a click finds): the chest leaned forward", nullptr, 30.0f, 10.0}}) {
                Scenario sc;
                sc.before.push_back({"hip", sit, 70, 40});
                sc.userPins = {lean.pin != nullptr ? std::string(lean.pin) : pelvisName};
                sc.pinsAfterBefore = true;
                sc.grab = "chest_2";
                sc.path = pullPath(arc(lean.degrees), 50, 40);
                const RunResult r = run(sc);
                const double pitch = pitchGainedDeg(r, hip);
                phaseLegs(lean.name,
                             // (Held in full and balanced over her feet: 27mm forward, 77 reclining.)
                             {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, lean.missMax),
                              // (The pelvis ROCKS with the trunk: it read 0.00 held in full.)
                              gateMin("the pelvis's pitch, the way of the lean (deg)", lean.degrees > 0.0f ? pitch : -pitch, 4.0),
                              gateMax("the hips moved (mm)", movedMm(r, hip), 8.0),
                              gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                              gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                              gateMax("hold oscillation (mm)", holdOscMm(r), 1.0)}, r);
            }
            {
                // A far reach from the seat: the trunk follows the arm, the seat stays.
                Scenario sc;
                sc.before.push_back({"hip", sit, 70, 40});
                sc.userPins = {"hip"};
                sc.pinsAfterBefore = true;
                sc.grab = "lHand";
                const float arm = glm::length(probe.boneWorldPosition(static_cast<std::size_t>(lHand)) -
                                              probe.boneWorldPosition(static_cast<std::size_t>(indexOf("lShldr"))));
                sc.path = pullPath(glm::vec3(-0.45f * arm, -0.18f * arm, 1.05f * arm), 60, 40);
                const RunResult r = run(sc);
                phaseLegs("[real] seated, hips pinned: a hand reached far forward",
                             {gateMax("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0),
                              gateMax("the hips moved (mm)", movedMm(r, hip), 1.0),
                              gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                              gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                              gateMax("hold oscillation (mm)", holdOscMm(r), 1.0)}, r);
            }
            {
                // A foot lifted and put out from the seat: the leg's alone.
                Scenario sc;
                sc.before.push_back({"hip", sit, 70, 40});
                sc.userPins = {"hip"};
                sc.pinsAfterBefore = true;
                sc.grab = "lFoot";
                // (Mostly OUT: the oldest generation's thighs stop at 100 degrees of flexion, and a
                // seated thigh is most of the way there.)
                const float shin = glm::length(probe.boneWorldPosition(static_cast<std::size_t>(indexOf("lFoot"))) - kneeP);
                sc.path = pullPath(glm::vec3(0.0f, 0.30f * shin, 0.60f * shin), 60, 40);
                const RunResult r = run(sc);
                phaseLegs("[real] seated, hips pinned: a foot lifted and put out",
                             {gateMax("foot-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0),
                              gateMax("the hips moved (mm)", movedMm(r, hip), 1.0),
                              gateMax("the head moved (mm)", movedMm(r, head), 5.0),
                              gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
            }
        } else {
            skipPhase("[real] seated, hips pinned: the leans, the reach and the foot put out", "bones not found on this rig");
        }
    }

    // --- THE BOW: the chest or the head taken DOWN as it goes forward, from standing. She folds —
    // the pelvis pitching over planted feet, the spine curling with it, the hips back under the
    // weight — and takes no step. Before: the trunk follow read every forward travel as a walk
    // (the chest down a third of its lever and forward four fifths: two steps, the hips 19cm
    // along, the spine bent 2 degrees a joint), and with the follow out of it the pelvis could not
    // pitch at all under a trunk drag: the fold was the spine's alone, 18-21 degrees a joint, and
    // stopped 7cm short at balance's wall.
    if (wants("trunk-bow")) {
        const int hip = need("hip");
        const int head = need("head");
        const int grabbed = indexOf("chest_2");
        std::vector<int> spine; // the spine's bones below the upper chest, by structure
        for (int cur = hip; cur >= 0 && spine.size() < 3;) {
            int next = -1;
            for (std::size_t i = 0; i < bones.size(); ++i) {
                if (bones[i].parent == cur && under(head, static_cast<int>(i))) {
                    next = static_cast<int>(i);
                }
            }
            if (next < 0 || next == grabbed) {
                break;
            }
            spine.push_back(next);
            cur = next;
        }
        const auto heightOverHip = [&](int node, float fallback) {
            return (node >= 0 && hip >= 0) ? probe.boneWorldPosition(static_cast<std::size_t>(node)).y -
                                                 probe.boneWorldPosition(static_cast<std::size_t>(hip)).y
                                           : fallback;
        };
        const float chestLever = heightOverHip(grabbed, 0.30f);
        const float headLever = heightOverHip(head, 0.57f);
        const auto spineBend = [&](const RunResult& r, double& twist, double& least, double& most) {
            twist = 0.0;
            least = 1.0e9;
            most = -1.0e9;
            for (const int b : spine) {
                if (static_cast<std::size_t>(b) < r.endEuler.size()) {
                    const glm::vec3 e = r.endEuler[static_cast<std::size_t>(b)];
                    twist = std::max(twist, static_cast<double>(std::max(std::abs(e.y), std::abs(e.z))));
                    least = std::min(least, static_cast<double>(e.x));
                    most = std::max(most, static_cast<double>(e.x));
                }
            }
        };
        struct Bow {
            const char* name;
            const char* grab;
            glm::vec3   offset;
            double      pitchMin;  // the pelvis's share of the fold (deg)
            double      spineMin;  // ... and every spine joint's
        };
        for (const Bow& bow : {Bow{"[real] a bow by the upper chest (down a third of its lever, forward four fifths)", "chest_2",
                                   glm::vec3(0.0f, -0.33f * chestLever, 0.80f * chestLever), 10.0, 8.0},
                               Bow{"[real] a bow by the head (down a sixth of its lever, forward a half)", "head",
                                   glm::vec3(0.0f, -0.18f * headLever, 0.52f * headLever), 7.0, 3.0}}) {
            Scenario sc;
            sc.grab = bow.grab;
            sc.path = pullPath(bow.offset, 50, 40);
            const RunResult r = run(sc);
            double twist = 0.0, least = 0.0, most = 0.0;
            spineBend(r, twist, least, most);
            phaseLegs(bow.name,
                         // (8mm: the idle arms HANG since 2026-09-20, a tenth of her weight 15cm further
                         // forward in a bow; balance is blind to it, but the solve's gradients are
                         // not quite, and the chest bow — at nine tenths of the cursor's bounded pull
                         // before — rests 4-5mm out on the main family.)
                         {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 8.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          // (The fold is SHARED: the pelvis pitched 8 degrees under a spine curled 66 was
                          // a hunch, 26 over a spine bent 1 degree a joint a plank.)
                          gateMin("the pelvis's pitch (deg)", endPitchDeg(r, hip), bow.pitchMin),
                          gateMin("the least-flexed spine joint (deg)", least, bow.spineMin),
                          gateMax("the most-flexed spine joint (deg)", most, 26.0),
                          gateMax("spine twist or side bend, the worst channel (deg)", twist, 3.0),
                          info("the hips went (mm)", hip >= 0 ? movedMm(r, hip) : 0.0),
                          gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 15.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 60.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
        }
        {
            // The bow and back up, in one drag: the pose is the target's.
            Scenario sc;
            sc.grab = "chest_2";
            const glm::vec3 offset(0.0f, -0.33f * chestLever, 0.80f * chestLever);
            sc.path = {{0, glm::vec3(0.0f), "start"}, {50, offset, "bow"}, {80, offset, "hold"},
                       {130, glm::vec3(0.0f), "back"}, {190, glm::vec3(0.0f), "hold"}};
            const RunResult r = run(sc);
            const double headOff =
                head >= 0 ? static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(head)] -
                                                            r.startPos[static_cast<std::size_t>(head)])) * 1000.0
                          : 0.0;
            phaseLegs("[real] a bow and back up (one drag)",
                         {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 1.0),
                          gateMax("the head off where it began (mm)", headOff, 1.5),
                          gateMax("the pelvis's pitch left (deg)", std::abs(endPitchDeg(r, hip)), 0.2),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
        }
        {
            // The bow let go of, then the chest taken back to where it sits at rest.
            Scenario sc;
            sc.before.push_back({"chest_2", glm::vec3(0.0f, -0.33f * chestLever, 0.80f * chestLever), 50, 30});
            sc.grab = "chest_2";
            sc.toRest = true;
            sc.path = pullPath(glm::vec3(0.0f, 0.1f, 0.0f), 50, 40);
            const RunResult r = run(sc);
            const double headOff =
                head >= 0 && static_cast<std::size_t>(head) < r.restPos.size()
                    ? static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(head)] -
                                                      r.restPos[static_cast<std::size_t>(head)])) * 1000.0
                    : 0.0;
            double twist = 0.0, least = 0.0, most = 0.0;
            spineBend(r, twist, least, most);
            phaseLegs("[real] a bow let go of, then the chest taken back up (two drags)",
                         {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0),
                          // (Read as a body taken BACKWARD across the floor, the rising chest walked the
                          // hips' home 12cm back: 25mm short, the pelvis still pitched 10 degrees; and
                          // on the oldest generation, whose bow lowers the hips, the pelvis stayed
                          // pitched 15 degrees under a spine extended to its limit against it.)
                          gateMax("the head off where it stood (mm)", headOff, 30.0),
                          gateMax("the pelvis's pitch left (deg)", std::abs(endPitchDeg(r, hip)), 3.0),
                          gateMax("the most-bent spine joint left (deg)", std::max(std::abs(least), std::abs(most)), 3.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 60.0)}, r);
        }
    }

    // THE BOW LET GO OF, THEN THE CHEST TAKEN EXACTLY STRAIGHT UP (2026-12-01): a cursor with no travel
    // across the floor at all - a drag in a front view, or the harness's own vertical path. A trunk
    // that comes more upright than the drag found it brings its hips under its target (THE UNFOLD:
    // Armature::ikUnfoldShift), and until 2026-12-01 that was computed only inside the block that reads
    // the grab's travel ACROSS the floor - so an exactly vertical drag got none, and the hips' home
    // jumped the tick the cursor first left the vertical. Measured with that fix taken back, on the
    // eight rigs: the hips come 10.5-12.5mm forward, the chest rests 35-72mm under its cursor; with
    // it 51-72mm forward and 19-52mm under (the rise asked is two fifths of the chest's lever, which
    // a trunk still folded a little does not have: how far the chest gets is information).
    if (wants("trunk-bow-up")) {
        const int hip = need("hip");
        const int chest = need("chest_2");
        const int head = need("head");
        const float chestLever = hip >= 0 && chest >= 0 ? probe.boneWorldPosition(static_cast<std::size_t>(chest)).y -
                                                                 probe.boneWorldPosition(static_cast<std::size_t>(hip)).y
                                                         : 0.30f;
        Scenario sc;
        sc.before.push_back({"chest_2", glm::vec3(0.0f, -0.33f * chestLever, 0.80f * chestLever), 50, 30});
        sc.grab = "chest_2";
        sc.path = pullPath(glm::vec3(0.0f, 0.40f * chestLever, 0.0f), 40, 30);
        const RunResult r = run(sc);
        const auto alongMm = [&](int bone) { // a joint's travel FORWARD over the measured drag
            const std::size_t b = static_cast<std::size_t>(bone);
            return bone >= 0 && b < r.endPos.size() ? static_cast<double>(r.endPos[b].z - r.startPos[b].z) * 1000.0 : 0.0;
        };
        phaseLegs("[real] a bow let go of, then the chest taken exactly straight up",
                  {gateMin("the hips came forward (mm)", alongMm(hip), 35.0),
                   info("the chest rose (mm)", roseMm(r, chest)),
                   info("the rise asked (mm)", static_cast<double>(0.40f * chestLever) * 1000.0),
                   info("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                   // (94-136; 56-88 with the hips left behind - too near each other for a gate.)
                   info("the head came back (mm)", -alongMm(head)),
                   info("the pelvis's pitch gained (deg)", pitchGainedDeg(r, hip)),
                   gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                   gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 20.0),
                   gateMax("body-volume penetration (mm)", r.volumePenetrationMax * 1000.0, 5.0),
                   gateMax("worst single-tick jump (mm)", jumpMm(r), 30.0),
                   gateMax("hold oscillation (mm)", holdOscMm(r), 1.0)}, r);
    }

    // --- THE HEAD STAYS UP (Armature::rightIdleHead): the neck gives a tilting trunk most of its
    // tilt back, so a lean, a hinge, a walk, a kneel leave her looking ahead and a deep bow at the
    // floor in front of her — not at her feet, the head riding the chest. And A RELEASE MID-STEP
    // KEEPS THE POSE: the settle is the drag continued under a still cursor; as a solve of its
    // own with no target for a trunk drag, a bow let go of while a foot was in the air sprang
    // back 45 degrees toward upright, the arms and the head riding.
    if (wants("head-right")) {
        const int hip = need("hip");
        const int head = need("head");
        const int chest = need("chest_2");
        const float lever = (chest >= 0 && hip >= 0) ? probe.boneWorldPosition(static_cast<std::size_t>(chest)).y -
                                                           probe.boneWorldPosition(static_cast<std::size_t>(hip)).y
                                                     : 0.30f;
        const auto movedInSettle = [&](const RunResult& r, int bone) {
            return bone >= 0 ? static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(bone)] -
                                                               r.dragEndPos[static_cast<std::size_t>(bone)])) * 1000.0
                             : 0.0;
        };
        // The neck's extension: the flexion channels (x) of the head and the bones between it and
        // the upper chest, summed and negated.
        const auto neckGiven = [&](const RunResult& r) {
            double given = 0.0;
            for (int cur = head; cur >= 0 && cur != chest; cur = bones[static_cast<std::size_t>(cur)].parent) {
                if (static_cast<std::size_t>(cur) < r.endEuler.size()) {
                    given -= static_cast<double>(r.endEuler[static_cast<std::size_t>(cur)].x);
                }
            }
            return given;
        };
        {
            // The hip hinge: hips 10cm back, the chest forward over the feet — the head up.
            Scenario sc;
            sc.grab = "hip";
            sc.path = pullPath(glm::vec3(0.0f, 0.0f, -0.10f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] hips 10cm back: the head stays up",
                      {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 1.0),
                       gateMin("gaze over the horizon (deg; it read -23 to -29, riding)", r.gazeEndDeg, -10.0),
                       gateMax("gaze over the horizon (deg)", r.gazeEndDeg, 4.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("hold oscillation (mm)", holdOscMm(r), 2.0)}, r);
        }
        {
            // A deep bow: she looks at the floor ahead of her — most of 30 degrees given back.
            Scenario sc;
            sc.grab = "chest_2";
            sc.path = pullPath(glm::vec3(0.0f, -lever / 3.0f, 0.8f * lever), 60, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] a bow by the upper chest: the head looks ahead of her feet",
                      {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 8.0),
                       // (How deep the chest tilts in this bow is the rig's — riding, the gaze read -46 to
                       // -71 across the eight — so the gate is what the NECK gives back: its bones' flexion
                       // channels, summed; C tanh(tilt / C) with C = 30 is 26-29 degrees here.)
                       gateMin("the neck gives back (deg; 0 riding)", neckGiven(r), 20.0),
                       gateMax("the neck gives back (deg)", neckGiven(r), 32.0),
                       gateMax("gaze over the horizon (deg; a bow is not a level head)", r.gazeEndDeg, -10.0),
                       gateMax("the head's sideways tilt (deg)", std::abs(r.headRollEndDeg), 2.0)}, r);
        }
        {
            // Out and home in one drag: the neck is a function of the trunk's pose.
            Scenario sc;
            sc.grab = "hip";
            const glm::vec3 back(0.0f, 0.0f, -0.10f);
            sc.path = {{0, glm::vec3(0.0f), "start"}, {50, back, "out"}, {70, back, "hold"},
                       {120, glm::vec3(0.0f), "home"}, {170, glm::vec3(0.0f), "hold"}};
            const RunResult r = run(sc);
            phaseLegs("[real] hips 10cm back and home: the head as it was",
                      {gateMax("gaze off where it began (deg)", std::abs(r.gazeEndDeg - r.gazeStartDeg), 0.3),
                       gateMax("the head off where it began (mm)",
                               head >= 0 ? static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(head)] -
                                                                           r.startPos[static_cast<std::size_t>(head)])) * 1000.0
                                         : 0.0,
                               1.5)}, r);
        }
        {
            // The bow let go of, the chest then taken back up: two drags compose.
            Scenario sc;
            sc.grab = "chest_2";
            sc.before.push_back({"chest_2", glm::vec3(0.0f, -lever / 3.0f, 0.8f * lever), 60, 40});
            sc.toRest = true;
            sc.path = pullPath(glm::vec3(0.0f, 0.10f, -0.10f), 60, 40); // (toRest: replaced by the way home)
            const RunResult r = run(sc);
            phaseLegs("[real] a bow let go of, the chest taken back up: the head level again",
                      {gateMin("gaze over the horizon (deg)", r.gazeEndDeg, -5.0),
                       gateMax("gaze over the horizon (deg)", r.gazeEndDeg, 5.0)}, r);
        }
        {
            // A head the user DRAGS is the user's: the righting stands down (the solve has the neck).
            Scenario sc;
            sc.grab = "head";
            sc.path = pullPath(glm::vec3(0.0f, -0.05f, 0.12f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] the head dragged down and forward: it goes where it is taken",
                      {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 1.0),
                       gateMax("gaze over the horizon (deg; a head taken down looks down)", r.gazeEndDeg, -3.0)}, r);
        }
        // THE NECK IS THE SPINE'S TOP (the couplings in Armature::solveIk): a dragged head takes the
        // BODY with it, the bend shared down the whole spine. Priced as a limb and uncoupled the
        // neck took a head drag alone, to its limits — and the rigs disagreed about which way.
        const auto neckWorst = [&](const RunResult& r) {
            double worst = 0.0;
            for (int cur = head >= 0 ? bones[static_cast<std::size_t>(head)].parent : -1; cur >= 0 && cur != chest;
                 cur = bones[static_cast<std::size_t>(cur)].parent) {
                if (static_cast<std::size_t>(cur) < r.endEuler.size()) {
                    const glm::vec3 e = r.endEuler[static_cast<std::size_t>(cur)];
                    worst = std::max({worst, static_cast<double>(std::abs(e.x)), static_cast<double>(std::abs(e.y)),
                                      static_cast<double>(std::abs(e.z))});
                }
            }
            return worst;
        };
        {
            Scenario sc;
            sc.grab = "head";
            sc.path = pullPath(glm::vec3(0.0f, -0.03f, -0.15f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] the head pulled 15cm back and a little down: she steps back, head up",
                      {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0),
                       // (One generation threw its head back to the sky — both neck bones at their
                       // limits, -25 and -27 degrees, the gaze 55 up — another flexed its neck 20 the
                       // other way and looked at the floor.)
                       gateMax("the most-bent neck bone (deg; it read 20-27)", neckWorst(r), 8.0),
                       gateMin("gaze over the horizon (deg)", r.gazeEndDeg, -10.0),
                       gateMax("gaze over the horizon (deg)", r.gazeEndDeg, 12.0)}, r);
        }
        {
            Scenario sc;
            sc.grab = "head";
            sc.path = pullPath(glm::vec3(0.15f, -0.04f, 0.0f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] the head pulled 15cm sideways: the body leans, the neck is not broken",
                      {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 3.0),
                       gateMax("the most-bent neck bone (deg; it read 40, its limit)", neckWorst(r), 20.0),
                       gateMax("the head's sideways tilt (deg; it read 45-50)", std::abs(r.headRollEndDeg), 25.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 2.0)}, r);
        }
        {
            // LET GO OF MID-STEP. The chest dragged a whole lever forward walks; the button comes
            // up four ticks into the hold, a foot in the air. What the settle may move is the foot.
            Scenario sc;
            sc.grab = "chest_2";
            sc.path = pullPath(glm::vec3(0.0f, -lever / 3.0f, 1.0f * lever), 40, 4);
            sc.asymmetryGateMm = -1.0; // (a WALK: one foot is ahead of the other, and in the air at mouse-up)
            const RunResult r = run(sc);
            const int elbow = need("lForeArm");
            phaseLegs("[real] a walking bow let go of mid-step: the settle keeps the pose",
                      {gateMin("settle ticks (the premise: a step was in flight)", static_cast<double>(r.settleTicks), 1.0),
                       gateMax("the chest moved in the settle (mm; it read 150-250)", movedInSettle(r, chest), 12.0),
                       gateMax("the head moved in the settle (mm)", movedInSettle(r, head), 25.0),
                       gateMax("an elbow moved in the settle (mm)", movedInSettle(r, elbow), 25.0),
                       gateMax("gaze changed in the settle (deg)", std::abs(r.gazeEndDeg - r.gazeDragEndDeg), 4.0)}, r);
        }
    }

    // --- A TRUNK joint dragged across the floor takes the BODY with it (the Armature's trunk
    // follow): a lean first, then the hips, and the stance walks after them. Left to the prices
    // the hips stood still and balance walled the lean in: the upper chest pulled 20cm back
    // stopped 12cm short with no step, 20cm forward 5 short, the neck 8, the head 4.
    if (wants("trunk-follow")) {
        const int hip = need("hip");
        struct Pull {
            const char* name;
            const char* grab;
            glm::vec3   offset;
            double      missMax;  // the grab's distance from the cursor at rest (mm)
            double      stepsMax; // (a sideways pull this size is a lean and a weight shift: no step)
        };
        for (const Pull& pull : {Pull{"[real] upper chest pulled 20cm back", "chest_2", glm::vec3(0.0f, 0.0f, -0.20f), 3.0, 4.0},
                                 Pull{"[real] upper chest pulled 20cm forward", "chest_2", glm::vec3(0.0f, 0.0f, 0.20f), 3.0, 4.0},
                                 Pull{"[real] upper chest pulled 20cm sideways", "chest_2", glm::vec3(0.20f, 0.0f, 0.0f), 12.0, 2.0},
                                 Pull{"[real] head pulled 20cm back", "head", glm::vec3(0.0f, 0.0f, -0.20f), 3.0, 4.0}}) {
            Scenario sc;
            sc.grab = pull.grab;
            sc.path = pullPath(pull.offset, 70, 60);
            const RunResult r = run(sc);
            const double hipWent =
                hip >= 0 ? static_cast<double>(glm::dot(r.endPos[static_cast<std::size_t>(hip)] - r.startPos[static_cast<std::size_t>(hip)],
                                                        glm::normalize(pull.offset)))
                         : 0.0;
            double feetOffFloor = 0.0;
            for (const int c : r.contactPins) {
                feetOffFloor = std::max(feetOffFloor, std::abs(static_cast<double>(r.endPos[static_cast<std::size_t>(c)].y) - r.contactBindMinY));
            }
            phaseLegs(pull.name,
                         {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, pull.missMax),
                          gateMin("the hips went along (mm)", hipWent * 1000.0, 40.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), pull.stepsMax),
                          // (A sideways pull this size shifts the weight 11cm over one foot with no
                          // step on the wide-standing generations, and the pelvis stays level under a
                          // trunk drag — the sway's roll is the pelvis drag's — so the far foot stands
                          // 3cm up on its toes: the free leg of a weight shift.)
                          gateMax("feet off floor at the end (mm)", feetOffFloor * 1000.0, 40.0),
                          gateMax("the head's worst single-tick move (mm)", r.headJumpMax * 1000.0, 60.0),
                          gateMax("drag lag, mean (mm)", r.phases.empty() ? 0.0 : r.phases[0].lagMean() * 1000.0, 25.0),
                          // (The last gathering step can still be landing in the hold's first ticks.)
                          gateMax("hold oscillation (mm)", holdOscMm(r), 8.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 20.0)}, r);
        }
        {
            // There and back again, short of a step: the lean and the follow are functions of the
            // target, so she stands as she stood. (Past a step she does not: the stance has walked,
            // and the chest brought home leans back over it.)
            Scenario sc;
            sc.grab = "chest_2";
            sc.path = {{0, glm::vec3(0.0f), "start"},
                       {40, glm::vec3(0.05f, 0.0f, -0.03f), "out"},
                       {70, glm::vec3(0.05f, 0.0f, -0.03f), "hold"},
                       {110, glm::vec3(0.0f), "home"},
                       {170, glm::vec3(0.0f), "hold"}};
            const RunResult r = run(sc);
            const int head = need("head");
            const double headOff =
                head >= 0 ? static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(head)] -
                                                            r.startPos[static_cast<std::size_t>(head)])) * 1000.0
                          : 0.0;
            phaseLegs("[real] upper chest 6cm out, then home",
                         {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 1.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("the head off where it began (mm)", headOff, 1.0),
                          gateMax("the head's worst single-tick move (mm)", r.headJumpMax * 1000.0, 60.0)}, r);
        }
    }
}

} // namespace ikharness
