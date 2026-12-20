// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file realphases_tied.cpp
 * @brief Real-figure phases (RealPhases, realphases_detail.h): WRISTS AND ANKLES TIED — the solve
 *        beside a skin contact must stay cheap — and A HELD DRAG AT REST: a figure held with the
 *        mouse still stands still, and is not solved again until the mouse moves.
 *
 * Two reports made these (2026-12-04; the user: "With wrists and ankles tied posing is still a bit
 * laggy and somewhat unruly", and "when trying to move the arm to a position that would intersect,
 * it avoids the collision, but the model spazes out and twitches ... The figure shouldnt twitch,
 * especially if the mouse is not moving but still grabbing").
 *
 * `tied-both`: the wrists brought together in front of her and joined, the feet brought to a
 * hand's width apart and joined — both pairs at once, the user's scene — and then seven gestures a
 * user makes with her so: the hands into the lap, the hips down, the hands up, a bow, a knee, a
 * foot, a hand to the side. Each is gated on what the ties and the skin promise (the pairs'
 * distances, skin inside skin), on its worst single tick, on its hold coming to rest — and on WHAT
 * IT COSTS THE SOLVER: the iterations a tick runs (Armature::ikTickWork), every descent's, a number
 * that is the same on every machine where a time is not. Before the round the hands pulled into the
 * lap ran 67 iterations a tick on the base rig, three descents of them; they run 12.
 *
 * `hold-rest`: a hand held with the cursor INSIDE the belly (it lies on the belly and is still: it
 * turned onto it and off it again for as long as it was held), a hand held in front of the hip (the
 * elbow is still: it jittered), and an ordinary held drag (after kRestTicks quiet ticks the
 * solver does nothing — and the pose follows again the moment the cursor moves).
 *
 * A/B: IK_JS_CONTACT_RETRY_EVERY_CALL=1 IK_JS_CONTACT_RETRY_RUNS_OUT=1 IK_JS_CONTACT_DAMPING_FRESH=1
 * IK_JS_CONTACT_CRAWL=0 IK_JS_CONTACT_CRAWL_STILL=0 is the solver as it was beside a contact (the
 * work gates of `tied-both` fail); IK_NO_DRAG_REST=1 a held drag solved for as long as it is held
 * (every "the solver idle" gate fails); IK_JS_HAND_LAY_TARGET_SPEED=1 the hand lay gated on the
 * target's speed alone (the belly phase fails); IK_JS_AKIMBO_PULLS_IN=1 the akimbo reference both
 * ways (the hip phase fails).
 */

#include "realphases_detail.h"

using namespace pose;

namespace ikharness {

/// Wrists and ankles tied: the solve's cost beside a contact; and a held drag at rest.
void RealPhases::tiedPhases() {
    // (wants() is what prepares the probe: asked before a bone is looked up on it.)
    const bool wantsTied = wants("tied-both");
    const bool wantsRest = wants("hold-rest");
    if (!wantsTied && !wantsRest) {
        return;
    }
    const Armature& posed = restPosed;
    const int lHand = resolveBone(posed, "lHand"), rHand = resolveBone(posed, "rHand");
    const int lThigh = resolveBone(posed, "lThigh"), rThigh = resolveBone(posed, "rThigh");
    const int lShin = resolveBone(posed, "lShin");
    const int lFoot = resolveBone(posed, "lFoot"), rFoot = resolveBone(posed, "rFoot");
    const int lShldr = resolveBone(posed, "lShldr");
    const int hip = resolveBone(posed, "hip");
    const int chest = resolveBone(posed, "chest_2");
    const bool found = lHand >= 0 && rHand >= 0 && lThigh >= 0 && rThigh >= 0 && lShin >= 0 && lFoot >= 0 && rFoot >= 0 && lShldr >= 0 &&
                       hip >= 0 && chest >= 0;
    const auto at = [&](int bone) { return posed.boneWorldPosition(static_cast<std::size_t>(bone)); };

    // --- WRISTS AND ANKLES TIED ---------------------------------------------------------------
    if (wantsTied) {
        if (!found) {
            skipPhase("[real] wrists and ankles tied: the hands pulled into the lap", "a hand, a leg joint, the chest or the hips not found on this rig");
        } else {
            const float armScale = glm::length(at(lHand) - at(lShldr)) / 0.516f;
            const float thighLen = glm::length(at(lShin) - at(lThigh));
            const float chestLever = at(chest).y - at(hip).y;
            // The scene: the wrists together in front of her (as the joined-pin and skin phases bring
            // them), the feet a hand's width apart, and both pairs joined.
            const glm::vec3 pL = at(lHand), pR = at(rHand);
            const glm::vec3 meet = 0.5f * (pL + pR) + glm::vec3(0.0f, 0.10f, 0.22f) * armScale;
            const float     gap = 0.05f * armScale;
            const glm::vec3 across = at(rFoot) - at(lFoot);
            const float     apart = glm::length(across);
            const float     keep = std::min(0.15f * armScale, 0.8f * apart);
            Scenario base;
            base.before = {PreludeDrag{"lHand", meet + glm::vec3(gap, 0.0f, 0.0f) - pL, 60, 30},
                           PreludeDrag{"rHand", meet - glm::vec3(gap, 0.0f, 0.0f) - pR, 60, 30},
                           PreludeDrag{"lFoot", across * ((apart - keep) / std::max(apart, 1.0e-4f)), 60, 30}};
            base.pinsAfterBefore = true;
            base.joined = {{"lHand", "rHand"}, {"lFoot", "rFoot"}};

            struct Gesture {
                const char* label;
                const char* grab;
                glm::vec3   offset;
                double      jumpGate;      ///< worst single tick through move and hold (mm)
                double      workMoveGate;  ///< the solver's work a tick through the move, mean (0: reported)
                double      workHoldGate;  ///< ... through the hold, mean (0: reported)
                double      workWorstGate; ///< ... and the worst tick's, move and hold (0: reported)
                int         holdTicks;     ///< how long the cursor is held still at the end
            };
            // (The work gates stand where the two solvers are far apart on every rig — passes and
            // trials a tick, the eight reference rigs, as it is against as it was: the lap 98-149
            // against 216-320 through the move, 28-48 against 146-471 through the hold, a worst tick
            // of 218-357 against 470-1020; the bow 83-162 against 329-464, 22-51 against 230-630,
            // 163-463 against 817-1151; a hand to the side 75-118 against 170-208 and 8-20 against
            // 48-126. The hips down cost what they did, 20-29, and the others differ by too little
            // on one rig or another to gate: reported.)
            // (The foot taken forward jumps where the standing foot lets go and the tie hauls the
            // other leg after it: 43-87mm on the eight rigs, and 43-122 since the tied hands lie on
            // the belly's own skin, 2026-12-04 — five rigs lower, the male rig's 86 at 122. Its gate
            // reads 135.)
            // (The lap is held THREE seconds, 2026-12-04: the tied forearms come to rest on the
            // trunk's own skin now, and on one character of the sweep the descent goes on finding
            // its last tenths of a millimetre for two and a half seconds after the cursor stops —
            // steps that grow from 0.05 to 0.2mm over four or five ticks, every dozen ticks, each
            // one over the rest's 0.15mm starting its count again — where the others are at rest
            // within one and a half. Nothing the eye sees; the solver is busy that much longer.)
            const Gesture gestures[] = {
                {"[real] wrists and ankles tied: the hands pulled into the lap", "lHand", glm::vec3(0.0f, -0.32f, -0.20f) * armScale, 60.0, 190.0, 90.0, 440.0, 180},
                {"[real] wrists and ankles tied: the hips taken down", "hip", glm::vec3(0.0f, -0.80f * thighLen, 0.0f), 80.0, 0.0, 0.0, 0.0, 120},
                {"[real] wrists and ankles tied: the hands raised", "lHand", glm::vec3(0.0f, 0.45f, 0.0f) * armScale, 60.0, 0.0, 0.0, 0.0, 120},
                {"[real] wrists and ankles tied: the chest bowed", "chest_2", glm::vec3(0.0f, -0.5f * chestLever, 1.0f * chestLever), 110.0, 220.0, 110.0, 600.0, 120},
                {"[real] wrists and ankles tied: a knee drawn forward and out", "lShin", glm::vec3(0.24f, 0.12f, 0.36f) * thighLen, 110.0, 0.0, 0.0, 0.0, 120},
                {"[real] wrists and ankles tied: a foot taken forward", "lFoot", glm::vec3(0.0f, 0.24f, 0.48f) * thighLen, 135.0, 0.0, 0.0, 0.0, 120},
                {"[real] wrists and ankles tied: a hand taken to the side", "lHand", glm::vec3(0.30f, 0.0f, 0.0f) * armScale, 60.0, 150.0, 40.0, 0.0, 120},
            };
            const auto workRow = [](const char* label, double value, double limit) { return limit > 0.0 ? gateMax(label, value, limit) : info(label, value); };
            for (const Gesture& g : gestures) {
                Scenario sc = base;
                sc.grab = g.grab;
                sc.path = pullPath(g.offset, 40, g.holdTicks);
                const RunResult r = run(sc);
                reportPhase(g.label,
                            {gateMax("the wrists' and the ankles' distance changed (mm)", r.joinedDevMax * 1000.0, 0.5),
                             gateMax("skin inside skin, drag+settle (mm)", r.skinHeldMax * 1000.0, 3.0),
                             gateMax("worst single-tick jump (mm)", dragJumpMm(r), g.jumpGate),
                             info("mean drag lag (mm)", r.phases.empty() ? 0.0 : r.phases[0].lagMean() * 1000.0),
                             gateMax("the hold: accumulated reversal of the grab (mm)", holdOscMm(r), 3.0),
                             gateMin("the hold comes to rest: ticks running with no joint moving, at its end", quietTicks(r, 1), 20.0),
                             // (The bow, held out of reach against both ties, is the slowest of the seven to
                             // come to rest — 24 to 80 ticks into its hold on the eight rigs, the tied hands
                             // still turning about each other — so how long the solver has been idle by the
                             // end of two seconds is reported there: 0 on one rig, 21 to 42 on the others.
                             // For the other six the gate is that the solver DID go idle before the hold
                             // ended — five ticks: on a custom body a foot taken forward against both ties
                             // goes on arriving for a second and more after the cursor stops, and rests
                             // seven ticks before the end of the two the phase holds it for.)
                             std::string(g.grab) == "chest_2" ? info("... and the solver idle (ticks running)", idleTicks(r, 1))
                                                            : gateMin("... and the solver idle (ticks running)", idleTicks(r, 1), 5.0),
                             workRow("the solver's work a tick through the move (passes and trials, mean)", workMean(r, 0), g.workMoveGate),
                             workRow("... through the hold (mean)", workMean(r, 1), g.workHoldGate),
                             workRow("... the worst tick", std::max(workWorst(r, 0), workWorst(r, 1)), g.workWorstGate)});
            }
        }
    }

    // --- A HELD DRAG AT REST --------------------------------------------------------------------
    if (wantsRest) {
        if (!found) {
            skipPhase("[real] a hand held with the cursor inside the belly", "a hand, a leg joint, the chest or the hips not found on this rig");
            return;
        }
        const float armScale = glm::length(at(lHand) - at(lShldr)) / 0.516f;
        // 1. THE CURSOR INSIDE THE BELLY: a point on the spine's line two fifths of the way from the
        // hips to the upper chest — inside the body, where no hand can be. The hand is held off by
        // the body's volumes, lies on its palm there, and stands still. (It turned onto the belly,
        // the turn moved the target the solve is given, the moving target read as a hand in motion,
        // the lay let go and the hand turned back: 10-17mm a tick for as long as it was held, a
        // forearm thrown 55 every dozen ticks, the mouse dead still.)
        {
            const glm::vec3 inBelly = glm::mix(at(hip), at(chest), 0.4f);
            Scenario sc;
            sc.grab = "lHand";
            sc.path = pullPath(inBelly - at(lHand), 40, 120);
            const RunResult r = run(sc);
            reportPhase("[real] a hand held with the cursor inside the belly: it lies there and is still",
                        {gateMax("the hold: accumulated reversal of the grab (mm)", holdOscMm(r), 5.0),
                         gateMin("the hold comes to rest: ticks running with no joint moving, at its end", quietTicks(r, 1), 40.0),
                         gateMin("... and the solver idle (ticks running)", idleTicks(r, 1), 20.0),
                         info("the hold: worst single-tick jump (mm)", jumpMm(r, 1)),
                         info("the body holds the hand's target from the cursor (mm)", r.targetHeldBack * 1000.0),
                         info("steps", static_cast<double>(r.stepsTaken))});
        }
        // 2. A HAND HELD IN FRONT OF THE HIP: taken in toward the midline, a little down and forward
        // — onto the front of the hip, where the hand lay's akimbo reference speaks. The elbow stands
        // still. (The reference that takes the elbow OUT was read both ways — pulling it IN where
        // the arm already stood further out than the forearm's reach of the hand allows — and gated
        // hard on that reach: the elbow went out and in by a centimetre in a cycle of two to six
        // ticks for as long as the hand was held. IK_JS_AKIMBO_PULLS_IN=1 is that: no tick of the
        // hold is quiet.)
        {
            const float     outward = at(lThigh).x > at(rThigh).x ? 1.0f : -1.0f; // the left side's sign of x
            const glm::vec3 inFront = glm::vec3(-outward * 0.35f, -0.10f, 0.10f) * armScale;
            Scenario sc;
            sc.grab = "lHand";
            sc.path = pullPath(inFront, 40, 120);
            const RunResult r = run(sc);
            reportPhase("[real] a hand held in front of the hip: the elbow is still",
                        {gateMax("the hold: accumulated reversal of the grab (mm)", holdOscMm(r), 3.0),
                         gateMin("the hold comes to rest: ticks running with no joint moving, at its end", quietTicks(r, 1), 40.0),
                         gateMin("... and the solver idle (ticks running)", idleTicks(r, 1), 20.0),
                         info("the hold: worst single-tick jump (mm)", jumpMm(r, 1)),
                         info("steps", static_cast<double>(r.stepsTaken))});
        }
        // 3. AN ORDINARY HELD DRAG RESTS, AND FOLLOWS AGAIN: a hand raised in front of her and held a
        // second and a half — from kRestTicks quiet ticks on the solver does nothing — then taken a
        // palm higher: the pose follows from the first tick of the move, and rests on the cursor.
        {
            const glm::vec3 raised = glm::vec3(-0.10f, 0.25f, 0.20f) * armScale;
            const glm::vec3 higher = raised + glm::vec3(0.0f, 0.10f, 0.0f) * armScale;
            Scenario sc;
            sc.grab = "lHand";
            sc.path = {{0, glm::vec3(0.0f), "start"}, {30, raised, "move"}, {120, raised, "hold"}, {150, higher, "move on"}, {220, higher, "hold"}};
            const RunResult r = run(sc);
            reportPhase("[real] a held drag rests, and follows again when the cursor moves",
                        {gateMin("the first hold: the solver idle at its end (ticks running)", idleTicks(r, 1), 30.0),
                         gateMin("... no joint moving (ticks running)", quietTicks(r, 1), 60.0),
                         gateMin("moved on: the ticks the pose changed, of 30", r.phases.size() > 2 ? static_cast<double>(r.phases[2].movedTicks) : 0.0, 28.0),
                         gateMax("... the hand's rest from the cursor at the end (mm)", r.restingMiss * 1000.0, 3.0),
                         gateMin("the second hold: the solver idle at its end (ticks running)", idleTicks(r, 3), 5.0),
                         info("steps", static_cast<double>(r.stepsTaken))});
        }
    }
}

} // namespace ikharness
