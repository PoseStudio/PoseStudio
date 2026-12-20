// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file realphases_floor.cpp
 * @brief Real-figure phases (RealPhases, realphases_detail.h): crouches, the live contacts (hands planting, the kneel), everything made from a kneel, and sitting on the floor.
 *        The blocks are verbatim the text that set their gates; realphases.cpp has the map of
 *        the families and the helpers they call.
 */

#include "realphases_detail.h"

using namespace pose;

namespace ikharness {

/// Crouches by the chest and the hip, and standing back up out of one.
void RealPhases::crouchPhases() {
    // --- Pushing the chest down folds a crouch over the planted feet; no foot buries itself.
    if (wants("crouch-push")) {
        Scenario sc;
        sc.grab = "chest_2";
        sc.path = pullPath(glm::vec3(0.0f, -0.25f, 0.0f), 60, 90);
        const RunResult r = run(sc);
        // The push must be FOLLOWED: the pelvis's vertical posture price once met the cursor's
        // bounded pull at 10cm of crouch, and however far the chest was pushed the hips sank 8-10cm
        // and stopped ("she crouches a bit and gets stuck") — it now yields to a downward gesture
        // (kRootYieldStiffness) and the hips come down 22-25cm under this 25cm push on every rig.
        // At that depth the oldest generation's ankles run out and its heels lift: 9 degrees of
        // foot pitch about the ball, by design (hence this phase's own foot-rotation gate).
        phaseLegs("[real] chest push-down (chest_2 -25cm y)",
                     {gateMin("hip drop at release (m)", r.hipDropAtRelease, 0.20),
                      info("hip drop after settle (m)", -r.hipDispY),
                      gateMax("lowest contact vs floor, drag (mm)", (r.contactBindMinY - r.contactMinY) * 1000.0, 10.0),
                      gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0),
                      gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 80.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 20.0)}, r,
                  LegGates{10.0, 30.0, 12.0, -1.0});
    }

    // --- ... and from a crouch she was LEFT in, the next drag must stand her back up. The crouch
    // is made and released first (Scenario::before), so it is the measured drag's posture
    // reference — and the pelvis's vertical price met the bounded pull from below exactly as it
    // had from above: pulled back up 30cm, the hips rose 10cm and stopped, the spine stretching
    // after a cursor the chest ended 19cm short of ("pulling back up does not cause her to stand
    // back up"). The price now yields upward too, by the height the legs had left when the drag
    // began (m_jsRootRiseRoom) — none for a drag that begins standing, so those are untouched.
    if (wants("stand-up")) {
        Scenario sc;
        sc.before.push_back({"chest_2", glm::vec3(0.0f, -0.30f, 0.0f), 90, 40});
        sc.grab = "chest_2";
        sc.path = pullPath(glm::vec3(0.0f, 0.30f, 0.0f), 90, 60);
        const RunResult r = run(sc);
        phaseLegs("[real] stand back up (a released 30cm crouch, chest_2 +30cm y)",
                     {gateMin("hip rise (m)", r.hipDispY, 0.24),
                      gateMax("chest-to-cursor at rest (mm)", r.restingMiss * 1000.0, 10.0),
                      gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0),
                      gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 30.0),
                      info("heel lift max (mm)", r.contactRiseMax * 1000.0),
                      gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 20.0)}, r);
    }

    // --- Dragging the hip down is an explicit crouch: deep, feet planted.
    if (wants("hip-crouch")) {
        Scenario sc;
        sc.grab = "hip";
        sc.path = pullPath(glm::vec3(0.0f, -0.12f, 0.0f), 40, 80);
        const RunResult r = run(sc);
        phaseLegs("[real] hip crouch (hip -12cm y)",
                     {gateMin("hip drop at release (m)", r.hipDropAtRelease, 0.10),
                      info("hip drop after settle (m)", -r.hipDispY),
                      gateMax("lowest contact vs floor, drag (mm)", (r.contactBindMinY - r.contactMinY) * 1000.0, 5.0),
                      // The toe joints ride the sole's transient pitch ~2cm below their rest
                      // height (a centimetre through the floor) — a known soft spot, guarded.
                      gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0),
                      gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 30.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 20.0)}, r, kCrouchLegs);
    }
}

/// Live contacts: the hands planting on an all-fours descent and rising off it, the kneel.
void RealPhases::contactPhases() {
    if (wants("hands-plant")) {
        if (allFoursDrop <= 0.0f) {
            skipPhase("[real] all fours: hands plant",
                        "the all-fours pre-pose does not bring the hands to the floor on this rig");
        } else {
            Scenario sc;
            sc.grab = "hip";
            sc.path = pullPath(glm::vec3(0.0f, -allFoursDrop, 0.0f), 80, 60);
            sc.prePose = kAllFoursPose;
            // (The symmetry gate's first catch, 2026-09-21: the hands came down 35-60mm lopsided on six
            // of the eight rigs, the idle arms' hang stopping the second arm against the first where
            // its loop had just left it. 0.0-0.3mm since the stop is order-independent.)
            const RunResult r = run(sc);
            char name[128];
            std::snprintf(name, sizeof(name), "[real] all fours: hands plant (hip -%.0fcm y, bent at the hips)",
                          allFoursDrop * 100.0f);
            // The gesture is sized for a trunk that keeps its pitch as the hip goes down. A
            // pelvis drag may TILT the pelvis (the root's rotation is an unknown there), and on
            // the oldest generation — thighs out of flexion at -100 deg — it does: the folded
            // trunk comes up with it and the hands stop 20cm above the floor. Beyond the rig,
            // like the arm gestures on a limit-bound shoulder: informational there.
            const bool handsCameDown = r.handsMinY < 0.10;
            phaseLegs(name,
                         {handsCameDown ? gateMin("live contacts planted (max at once)", r.livePinsMax, 2.0)
                                        : info("live contacts planted, hands never came down", r.livePinsMax),
                          handsCameDown ? gateMin("pins at mouse-up (feet + hands)", r.pinsAtRelease, 4.0)
                                        : info("pins at mouse-up, hands never came down", r.pinsAtRelease),
                          // A planted hand is free to TURN (a live contact holds a place, not an
                          // orientation), and on the character rig it settles flatter onto the
                          // floor, its joint 6cm up: what "fingers through the floor" means is the
                          // floor penetration row below (every joint, the fingers included), so
                          // that is the gate; the height is a 5cm guard.
                          // (The WRIST, which lies 3.5-4.5cm over the floor now that a landed hand
                          // rolls onto its palm; it stood 15cm up, on its fingertips, and this
                          // gate said 5cm. Never through the floor:)
                          gateMin("lower hand height min (m)", r.handsMinY, 0.02),
                          // (Where the hands CAME DOWN, that is — the rows above already say so. Since THE
                          // SKIN SHELL, 2026-12-03, a heavy body's thighs come to rest against the
                          // forearms this pre-pose holds out in front of them, rigid with the chest:
                          // the hips stop there and the hands 12cm up, with four pins — the feet and
                          // two knees — where "four pins" used to mean the hands. One character of
                          // the sweep; before, her thighs went through her forearms.)
                          (handsCameDown && r.pinsAtRelease >= 4.0)
                              ? gateMax("lower hand height at the end (m; on its fingertips it read 0.15)", r.handsEndY, 0.09)
                              : info("lower hand height at the end, hands never came down (m)", r.handsEndY),
                          // 15: seven generations hold within 1.5mm; the oldest (shoulder
                          // flexion ends at -75°, the pre-pose's -90° clamps) rises 12.6mm.
                          gateMax("hand rise off its plant at the end (mm)", (r.handsEndY - r.handsMinY) * 1000.0, 15.0),
                          gateMax("live pin slide (mm)", r.livePinSlideMax * 1000.0, 100.0),
                          // (The target is 3cm PAST where the fingertips touch, by design: the
                          // planted hands stop the hip about that far short of it — 3.2cm on the
                          // male rig since the pelvis's rotation got its real price.)
                          gateMin("hip drop at release (m)", r.hipDropAtRelease, allFoursDrop - 0.04),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 25.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
        }
    }
    // (2) ... and standing back up out of it: the planted hands must LET GO again (a live
    // contact is a unilateral support — the arms go taut, then lift off), and the figure rises
    // with its feet still planted, the hip on the cursor.
    if (wants("hands-rise")) {
        if (allFoursDrop <= 0.0f) {
            skipPhase("[real] all fours, then rise",
                        "the all-fours pre-pose does not bring the hands to the floor on this rig");
        } else {
            Scenario sc;
            sc.grab = "hip";
            const glm::vec3 down(0.0f, -allFoursDrop, 0.0f);
            // (ALL THE WAY back up, where it was 35cm: hands that lie FLAT give the arms a hand's
            // length more reach than hands on their fingertips did - at 35cm, and at 50, she stands
            // in a forward fold with her fingertips still on the floor, the hip on its cursor, which
            // is right. Back at standing height they cannot reach it, and must let go.)
            const glm::vec3 up(0.0f, -0.05f, 0.0f);
            sc.path = {{0, glm::vec3(0.0f), "start"}, {80, down, "down"}, {110, down, "hold"},
                       {190, up, "up"},              {250, up, "hold-up"}};
            sc.prePose = kAllFoursPose;
            const RunResult r = run(sc);
            phaseLegs("[real] all fours, then rise (the hip all the way back up)",
                         {r.handsMinY < 0.10 ? gateMin("live contacts planted (max at once)", r.livePinsMax, 2.0)
                                             : info("live contacts planted, hands never came down", r.livePinsMax),
                          gateMax("pins at mouse-up (hands released)", r.pinsAtRelease, 2.0),
                          gateMin("lower hand height at the end (m)", r.handsEndY, 0.25),
                          gateMin("lower hand height min (m)", r.handsMinY, 0.02),
                          gateMax("hip-to-cursor at rest (mm)", r.restingMiss * 1000.0, 20.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 25.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
        }
    }
    // (3) A KNEEL: the hip dragged down and forward until the knees reach the floor. Both
    // knees must plant as supports (with the feet still pinned: the solver restores each foot
    // through its knee pin) and end on the floor. The feet slide back as a real kneel's do (the
    // shin can only lie flat with the ankle a shin's length behind the knee), and the toes of
    // the pinned feet still dip through the floor — the ankle pin holds the standing height;
    // info rows here. (SINCE 2026-09-26 the foot behind a landed knee LIES FLAT on its top —
    // the phase's name — and what follows is the record of the toe-tuck kneel it replaced.)
    // Since the heel-lift round the kneel is a TOE-TUCK kneel: the pitched feet come up onto
    // their toes (the ankle pins rise ~7cm) and the hips travel 30cm forward to sit over the
    // knees — with the hips only 20cm forward the raised ankles held the knees 5cm off the
    // floor. The feet drift is the heel lift plus the slide a kneel needs.
    if (wants("kneel")) {
        Scenario sc;
        sc.grab = "hip";
        sc.path = pullPath(glm::vec3(0.0f, -kneelDrop, kneelForward), 90, 60);
        const RunResult r = run(sc);
        char name[128];
        std::snprintf(name, sizeof(name), "[real] kneel: knees plant (hip -%.0fcm y +%.0fcm z, feet lying flat)",
                      kneelDrop * 100.0f, kneelForward * 100.0f);
        phaseLegs(name,
                     {gateMin("live contacts planted (max at once)", r.livePinsMax, 2.0),
                      gateMin("pins at mouse-up (feet + knees)", r.pinsAtRelease, 4.0),
                      gateMax("lower knee over its floor clearance at the end (m)", r.kneesEndY - kneeClearance, 0.015),
                      gateMax("live pin slide (mm)", r.livePinSlideMax * 1000.0, 60.0),
                      gateMin("hip drop at release (m)", r.hipDropAtRelease, kneelNatural - 0.03),
                      // The kneel round: the knees come down over the feet, not 15cm outside them.
                      // (Under the solver removed 2026-09-18 a knee seed capped at 3cm did it, with the
                      // heel lift moving the ankle inward under a tucked foot; the gate is the guard.)
                      gateMax("knee outboard of its foot at the end (mm)", r.kneeOverFootEnd * 1000.0, 110.0),
                      info("heel lift max (mm)", r.contactRiseMax * 1000.0),
                      info("feet drift (mm)", r.contactDriftMax * 1000.0),
                      gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 35.0),
                      // The HOLD must be still. It was not: the foot's orientation rows were
                      // mis-linearized at a large pitch (jointsolver.cpp: lateralAxisError), the
                      // solve crept and broke out by turns, and through a kneel's still hold the
                      // pose jumped 10cm at a time and oscillated 3cm — behind gates that only
                      // read where the knees ended.
                      // (25 since the feet lie flat, 2026-09-26: the foot rolls onto its top at 150
                      // degrees a second once its knee has landed — 16-20mm a tick at a toe tip —
                      // and on the rig whose knees land last it is still rolling in the hold. A roll
                      // is not a pop; the gate is for the pops.)
                      gateMax("worst single-tick jump in the still hold (mm)",
                              jumpMm(r, 1), 25.0),
                      gateMax("grabbed joint's oscillation in the still hold (mm)",
                              holdOscMm(r), 3.0),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
    }

    // ... and a kneel made the way a USER makes it: a few centimetres deeper and shorter than the
    // rig's own. (2026-09-21) The knees were nailed, in full, to the spot they HOVERED over when
    // they crossed the landing band, and brought straight down there — which a tucked foot at its
    // ankle's limits cannot follow: the knee's pin and the ball's pulled the leg apart with 47,000
    // against the cursor's 1,000 and the hips were thrown 20cm down and back in ONE tick (the
    // in-app galleries' only remaining POP, in two of them). A landing knee is now held in its
    // height, softly in its place, and planted where it lands; the foot below a planted knee
    // keeps its place softly; and with her knees planted the pelvis's tilt is dear — the hips a
    // kneeling body cannot lower were being found by tipping the pelvis 50 degrees.
    if (wantsSized("kneel", kneelDrop, "the kneel could not be sized on this rig")) {
        const int hipBone = need("hip");
        const int pelvisBone = findPelvisBone(); // the hip's child that the legs hang from
        Scenario sc;
        sc.grab = "hip";
        sc.path = pullPath(glm::vec3(0.0f, -(kneelDrop + 0.02f), kneelForward - 0.04f), 90, 40);
        const RunResult r = run(sc);
        phaseLegs("[real] kneel, a little deeper and shorter than the rig's own (what a user drags)",
                  {gateMin("live contacts planted (max at once)", r.livePinsMax, 2.0),
                   // (209mm on the main family: the hips thrown down and back as the knees landed.)
                   gateMax("worst single-tick jump (mm; it read 209)", jumpMm(r), 80.0),
                   gateMax("worst single-tick jump in the still hold (mm)", jumpMm(r, 1), 25.0), // (25: the roll onto the top, see the kneel phase)
                   // (27 + 25 degrees, the pelvis bone at its limit, before its tilt was dear on planted knees.)
                   gateMax("the pelvis's tilt, root and pelvis bone together (deg; it read 52)",
                           std::abs(pitchGainedDeg(r, hipBone) + pitchGainedDeg(r, pelvisBone)), 25.0),
                   info("hip-to-cursor at rest (mm; rigid thighs over planted knees)", r.restingMiss * 1000.0),
                   gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 35.0),
                   gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
    }
}

/// From a kneel: onto all fours, up off them, prone, sat back onto the heels, a limb moved, the repeated drag, the lunge, standing up out of a kneel and a sit.
void RealPhases::kneelPhases() {
    // (4) ... and GETTING UP out of a kneel that was let go of. The kneel is made and released
    // first (Scenario::before), to a realistic depth — 4cm past the kneeling height — so the
    // measured drag begins kneeling: knees on the floor because of the POSE. Planted like feet
    // (the most proximal contact of each leg, held in full, leashed, steppable) they kept a
    // kneeling figure down: dragged up by the hip she arrived 4cm short with a toe through the
    // floor after the stepper "stepped" her knees, and pulled up by the chest she was read as
    // beyond her leashes' reach and LIFTED off the floor, dangling. A drag now begins in the
    // state the last one ended in (IkRig::seedPoseContacts: the feet pinned, the knees live
    // contacts that lift off), rising carries the hips back over the feet, turns the pelvis
    // upright and the legs home, and puts the heels down (see the RISING notes in solveIk).
    // --- KNEELING, and a LIMB moved: she stays on her knees. Getting up is read off the cursor's
    // upward travel, which for a trunk joint or the pelvis IS the body's — and for a limb is not:
    // a hand raised 40cm (a reach the arm has by itself) stood a kneeling figure 28cm up off her
    // knees, and a knee drawn up for a half kneel stood her up the same way. A limb now asks the
    // body up only by what lies beyond its own reach.
    // --- ONTO ALL FOURS, the way a user makes it: a kneel made and let go of, then the CHEST taken
    // forward and down until the hands are on the floor. Until 2026-09-21 there was no gesture for
    // it (hands pushed to the floor were answered by a deep squat, and from a kneel the chest stalled
    // 26-30cm short: the spine curled to its limit over a pelvis that never pitched, the hands 19cm
    // up). A drag that BEGINS on her knees folds at the HIPS (the bow's hinge, the pelvis's pitch
    // cheap and all but uncoupled from the spine: a flat back over upright thighs); the idle arms
    // hang PLUMB under a trunk that has tilted, so the hands land under the shoulders; and a hand
    // on the floor holds its place at its FINGERTIP and is pulled softly onto its PALM, fingers
    // forward, so it rolls down as the shoulder does (held at the wrist it stood on its fingertips,
    // the arm a rigid strut, and the back rounded instead). Sized per rig: the chest ends an arm's
    // length and a palm over the floor, four fifths of its lever ahead of where it knelt.
    if (wantsSized("kneel-allfours", kneelNatural, "the kneel could not be sized on this rig")) {
        const Armature& posedProbe = restPosed;
        const int hip = resolveBone(posedProbe, "hip");
        const int pelvisBone = findPelvisBone();
        const int chest = resolveBone(posedProbe, "chest_2");
        const int shoulder = resolveBone(posedProbe, "lShldr");
        const int elbow = resolveBone(posedProbe, "lForeArm");
        const int hand = resolveBone(posedProbe, "lHand");
        const int handR = resolveBone(posedProbe, "rHand");
        if (hip < 0 || chest < 0 || shoulder < 0 || elbow < 0 || hand < 0 || handR < 0) {
            skipPhase("[real] onto all fours: a kneel, then the chest forward and down", "bones not found on this rig");
        } else {
            const auto at = [&](int b) { return posedProbe.boneWorldPosition(static_cast<std::size_t>(b)); };
            const float armLength = glm::length(at(elbow) - at(shoulder)) + glm::length(at(hand) - at(elbow));
            const float lever = at(chest).y - at(hip).y;
            const float chestKneeling = at(hip).y - (kneelNatural + 0.04f) + lever;
            // (On all fours the trunk lies forward from the hips, so the shoulders are AHEAD of the
            // upper chest joint, not above it: the chest joint sits about at the shoulders' height,
            // an arm's length and a palm over the floor. Asked a standing shoulder-to-chest offset
            // LOWER than that, the chest was pushed under the natural pose - a push-up's bottom on
            // bent elbows, the spine curled 60 degrees - which is not the gesture.)
            const float chestOnAllFours = armLength + 0.03f - 0.25f * (at(shoulder).y - at(chest).y);
            Scenario sc;
            sc.before.push_back({"hip", glm::vec3(0.0f, -(kneelNatural + 0.04f), kneelForward), 90, 40});
            sc.grab = "chest_2";
            sc.path = pullPath(glm::vec3(0.0f, -(chestKneeling - chestOnAllFours), 0.80f * lever), 100, 60);
            RunResult r = run(sc);
            if (limitBoundEnd(r, "lShldr")) {
                r.symmetricGesture = false; // (hands that land on a limit-bound arm land lopsided: 18mm on the oldest rig)
            }
            double spineMost = 0.0;
            for (const char* name : {"abdomenLower", "abdomenUpper", "abdomen2", "chest", "chestLower", "spine1", "spine2", "spine3"}) {
                const int b = posedProbe.boneIndex(name);
                if (b >= 0 && b != chest) {
                    spineMost = std::max(spineMost, std::abs(endPitchDeg(r, b)));
                }
            }
            const double wristsUp = std::max(static_cast<double>(r.endPos[static_cast<std::size_t>(hand)].y),
                                             static_cast<double>(r.endPos[static_cast<std::size_t>(handR)].y));
            const double handsApart = std::abs(static_cast<double>(r.endPos[static_cast<std::size_t>(hand)].x - r.endPos[static_cast<std::size_t>(handR)].x));
            const double shouldersApart = 2.0 * std::abs(static_cast<double>(at(shoulder).x));
            // (The oldest generation's shoulder flexion ends at -75 degrees: its hands land on their
            // fingertips close together under the chest and cannot roll flat - a limb that cannot
            // serve the gesture, so the hands' gates are informational there, as in the arm phases.)
            // (... by the RIG's limits, not the end pose: with the pelvis yielding to the push the
            // shoulder no longer ends AT its limit there, and the hands still land on their fingertips.)
            float shoulderFlexionEnds = -180.0f;
            for (const auto& b : bones) {
                if (b.name == resolveBoneName(posedProbe, "lShldr")) {
                    for (int a = 0; a < 3; ++a) {
                        if (b.rotationLimited[a] && b.rotationMax[a] - b.rotationMin[a] >= 10.0f) {
                            shoulderFlexionEnds = std::max(shoulderFlexionEnds, -std::abs(std::min(b.rotationMin[a], 0.0f)));
                        }
                    }
                    float most = 0.0f;
                    for (int a = 0; a < 3; ++a) {
                        if (b.rotationLimited[a]) {
                            most = std::min(most, b.rotationMin[a]);
                        }
                    }
                    shoulderFlexionEnds = most;
                }
            }
            const bool armBound = limitBoundEnd(r, "lShldr") || shoulderFlexionEnds > -85.0f;
            phaseLegs("[real] onto all fours: a kneel, then the chest forward and down",
                      {gateMin("floor contacts: two knees and two hands", static_cast<double>(r.livePinsMax), 4.0),
                       gateMax("chest to the cursor at rest (mm; it read 260-300)", r.restingMiss * 1000.0, 40.0),
                       // (45-66: the fold is shared with the spine, three joints at 8-22 degrees each -
                       // the in-app shot reads as a natural all-fours, the back a little rounded.)
                       gateMin("the pelvis pitched forward, root and pelvis bone (deg; it read 12)", endPitchDeg(r, hip) + endPitchDeg(r, pelvisBone), 40.0),
                       gateMax("the most-curled spine joint (deg; it read 35, its limit)", spineMost, 25.0),
                       armBound ? info("the higher wrist over the floor, shoulder limit-bound (mm)", wristsUp * 1000.0)
                                : gateMax("the higher wrist over the floor (mm; on its fingertips it read 160)", wristsUp * 1000.0, 90.0),
                       gateMax("the hands apart, over the shoulders' width (it read 3: a metre)", handsApart / std::max(shouldersApart, 1.0e-3), 1.8),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm; the hand snapped 158 to flat before its palm was eased)",
                               dragJumpMm(r), 80.0),
                       gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 25.0)}, r);
        }
    }

    // --- UP OFF ALL FOURS BY THE CHEST (2026-09-22): from all fours (a kneel, then the chest taken
    // forward and down, both let go of) the upper chest taken back UP and BACK to where the kneel
    // had it: she comes up onto her KNEES - the trunk up over the hips, the knees where they were,
    // her arms hanging under her shoulders (hangIdleArms) - and no further in that drag: a kneeling
    // trunk comes up about the hips first, as a seated one does (dragIkTick, IK_JS_KNEEL_RISES),
    // and the knees are held DOWN while the trunk can give what is asked (m_jsKneelHold,
    // IK_JS_NO_KNEEL_HOLD). Before: read as the cursor's whole upward travel the lift was getting
    // up from its first centimetre - the knees unloaded and 6cm off the floor under a trunk still
    // leaning, the legs sent home; and with the rise off, straightening the legs off the toes was
    // the solve's cheap way up (knees 4.5cm in the air). And the arms ended straight out in front
    // of her (the hang's stop, see hangIdleArms).
    if (wantsSized("allfours-up", kneelNatural, "the kneel could not be sized on this rig")) {
        const Armature& posedProbe = restPosed;
        const int hip = resolveBone(posedProbe, "hip");
        const int pelvisBone = findPelvisBone();
        const int chest = resolveBone(posedProbe, "chest_2");
        const int shoulder = resolveBone(posedProbe, "lShldr");
        const int elbow = resolveBone(posedProbe, "lForeArm");
        const int hand = resolveBone(posedProbe, "lHand");
        const int shin = resolveBone(posedProbe, "lShin");
        const int shinR = resolveBone(posedProbe, "rShin");
        if (hip < 0 || chest < 0 || shoulder < 0 || elbow < 0 || hand < 0 || shin < 0 || shinR < 0) {
            skipPhase("[real] up off all fours by the chest: onto her knees", "bones not found on this rig");
        } else {
            const auto at = [&](int b) { return posedProbe.boneWorldPosition(static_cast<std::size_t>(b)); };
            const float armLength = glm::length(at(elbow) - at(shoulder)) + glm::length(at(hand) - at(elbow));
            const float lever = at(chest).y - at(hip).y;
            const float chestKneeling = at(hip).y - (kneelNatural + 0.04f) + lever;
            const float chestOnAllFours = armLength + 0.03f - 0.25f * (at(shoulder).y - at(chest).y);
            Scenario sc;
            sc.before.push_back({"hip", glm::vec3(0.0f, -(kneelNatural + 0.04f), kneelForward), 90, 40});
            sc.before.push_back({"chest_2", glm::vec3(0.0f, -(chestKneeling - chestOnAllFours), 0.80f * lever), 100, 40});
            sc.grab = "chest_2";
            // (Back up and back by what the second prelude took it down and forward: the kneel's
            // chest, over its hips, within the trunk's reach about them - a kneel-up, not a stand-up.)
            sc.path = pullPath(glm::vec3(0.0f, chestKneeling - chestOnAllFours, -0.80f * lever), 100, 60);
            RunResult r = run(sc);
            if (limitBoundEnd(r, "lShldr")) {
                // (As in the all-fours phase: hands that landed on a limit-bound arm landed lopsided, and
                // the shoulders' TWIST — invisible to the joints while the arms stood straight on the
                // floor — differs by 2 degrees between the sides; hung, that is 50mm at the fingertips.)
                r.symmetricGesture = false;
            }
            const auto kneeY = [&](int b) { return static_cast<double>(r.endPos[static_cast<std::size_t>(b)].y); };
            const auto kneeStartY = [&](int b) { return static_cast<double>(r.startPos[static_cast<std::size_t>(b)].y); };
            const double kneesRose = std::max(kneeY(shin) - kneeStartY(shin), kneeY(shinR) - kneeStartY(shinR)) * 1000.0;
            // (The upper arm's direction from straight down, as the in-app scripts' hang.<bone>.)
            const auto hangDegAt = [&](const std::vector<glm::vec3>& pos, int socket, int fold) {
                const glm::vec3 d = pos[static_cast<std::size_t>(fold)] - pos[static_cast<std::size_t>(socket)];
                const float len = glm::length(d);
                return len > 1.0e-4f ? static_cast<double>(glm::degrees(std::acos(glm::clamp(-d.y / len, -1.0f, 1.0f)))) : 0.0;
            };
            const int shoulderR = resolveBone(posedProbe, "rShldr");
            const int elbowR = resolveBone(posedProbe, "rForeArm");
            const double armsHang = std::max(hangDegAt(r.endPos, shoulder, elbow), shoulderR >= 0 && elbowR >= 0 ? hangDegAt(r.endPos, shoulderR, elbowR) : 0.0);
            const double armsHangAtMouseUp = std::max(hangDegAt(r.dragEndPos, shoulder, elbow), shoulderR >= 0 && elbowR >= 0 ? hangDegAt(r.dragEndPos, shoulderR, elbowR) : 0.0);
            phaseLegs("[real] up off all fours by the chest: onto her knees",
                      {gateMax("chest to the cursor at rest (mm)", r.restingMiss * 1000.0, 40.0),
                       gateMax("the knees risen off their all-fours height (mm; they read 45-60)", kneesRose, 15.0),
                       gateMax("the pelvis pitched forward, root and pelvis bone (deg; on all fours 45-66)", endPitchDeg(r, hip) + endPitchDeg(r, pelvisBone), 40.0),
                       info("the upper arms from straight down at mouse-up, the worse (deg)", armsHangAtMouseUp),
                       gateMax("the upper arms from straight down, the worse (deg; they read 60-70, held out in front)", armsHang, 40.0),
                       gateMax("lift-off (every pin released)", r.suspended ? 1.0 : 0.0, 0.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       gateMax("worst single-tick jump (mm)", dragJumpMm(r), 80.0),
                       // (30: the fingertips of arms HANGING at kArmHangStepDeg and wrists relaxing
                       // at kWristRelaxStepDeg step 17-27mm a tick through the hold — 27 on the
                       // oldest generation since its thighs adduct (the fold rule's hinge test,
                       // 2026-09-25), 17-19 before. A pop would read 60 and more.)
                       gateMax("hold-still worst jump (mm)", r.phases[1].maxJump * 1000.0, 30.0),
                       gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 25.0)}, r);
        }
    }

    // --- PRONE (2026-09-22): from all fours (a kneel, then the chest taken forward and down, both
    // let go of) the HIPS taken a thigh's length and more forward, and down to the floor: she lies on
    // her belly, the thighs forward from the planted knees, the shins folded up behind, the hands
    // where they were planted, her face on the floor. Three rules made it (solveIk / updateContacts):
    // the head is no prop under a pelvis drag (planted as a contact when the face touched, it stood
    // her on her head), the pelvis's kneel-tilt price fades as the hips go ahead of a planted knee
    // (dear, the thigh met its extension limit with the pelvis 22 degrees from upright and the hips
    // 30cm up), and the foot behind such a knee gives up its height rows (its shin comes up). The hip
    // and chest heights are the rig's own (a thigh's length forward on the newest generation's long
    // thighs is not yet flat: informational); the base rigs read the hip 14-20cm up. By the CHEST it is
    // not a gesture: the hands are planted contacts that never walk, the arms fold back under the
    // belly (a hand walk under the sockets was tried and thrown out: the two arms met under the
    // chest and broke the pose to one side on five rigs). The oldest rig's arms fold under and meet
    // (asymmetry 317mm): the symmetry gate is off here.
    if (wantsSized("prone", kneelNatural, "the kneel could not be sized on this rig")) {
        const Armature& posedProbe = restPosed;
        const int hip = resolveBone(posedProbe, "hip");
        const int pelvisBone = findPelvisBone();
        const int chest = resolveBone(posedProbe, "chest_2");
        const int shoulder = resolveBone(posedProbe, "lShldr");
        const int elbow = resolveBone(posedProbe, "lForeArm");
        const int hand = resolveBone(posedProbe, "lHand");
        const int shin = resolveBone(posedProbe, "lShin");
        const int thigh = resolveBone(posedProbe, "lThigh");
        const int head = resolveBone(posedProbe, "head");
        if (hip < 0 || chest < 0 || shoulder < 0 || elbow < 0 || hand < 0 || shin < 0 || thigh < 0) {
            skipPhase("[real] prone: from all fours, the hips taken forward and down", "bones not found on this rig");
        } else {
            const auto at = [&](int b) { return posedProbe.boneWorldPosition(static_cast<std::size_t>(b)); };
            const float armLength = glm::length(at(elbow) - at(shoulder)) + glm::length(at(hand) - at(elbow));
            const float lever = at(chest).y - at(hip).y;
            const float chestKneeling = at(hip).y - (kneelNatural + 0.04f) + lever;
            const float chestOnAllFours = armLength + 0.03f - 0.25f * (at(shoulder).y - at(chest).y);
            const float thighLength = glm::length(at(shin) - at(thigh));
            // (Where the hip joint rests on her belly: over the pelvis's flesh on its front — the
            // reading the floor rows use, in the bind frame the belly faces +z — plus a centimetre;
            // and the hips end a thigh's length ahead of the planted knees, which stay.)
            // THE RIG'S OWN FIT, read off the phases' rest probe — the one armature here that carries
            // the body mesh and a rig (wants()). Until 2026-12-02 it was read off a probe of this
            // block's own, which had a rig only where one of its lookups had to build one — never on
            // a reference rig: the constant 0.10 + 0.01 m on all eight, whatever this comment said.
            // Fitted it is 105-128 mm on them (the main family 105-117, the oldest generation 128),
            // and every row of the phase reads within its gate as before: she rests on her own flesh
            // either way (the hip joint ends at the same height to 0.003 mm), so what moves is how far
            // UNDER that the cursor asks — the resting miss, an information row, by -12 to +4 mm — and
            // with it the worst tick by 4 mm at most and the oldest rig's floor penetration, 6.2 to 3.2.
            // A dump with no body mesh sample keeps the constant (a rig sized off the skeleton alone
            // reads the bare flesh radius there).
            const IkRig* fittedRig = g_bodyMesh.empty() ? nullptr : probe.ikRig();
            const float  hipProne = (fittedRig != nullptr ? fittedRig->floorClearanceAlong(hip, glm::vec3(0.0f, 0.0f, 1.0f)) : 0.10f) + 0.01f;
            const float hipOnAllFours = at(hip).y - (kneelNatural + 0.04f) + 0.0f; // (the kneel's hip height: over the knees)
            Scenario sc;
            sc.before.push_back({"hip", glm::vec3(0.0f, -(kneelNatural + 0.04f), kneelForward), 90, 40});
            sc.before.push_back({"chest_2", glm::vec3(0.0f, -(chestKneeling - chestOnAllFours), 0.80f * lever), 100, 40});
            sc.grab = "hip";
            // (A full thigh and a little more ahead of the planted knees: the thigh lies flat forward
            // from the knee, the shin folded up behind, and the hip joint sits a hand past the
            // thigh's far end. Short of that the hips cannot come down: a thigh's length forward the
            // thigh stood at 45 degrees with the hips 30cm up, whatever the cursor asked.)
            sc.path = pullPath(glm::vec3(0.0f, -(hipOnAllFours - hipProne), (std::getenv("IK_HARNESS_PRONE_SHARE") ? static_cast<float>(std::atof(std::getenv("IK_HARNESS_PRONE_SHARE"))) : 1.25f) * thighLength), 140, 60);
            sc.asymmetryGateMm = -1.0; // (informational: the oldest rig's arms fold under the chest and meet)
            const RunResult r = run(sc);
            const auto endY = [&](int b) { return b >= 0 ? static_cast<double>(r.endPos[static_cast<std::size_t>(b)].y) : 0.0; };
            // THE ARMS FOLD OR STAND: the hands are planted where all fours put them and never walk,
            // so the shoulders can come forward and down only as far as the arms give under the
            // body. On the third generation and the newest the drag's travel (a thigh and a quarter)
            // outruns what the arm gives — the third's forearm ends dead straight with the WRIST
            // at its limits, a strut holding the shoulders up; the newest's hands go taut and LIFT
            // OFF — and the hips stop 30-40cm up: a hand walk this design has no gesture for. There
            // the height is informational; elsewhere it is GATED (2026-09-23) — it had been
            // informational everywhere, and the slack hands' ceiling of round 77 stopped the descent
            // dead on every rig for nine rounds (the hips 45cm up) with no gate to say so.
            // (SINCE THE PRONE OF 2026-10-29 the hands let go BY DESIGN — trailing leashes released by
            // the target's share — so a lift-off no longer says the arms stood as struts, and the hip's
            // height is GATED on every rig: the body rests on its own flesh (the thigh's, the belly's).
            // The lift-off and the wrist's limit stay as information.)
            const bool handsLifted = r.liveLiftOffs > 0;
            const bool wristBound = limitBoundEnd(r, "lHand");
            phaseLegs("[real] prone: from all fours, the hips taken forward and down",
                      {info("hip to the cursor at rest (mm; 110-200 on her belly; the arms as struts, 300-450)", r.restingMiss * 1000.0),
                       info("the hands lifted off (1) or the wrist ended limit-bound (2); by design since 2026-10-29", (handsLifted ? 1.0 : 0.0) + (wristBound ? 2.0 : 0.0)),
                       gateMax("the hip joint over the floor at the end (mm; on her belly: 130-200; on all fours, 450)",
                               endY(hip) * 1000.0, static_cast<double>(hipProne + 0.12f) * 1000.0),
                       info("where her belly rests the hip joint, by the rig's fit plus 1cm: the height asked (mm)", static_cast<double>(hipProne) * 1000.0),
                       info("the chest joint over the floor at the end (mm)", endY(chest) * 1000.0),
                       info("the knee over the floor at the end (mm)", endY(shin) * 1000.0),
                       info("the head over the floor at the end (mm)", endY(head) * 1000.0),
                       info("the pelvis pitched forward, root and pelvis bone (deg)", endPitchDeg(r, hip) + endPitchDeg(r, pelvisBone)),
                       info("live contacts at mouse-up", static_cast<double>(r.pinsAtRelease)),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                       // (120-126 on the male and the oldest rig: the hands lift off and re-plant under the still
                       // cursor as the body settles forward, 5-6cm a time - a soft spot.)
                       // (Informational where a wrist ends limit-bound: the third generation's arms,
                       // folding under the belly with the wrists at their limits, flip basins 224mm in
                       // a tick under the corrected rotation order — the prone hold's known twitch.)
                       (limitBoundEnd(r, "lHand") || limitBoundEnd(r, "rHand"))
                           ? info("worst single-tick jump (mm; a wrist limit-bound)", dragJumpMm(r))
                           : gateMax("worst single-tick jump (mm; the feet flipped 164 let go of outright)", dragJumpMm(r), 150.0),
                       gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 25.0)}, r);
        }
    }

    // --- A KNEEL SAT BACK ONTO THE HEELS: from a kneel made and let go of, the hips taken down and
    // back. The hips FOLD and the trunk stays up. On one generation it reclined 41 degrees instead
    // (the root pitched back 20, the pelvis bone 21 more, the hips flexed 9 where the others flex
    // 50): its thighs carry their twist helpers as children beside the shin, and "a girdle joint
    // with two children" - what the pelvis bone was taken for - priced THEM like a pelvis on planted
    // knees (IkRig::isPelvisBone now asks that both LEGS hang from it). Found by looking at the
    // in-app floor gallery on a custom character of that generation; no gate measured a trunk's
    // lean on the heels.
    if (wantsSized("kneel-heels", kneelNatural, "the kneel could not be sized on this rig")) {
        const int hip = need("hip");
        const int pelvisBone = findPelvisBone();
        const int thigh = need("lThigh");
        Scenario sc;
        sc.before.push_back({"hip", glm::vec3(0.0f, -(kneelNatural + 0.04f), kneelForward), 90, 40});
        sc.grab = "hip";
        sc.path = pullPath(glm::vec3(0.0f, -0.10f, -0.30f), 60, 40);
        const RunResult r = run(sc);
        const auto pitch = [&](int bone, const std::vector<glm::vec3>& euler) {
            return bone >= 0 && static_cast<std::size_t>(bone) < euler.size() ? static_cast<double>(euler[static_cast<std::size_t>(bone)].x) : 0.0;
        };
        const double trunkBack = -(pitch(hip, r.endEuler) + pitch(pelvisBone, r.endEuler));
        const double hipsFold = -(pitch(thigh, r.endEuler) - pitch(thigh, r.startEuler));
        phaseLegs("[real] a kneel sat back onto the heels: the hips fold, the trunk stays up",
                  {gateMax("the pelvis pitched back, root and pelvis bone (deg; it read 38 on one generation)", trunkBack, 15.0),
                   gateMin("the hips' flexion gained (deg; it read 5 there; 15 on the oldest rig, 23-27 on the others)", hipsFold, 12.0),
                   info("hip to the cursor at rest (mm; her rigid thighs stop the hips over planted knees: 35-92)", r.restingMiss * 1000.0),
                   gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                   gateMax("worst single-tick jump (mm)", dragJumpMm(r), 60.0)}, r);
    }

    if (wantsSized("kneel-limb", kneelNatural, "the kneel could not be sized on this rig")) {
        const glm::vec3 down(0.0f, -(kneelNatural + 0.04f), kneelForward);
        const int hip = need("hip");
        const int lShin = need("lShin");
        const int rShin = need("rShin");
        {
            Scenario sc;
            sc.before.push_back({"hip", down, 90, 40});
            sc.grab = "lHand";
            sc.path = pullPath(glm::vec3(0.0f, 0.40f, 0.10f), 50, 40);
            const RunResult r = run(sc);
            phaseLegs("[real] kneeling, a hand raised 40cm: she stays on her knees",
                         {gateMax("hand-to-cursor at rest (mm)", r.restingMiss * 1000.0, 2.0),
                          gateMax("the hips moved (mm)", movedMm(r, hip), 20.0),
                          gateMax("the left knee moved (mm)", movedMm(r, lShin), 20.0),
                          gateMax("the right knee moved (mm)", movedMm(r, rShin), 20.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
        }
        {
            // THE HALF KNEEL (2026-09-22): the knee drawn up out of the kneel to hip height and forward
            // — past what the shin reaches over the tucked foot, so the foot lets go — swings its
            // foot UNDER it and lands it ahead, the shin coming down from the knee, the sole flat
            // (solveIk: kneeHangOffset, the hang's offset swung to vertical by the lift, the place
            // spring's spot with it, the sole and toes turned flat). It used to trail at knee height
            // behind — the hang held it where the drag FOUND it, behind a kneeling knee — with the
            // shin folded to its limit and the foot up against the thigh. (The 25cm draw above stays
            // within the shin's reach over the tucked foot: there the knee swings over its planted
            // foot, by design.)
            Scenario sc;
            sc.before.push_back({"hip", down, 90, 40});
            sc.grab = "lShin";
            // (Sized by the THIGH — a length is a body's: 42cm on a half-size character pulled the
            // knee above its hip and the whole leg into the air, the foot 76cm up.)
            const int   lThighB = indexOf("lThigh");
            const float thighLen = (lThighB >= 0 && lShin >= 0)
                                       ? glm::length(probe.boneWorldPosition(static_cast<std::size_t>(lShin)) -
                                                     probe.boneWorldPosition(static_cast<std::size_t>(lThighB)))
                                       : 0.45f;
            sc.path = pullPath(glm::vec3(0.0f, 0.93f * thighLen, 0.67f * thighLen), 80, 40);
            const RunResult r = run(sc);
            const int lFootB = need("lFoot");
            const double footAheadOfKnee = (lFootB >= 0 && lShin >= 0)
                                               ? static_cast<double>(r.endPos[static_cast<std::size_t>(lFootB)].z - r.endPos[static_cast<std::size_t>(lShin)].z) * 1000.0
                                               : 0.0;
            const double footUp = lFootB >= 0 ? static_cast<double>(r.endPos[static_cast<std::size_t>(lFootB)].y) * 1000.0 : 0.0;
            const double shinFlex = lShin >= 0 && static_cast<std::size_t>(lShin) < r.endEuler.size() ? static_cast<double>(r.endEuler[static_cast<std::size_t>(lShin)].x) : 0.0;
            const double rise = lShin >= 0 ? static_cast<double>(r.endPos[static_cast<std::size_t>(lShin)].y - r.startPos[static_cast<std::size_t>(lShin)].y) * 1000.0 : 0.0;
            phaseLegs("[real] kneeling, a knee drawn up to hip height: the half kneel",
                         {gateMin("the drawn knee rose (mm)", rise, 0.66 * thighLen * 1000.0),
                          gateMin("the foot ahead of its knee at the end (mm; behind, folded up, it read -300)", footAheadOfKnee, -60.0),
                          gateMax("the foot over the floor at the end (mm; up against the thigh it read 250)", footUp, 120.0),
                          gateMax("the shin's flexion at the end (deg; it read 155, its limit)", shinFlex, 110.0),
                          gateMax("the hips moved (mm)", movedMm(r, hip), 75.0),
                          gateMax("the other knee moved (mm)", movedMm(r, rShin), 30.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0),
                          // (44-47 on the main family and the newest; 92-136 on the three older generations,
                          // whose kneeling knee shoots 10cm out and back in the draw's first centimetres
                          // — before the foot lets go, in the 25cm draw below just the same, which never
                          // gated it; not this round's: a soft spot.)
                          gateMax("worst single-tick jump (mm)", dragJumpMm(r), 150.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
        }
        {
            Scenario sc;
            sc.before.push_back({"hip", down, 90, 40});
            sc.grab = "lShin";
            sc.path = pullPath(glm::vec3(0.0f, 0.25f, 0.15f), 60, 40);
            const RunResult r = run(sc);
            const double rise = lShin >= 0 ? static_cast<double>(r.endPos[static_cast<std::size_t>(lShin)].y -
                                                                 r.startPos[static_cast<std::size_t>(lShin)].y) * 1000.0
                                           : 0.0;
            phaseLegs("[real] kneeling, a knee drawn up 25cm: the other stays down",
                         {gateMin("the drawn knee rose (mm)", rise, 230.0),
                          // (60-71 on all eight since 2026-09-22; it read 135-139 on the three oldest
                          // generations — the knee shot 8-10cm out and back as its foot began to let go:
                          // the sole and toes turned flat by the lift's first centimetres while the foot
                          // still stood on its tucked toes, pushing them 18mm into the floor's rows.)
                          gateMax("the drawn knee's worst single-tick move (mm)", r.kneeStepMax * 1000.0, 90.0),
                          // (42-60mm since the knees rest their flesh's radius up, 4-5cm, not 1.5: the
                          // guard is against her STANDING UP under a drawn knee — 283mm.)
                          // (70.7 on the main family since the live contacts' hold is eased over the ticks, 2026-09-21.)
                          gateMax("the hips moved (mm)", movedMm(r, hip), 75.0),
                          gateMax("the other knee moved (mm)", movedMm(r, rShin), 30.0),
                          // (Against clearances fitted to the skin — 4-24cm where they were 1.5: 23mm on one
                          // generation, for a tick, as the drawn knee's thigh passes over the other shin.)
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
        }
    }

    // --- A DRAG REPEATED IS THE SAME DRAG (2026-09-24): a kneel made from the rest pose, and the
    // same kneel made after another kneel and a Reset Pose, end in the SAME pose — to the last
    // bit. They did not (2026-09-23): a zero Euler composed as localBind * OR * I * OR^-1 is the
    // bind to a float rounding, a reset left every world matrix 1e-7 off the freshly built
    // figure's, and an unconverged solve grew that to 2e-5 in a tick — and to another basin of a
    // chaotic gesture (Armature::recomposePoseLocal composes a zero Euler to the bind exactly).
    // The gate is ZERO: the pose is a function of the pose it began from and the target.
    if (wantsSized("repeat", kneelNatural, "the kneel could not be sized on this rig")) {
        const glm::vec3 down(0.0f, -(kneelNatural + 0.04f), kneelForward);
        Scenario once;
        once.grab = "hip";
        once.path = pullPath(down, 90, 40);
        Scenario again = once;
        again.before.push_back({"hip", down, 90, 40});
        again.resetAfterBefore = true;
        const RunResult a = run(once);
        const RunResult b = run(again);
        double eulerDiff = 0.0, posDiff = 0.0;
        for (std::size_t i = 0; i < a.endEuler.size() && i < b.endEuler.size(); ++i) {
            eulerDiff = std::max(eulerDiff, static_cast<double>(glm::length(a.endEuler[i] - b.endEuler[i])));
        }
        for (std::size_t i = 0; i < a.endPos.size() && i < b.endPos.size(); ++i) {
            posDiff = std::max(posDiff, static_cast<double>(glm::length(a.endPos[i] - b.endPos[i])));
        }
        phaseLegs("[real] a kneel repeated after a Reset Pose ends in the same pose, to the last bit",
                  {gateMax("the largest channel difference (deg; it read 0.002 before the exact bind)", eulerDiff, 0.0),
                   gateMax("the largest joint difference (mm)", posDiff * 1000.0, 0.0),
                   info("hip to the cursor at rest, the second time (mm)", b.restingMiss * 1000.0)}, b);
    }

    // --- A LUNGE down onto the back knee: one foot slid a stride back and let go of, then the
    // hips taken down. The sway's roll is for a leg that has RUN OUT of length; in a split stance
    // hips going down change the two legs' straight heights by different amounts with no sway at
    // all, and the lunge came out with the pelvis rolled 14 degrees, the front foot rolled to its
    // limit and the front knee across the midline.
    if (wants("lunge")) {
        const int lShin = need("lShin");
        const int rShin = need("rShin");
        const int lFoot = need("lFoot");
        Scenario sc;
        sc.before.push_back({"rFoot", glm::vec3(0.0f, 0.0f, -0.60f), 90, 40});
        sc.grab = "hip";
        // (38cm down with the knee's old 1.5cm clearance: the back knee now lands its flesh's
        // radius up, and a target under that is one the landed knee rightly refuses.)
        sc.path = pullPath(glm::vec3(0.0f, -(0.38f - (kneeClearance - 0.015f)), 0.0f), 80, 40);
        const RunResult r = run(sc);
        const auto at = [&](int bone) { return bone >= 0 ? r.endPos[static_cast<std::size_t>(bone)] : glm::vec3(0.0f); };
        // (The pelvis GRABBED is the hip the harness drags: its own channels are the root's. How
        // far down the back knee comes is the rig's legs'; a front knee 8-12cm inside its foot is
        // the zero-twist leg plane of a wide stance, the crouches' mild valgus — a guard, not the
        // point.)
        const int hipBone = need("hip");
        const glm::vec3 pelvisTurn = hipBone >= 0 && static_cast<std::size_t>(hipBone) < r.endEuler.size()
                                         ? r.endEuler[static_cast<std::size_t>(hipBone)]
                                         : glm::vec3(0.0f);
        phaseLegs("[real] a lunge down toward the back knee (rFoot 60cm back, then hip -38cm)",
                     {// (A back knee that has LANDED — within half a centimetre of its floor clearance —
                      // rightly stops the hips: how deep a lunge goes is the rig's legs'.)
                      gateMax("hip-to-cursor at rest, unless the back knee has landed (mm)",
                              at(rShin).y <= kneeClearance + 0.005f ? 0.0 : r.restingMiss * 1000.0, 30.0),
                      info("hip-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                      // (8: a cursor held out of reach pulls at its full bound since 2026-09-21 — JointSolver::
                      // residuals — and on the character rig, whose back knee lands before the hip is where
                      // it was asked, the over-deep press rolls the pelvis 7.3 degrees where it rolled 3.2.)
                      gateMax("pelvis roll (deg)", static_cast<double>(std::abs(pelvisTurn.z)), 8.0),
                      // (12 since THE STRIDE TURNS THE HIPS, 2026-11-02: the foot slid 60cm back turns the
                      // pelvis 7.5-9 degrees toward the front leg, and the lunge keeps the stride's turn —
                      // a lunge made from a stride has its hips a little open, as an untrained one does;
                      // it read 0.0-0.9 with a square pelvis. The gate is still the lunge's own: a pelvis
                      // turned to find depth reads far past it.)
                      gateMax("pelvis heading (deg)", static_cast<double>(std::abs(pelvisTurn.y)), 12.0),
                      gateMax("the front knee off its foot, sideways (mm)",
                              static_cast<double>(std::abs(at(lShin).x - at(lFoot).x)) * 1000.0, 140.0),
                      info("the back knee over the floor (mm)", static_cast<double>(at(rShin).y) * 1000.0),
                      gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 20.0),
                      gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                      gateMax("worst single-tick jump (mm)", jumpMm(r), 60.0)}, r);
    }

    if (wantsSized("kneel-stand", kneelNatural, "the kneel could not be sized on this rig")) {
        const glm::vec3 down(0.0f, -(kneelNatural + 0.04f), kneelForward);
        for (const char* grab : {"hip", "chest_2"}) {
            Scenario sc;
            sc.before.push_back({"hip", down, 90, 40});
            sc.grab = grab;
            // Back to where the joint sits AT REST (Scenario::toRest), not "the kneel undone":
            // a kneel pitches the torso, so the chest's kneeling position plus the hip's reversed
            // travel ends behind where a balanced standing chest sits — 13cm behind on the newest
            // generation — and balance rightly refuses it (the chest stopped 13cm short of a
            // target no standing body can hold).
            sc.path = pullPath(-down, 120, 60);
            sc.toRest = true;
            const RunResult r = run(sc);
            const bool byHip = std::string(grab) == "hip";
            char name[128];
            std::snprintf(name, sizeof(name), "[real] getting up out of a released kneel, by the %s",
                          byHip ? "hip" : "chest");
            // OPEN: the main figure family gets up CLEAN (heels 14-23mm over their standing
            // height, the grab on the cursor to 0.04mm, nothing through the floor); on the four
            // other generations she gets up — no lift-off, no step, the hips all the way — but
            // ends on lifted heels (4-7cm) and, pulled by the chest, 1-7cm short of the cursor.
            // Not their toes' range, not the foot's priced channel (both tried). The gates below
            // guard today's level on every rig; the numbers to beat are the main family's.
            phaseLegs(name,
                         {gateMax("lifted off the floor (0 = no)", r.suspended ? 1.0 : 0.0, 0.0),
                          // (No step on seven rigs. The oldest generation's kneel leaves its feet
                          // 12cm from where its stance wants them, and once she is up she gathers
                          // them — one or two steps, a fair thing for a body to do.)
                          gateMax("steps", static_cast<double>(r.stepsTaken), 2.0),
                          gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 10.0),
                          gateMin("hip rise (m)", r.hipDispY, kneelNatural - 0.06),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 35.0),
                          // (Against the ANKLE's own standing height: in a tucked-toe kneel several
                          // generations' ankles sit above the contact height, the drag's foot pin is
                          // then the TOES joint, and measured against the lowest pin's rest height a
                          // perfectly flat foot read as "heels 7cm up".)
                          gateMax("heels above their standing height at the end (mm)",
                                  (r.feetMinY - r.feetBindMinY) * 1000.0, 30.0),
                          // By the chest the SPINE still buckles sideways for a few ticks mid-rise
                          // (the chest goes up and back while the legs hold the hips; the back runs
                          // out of backward bend and twists to follow, then snaps straight): a known
                          // soft spot, read here as a fingertip's jump — gated by the hip only.
                          // (A rising body UNLOADS its floor contacts with the rise — Armature::solveIk: it
                          // read 16-162mm while a knee's hold went all at once; 18-73 now.)
                          // (100 and 25 since the feet lie flat in a kneel, 2026-09-26: getting up out of a
                          // FLAT kneel rolls the feet back onto their toes first — the knee's ceiling lifts
                          // with the roll, so the hips wait on it (a mean lag of 15-22mm where the tucked
                          // kneel's read 3-8) — and the handed-over foot's rows come back over the share's
                          // fade (60-97mm at a toe or shin in the tick they land). 85 and 15 before.)
                          // (120 since the bones' frames were put right, 2026-09-30 — every foot now
                          // pitches about its own axis, 7 degrees from where it did: 45-88 on seven rigs,
                          // where the unrolling foot now comes off the floor to turn over; 114 on the
                          // generation whose toes fan from the mid-foot, in the tick its one gathering
                          // step lifts a foot that still stands on its toes — a step's own start, late
                          // in the rise. It read 88 there.)
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 120.0),
                          gateMax("grab's lag behind the cursor, mean (mm)", r.phases.empty() ? 0.0 : r.phases[0].lagMean() * 1000.0, 25.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
        }
    }

    // (4b) ... and out of a kneel WITH ONE FOOT RAISED BETWEEN THE TWO DRAGS (2026-12-01): the kneel made
    // and let go of, the left shin folded up behind its knee with a dial (FK - no drag plants that
    // foot again), and the hips taken back to where they sit at rest. She stands up on the other leg,
    // the raised foot's knee coming up with the hips. A kneel lays the feet FLAT and remembers each
    // foot's share of it with the knee it lies behind (Armature::m_jsFootFlat / m_jsFootKnee), and until
    // 2026-12-01 a foot the next drag did NOT plant kept both: its knee wore the unroll's ceiling
    // (planted height + 25cm) and a deferred lift-off for the whole drag. Measured with that fix
    // taken back: on three of the eight rigs (a main-family one, the third generation and the newest:
    // the ones whose kneel leaves that knee a contact of the next drag) the knee rose 250.05mm exactly
    // and stopped, the hips 164-189mm under their cursor with two pins standing; the five others read
    // as they do now. With it, on all eight: the hips on the cursor to 0.06-0.17mm, the knee up
    // 433-513mm, one pin, worst tick 32-58mm.
    if (wantsSized("kneel-foot-up", kneelNatural, "the kneel could not be sized on this rig")) {
        const glm::vec3 down(0.0f, -(kneelNatural + 0.04f), kneelForward);
        const int raisedKnee = need("lShin");
        const int raisedFoot = need("lFoot");
        const int otherKnee = need("rShin");
        Scenario sc;
        sc.before.push_back({"hip", down, 90, 40});
        sc.fkAfterBefore.push_back({"lShin", glm::vec3(150.0f, 0.0f, 0.0f)});
        sc.grab = "hip";
        sc.path = pullPath(-down, 120, 60);
        sc.toRest = true;
        const RunResult r = run(sc);
        const auto heightMm = [](const std::vector<glm::vec3>& at, int bone) {
            return bone >= 0 && static_cast<std::size_t>(bone) < at.size() ? static_cast<double>(at[static_cast<std::size_t>(bone)].y) * 1000.0 : 0.0;
        };
        phaseLegs("[real] out of a kneel with one foot raised by a dial, by the hip",
                  {gateMax("lifted off the floor (0 = no)", r.suspended ? 1.0 : 0.0, 0.0),
                   gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                   // (0.06-0.17 on the eight rigs; 164-189 on three with the share kept.)
                   gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 10.0),
                   gateMin("hip rise (m)", r.hipDispY, kneelNatural - 0.06),
                   info("the kneel's depth, the rise asked (m)", static_cast<double>(kneelNatural)),
                   info("the raised foot over the floor at the press (mm)", heightMm(r.startPos, raisedFoot)),
                   info("the raised foot's knee at the press (mm)", heightMm(r.startPos, raisedKnee)),
                   info("the raised foot's knee at the end (mm)", heightMm(r.endPos, raisedKnee)),
                   // (433-513mm; 250.05 under the unroll's ceiling - the planted height + 25cm, to the
                   // hundredth of a millimetre. GATED AS A SHARE OF THE KNEEL'S DEPTH, the body's own
                   // measure, since 2026-12-02: 1.00-1.10 on the eight rigs and on the sweep's 23
                   // characters, 0.55-0.59 under the ceiling. In millimetres - 380, the first cut - two
                   // short-legged characters of the sweep read 371 and 374 with the knee as free as
                   // anyone's: 1.07 and 1.10 of their kneel.)
                   info("the raised foot's knee rose (mm)", roseMm(r, raisedKnee)),
                   gateMin("... as a share of the kneel's depth", kneelNatural > 0.0f ? roseMm(r, raisedKnee) / (static_cast<double>(kneelNatural) * 1000.0) : 0.0, 0.85),
                   info("the other knee at the end (mm)", heightMm(r.endPos, otherKnee)),
                   info("the raised foot at the end (mm)", heightMm(r.endPos, raisedFoot)),
                   // (One: the standing foot. The raised foot's knee, kept as a contact in mid-air, was
                   // the second.)
                   gateMax("pins at mouse-up", static_cast<double>(r.pinsAtRelease), 1.0),
                   info("live pins, the most at once", static_cast<double>(r.livePinsMax)),
                   gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 35.0),
                   // (32-58, a shin's swing as the standing knee lets go; 82 on one small character of
                   // the sweep, hence 100 since 2026-12-02 - 85 at the first cut.)
                   gateMax("worst single-tick jump (mm)", jumpMm(r), 100.0),
                   gateMax("grab's lag behind the cursor, mean (mm)", r.phases.empty() ? 0.0 : r.phases[0].lagMean() * 1000.0, 25.0),
                   gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
    }

    // (5) ... and out of a SIT on the floor, by the chest and by the head: the pelvis rolled 25
    // degrees back, the thighs at their flexion limit, the hips half a metre behind the feet. The
    // grabbed joint goes back to where it sits at rest (Scenario::toRest); she must arrive
    // standing — on the cursor, on flat feet — without being lifted, stepping about or jumping.
    if (wantsSized("sit-stand", sitDrop, "the sit could not be sized on this rig")) {
        for (const char* grab : {"chest_2", "head"}) {
            Scenario sc;
            sc.before.push_back({"hip", glm::vec3(0.0f, -sitDrop, -0.50f), 100, 40});
            sc.grab = grab;
            sc.path = pullPath(glm::vec3(0.0f, 0.5f, 0.0f), 150, 60);
            sc.toRest = true;
            const RunResult r = run(sc);
            char name[128];
            std::snprintf(name, sizeof(name), "[real] getting up out of a released sit, by the %s",
                          std::string(grab) == "head" ? "head" : "chest");
            phaseLegs(name,
                         {gateMax("lifted off the floor (0 = no)", r.suspended ? 1.0 : 0.0, 0.0),
                          gateMax("steps", static_cast<double>(r.stepsTaken), 2.0),
                          gateMax("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0, 10.0),
                          gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 35.0),
                          gateMax("heels above their standing height at the end (mm)",
                                  (r.feetMinY - r.feetBindMinY) * 1000.0, 30.0),
                          // (A rising body UNLOADS its floor contacts with the rise — Armature::solveIk: it
                          // read 16-162mm while a knee's hold went all at once; 18-73 now.)
                          gateMax("worst single-tick jump (mm)", jumpMm(r), 85.0),
                          gateMax("grab's lag behind the cursor, mean (mm)", r.phases.empty() ? 0.0 : r.phases[0].lagMean() * 1000.0, 15.0),
                          gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
        }
    }
}

/// Sitting on the floor and what the floor stops: the seat, the recline, the lay-down and the sit-up.
void RealPhases::sitPhases() {
    // --- SITTING on the floor: the hip dragged down to 15cm and 50cm back behind the feet.
    // The thighs run out of flexion and the pelvis bone of its 25° well before the hip gets
    // there, and the solver then loses the feet (15cm off their pins, the toes 4cm through the
    // floor, on every rig); the root pitches back instead, as a real sit does (the root's
    // rotation is one of a pelvis drag's unknowns; under the solver removed 2026-09-18 a
    // pelvis-tilt assist did it). The feet must stay planted and the hip arrive.
    if (wants("sit")) {
        Scenario sc;
        sc.grab = "hip";
        sc.path = pullPath(glm::vec3(0.0f, -sitDrop, -0.50f), 100, 60);
        const RunResult r = run(sc);
        char name[128];
        std::snprintf(name, sizeof(name), "[real] sit on the floor (hip -%.0fcm y -50cm z)",
                      sitDrop * 100.0f);
        phaseLegs(name,
                     {gateMin("hip drop at release (m)", r.hipDropAtRelease, sitDrop - 0.03),
                      gateMax("hip-to-cursor at rest (mm)", r.restingMiss * 1000.0, 20.0),
                      gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 25.0),
                      info("feet drift during the drag, max (mm)", r.contactDriftMaxDrag * 1000.0),
                      gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0),
                      info("pelvis tilt at the end (deg)", r.grabEulerEnd.x - r.grabEulerStart.x),
                      gateMax("settle max step (mm)", r.settleMaxStep * 1000.0, 21.0)}, r);
    }

    // --- THE FLOOR STOPS HER FLESH, AND A SEAT ON IT IS A SUPPORT. The joints above the feet had
    // one floor clearance, 1.5cm: a sit went on down until the hip JOINT was 1.5cm over the floor
    // — 20cm of flesh through it — and the pelvis, never within a centimetre of THAT, was never a
    // contact: a sitting figure stood on her feet alone, 40cm out of balance, and reclined by the
    // chest her arms were flung out as counterweights the tick her hands touched down (70cm at
    // the fingertips, in one tick). The clearances are fitted to the skin now (IkRig::
    // fitFloorClearances), a pelvis resting on the floor is a contact under any drag but its own,
    // and balance stands down while it does.
    if (wantsSized("floor-seat", sitDrop, "the sit could not be sized on this rig")) {
        const int hip = resolveBone(probe, "hip");
        const int head = resolveBone(probe, "head");
        {
            // Dragged 12cm DEEPER than the seat: the floor's rows stop the hips on her flesh.
            Scenario sc;
            sc.grab = "hip";
            sc.path = pullPath(glm::vec3(0.0f, -(sitDrop + 0.12f), -0.50f), 110, 50);
            // (The symmetry gate's second catch: pushed 12cm past the seat, two generations ended with
            // both knees 5-7cm over to one side. The floor's rows on the pelvis's flesh were lopsided:
            // extreme points taken along a direction lattice that was not mirror-symmetric, four of
            // them picked lowest-first. 0.0000mm since both are mirror-closed.)
            const RunResult r = run(sc);
            const double hipOver = hip >= 0 ? static_cast<double>(r.endPos[static_cast<std::size_t>(hip)].y) : 0.0;
            phaseLegs("[real] sat down 12cm too deep: the floor stops her on her seat",
                      {gateMin("the hip joint over the floor, less its seat's clearance (mm; it read -180)",
                               (hipOver - static_cast<double>(seatClearance)) * 1000.0, -25.0),
                       gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 30.0),
                       gateMax("hold: worst single-tick jump (mm)", jumpMm(r, 1), 10.0)}, r);
        }
        {
            // A sit made and let go of, then reclined by the chest: no limb is flung anywhere.
            // (The sit as a user makes it: the hips dragged until the FLOOR stops them.)
            Scenario sc;
            sc.before.push_back({"hip", glm::vec3(0.0f, -(sitDrop + 0.05f), -0.50f), 100, 40});
            sc.grab = "chest_2";
            sc.path = pullPath(glm::vec3(0.0f, -0.25f, -0.35f), 80, 50);
            const RunResult r = run(sc);
            const double headBack = head >= 0 ? static_cast<double>(r.startPos[static_cast<std::size_t>(head)].z -
                                                                    r.endPos[static_cast<std::size_t>(head)].z) * 1000.0
                                              : 0.0;
            phaseLegs("[real] sitting on the floor, reclined by the chest: she leans back, nothing is flung",
                      {gateMin("live contacts at once (the seat is one)", r.livePinsMax, 1.0),
                       gateMin("the head went back (mm; 30 while balance walled it)", headBack, 200.0),
                       // (38-48mm; 99 at a fingertip on the newest generation, the tick a hanging hand lands and its arm is the solve's.)
                       gateMax("worst single-tick jump (mm; it read 680)", jumpMm(r), 120.0),
                       // (The target is out of reach by design, so the hold's first ticks are the move's
                       // last: 38mm on the short-armed generation, whose forearms are down too.)
                       gateMax("hold: worst single-tick jump (mm)", jumpMm(r, 1), 45.0),
                       // (THE HOLD COMES TO REST, 2026-12-03: on five of the eight rigs the seat's fading hold
                       // and the pose it decides chased each other through the whole hold — a knee trembling
                       // 3-27mm a tick — and on through the settle to its 120-tick cap, two seconds after the
                       // mouse-up. The fade's step is halved at each reversal under a still target now
                       // (ikPinRowLiveContact; IK_JS_FADE_STEP_FIXED is the A/B): no settle tick at all.)
                       gateMax("after the mouse-up: worst single-tick step (mm; it read 2.6-27 for 120 ticks)", r.settleMaxStep * 1000.0, 1.0),
                       gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
        }
        {
            // THE SAME SIT WITH BOTH HANDS PINNED where they hang beside her, reclined by the chest past
            // what the arms give (2026-12-03, with the pins that hold under a trunk drag): the pins hold,
            // the chest goes as far as the arms let it, and SHE COMES TO REST. Held up between her
            // pinned hands and her feet the seat hangs a centimetre or three off the floor, in the
            // middle of its hold's fade, and at a fixed fade step she swung on her taut arms for as
            // long as the cursor was held: a five-tick cycle, 14mm at a knee every tick.
            Scenario sc;
            sc.before.push_back({"hip", glm::vec3(0.0f, -(sitDrop + 0.05f), -0.50f), 100, 40});
            sc.userPins = {"lHand", "rHand"};
            sc.pinsAfterBefore = true;
            sc.grab = "chest_2";
            sc.path = pullPath(glm::vec3(0.0f, -0.10f, -0.25f), 60, 90);
            const RunResult r = run(sc);
            phaseLegs("[real] sitting on the floor, both hands pinned, reclined past what the arms give: the pins hold, she comes to rest",
                      {gateMax("a pinned hand moved (mm)", r.userPinDistMax * 1000.0, 0.05),
                       gateMin("the chest still went (mm)", grabTravelMm(r), 50.0),
                       gateMax("worst single-tick jump (mm)", jumpMm(r), 60.0),
                       gateMax("after the mouse-up: worst single-tick step (mm)", r.settleMaxStep * 1000.0, 1.0),
                       gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
        }
        // LAID DOWN ON HER BACK, and sat back up (2026-09-21, the user: "her hip stays pointed
        // up"). The pelvis's pitch was the bow's — a third of a recline, the spine the rest, arched
        // to its limits over a pelvis 40 degrees from the floor — and, 30cm and more from a cursor
        // she could have reached, the solver's model pulled a sixth as hard as the cost it was
        // descending (JointSolver::residuals: a bounded ask at full weight). The seat ROLLS now:
        // the pelvis's pitch reference goes with the target about the seat (Armature::solveIk).
        const int chestBone = resolveBone(probe, "chest_2");
        if (hip >= 0 && chestBone >= 0 && head >= 0) {
            const glm::vec3 rod = probe.boneWorldPosition(static_cast<std::size_t>(chestBone)) -
                                  probe.boneWorldPosition(static_cast<std::size_t>(hip));
            const float trunk = glm::length(rod);
            // From where the chest sits over the seat to where it lies behind it: down to where
            // its own back rests (the chest sits its height over the hips above the seat's
            // clearance, less what the sit's tilt takes), back by nine tenths of the trunk's
            // length (within the trunk's reach of the seat, so the seat need not slide).
            const glm::vec3 down(0.0f, -(0.97f * rod.y + seatClearance - chestBackClearance - 0.01f), -0.90f * trunk);
            std::vector<int> spine; // the spine's bones from the hip up to the upper chest
            for (int cur = chestBone; cur >= 0 && cur != hip; cur = bones[static_cast<std::size_t>(cur)].parent) {
                spine.push_back(cur);
            }
            const auto spineArch = [&](const RunResult& r) {
                double worst = 0.0; // the most EXTENDED spine joint (its flexion channel gone negative)
                for (const int b : spine) {
                    const std::size_t at = static_cast<std::size_t>(b);
                    if (at < r.endEuler.size()) {
                        worst = std::max(worst, static_cast<double>(r.startEuler[at].x - r.endEuler[at].x));
                    }
                }
                return worst;
            };
            const auto pitchBack = [&](const RunResult& r) {
                const std::size_t at = static_cast<std::size_t>(hip);
                return at < r.endEuler.size() ? static_cast<double>(r.startEuler[at].x - r.endEuler[at].x) : 0.0;
            };
            // (The sit is made the way a user makes it — the hips dragged until the FLOOR stops them,
            // 5cm past the seat: stopped a centimetre or two short, one generation's pelvis hovered
            // just outside the band a resting seat is recognized in, and she was no seated figure.)
            const glm::vec3 sitDown(0.0f, -(sitDrop + 0.05f), -0.50f);
            {
                Scenario sc;
                sc.before.push_back({"hip", sitDown, 100, 40});
                sc.grab = "chest_2";
                sc.path = pullPath(down, 110, 60);
                const RunResult r = run(sc);
                const double chestUp = static_cast<double>(r.endPos[static_cast<std::size_t>(chestBone)].y);
                const double headUp = static_cast<double>(r.endPos[static_cast<std::size_t>(head)].y);
                phaseLegs("[real] sitting on the floor, laid down on her back by the chest",
                          {// (-35 to -45 while the pitch was the bow's: the hips stayed pointed up. The
                           // pitch itself, not its change: the oldest generation SITS 26 degrees back.)
                           gateMax("the pelvis's pitch at the end (deg; -90 = flat on her back)",
                                   static_cast<std::size_t>(hip) < r.endEuler.size() ? static_cast<double>(r.endEuler[static_cast<std::size_t>(hip)].x) : 0.0,
                                   -65.0),
                           info("the pelvis rolled back by (deg)", pitchBack(r)),
                           // (18-20, every spine joint at its limit, before.)
                           gateMax("the most-arched spine joint (deg of extension)", spineArch(r), 10.0),
                           gateMax("the chest joint over where its back rests (mm; it read 220)",
                                   (chestUp - static_cast<double>(chestBackClearance)) * 1000.0, 40.0),
                           gateMax("the head joint over the floor (mm)", headUp * 1000.0, 260.0),
                           info("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                           // (12-16cm at the fingertips, tick after tick, while the hands landed and the
                           // arms were the solve's; and the seat's hold came and went on alternate ticks.)
                           gateMax("worst single-tick jump (mm; it read 157)", jumpMm(r), 80.0),
                           gateMax("hold: worst single-tick jump (mm)", jumpMm(r, 1), 25.0),
                           gateMax("hold oscillation (mm)", holdOscMm(r), 2.0),
                           gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0),
                           gateMax("feet drift (mm)", r.contactDriftMax * 1000.0, 40.0),
                           gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
            }
            {
                // ... let go of, and sat back up by the chest in a second drag.
                Scenario sc;
                sc.before.push_back({"hip", sitDown, 100, 40});
                sc.before.push_back({"chest_2", down, 110, 40});
                sc.grab = "chest_2";
                sc.path = pullPath(-down, 110, 60);
                const RunResult r = run(sc);
                const std::size_t at = static_cast<std::size_t>(hip);
                const double pitchUp = at < r.endEuler.size() ? static_cast<double>(r.endEuler[at].x - r.startEuler[at].x) : 0.0;
                const double chestRose = static_cast<double>(r.endPos[static_cast<std::size_t>(chestBone)].y -
                                                             r.startPos[static_cast<std::size_t>(chestBone)].y);
                phaseLegs("[real] lying on her back, sat back up by the chest",
                          {// (3-28 degrees, the chest brought up by a spine curled to its limits, while a
                           // lying figure's chest — level with her hips — did not count as upper body.)
                           gateMin("the pelvis rolled back up (deg)", pitchUp, 55.0),
                           gateMin("the chest came up, as a share of the way it went down", chestRose / std::max(1.0e-3, static_cast<double>(-down.y)), 0.75),
                           // (Where she SAT is not always where she can sit again: the seat slid a few
                           // centimetres as she was laid down, and the thighs meet their flexion limit
                           // sooner from there — 3-10cm on some generations. Open.)
                           info("grab-to-cursor at rest (mm)", r.restingMiss * 1000.0),
                           gateMax("lifted off the floor (0 = no)", r.suspended ? 1.0 : 0.0, 0.0),
                           gateMax("worst single-tick jump (mm)", jumpMm(r), 70.0),
                           gateMax("hold oscillation (mm)", holdOscMm(r), 6.0),
                           gateMax("floor penetration, any joint (mm)", r.penetrationMax * 1000.0, 30.0),
                           gateMax("steps", static_cast<double>(r.stepsTaken), 0.0)}, r);
            }
        } else {
            skipPhase("[real] sitting on the floor, laid down on her back by the chest, and sat back up", "bones not found on this rig");
        }
    }
}

} // namespace ikharness
