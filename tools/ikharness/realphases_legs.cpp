// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file realphases_legs.cpp
 * @brief Real-figure phases (RealPhases, realphases_detail.h): self-collision, the feet (stance), knee and elbow drags, and pelvis drags.
 *        The blocks are verbatim the text that set their gates; realphases.cpp has the map of
 *        the families and the helpers they call.
 */

#include "realphases_detail.h"

using namespace pose;

namespace ikharness {

/// Self-collision: a limb across the body, limb against limb, the FK collision stop.
void RealPhases::collisionPhases() {
    // --- SELF-COLLISION (the body volumes, IkRig::bodyVolumes): an arm dragged across the
    // chest to the far side goes AROUND the torso instead of through it, and a foot dragged
    // across the other leg goes around that thigh. The cursor's straight path runs through the
    // volume both times; the target itself ends outside it, so the hand/foot must arrive.
    if (wants("arm-across")) {
        Scenario sc;
        sc.grab = "lHand";
        // The target sits just past the OTHER shoulder — 6cm outboard of it, 16cm below, 10cm
        // in front — measured from the rest pose the drag starts in (the T-pose rigs' lowered
        // arms included), so the reach is the same gesture on every generation: a fixed offset
        // from the hand's rest landed 39cm past the spine on the oldest rigs, beyond any reach
        // around the chest.
        glm::vec3 offset(-0.73f, 0.21f, 0.03f);
        {
            const Armature& posedProbe = restPosed;
            const int hand = resolveBone(posedProbe, "lHand");
            const int other = resolveBone(posedProbe, "rShldr");
            if (hand >= 0 && other >= 0) {
                offset = posedProbe.boneWorldPosition(static_cast<std::size_t>(other)) +
                         glm::vec3(-0.06f, -0.16f, 0.10f) -
                         posedProbe.boneWorldPosition(static_cast<std::size_t>(hand));
            }
        }
        sc.path = pullPath(offset, 70, 60);
        const RunResult r = run(sc);
        // A gesture the rig CANNOT make — a shoulder that ends LIMIT-BOUND (the third
        // generation's, pre-posed by its adduction channel), or a pre-posed T-pose rig whose
        // hand stops more than 10cm short — makes the volume and stance rows informational:
        // the hand is held back by the volume rows, the arm rests against the capsule, the
        // solver leans the chest after the cursor and the figure steps toward it (the balance
        // stepper's designed response to a sustained lean). The transient gate was sized for
        // the solver removed 2026-09-18, whose applied pose ran a few ticks behind its own state
        // as the arm swept across; it stays as the guard.
        // A pre-posed T-pose rig whose hand stops more than 10cm short cannot make the gesture
        // at all (the third generation: its hand rests against the chest's side, 2-3cm into
        // the capsule its limit-bound arm cannot leave); the rows are then the rig's.
        const bool armBound = limitBoundEnd(r, "lShldr");
        const bool infeasible = !restPose.empty() && r.restingMiss > 0.10;
        phaseLegs("[real] arm across the chest (lHand to just past the other shoulder, through the torso)",
                     {infeasible ? info("body-volume penetration, drag+settle, gesture infeasible (mm)", r.volumePenetrationMax * 1000.0)
                                 : gateMax("body-volume penetration, drag+settle (mm)", r.volumePenetrationMax * 1000.0, 35.0),
                      (armBound || infeasible) ? info("body-volume penetration at the end, shoulder limit-bound (mm)", r.volumePenetrationEnd * 1000.0)
                                               : gateMax("body-volume penetration at the end (mm)", r.volumePenetrationEnd * 1000.0, 10.0),
                      gateMax("rider (finger) penetration, drag+settle (mm)", r.riderPenetrationMax * 1000.0, 120.0),
                      infeasible ? info("rider (finger) penetration at the end, gesture infeasible (mm)", r.riderPenetrationEnd * 1000.0)
                                 : gateMax("rider (finger) penetration at the end (mm)", r.riderPenetrationEnd * 1000.0, 10.0),
                      // The reach itself is the rig's: the oldest generations' shoulders (the
                      // T-pose rigs, their adduction 7° from its limit once pre-posed) stop the
                      // hand in front of the sternum, 16-25cm short — info, not a gate.
                      info("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                      infeasible ? info("feet drift, gesture infeasible (mm)", r.contactDriftMax * 1000.0)
                                 : gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 20.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
    }
    if (wants("leg-across")) {
        Scenario sc;
        sc.grab = "lFoot";
        sc.path = pullPath(glm::vec3(-0.40f, 0.12f, 0.10f), 70, 60);
        const RunResult r = run(sc);
        phaseLegs("[real] foot across the other leg (lFoot -40cm x +12cm y +10cm z, through the thigh)",
                     {gateMax("body-volume penetration, drag+settle (mm)", r.volumePenetrationMax * 1000.0, 35.0),
                      gateMax("body-volume penetration at the end (mm)", r.volumePenetrationEnd * 1000.0, 10.0),
                      gateMax("rider (finger) penetration, drag+settle (mm)", r.riderPenetrationMax * 1000.0, 120.0),
                      gateMax("rider (finger) penetration at the end (mm)", r.riderPenetrationEnd * 1000.0, 10.0),
                      // The reach is the rig's since the SHIN is tested too (the second
                      // self-collision round): the crossing shin must clear the other thigh
                      // by both radii, and the shorter-legged generations stop 15cm short of
                      // a cursor 40cm across — info, not a gate.
                      info("foot-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                      gateMax("standing foot drift (mm)", r.contactDriftMax * 1000.0, 20.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
    }

    // --- LIMB AGAINST LIMB (the self-collision round 2): the left hand dragged onto the middle
    // of the OTHER forearm, and the left foot onto the middle of the OTHER shin, both measured
    // from the rest pose the drag starts in. Neither target is reachable — it sits on the
    // other limb's axis — so the hand/foot must stop at that limb's surface (its capsule plus
    // the hand's/foot's clearance) without going through it.
    if (wants("arm-vs-arm") || wants("shin-across") || wants("legs-cross")) {
        const Armature& posedProbe = restPosed;
        const auto at = [&](const char* name) {
            const int i = resolveBone(posedProbe, name);
            return i >= 0 ? posedProbe.boneWorldPosition(static_cast<std::size_t>(i)) : glm::vec3(0.0f);
        };
        if (wants("arm-vs-arm")) {
            Scenario sc;
            sc.grab = "lHand";
            // The other forearm's middle, 15cm above and 10cm in front of it: at the forearm's
            // own level the reach across the belly strained the stance into a step on the
            // character rig, and on the third generation — a limit-bound shoulder — into a
            // trunk twist that slid the feet 16cm and put the hand 6cm into the torso (the
            // same with the limb capsules off: the gesture's, not this round's); higher or
            // closer the third generation's hand crosses the chest 32-47mm deep. Here every
            // rig crosses and stops where the arm runs out (13-30cm short of the far forearm
            // — the reach is the rig's, the penetration is the gate).
            const glm::vec3 target = 0.5f * (at("rForeArm") + at("rHand")) + glm::vec3(0.0f, 0.15f, 0.10f);
            sc.path = pullPath(target - at("lHand"), 70, 60);
            const RunResult r = run(sc);
            const bool armBound = limitBoundEnd(r, "lShldr"); // see arm-across
            const bool infeasible = !restPose.empty() && r.restingMiss > 0.10;
            // The transients here are regression guards, not a spec. (THE RECORD of the solver
            // removed 2026-09-18, under which the 130mm was set: on the main family the
            // wrist and the fingers cut up to 12cm into the chest for ~20 ticks of the reach —
            // the solver's own arm is already round the far side (its state is clean every
            // tick), and the applied arm, whose Euler-clamped shoulder cannot take that
            // position-level path, lags it through the chest until the extraction catches up;
            // the lift then lands it (0 at the end on every rig). A governor slow-down of the
            // sunk limb and a lift of the full depth were both measured and rejected (the
            // first stalled every cross-body reach and stepped the figure, the second moved
            // the transient 5mm).) The feet slide up to 2cm under the reach on the male rig.
            phaseLegs("[real] hand onto the other forearm (lHand to the middle of rForeArm)",
                         {infeasible ? info("body-volume penetration, drag+settle, gesture infeasible (mm)", r.volumePenetrationMax * 1000.0)
                                     : gateMax("body-volume penetration, drag+settle (mm)", r.volumePenetrationMax * 1000.0, 130.0),
                          (armBound || infeasible) ? info("body-volume penetration at the end, shoulder limit-bound (mm)", r.volumePenetrationEnd * 1000.0)
                                                   : gateMax("body-volume penetration at the end (mm)", r.volumePenetrationEnd * 1000.0, 10.0),
                          gateMax("rider (finger) penetration, drag+settle (mm)", r.riderPenetrationMax * 1000.0, 130.0),
                          infeasible ? info("rider (finger) penetration at the end, gesture infeasible (mm)", r.riderPenetrationEnd * 1000.0)
                                     : gateMax("rider (finger) penetration at the end (mm)", r.riderPenetrationEnd * 1000.0, 10.0),
                          info("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                          (armBound || infeasible) ? info("feet drift, shoulder limit-bound (mm)", r.contactDriftMax * 1000.0)
                                                   : gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 30.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
        }
        if (wants("legs-cross")) {
            // The left foot planted just OUTSIDE the right foot, a little ahead: the left shin
            // then crosses the right shin between the knees and the ankles — where no joint
            // sits. The segment rule must keep the shins apart by their two radii.
            Scenario sc;
            sc.grab = "lFoot";
            const glm::vec3 rf = at("rFoot");
            const glm::vec3 lf = at("lFoot");
            const float outward = rf.x < lf.x ? -0.06f : 0.06f;
            const glm::vec3 target = rf + glm::vec3(outward, 0.0f, 0.08f);
            sc.path = pullPath(target - lf, 80, 60);
            const RunResult r = run(sc);
            phaseLegs("[real] legs crossed (lFoot planted just outside rFoot; the shins cross)",
                         {gateMax("body-volume penetration, drag+settle (mm)", r.volumePenetrationMax * 1000.0, 35.0),
                          gateMax("body-volume penetration at the end (mm)", r.volumePenetrationEnd * 1000.0, 10.0),
                          gateMax("rider (finger) penetration, drag+settle (mm)", r.riderPenetrationMax * 1000.0, 120.0),
                          gateMax("rider (finger) penetration at the end (mm)", r.riderPenetrationEnd * 1000.0, 10.0),
                          info("foot-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                          gateMax("standing foot drift (mm)", r.contactDriftMax * 1000.0, 20.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
        }
        if (wants("shin-across")) {
            Scenario sc;
            sc.grab = "lFoot";
            // The other shin's middle, 5cm in front of it.
            const glm::vec3 target = 0.5f * (at("rShin") + at("rFoot")) + glm::vec3(0.0f, 0.0f, 0.05f);
            sc.path = pullPath(target - at("lFoot"), 70, 60);
            const RunResult r = run(sc);
            phaseLegs("[real] foot onto the other shin (lFoot to the middle of rShin)",
                         {gateMax("body-volume penetration, drag+settle (mm)", r.volumePenetrationMax * 1000.0, 35.0),
                          // The calf's closest point ends 0-13mm inside the other shin's capsule
                          // (the male rig the deepest): a regression guard, not a spec — two
                          // calves overlapping a centimetre in a capsule model is not a visible
                          // collision, and the capsule radius is itself a guess at the flesh.
                          gateMax("body-volume penetration at the end (mm)", r.volumePenetrationEnd * 1000.0, 15.0),
                          gateMax("rider (finger) penetration, drag+settle (mm)", r.riderPenetrationMax * 1000.0, 120.0),
                          gateMax("rider (finger) penetration at the end (mm)", r.riderPenetrationEnd * 1000.0, 10.0),
                          info("foot-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                          gateMax("standing foot drift (mm)", r.contactDriftMax * 1000.0, 20.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
        }
    }

    // --- FK COLLISION STOP (the self-collision round 2): every channel of the shoulder, elbow,
    // thigh and knee swept both ways in 5 deg wheel notches from rest — each sweep on a fresh
    // pose — must never push a limb joint into a body volume (Armature::nudgeSelectedBone
    // bisects the rotation back to the surface). The reach the stop leaves is reported.
    if (wants("fk-collide")) {
        double worstDepth = 0.0;
        int sweeps = 0;
        int blocked = 0;
        double blockedDeg = 0.0; // rotation given up to the stop, summed
        std::vector<std::string> notes;
        for (const char* canonical : {"lShldr", "lForeArm", "lThigh", "lShin", "rShldr", "rThigh"}) {
            for (int axis = 0; axis < 3; ++axis) {
                for (int dir = -1; dir <= 1; dir += 2) {
                    Armature arm;
                    arm.build(bones);
                    // (The body mesh sample BEFORE the rig is built - the first nudge builds it: the
                    // stop and the measure below then read the mesh-fitted volumes, the application's.
                    // Until 2026-12-01 this armature had none, and the phase tested skeleton-sized
                    // capsules no figure in the application ever has.)
                    applyBodyMesh(arm, 1.0f);
                    for (const auto& pp : restPose) {
                        arm.setBoneRotation(resolveBoneName(arm, pp.first), pp.second);
                    }
                    const int b = resolveBone(arm, canonical);
                    if (b < 0) {
                        continue;
                    }
                    arm.selectBoneByName(arm.boneName(static_cast<std::size_t>(b)));
                    const glm::vec3 start = arm.boneEuler(static_cast<std::size_t>(b));
                    glm::vec3 delta(0.0f);
                    delta[axis] = 5.0f * static_cast<float>(dir);
                    // Without the stop the limits alone bound the sweep: measure that reach first.
                    glm::vec3 freeEnd = start;
                    {
                        Armature posedProbe;
                        posedProbe.build(bones);
                        for (const auto& pp : restPose) {
                            posedProbe.setBoneRotation(resolveBoneName(posedProbe, pp.first), pp.second);
                        }
                        glm::vec3 e = start;
                        for (int k = 0; k < 40; ++k) {
                            e += delta;
                            posedProbe.setBoneRotation(posedProbe.boneName(static_cast<std::size_t>(b)), e);
                            e = posedProbe.boneEuler(static_cast<std::size_t>(b));
                        }
                        freeEnd = e;
                    }
                    for (int k = 0; k < 40; ++k) {
                        arm.nudgeSelectedBone(delta);
                        worstDepth = std::max(worstDepth, volumePenetration(arm));
                    }
                    const glm::vec3 end = arm.boneEuler(static_cast<std::size_t>(b));
                    const double gaveUp = std::abs(freeEnd[axis] - end[axis]);
                    ++sweeps;
                    if (gaveUp > 0.5) {
                        ++blocked;
                        blockedDeg += gaveUp;
                        char buf[96];
                        std::snprintf(buf, sizeof(buf), "%s %c%c stopped %.0f deg short of its limit",
                                      canonical, "xyz"[axis], dir < 0 ? '-' : '+', gaveUp);
                        notes.push_back(buf);
                    }
                }
            }
        }
        // (3mm: the stop lets a rotation in no deeper than 2mm, and the worst sweep reads 1.88-2.00
        // on the eight rigs against the MESH-FITTED volumes - 2026-12-01, when this phase's armature
        // got the body mesh; against the skeleton-sized capsules it had tested until then, 1.76-1.98.
        // With the fitted torso the arms' adduction now meets the body 1-5 degrees before its limit
        // on four of the rigs - four sweeps shortened there, where two were - and the thighs stop
        // 1-11 degrees short of theirs where they stopped 3-13.)
        std::vector<Gate> gates{gateMax("worst body-volume penetration over every sweep (mm)", worstDepth * 1000.0, 3.0),
                                // (36 on a rig with all six limbs. A rig with none of them sweeps nothing,
                                // and a worst depth of zero then says nothing: at least one.)
                                gateMin("sweeps", sweeps, 1.0), info("sweeps the stop shortened", blocked),
                                info("rotation given up to the stop, total (deg)", blockedDeg)};
        reportPhase("[real] FK collision stop: limb sweeps from rest", gates);
        if (v) {
            for (const std::string& note : notes) {
                std::printf("      %s\n", note.c_str());
            }
        }
    }
}

/// The feet: the deep crouch's heel lift, the hover healed, a strained release, a foot lifted and a foot placed.
void RealPhases::stancePhases() {
    // (The two MID-DRAG ROTATE phases — the X/Y/Z wheel held during a drag turned the grabbed
    // joint while the IK kept placing it — went with the wheel rotation on 2026-09-30: no gesture
    // turns a joint in the middle of a drag any more.)

    // --- A DEEP crouch lifts the heels: once the ankle's dorsiflexion range is spent the sole
    // pitches, and before the heel-lift round the toes rode it 6-8cm through the floor. The
    // standing pin now rises by the toes' hang and the toes hold their orientation, so the
    // figure comes up onto the balls of its feet with the toes on the floor.
    if (wants("deep-crouch")) {
        Scenario sc;
        sc.grab = "hip";
        sc.path = pullPath(glm::vec3(0.0f, -0.50f, 0.0f), 80, 60);
        const RunResult r = run(sc);
        // The sole PITCHES here by design (the heel lifts), so the planted-foot rotation is
        // an info row; the knees keep the crouch gates.
        phaseLegs("[real] deep crouch (hip -50cm y): heels lift, toes stay on the floor",
                     {gateMin("hip drop at release (m)", r.hipDropAtRelease, 0.47),
                      info("heel lift max (mm)", r.contactRiseMax * 1000.0),
                      gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 20.0),
                      gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 80.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r,
                  LegGates{15.0, 30.0, -1.0, -1.0});
    }

    // --- A hovering figure is healed back onto the floor by its next drag.
    if (wants("hover-heal")) {
        Scenario sc;
        sc.grab = "lHand";
        sc.hover = 0.03f;
        sc.path = pullPath(glm::vec3(0.08f, 0.0f, 0.0f), 30, 90);
        const RunResult r = run(sc);
        double feetY = 1e9;
        for (const int c : r.contactPins) {
            feetY = std::min(feetY, static_cast<double>(r.endPos[static_cast<std::size_t>(c)].y));
        }
        phaseLegs("[real] hover heal (3cm hover, gentle hand pull)",
                     {gateMax("lowest contact vs floor after (mm)", std::abs(r.contactBindMinY < 1e8 ? feetY - r.contactBindMinY : 0.0) * 1000.0, 5.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 20.0)}, r);
    }

    // --- A strained pull (beyond the arm's reach, forward) and its release: the pins land
    // exactly, every settle tick small.
    if (wants("strained-release")) {
        Scenario sc;
        sc.grab = "lHand";
        sc.path = pullPath(glm::vec3(0.0f, 0.10f, 0.55f), 60, 60);
        const RunResult r = run(sc);
        phaseLegs("[real] strained pull + release (lHand +55cm z)",
                     // (A standing foot bears on its BALL; the pin measured here is the heel's
                     // soft hold, which a strained pull moves by a millimetre or two.)
                     {gateMax("worst pin after settle (mm)", r.settleWorstPinErr * 1000.0, 5.0),
                      gateMax("feet drift after settle (mm)", r.contactDriftMax * 1000.0, 20.0),
                      gateMax("steps taken", r.stepsTaken, 0.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 20.0),
                      gateMax("settle ticks", r.settleTicks, 45.0),
                      info("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                      info("hand moved through settle (mm)", r.holdDrift * 1000.0)}, r);
    }

    // --- Dragging a foot back and up TRACKS the lift and holds after release.
    if (wants("foot-lift")) {
        Scenario sc;
        sc.grab = "lFoot";
        sc.path = pullPath(glm::vec3(0.0f, 0.15f, -0.10f), 40, 80);
        const RunResult r = run(sc);
        const int rFootFl = need("rFoot");
        const int lThighFl = need("lThigh");
        const int rThighFl = need("rThigh");
        const double freeHipLowerFl = (lThighFl >= 0 && rThighFl >= 0)
                                          ? static_cast<double>(r.endPos[static_cast<std::size_t>(rThighFl)].y - r.endPos[static_cast<std::size_t>(lThighFl)].y) * 1000.0
                                          : 0.0;
        phaseLegs("[real] foot lift (lFoot +15cm y, -10cm z)",
                     {gateMin("foot lift reached (m)", r.grabEnd.y - r.grabStart.y, 0.13),
                      // (CONTRAPPOSTO, 2026-09-25: the lifted leg's socket ends lower than the standing one's.)
                      gateMin("contrapposto: the free hip lower than the standing hip (mm)", freeHipLowerFl, 5.0),
                      gateMax("foot-to-cursor at rest (mm)", r.restingMiss * 1000.0, 15.0),
                      // (THE WEIGHT SHIFT, 2026-09-25: a foot lifted off a two-footed stance takes
                      // the hips over the standing foot. It read 200-240 before: she stood on one
                      // leg with her weight between where the feet had been.)
                      gateMax("the weight over the standing foot: centre of mass outside its footprint (mm)",
                              comOutsideFootMm(r, rFootFl, bones), 25.0),
                      info("hip displacement (mm)", r.hipDisp * 1000.0),
                      gateMax("foot moved through settle (mm)", r.holdDrift * 1000.0, 10.0),
                      gateMax("standing foot drift (mm)", r.contactDriftMax * 1000.0, 15.0)},
                  // 100: the lifted leg's knee must not shimmer (151 under the solver removed
                  // 2026-09-18, before its dragged-limb prior exemption); 36 on the base rig, 60-80 on
                  // the male and oldest rigs.
                  r, LegGates{-1.0, -1.0, -1.0, 100.0});
    }

    // --- PLACING A FOOT: a foot dragged along the floor reshapes the STANCE (the SLIDE in
    // Armature::solveIk) — the hips come between the feet and down, the sole stays on the floor,
    // the leg does not turn — and a stance narrowed again stands her back up. Before it a 30cm
    // step turned the thigh 57 degrees, a 55cm stride stopped 4cm short with the hips where they
    // had been, a 40cm side step 7cm short, and the foot rode its shin (on its inner edge out to
    // the side; toes first into the floor behind).
    if (wants("foot-place")) {
        const int head = need("head");
        const int lShin = need("lShin");
        const int rShin = need("rShin");
        // A foot's lowest rider (a toe joint) against where it stood: the sole is on the floor.
        const auto soleOffFloor = [&](const RunResult& r, const char* foot) {
            const int f = need(foot);
            double worst = 0.0;
            for (std::size_t i = 0; f >= 0 && i < bones.size() && i < r.endPos.size(); ++i) {
                if (under(static_cast<int>(i), f)) {
                    worst = std::max(worst, static_cast<double>(std::abs(r.endPos[i].y - r.restPos[i].y)));
                }
            }
            return worst * 1000.0;
        };
        const auto headDrop = [&](const RunResult& r) {
            return head >= 0 ? (r.restPos[static_cast<std::size_t>(head)].y - r.endPos[static_cast<std::size_t>(head)].y) * 1000.0
                             : 0.0;
        };
        struct Slide {
            const char* name;
            glm::vec3   offset;
            double      hipsFollow; // the hips' travel, as a share of the foot's, at least
        };
        for (const Slide& sl : {Slide{"[real] stride (lFoot +50cm z along the floor)", glm::vec3(0.0f, 0.0f, 0.50f), 0.40},
                                Slide{"[real] step back (lFoot -40cm z along the floor)", glm::vec3(0.0f, 0.0f, -0.40f), 0.40},
                                Slide{"[real] side step (lFoot +40cm x along the floor)", glm::vec3(0.40f, 0.0f, 0.0f), 0.40}}) {
            Scenario sc;
            sc.grab = "lFoot";
            sc.path = pullPath(sl.offset, 90, 60);
            const RunResult r = run(sc);
            phaseLegs(sl.name,
                         {gateMax("foot-to-cursor at rest (mm)", r.restingMiss * 1000.0, 3.0),
                          gateMin("hips' travel, share of the foot's", r.hipDisp / glm::length(sl.offset), sl.hipsFollow),
                          gateMax("the placed sole off the floor, worst joint (mm)", soleOffFloor(r, "lFoot"), 12.0),
                          // (The standing HEEL may lift behind a long stride: that is a stride.)
                          gateMax("standing foot drift (mm)", r.contactDriftMax * 1000.0, 45.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 5.0),
                          gateMax("head drop (mm)", headDrop(r), 120.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                          gateMax("foot's lag behind the cursor, mean (mm)", r.phases.empty() ? 0.0 : r.phases[0].lagMean() * 1000.0, 8.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)},
                      r, LegGates{8.0, -1.0, -1.0, 10.0});
        }
        // A NEW drag's home is the pose it begins in: a wide stance let go of, then the same foot
        // brought back in, must stand her back up (it stopped 4cm short on knees bent 30 degrees
        // — the flat foot's floor rows trapped the solve, then the wide stance's hip height was
        // cheaper to keep than two straight legs).
        {
            Scenario sc;
            sc.before.push_back({"lFoot", glm::vec3(0.40f, 0.0f, 0.0f), 90, 40});
            sc.grab = "lFoot";
            sc.path = pullPath(glm::vec3(-0.40f, 0.0f, 0.0f), 90, 60);
            sc.toRest = true;
            const RunResult r = run(sc);
            phaseLegs("[real] side step, released, and back in (lFoot +40cm x, then home)",
                         {gateMax("foot-to-cursor at rest (mm)", r.restingMiss * 1000.0, 3.0),
                          gateMax("head below its standing height at the end (mm)", headDrop(r), 10.0),
                          gateMax("knee bend at the end, either leg (deg)", std::max(endBendDeg(r, lShin), endBendDeg(r, rShin)), 12.0),
                          gateMax("the placed sole off the floor, worst joint (mm)", soleOffFloor(r, "lFoot"), 12.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)},
                      r, LegGates{8.0, -1.0, -1.0, 10.0});
        }
        // Two steps: the left foot 45cm forward and let go, then the right brought up beside it.
        {
            Scenario sc;
            sc.before.push_back({"lFoot", glm::vec3(0.0f, 0.0f, 0.45f), 90, 40});
            sc.grab = "rFoot";
            sc.path = pullPath(glm::vec3(0.0f, 0.0f, 0.45f), 90, 60);
            const RunResult r = run(sc);
            phaseLegs("[real] two steps forward (lFoot +45cm z released, then rFoot beside it)",
                         {gateMax("foot-to-cursor at rest (mm)", r.restingMiss * 1000.0, 3.0),
                          gateMax("head below its standing height at the end (mm)", headDrop(r), 15.0),
                          gateMax("knee bend at the end, either leg (deg)", std::max(endBendDeg(r, lShin), endBendDeg(r, rShin)), 20.0),
                          gateMax("the placed sole off the floor, worst joint (mm)", soleOffFloor(r, "rFoot"), 12.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)},
                      r, LegGates{8.0, -1.0, -1.0, 10.0});
        }
        // Lifted, carried and set down in ONE drag: the slide lets go as the foot leaves the floor
        // (the hips go back, the foot rides its shin) and takes hold again as it comes down.
        {
            const float k = 1.0f;
            Scenario sc;
            sc.grab = "lFoot";
            sc.path = {{0, glm::vec3(0.0f), "start"},
                       {30, glm::vec3(0.0f, 0.20f, 0.0f) * k, "lift"},
                       {75, glm::vec3(0.35f, 0.20f, 0.10f) * k, "carry"},
                       {105, glm::vec3(0.35f, 0.0f, 0.10f) * k, "set down"},
                       {165, glm::vec3(0.35f, 0.0f, 0.10f) * k, "hold"}};
            const RunResult r = run(sc);
            double jump = 0.0;
            for (const PhaseStats& ph : r.phases) {
                jump = std::max(jump, ph.maxJump);
            }
            phaseLegs("[real] foot lifted, carried and set down (lFoot up 20cm, 35cm across, down)",
                         {gateMax("foot-to-cursor at rest (mm)", r.restingMiss * 1000.0, 3.0),
                          gateMin("hips' travel (m)", r.hipDisp, 0.10 * k),
                          gateMax("the placed sole off the floor, worst joint (mm)", soleOffFloor(r, "lFoot"), 12.0),
                          gateMax("standing foot drift (mm)", r.contactDriftMax * 1000.0, 20.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 5.0),
                          // (50: a STRAIGHT knee leaves straight in one 6-degree move — the
                          // solver's fold retry, 44mm at the knee — at the lift's first tick and
                          // again as the hips come across and the reaching leg unlocks. 70 since
                          // the weight shift, 2026-09-25: the hips go over the standing foot as the
                          // foot lifts and come back between the feet as it lands, and the sole of
                          // a foot carried on a taut leg rolls flat over its descent at
                          // kSoleTurnStepDeg — 46-61 at the toes across the rigs, 85 before the ease.)
                          gateMax("worst single-tick jump (mm)", jump * 1000.0, 70.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)},
                      // (The knee goes up and comes down: its "tremble" here is the path's. The
                      // twist: 12 since the weight shift — the foot is carried 35cm one way while
                      // the hips go 22cm the other, 57cm of abduction at 20cm of height, and the
                      // leg reaches the last of it with 10 degrees of twist mid-flight; 3 before.)
                      r, LegGates{12.0, -1.0, -1.0, -1.0});
        }
    }
}

/// A knee dragged over its planted foot; an elbow swivelled about a hand that stays.
void RealPhases::limbDragPhases() {
    // --- DRAGGING A KNEE: the foot below it stays PLANTED (IkRig::liftedByDrag) and the knee
    // swings over it — out, in, forward — the leg turning on its heel; pulled UP past where the
    // drag began the foot lets go, trails, and hangs under the knee (the knee drag in
    // Armature::solveIk), and brought back down it returns to its spot, exactly. Before it the
    // rig released the foot and the leg rode the knee rigidly: 15cm forward was a goose step paid
    // for by the STANDING knee, 10cm inward ran the thigh's twist to its limit, and a knee raise
    // stopped 17cm short of the cursor.
    if (wants("knee-drag")) {
        const int lFoot = indexOf("lFoot");
        const int rFoot = need("rFoot");
        const int lShin = indexOf("lShin");
        const int head = need("head");
        struct Swing {
            const char* name;
            glm::vec3   offset;
            int         axis;   // the axis the knee must travel along
            double      travel; // ... at least this far (m)
        };
        for (const Swing& sw : {Swing{"[real] knee swung out over its foot (lShin +12cm x)", glm::vec3(0.12f, 0.0f, 0.0f), 0, 0.08},
                                Swing{"[real] knee pushed forward over its foot (lShin +15cm z)", glm::vec3(0.0f, 0.0f, 0.15f), 2, 0.10}}) {
            Scenario sc;
            sc.grab = "lShin";
            sc.path = pullPath(sw.offset, 60, 60);
            const RunResult r = run(sc);
            phaseLegs(sw.name,
                         {gateMin("knee travel (m)", std::abs(r.grabEnd[sw.axis] - r.grabStart[sw.axis]), sw.travel),
                          gateMax("the knee's foot left its spot (mm, the ankle)", movedMm(r, lFoot), 5.0),
                          gateMax("the other foot moved (mm)", movedMm(r, rFoot), 10.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 5.0),
                          // (45: a knee that stands a little BEHIND straight — the male rig's —
                          // leaves straight in the solver's one 6-degree fold retry, 37mm.)
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 45.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.0),
                          info("hip displacement (mm)", r.hipDisp * 1000.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
        }
        // The raise, held: the knee at the cursor's height (as far ahead as the thigh's length
        // puts it), the shin hanging, the hips where they were.
        {
            Scenario sc;
            sc.grab = "lShin";
            sc.path = pullPath(glm::vec3(0.0f, 0.35f, 0.0f), 70, 60);
            const RunResult r = run(sc);
            double hang = 0.0;
            double hangZ = 0.0;
            if (lFoot >= 0 && lShin >= 0) {
                const glm::vec3 now = r.endPos[static_cast<std::size_t>(lFoot)] - r.endPos[static_cast<std::size_t>(lShin)];
                const glm::vec3 was = r.startPos[static_cast<std::size_t>(lFoot)] - r.startPos[static_cast<std::size_t>(lShin)];
                hang = static_cast<double>(glm::length(glm::vec2(now.x - was.x, now.z - was.z))) * 1000.0;
                hangZ = static_cast<double>(std::abs(now.z - was.z)) * 1000.0;
            }
            // CONTRAPPOSTO (2026-09-25): standing on one leg, the pelvis rolls the FREE side down —
            // the lifted (left) leg's socket ends lower than the standing one's. Sign-free across
            // the rigs (the root's roll channel is not).
            const int lThighRd = need("lThigh");
            const int rThighRd = need("rThigh");
            const double freeHipLower = (lThighRd >= 0 && rThighRd >= 0)
                                            ? static_cast<double>(r.endPos[static_cast<std::size_t>(rThighRd)].y - r.endPos[static_cast<std::size_t>(lThighRd)].y) * 1000.0
                                            : 0.0;
            phaseLegs("[real] knee raise (lShin +35cm y, held)",
                         {gateMin("knee height gained (m)", r.grabEnd.y - r.grabStart.y, 0.32),
                          gateMin("contrapposto: the free hip lower than the standing hip (mm)", freeHipLower, 5.0),
                          // (THE WEIGHT SHIFT, 2026-09-25: the hips come over the standing foot as
                          // the other lifts — 22cm on this rig's wide A-pose — and the raised knee,
                          // held at its cursor, stands that far outside its socket: a hanging shin
                          // lies in the abducted thigh's plane, its foot toward the midline. Fore
                          // and aft the ankle still hangs under the knee; sideways it reads ~150.)
                          // (100 since 2026-10-27, the rotation order composed the format's way: a
                          // flexed thigh ABDUCTS now where it rolled, the knee's goal — on the thigh's
                          // reach about its socket as the drag FOUND it, 24cm inboard of where the
                          // weight shift has carried the socket — rests 4cm short in z, and the hang
                          // under that goal stands the foot 6cm ahead of the knee: 59 on this rig, 60-83
                          // across the character sweep, where the old composition read 3-19. A shin
                          // hanging 8 degrees forward of plumb; the shots read as a knee raise. A goal
                          // sphere that follows the weight shift would close it — a round of its own.)
                          gateMax("the ankle off its hang under the knee, fore-aft (mm)", hangZ, 100.0),
                          info("the ankle off its hang under the knee (mm, floor plane)", hang),
                          gateMax("the weight over the standing foot: centre of mass outside its footprint (mm)",
                                  comOutsideFootMm(r, rFoot, bones), 25.0),
                          info("hip displacement (mm)", r.hipDisp * 1000.0),
                          gateMax("the other foot moved (mm)", movedMm(r, rFoot), 10.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("lifted off the floor (0 = no)", r.suspended ? 1.0 : 0.0, 0.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 5.0),
                          // (A fast swing, by geometry: a thigh hanging straight down gains height
                          // as the square of its swing, so the knee's first 8cm of height are 25cm
                          // of travel — and the toes are half a metre further out on that lever.)
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 70.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
        }
        // ... and brought back down in the same drag: the foot returns to its spot and she
        // stands as she stood (the pose is a function of the target).
        {
            Scenario sc;
            sc.grab = "lShin";
            sc.path = {{0, glm::vec3(0.0f), "start"},
                       {70, glm::vec3(0.0f, 0.35f, 0.0f), "raise"},
                       {100, glm::vec3(0.0f, 0.35f, 0.0f), "hold"},
                       {170, glm::vec3(0.0f), "lower"},
                       {230, glm::vec3(0.0f), "hold"}};
            const RunResult r = run(sc);
            double jump = 0.0;
            for (const PhaseStats& ph : r.phases) {
                jump = std::max(jump, ph.maxJump);
            }
            const double headOff =
                head >= 0 ? static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(head)] -
                                                            r.startPos[static_cast<std::size_t>(head)])) * 1000.0
                          : 0.0;
            phaseLegs("[real] knee raise and back down (lShin +35cm y, then home)",
                         {gateMax("the knee's foot off its spot at the end (mm)", movedMm(r, lFoot), 2.0),
                          gateMax("the knee off where it began (mm)", movedMm(r, lShin), 2.0),
                          gateMax("the head off where it began (mm)", headOff, 2.0),
                          gateMax("hip displacement (mm)", r.hipDisp * 1000.0, 2.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 5.0),
                          gateMax("worst single-tick jump (mm)", jump * 1000.0, 70.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
        }
    }

    // --- DRAGGING AN ELBOW: what an elbow is grabbed for is its swivel, so the HAND tends to stay
    // where it is (the elbow drag in Armature::solveIk) — softly on a bent arm, in full when the
    // hand is pinned (a user pin below the dragged joint HOLDS now) or stands on the floor (a
    // contact below it is seeded) — and an elbow raised beside the body lifts out to the side on
    // the shoulder, not on a shrugged collar. Before it the forearm rode the elbow rigidly (every
    // elbow adjustment threw the hand off what it had been placed on), a pinned hand sat the drag
    // out, and raising an elbow 20cm turned the collar 46 degrees.
    if (wants("elbow-drag")) {
        const int lHand = need("lHand");
        const int lShldr = need("lShldr");
        const auto bendAtStart = [](const RunResult& r) {
            return static_cast<double>(std::max({std::abs(r.grabEulerStart.x), std::abs(r.grabEulerStart.y),
                                                 std::abs(r.grabEulerStart.z)}));
        };
        // The arm is BENT first, by the hand (in, up and forward: a hand brought before the hip)
        // and let go of — the pose an elbow adjustment is made in.
        const PreludeDrag bendArm{"lHand", glm::vec3(-0.20f, 0.10f, 0.15f), 60, 30};
        {
            Scenario sc;
            sc.before.push_back(bendArm);
            sc.grab = "lForeArm";
            sc.path = pullPath(glm::vec3(0.08f, 0.0f, 0.0f), 50, 50);
            const RunResult r = run(sc);
            phaseLegs("[real] elbow swung out on a bent arm (lForeArm +8cm x; the hand tends to stay)",
                         {info("elbow bend as the drag began (deg)", bendAtStart(r)),
                          // (Along its ARC: an elbow lives on the upper arm's reach about the
                          // socket, so swung outward it also rises — a cursor taken 8cm sideways
                          // is met 3-7cm out and 2-4cm up, and the body stays where it was.)
                          gateMin("elbow travel (m)", glm::length(r.grabEnd - r.grabStart), 0.04),
                          // (36-38 on the two oldest generations before the hand lay: their prelude hand, brought before the hip,
                          // now lies on the belly it was brought to, and the swivel carries a flat hand 45-55.)
                          gateMax("the hand left its place (mm)", movedMm(r, lHand), 60.0),
                          gateMax("the shoulder socket moved (mm)", movedMm(r, lShldr), 25.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 30.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.0),
                          gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 5.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
        }
        {
            Scenario sc;
            sc.before.push_back(bendArm);
            sc.grab = "lForeArm";
            sc.userPins = {"lHand"};
            sc.path = pullPath(glm::vec3(0.08f, 0.0f, 0.0f), 50, 50);
            const RunResult r = run(sc);
            phaseLegs("[real] elbow swung out with its hand PINNED (lForeArm +8cm x)",
                         {gateMax("user pin max distance (mm)", r.userPinDistMax * 1000.0, 1.0),
                          // (Informational where the shoulder ends limit-bound: the second generation's
                          // bent arm lands 3 degrees from its shoulder's flexion limit under the corrected
                          // rotation order, and the swivel toward it stops there — 1.5cm of the 3.)
                          limitBoundEnd(r, "lShldr") ? info("elbow travel (m; a shoulder limit-bound)", glm::length(r.grabEnd - r.grabStart))
                                                     : gateMin("elbow travel (m)", glm::length(r.grabEnd - r.grabStart), 0.03),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 30.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
        }
        // A straight arm's elbow raised beside the body: out to the side on the SHOULDER.
        {
            Scenario sc;
            sc.grab = "lForeArm";
            sc.path = pullPath(glm::vec3(0.0f, 0.20f, 0.0f), 50, 50);
            const RunResult r = run(sc);
            phaseLegs("[real] elbow raised beside the body (lForeArm +20cm y)",
                         {gateMin("elbow height gained (m)", r.grabEnd.y - r.grabStart.y, 0.12),
                          // (The shrug: the collar turned 46 degrees and carried the socket 10cm up.)
                          gateMax("the shoulder socket moved (mm)", movedMm(r, lShldr), 50.0),
                          gateMax("head moved (mm)", r.headDisp * 1000.0, 20.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 30.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.0),
                          gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 5.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
        }
        // On all fours (made and let go of), an elbow swung out: the hand stays on the floor.
        if (allFoursDrop > 0.0f) {
            Scenario sc;
            sc.prePose = kAllFoursPose;
            sc.before.push_back({"hip", glm::vec3(0.0f, -allFoursDrop, 0.0f), 80, 40});
            sc.grab = "lForeArm";
            sc.path = pullPath(glm::vec3(0.06f, 0.0f, 0.0f), 50, 50);
            const RunResult r = run(sc);
            // (ON the floor, that is — a contact: on the oldest generation the hands never come down,
            // and since the idle arms HANG they end the prelude 15cm up, pointing at the floor.)
            // (40, 2026-10-28: the second generation's hands come down since the hang's floor margin
            // stands clear of the seed band — they land on their RING-FINGER BASES 4.6cm apart under
            // the chest, and under the swing the wrist rolls 32mm about the planted finger; the rigs
            // whose contact is the wrist itself read 0.005.)
            // (THE SKIN SHELL, 2026-12-03: informational where the prelude leaves the two hands SIDE BY
            // SIDE, skin against skin — the second generation's, landed under the chest on their
            // ring-finger bases with the wrists a hand's width apart. The swing turns the planted hand
            // about its wrist, into the other hand, and the elbow travels 7mm of the 48 it travelled
            // when hands passed through hands: the pose's own, not the swing's.)
            const bool handDown = lHand >= 0 && r.startPos[static_cast<std::size_t>(lHand)].y < 0.10f;
            const int  rHandBone = indexOf("rHand");
            const bool handsApart = lHand < 0 || rHandBone < 0 ||
                                    glm::length(r.startPos[static_cast<std::size_t>(lHand)] - r.startPos[static_cast<std::size_t>(rHandBone)]) > 0.15f;
            // (... and where A LEG STANDS IN THE ELBOW'S WAY: on a short-limbed body this all fours —
            // the feet planted, the knees folded up beside the arms — has the knee right outside the
            // elbow, and an elbow swung out comes to rest against the shin, where it went through it
            // before: two small characters of the sweep, 0.5-4mm of the 47-49 they travelled. Read
            // off the drag's own target: held more than 2cm from the cursor by the body.)
            const bool legInTheWay = r.targetHeldBack > 0.02;
            phaseLegs("[real] on all fours, an elbow swung out (lForeArm +6cm x; its hand stays on the floor)",
                         {handDown ? gateMax("the hand left its place (mm)", movedMm(r, lHand), 40.0)
                                   : info("the hand left its place, hands never came down (mm)", movedMm(r, lHand)),
                          !handDown     ? info("elbow travel, hands never came down (m)", glm::length(r.grabEnd - r.grabStart))
                          : !handsApart ? info("elbow travel, the hands lie against each other (m)", glm::length(r.grabEnd - r.grabStart))
                          : legInTheWay ? info("elbow travel, a leg stands in the elbow's way (m)", glm::length(r.grabEnd - r.grabStart))
                                        : gateMin("elbow travel (m)", glm::length(r.grabEnd - r.grabStart), 0.03),
                          info("the body holds the elbow's target from the cursor (mm)", r.targetHeldBack * 1000.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 25.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 40.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.5),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
        } else {
            skipPhase("[real] on all fours, an elbow swung out (lForeArm +6cm x; its hand stays on the floor)",
                      "the all-fours descent could not be sized on this rig");
        }
    }
}

/// Pelvis drags: the sway, the hinge, the girdle grabs, the walks and the stepping chest drag.
void RealPhases::pelvisPhases() {
    // --- THE HIP SWAY: the pelvis dragged sideways over its standing feet ROLLS (the side it goes
    // toward comes up: the sway's roll reference in Armature::solveIk), so the leg the hips go
    // over stays straight, and the spine takes the roll up so the chest stays level. Before it
    // the pelvis stayed level and that leg's knee — the cheapest joint in the body — bent 12
    // degrees for an 8cm sway while the other leg stood straight on a lifted heel: contrapposto
    // backwards. Brought back, she stands as she stood.
    if (wants("hip-sway")) {
        const int hipBone = indexOf("hip");
        const int head = indexOf("head");
        const int lShin = need("lShin");
        const int rShin = need("rShin");
        {
            Scenario sc;
            sc.grab = "hip";
            sc.path = pullPath(glm::vec3(0.08f, 0.0f, 0.0f), 50, 50);
            const RunResult r = run(sc);
            // The head against the hips, sideways: a torso that rides the rolled pelvis rigidly
            // leaves the head 8cm behind the hips; one that stays upright keeps it over them.
            double headBehind = 0.0;
            if (hipBone >= 0 && head >= 0) {
                const float was = r.startPos[static_cast<std::size_t>(head)].x - r.startPos[static_cast<std::size_t>(hipBone)].x;
                const float now = r.endPos[static_cast<std::size_t>(head)].x - r.endPos[static_cast<std::size_t>(hipBone)].x;
                headBehind = static_cast<double>(std::abs(now - was)) * 1000.0;
            }
            phaseLegs("[real] hip sway (hip +8cm x)",
                         {gateMax("hip-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0),
                          // (How much roll the sway calls for is the STANCE's: the main family
                          // stands wide — a hip socket 12cm inside its foot — and rolls 7 degrees
                          // for 8cm; the generations that stand with their feet under their hips
                          // pass OVER the near foot, both legs shorten, and 1-2 degrees is all
                          // there is to take up: their near knee gives 4, as it did before. The
                          // largest channel is read, so a shin's side bend at its 5-degree limit
                          // counts as "bend" here.)
                          gateMax("knee bend, the leg the hips went over (deg)", endBendDeg(r, lShin), 8.0),
                          gateMax("knee bend, the other leg (deg)", endBendDeg(r, rShin), 8.0),
                          info("pelvis roll (deg, its largest channel)", hipBone >= 0 ? endBendDeg(r, hipBone) : 0.0),
                          gateMax("the head left its place over the hips, sideways (mm)", headBehind, 35.0),
                          gateMax("feet drift (mm, a heel may lift)", r.contactDriftMax * 1000.0, 15.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 25.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
        }
        {
            Scenario sc;
            sc.grab = "hip";
            sc.path = {{0, glm::vec3(0.0f), "start"},
                       {50, glm::vec3(0.08f, 0.0f, 0.0f), "sway"},
                       {80, glm::vec3(0.08f, 0.0f, 0.0f), "hold"},
                       {130, glm::vec3(0.0f), "back"},
                       {190, glm::vec3(0.0f), "hold"}};
            const RunResult r = run(sc);
            const double headOff =
                head >= 0 ? static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(head)] -
                                                            r.startPos[static_cast<std::size_t>(head)])) * 1000.0
                          : 0.0;
            phaseLegs("[real] hip sway and back (hip +8cm x, then home)",
                         {gateMax("hip-to-cursor at rest (mm)", r.restingMiss * 1000.0, 1.0),
                          gateMax("the head off where it began (mm)", headOff, 1.0),
                          gateMax("pelvis roll left (deg)", hipBone >= 0 ? endBendDeg(r, hipBone) : 0.0, 0.2),
                          gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 1.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
        }
    }

    // --- THE HIP HINGE: a standing pelvis taken BACK (or back and down: a half squat) keeps its
    // balance with its TRUNK — the chest comes forward over the feet (pelvis balance in
    // Armature::solveIk: fore and aft only, the standing band of hip heights, drags that began
    // standing and have not stepped, not descents to the floor, not walks). Balance was simply
    // off under a pelvis drag: hips 10cm back left her bolt upright with her head 7cm behind her
    // heels, and a half squat sat back the same way. Brought back, she stands as she stood.
    if (wants("hip-hinge")) {
        const int head = need("head");
        const int lFoot = need("lFoot");
        // How far the head stands BEHIND the ankle (the figures face +z): a body whose head is
        // behind its heels is falling over backwards.
        const auto headBehindAnkle = [&](const RunResult& r) {
            return head >= 0 && lFoot >= 0 ? static_cast<double>(r.endPos[static_cast<std::size_t>(lFoot)].z -
                                                                 r.endPos[static_cast<std::size_t>(head)].z) * 1000.0
                                           : 0.0;
        };
        struct Hinge {
            const char* name;
            glm::vec3   offset;
        };
        for (const Hinge& h : {Hinge{"[real] hip hinge (hip -10cm z)", glm::vec3(0.0f, 0.0f, -0.10f)},
                               Hinge{"[real] half squat (hip -10cm y, -12cm z)", glm::vec3(0.0f, -0.10f, -0.12f)}}) {
            Scenario sc;
            sc.grab = "hip";
            sc.path = pullPath(h.offset, 50, 50);
            const RunResult r = run(sc);
            phaseLegs(h.name,
                         {gateMax("hip-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0),
                          gateMax("the head behind the ankles (mm; negative = ahead of them)", headBehindAnkle(r), 0.0),
                          gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 12.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 30.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
        }
        {
            Scenario sc;
            sc.grab = "hip";
            sc.path = {{0, glm::vec3(0.0f), "start"},
                       {50, glm::vec3(0.0f, 0.0f, -0.10f), "hinge"},
                       {80, glm::vec3(0.0f, 0.0f, -0.10f), "hold"},
                       {130, glm::vec3(0.0f), "back"},
                       {190, glm::vec3(0.0f), "hold"}};
            const RunResult r = run(sc);
            const double headOff =
                head >= 0 ? static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(head)] -
                                                            r.startPos[static_cast<std::size_t>(head)])) * 1000.0
                          : 0.0;
            phaseLegs("[real] hip hinge and back (hip -10cm z, then home)",
                         {gateMax("hip-to-cursor at rest (mm)", r.restingMiss * 1000.0, 1.0),
                          gateMax("the head off where it began (mm)", headOff, 1.5),
                          gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 1.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
        }
    }

    // --- The PELVIS GIRDLE: the joints a click on the hips FINDS. The rig root's own body is two
    // 2cm segments; the pelvic flesh belongs to the pelvis bone, the lower belly to the first
    // spine bone, the hip joints to the thighs — all within two bones of the root, and none can
    // go anywhere the pelvis does not take it. As ordinary trunk drags they met the root's
    // horizontal price: 2.2cm of hips for a 10cm drag, the grab 5-8cm short. They are pelvis
    // drags now (IkRig::girdleGrab), with the GRABBED joint on the cursor.
    if (wants("girdle-grab")) {
        const int hip = indexOf("hip");
        const int head = indexOf("head");
        const int lFoot = indexOf("lFoot");
        // By structure (the generations name them differently): the pelvis bone (findPelvisBone:
        // the hip's child over BOTH legs, else the rig standard's Pelvis role), the hip's child
        // under the head, and the first joint of the left leg — a child of the pelvis bone, or of
        // the hips where there is none.
        const int pelvisBone = findPelvisBone();
        int spineBone = -1, thigh = -1;
        for (std::size_t i = 0; i < bones.size() && hip >= 0; ++i) {
            if (bones[i].parent == hip && under(head, static_cast<int>(i))) {
                spineBone = static_cast<int>(i);
            }
        }
        const int legRoot = pelvisBone >= 0 && under(lFoot, pelvisBone) ? pelvisBone : hip;
        for (std::size_t i = 0; i < bones.size() && legRoot >= 0; ++i) {
            if (bones[i].parent == legRoot && under(lFoot, static_cast<int>(i))) {
                thigh = static_cast<int>(i);
            }
        }
        struct Grab {
            const char* name;
            int         bone;
            glm::vec3   offset;
        };
        for (const Grab& g : {Grab{"[real] pelvis-bone grab, 10cm back", pelvisBone, glm::vec3(0.0f, 0.0f, -0.10f)},
                              Grab{"[real] first-spine-bone grab, 8cm sideways", spineBone, glm::vec3(0.08f, 0.0f, 0.0f)},
                              Grab{"[real] thigh-socket grab, 10cm forward", thigh, glm::vec3(0.0f, 0.0f, 0.10f)}}) {
            if (g.bone < 0 || hip < 0) {
                skipPhase(g.name, "bone not found");
                continue;
            }
            Scenario sc;
            sc.grab = bones[static_cast<std::size_t>(g.bone)].name;
            sc.path = pullPath(g.offset, 50, 50);
            const RunResult r = run(sc);
            const double hipWent =
                static_cast<double>(glm::dot(r.endPos[static_cast<std::size_t>(hip)] - r.startPos[static_cast<std::size_t>(hip)],
                                             glm::normalize(g.offset)) /
                                    glm::length(g.offset));
            phaseLegs(g.name,
                         {gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 1.0),
                          gateMin("the hips' share of the drag", hipWent, 0.80),
                          // (Heel RISE counts as drift: hips taken 10cm forward stand 11-12mm up on
                          // the balls of the feet, grabbed by the root itself just the same.)
                          gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 15.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 30.0),
                          gateMax("hold oscillation (mm)", holdOscMm(r), 1.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
        }
    }

    // --- Hips taken BACK past their stance: the hinge lets go as the walk begins. (As a weight
    // that faded with the hips' distance it let the whole lean go in the last tenth of its range,
    // and was cut outright in the tick a step began: the head was thrown 16cm in one tick.)
    if (wants("hip-back-walk")) {
        Scenario sc;
        sc.grab = "hip";
        sc.path = pullPath(glm::vec3(0.0f, 0.0f, -0.25f), 60, 60);
        const RunResult r = run(sc);
        phaseLegs("[real] hips 25cm back (hinge, then a walk)",
                     {gateMax("hip-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0),
                      gateMin("steps", static_cast<double>(r.stepsTaken), 1.0),
                      gateMax("the head's worst single-tick move (mm)", r.headJumpMax * 1000.0, 50.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 10.0)}, r);
    }

    // --- A lateral HIP drag walks the figure: steps land at floor height, the hip tracks.
    for (const float dist : {0.35f, 0.60f}) {
        char name[96];
        std::snprintf(name, sizeof(name), "[real] hip walk (%.0fcm lateral)", dist * 100.0f);
        if (!wants("walk")) {
            break;
        }
        Scenario sc;
        sc.grab = "hip";
        const int moveTicks = static_cast<int>(dist / 0.004f); // ~0.24 m/s
        sc.path = pullPath(glm::vec3(dist, 0.0f, 0.0f), moveTicks, 150);
        const RunResult r = run(sc);
        double feetOffFloor = 0.0;
        for (const int c : r.contactPins) {
            feetOffFloor = std::max(feetOffFloor, std::abs(static_cast<double>(r.endPos[static_cast<std::size_t>(c)].y) - r.contactBindMinY));
        }
        // The stance should end centered under the hip target (the feet land at the target
        // plus their stance offset): both feet moved by roughly the drag distance.
        double feetMoved = 1e9;
        for (const int c : r.contactPins) {
            feetMoved = std::min(feetMoved, static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(c)] - r.startPos[static_cast<std::size_t>(c)])));
        }
        phaseLegs(name, {gateMin("steps taken", r.stepsTaken, dist > 0.5f ? 5.0 : 3.0),
                            gateMax("hip-to-target at rest (mm)", r.restingMiss * 1000.0, 15.0),
                            // (The trailing HEEL may rest lifted a couple of centimetres: the hip
                            // sits exactly on the cursor and the leg behind it is at its reach.)
                            gateMax("feet off floor at the end (mm)", feetOffFloor * 1000.0, 30.0),
                            gateMin("both feet followed (m)", feetMoved, dist - 0.13),
                            // 25: the settle's own per-tick cap is 20mm and a landing after a
                            // long walk runs right at it (20.3 base, 23.4 on the male rig).
                            gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 25.0)}, r, kLeanLegs);
    }

    // --- A sustained lateral CHEST drag re-plants the feet (balance-driven stepping) and lands
    // on its feet at release.
    if (wants("chest-step")) {
        Scenario sc;
        sc.grab = "chest";
        sc.path = pullPath(glm::vec3(0.45f, 0.0f, 0.0f), 110, 150);
        const RunResult r = run(sc);
        double feetOffFloor = 0.0;
        for (const int c : r.contactPins) {
            feetOffFloor = std::max(feetOffFloor, std::abs(static_cast<double>(r.endPos[static_cast<std::size_t>(c)].y) - r.contactBindMinY));
        }
        phaseLegs("[real] stepping chest drag (chest +45cm x)",
                     {gateMin("steps taken", r.stepsTaken, 2.0),
                      // (It rested 11-12cm short on the main family, 3 on the others, until the
                      // hips followed a dragged trunk joint: the gate was the miss's.)
                      gateMax("chest-to-cursor at rest (mm)", r.restingMiss * 1000.0, 5.0),
                      // (9 until the prompt step trigger of 2026-09-22 (kStepPromptFactor), 21 on the main
                      // family since: with the steps 20 ticks sooner the OTHER foot — 16cm from its spot
                      // against the leading foot's 17 — takes the first step, the walk's order flips,
                      // and the gathering step lands 6cm shorter: the trailing heel rests 2cm up, as
                      // the hip walks' trailing heel does (their gate is 30).)
                      gateMax("feet off floor at the end (mm)", feetOffFloor * 1000.0, 25.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 20.0)}, r, kLeanLegs);
    }
}

} // namespace ikharness
