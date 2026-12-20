// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file realphases_skin.cpp
 * @brief Real-figure phases (RealPhases, realphases_detail.h): THE SKIN SHELL — a body part
 *        dragged, pinned or tied against another stops at its skin (ik/skinshell.h, ikrigskin.cpp).
 *
 * The gestures are the ones the shell was made for (2026-12-03; the user, with three pictures of
 * limbs through limbs under joined pins: "can we make it so this never happens when posing?"):
 * a hand pushed into a thigh and on across the lap, the wrists tied and pulled into the lap, a
 * crouch with them there, a foot dragged through the other foot, the ankles tied, a hand tied to
 * its thigh through a crouch — and leg against leg: a knee dragged into the other knee (the
 * knees of a sit on the floor are reported beside it). Each is sized by the rig's own limbs, and each is gated on what the
 * shell PROMISES: how deep one part's skin stands inside another's over the pairs the drag holds,
 * beyond what the drag found (RunResult::skinHeldMax; the fingers give and are reported apart).
 *
 * A/B: IK_JS_NO_SKIN_ROWS=1 IK_JS_NO_SKIN_CLAMP=1 is the solve without the shell's rows and the
 * drag target's clamp — the same gestures, parts through parts: every phase here fails with it.
 * IK_SKIN_LEGS_FEET_ONLY=1 is a dragged leg asked about by its foot alone, as two legs that stand
 * are: the last phase's A/B (the knee then stands 15-50mm inside the other knee).
 */

#include "realphases_detail.h"

using namespace pose;

namespace ikharness {

/// The skin shell: hands and forearms against the legs, feet against each other, tied limbs.
void RealPhases::skinPhases() {
    if (!wants("skin-collide")) {
        return;
    }
    const Armature& posed = restPosed;
    const int lHand = resolveBone(posed, "lHand"), rHand = resolveBone(posed, "rHand");
    const int lThigh = resolveBone(posed, "lThigh"), rThigh = resolveBone(posed, "rThigh");
    const int lShin = resolveBone(posed, "lShin"), rShin = resolveBone(posed, "rShin");
    const int lFoot = resolveBone(posed, "lFoot"), rFoot = resolveBone(posed, "rFoot");
    const int lShldr = resolveBone(posed, "lShldr");
    const int hip = resolveBone(posed, "hip");
    if (lHand < 0 || rHand < 0 || lThigh < 0 || rThigh < 0 || lShin < 0 || rShin < 0 || lFoot < 0 || rFoot < 0 || lShldr < 0 || hip < 0) {
        skipPhase("[real] skin: a hand pushed into a thigh, then across the lap", "a hand, a leg joint or the hips not found on this rig");
        return;
    }
    const auto at = [&](int bone) { return posed.boneWorldPosition(static_cast<std::size_t>(bone)); };
    const float armScale = glm::length(at(lHand) - at(lShldr)) / 0.516f;
    const float thighLen = glm::length(at(lShin) - at(lThigh));
    // What a phase reports of one run: the shell's gate, and what the gesture did beside it.
    const auto held = [](const char* label, const RunResult& r, double limitMm) {
        return gateMax(label, r.skinHeldMax * 1000.0, limitMm);
    };
    const auto heldEnd = [](const char* label, const RunResult& r, double limitMm) {
        return gateMax(label, r.skinHeldEnd * 1000.0, limitMm);
    };
    const auto worstPair = [&](const RunResult& r) {
        if (v && r.skinHeldProbe >= 0 && r.skinHeldField >= 0 && r.skinHeldMax > 0.001) {
            std::printf("         deepest held: %s's skin in %s's, %.1f mm (tick %d)\n",
                        bones[static_cast<std::size_t>(r.skinHeldProbe)].name.c_str(),
                        bones[static_cast<std::size_t>(r.skinHeldField)].name.c_str(), r.skinHeldMax * 1000.0, r.skinHeldTick);
        }
    };

    // --- A HAND INTO A THIGH, AND ON ACROSS THE LAP. The cursor goes to a point ON THE THIGH'S
    // BONE, a third of the way down it — inside the flesh, where no hand can be — holds, and goes
    // on to the same point of the OTHER thigh, straight through the first. The hand stops on the
    // skin: head-on it rests there (the base figure's, 33cm from that cursor), and where the way
    // round is oblique it slides on round the thigh (the male rig's ends 9cm from it).
    {
        const glm::vec3 inLeft = glm::mix(at(lThigh), at(lShin), 0.33f);
        const glm::vec3 inRight = glm::mix(at(rThigh), at(rShin), 0.33f);
        Scenario sc;
        sc.grab = "lHand";
        sc.path = {{0, glm::vec3(0.0f), "start"},
                   {50, inLeft - at(lHand), "into the thigh"},
                   {80, inLeft - at(lHand), "hold"},
                   {130, inRight - at(lHand), "across the lap"},
                   {170, inRight - at(lHand), "hold"}};
        const RunResult r = run(sc);
        worstPair(r);
        reportPhase("[real] skin: a hand pushed into a thigh, then across the lap",
                    {held("skin inside skin, drag+settle (mm)", r, 3.0),
                     heldEnd("skin inside skin at the end (mm)", r, 2.0),
                     info("... with the fingers counted, drag+settle (mm)", r.fingerPenetrationMax * 1000.0),
                     // (The cursor is inside the far thigh: the hand rests against a leg, a thigh's
                     // thickness and more from it — and on the target the skin lets it have.)
                     info("the body holds the hand's target from the cursor (mm)", r.targetHeldBack * 1000.0),
                     // (40: the walk's own promise — along the skin the target waits for its joint and
                     // stands no more than kSlideLead, 3cm figure-scaled, ahead of it. 0.02 on six of the
                     // eight rigs, where the hand rests head-on against the first thigh; 10.4-10.5 on the
                     // two whose hand slides on round it; 27-36 on four heavy characters of the sweep,
                     // whose FOREARM lies on the thigh and holds the hand back at the cap. Before the cap
                     // those four read 36-275: the target had crept on along the skin without the hand.)
                     gateMax("the hand's rest from that target (mm)", r.restingMiss * 1000.0, 40.0),
                     gateMin("the hand went (mm)", grabTravelMm(r), 150.0 * static_cast<double>(armScale)),
                     gateMax("worst single-tick jump, into the thigh (mm)", std::max(jumpMm(r, 0), jumpMm(r, 1)), 60.0),
                     gateMax("worst single-tick jump, across the lap (mm)", std::max(jumpMm(r, 2), jumpMm(r, 3)), 80.0),
                     info("steps", static_cast<double>(r.stepsTaken))});
    }

    // --- THE WRISTS TIED (a joined pin), PULLED DOWN INTO THE LAP — and a crouch with them there.
    // The wrists are brought together in front of her as the joined-pin phases bring them, joined,
    // and a hand is taken down and back to where the thighs meet the body: both hands stop on the
    // thighs. For the crouch the hands are laid in the lap first and tied there, and the hips go
    // down: the thighs come up under the forearms (an arm with a joined pin in it was once exempt
    // from every keep-out row, as a hanging arm is: the thighs went 6cm through both forearms).
    {
        const glm::vec3 pL = at(lHand), pR = at(rHand);
        const glm::vec3 meet = 0.5f * (pL + pR) + glm::vec3(0.0f, 0.10f, 0.22f) * armScale;
        const float     gap = 0.05f * armScale;
        const glm::vec3 intoLap = glm::vec3(0.0f, -0.32f, -0.20f) * armScale;
        Scenario lap;
        lap.before = {PreludeDrag{"lHand", meet + glm::vec3(gap, 0.0f, 0.0f) - pL, 60, 30},
                      PreludeDrag{"rHand", meet - glm::vec3(gap, 0.0f, 0.0f) - pR, 60, 30}};
        lap.pinsAfterBefore = true;
        lap.joined = {{"lHand", "rHand"}};
        lap.grab = "lHand";
        lap.path = pullPath(intoLap, 50, 50);
        const RunResult rl = run(lap);
        worstPair(rl);

        Scenario crouch;
        crouch.before = {PreludeDrag{"lHand", meet + intoLap + glm::vec3(gap, 0.0f, 0.0f) - pL, 70, 30},
                         PreludeDrag{"rHand", meet + intoLap - glm::vec3(gap, 0.0f, 0.0f) - pR, 70, 30}};
        crouch.pinsAfterBefore = true;
        crouch.joined = {{"lHand", "rHand"}};
        crouch.grab = "hip";
        crouch.path = pullPath(glm::vec3(0.0f, -0.80f * thighLen, 0.0f), 50, 50);
        const RunResult rc = run(crouch);
        worstPair(rc);
        reportPhase("[real] skin: the wrists tied — pulled down into the lap, and a crouch with them there",
                    {held("into the lap: skin inside skin, drag+settle (mm)", rl, 3.0),
                     heldEnd("... at the end (mm)", rl, 2.0),
                     gateMax("... the pair's distance changed (mm)", rl.joinedDevMax * 1000.0, 0.5),
                     info("... with the fingers counted (mm)", rl.fingerPenetrationMax * 1000.0),
                     info("... the body holds the hand's target from the cursor (mm)", rl.targetHeldBack * 1000.0),
                     gateMax("... worst single-tick jump (mm)", dragJumpMm(rl), 60.0),
                     held("a crouch: skin inside skin, drag+settle (mm)", rc, 3.0),
                     heldEnd("... at the end (mm)", rc, 2.0),
                     gateMax("... the pair's distance changed (mm)", rc.joinedDevMax * 1000.0, 0.5),
                     info("... with the fingers counted (mm)", rc.fingerPenetrationMax * 1000.0),
                     gateMin("... the hips still went (mm)", grabTravelMm(rc), 500.0 * static_cast<double>(thighLen)),
                     gateMax("... worst single-tick jump (mm)", dragJumpMm(rc), 80.0)});
    }

    // --- A FOOT THROUGH THE OTHER FOOT: the cursor goes straight through the standing foot and
    // 12cm out the far side. The dragged foot stops against it (the drag target is walked there,
    // collide-and-slide: clamped afresh each tick it once hopped the leg, 11-14cm in a tick).
    {
        const glm::vec3 across = at(rFoot) - at(lFoot);
        const float     apart = glm::length(across);
        Scenario sc;
        sc.grab = "lFoot";
        sc.path = pullPath(across * ((apart + 0.12f) / std::max(apart, 1.0e-4f)), 60, 50);
        const RunResult r = run(sc);
        worstPair(r);
        reportPhase("[real] skin: a foot dragged through the other foot",
                    {held("skin inside skin, drag+settle (mm)", r, 3.0),
                     heldEnd("skin inside skin at the end (mm)", r, 2.0),
                     info("the body holds the foot's target from the cursor (mm)", r.targetHeldBack * 1000.0),
                     info("the foot's rest from that target (mm)", r.restingMiss * 1000.0),
                     gateMin("the foot went (mm)", grabTravelMm(r), 400.0 * static_cast<double>(apart)),
                     gateMax("worst single-tick jump (mm)", dragJumpMm(r), 80.0),
                     info("steps", static_cast<double>(r.stepsTaken))});
    }

    // --- THE ANKLES TIED: the feet brought to a hand's width apart, joined, and one foot taken
    // across in front of the other; then the knees bent with the ankles tied.
    {
        const glm::vec3 across = at(rFoot) - at(lFoot);
        const float     apart = glm::length(across);
        const float     keep = std::min(0.15f * armScale, 0.8f * apart);
        Scenario base;
        base.before = {PreludeDrag{"lFoot", across * ((apart - keep) / std::max(apart, 1.0e-4f)), 60, 30}};
        base.pinsAfterBefore = true;
        base.joined = {{"lFoot", "rFoot"}};

        Scenario cross = base;
        cross.grab = "lFoot";
        cross.path = pullPath(glm::normalize(across) * (0.16f * armScale) + glm::vec3(0.0f, 0.0f, 0.14f * armScale), 50, 50);
        const RunResult rx = run(cross);
        worstPair(rx);

        Scenario crouch = base;
        crouch.grab = "hip";
        crouch.path = pullPath(glm::vec3(0.0f, -0.65f * thighLen, 0.0f), 50, 50);
        const RunResult rc = run(crouch);
        worstPair(rc);
        reportPhase("[real] skin: the ankles tied — a foot taken across the other, and a crouch",
                    {held("a foot across: skin inside skin, drag+settle (mm)", rx, 3.0),
                     heldEnd("... at the end (mm)", rx, 2.0),
                     gateMax("... the pair's distance changed (mm)", rx.joinedDevMax * 1000.0, 0.5),
                     info("... the body holds the foot's target from the cursor (mm)", rx.targetHeldBack * 1000.0),
                     info("... the foot's rest from that target (mm)", rx.restingMiss * 1000.0),
                     gateMax("... worst single-tick jump (mm)", dragJumpMm(rx), 80.0),
                     held("a crouch: skin inside skin, drag+settle (mm)", rc, 3.0),
                     heldEnd("... at the end (mm)", rc, 2.0),
                     gateMax("... the pair's distance changed (mm)", rc.joinedDevMax * 1000.0, 0.5),
                     gateMin("... the hips still went (mm)", grabTravelMm(rc), 400.0 * static_cast<double>(thighLen)),
                     gateMax("... worst single-tick jump (mm)", dragJumpMm(rc), 80.0)});
    }

    // --- A HAND TIED TO ITS THIGH, THROUGH A CROUCH: the hand is laid on the front of its thigh
    // (the cursor a hand's breadth in front of the bone, a third of the way down), pinned to the
    // thigh, and the hips go down: the forearm lies along the thigh as it comes up, not in it.
    {
        const glm::vec3 onThigh = glm::mix(at(lThigh), at(lShin), 0.33f) + glm::vec3(0.0f, 0.0f, 0.10f * armScale);
        Scenario sc;
        sc.before = {PreludeDrag{"lHand", onThigh - at(lHand), 60, 30}};
        sc.pinsAfterBefore = true;
        sc.joined = {{"lHand", "lThigh"}};
        sc.grab = "hip";
        sc.path = pullPath(glm::vec3(0.0f, -0.75f * thighLen, 0.0f), 50, 50);
        const RunResult r = run(sc);
        worstPair(r);
        reportPhase("[real] skin: a hand tied to its thigh, through a crouch",
                    {held("skin inside skin, drag+settle (mm)", r, 3.0),
                     heldEnd("skin inside skin at the end (mm)", r, 2.0),
                     gateMax("the pair's distance changed (mm)", r.joinedDevMax * 1000.0, 0.5),
                     info("... with the fingers counted (mm)", r.fingerPenetrationMax * 1000.0),
                     gateMin("the hips still went (mm)", grabTravelMm(r), 500.0 * static_cast<double>(thighLen)),
                     gateMax("worst single-tick jump (mm)", dragJumpMm(r), 80.0)});
    }

    // --- LEG AGAINST LEG: a knee dragged into the other knee (the cursor goes to the other knee's
    // own joint). Between the two legs the body volumes' capsules stand for the legs' INNER surface
    // less a flesh margin, and a dragged knee went 15-50mm into the other; a leg the drag has hold
    // of is asked about part by part now (IkRig::beginSkinDrag). The measure is the legs' own
    // (RunResult::skinLegsMax: one leg's skin in the other's, beyond the bind's), so it reads the
    // same whichever pairs are in force. A SIT ON THE FLOOR is run beside it and REPORTED: two legs
    // that both stand keep the foot's rule — skin against skin they sway as a pair (beginSkinDrag
    // has the in-app sit-up that showed it) — so a deep sit's knees still meet at the capsules,
    // 28-35mm inside each other on the main family: the round's known limit, in every report.
    {
        Scenario knee;
        knee.grab = "lShin";
        knee.path = pullPath(at(rShin) - at(lShin), 50, 50);
        const RunResult rk = run(knee);
        std::vector<Gate> rows = {gateMax("a knee into the other: one leg's skin in the other's, drag+settle (mm)", rk.skinLegsMax * 1000.0, 3.0),
                                 gateMax("... at the end (mm)", rk.skinLegsEnd * 1000.0, 2.0),
                                 // (DO THEY TOUCH — 2026-12-06; the user, of a knee drawn in toward the other:
                                 // "they refuse to touch at the thighs ... it is critical that they are able to
                                 // touch". The knee is asked INTO the other: rigid, two legs meet where they are
                                 // widest — high on the inner thighs, a V — and stood there with the knees 4-13cm
                                 // apart (0.1-0.4mm pressed). The thighs' flesh gives to the other leg now
                                 // (IkRig::buildSkinLegGive): they end PRESSED together, and the knees closer.
                                 // Gated where the body holds the knee back from its cursor: one character's
                                 // other leg steps away with the weight shift and the knee reaches its cursor
                                 // touching nothing, before the round and after it.)
                                 rk.targetHeldBack > 0.005
                                     ? gateMin("... the thighs pressed into each other at the end (mm; their flesh gives)", -rk.legsApartEnd * 1000.0, 5.0)
                                     : info("... the thighs pressed into each other at the end [the knee reached its cursor: not gated] (mm)", -rk.legsApartEnd * 1000.0),
                                 info("... the knees' skins apart at the end (mm)", rk.kneesApartEnd * 1000.0),
                                 info("... the body holds the knee's target from the cursor (mm)", rk.targetHeldBack * 1000.0),
                                 gateMin("... the knee went (mm)", grabTravelMm(rk), 150.0 * static_cast<double>(glm::length(at(rShin) - at(lShin)))),
                                 // (80: 14-38 on the eight rigs. On a full-thighed character of the sweep the
                                 // inner THIGHS meet before the knees do, the knee waits there with the cursor
                                 // going on, and then crosses in front of the other knee in two ticks — 40mm at
                                 // the knee, 76 at a toe tip as the foot pivots on its heel under it.)
                                 gateMax("... worst single-tick jump (mm)", dragJumpMm(rk), 80.0)};
        if (sitDrop > 0.0f) {
            Scenario sit;
            sit.grab = "hip";
            sit.path = pullPath(glm::vec3(0.0f, -sitDrop, -0.50f), 100, 60);
            const RunResult rs = run(sit);
            rows.push_back(info("a sit on the floor (two legs that stand: the capsules'): one leg's skin in the other's (mm)", rs.skinLegsMax * 1000.0));
            rows.push_back(info("... at the end (mm)", rs.skinLegsEnd * 1000.0));
        }
        reportPhase("[real] skin: leg against leg — a knee dragged into the other knee", rows);
    }

    // --- THE HANDS BROUGHT TOGETHER (2026-12-06; the user: "hands and wrists coming together, they
    // collide before touching"): the right hand placed in front of her at the middle and pinned
    // there, the left hand taken to it and 4cm past. The skin keeps the two apart — and must let
    // them TOUCH. The two ARMS' gap read at the end, fingers left out — the left hand as often
    // slides past the right and rests with its wrist against it as stops palm to palm. Where it
    // does, the FOREARMS' capsules held it: 5.0mm apart on one character of the sweep, 5-7mm in the
    // same gesture in the application, the hand 9cm short of the pointer — until the forearm
    // capsules stood down for the skin where an arm is dragged (kSkinCoversMovedArms) and the drag
    // target's clamp stopped holding the dragged forearm itself off the other one.
    {
        const glm::vec3 meet(0.5f * (at(lHand).x + at(rHand).x), at(lHand).y + 0.30f * armScale, at(hip).z + 0.25f * armScale);
        const glm::vec3 placeRight = meet + glm::vec3(-0.03f * armScale, 0.0f, 0.0f);
        Scenario sc;
        sc.before = {PreludeDrag{"rHand", placeRight - at(rHand), 60, 30}};
        sc.userPins = {"rHand"};
        sc.pinsAfterBefore = true;
        sc.grab = "lHand";
        sc.path = pullPath(placeRight + glm::vec3(-0.04f * armScale, 0.0f, 0.0f) - at(lHand), 60, 50);
        const RunResult r = run(sc);
        worstPair(r);
        // (The gap is gated where the body HOLDS the hand back from its cursor — then something stops
        // it, and that must be the other arm's skin, touched; a hand that slid on round the other
        // and reached its cursor, as the second generation's does, makes no claim — nor its jump: going
        // round, a hand hops (84mm on that rig, 209 on one character, the same before the round).)
        const bool held_back = r.targetHeldBack > 0.005;
        reportPhase("[real] skin: the hands brought together",
                    {held("skin inside skin, drag+settle (mm)", r, 3.0),
                     heldEnd("skin inside skin at the end (mm)", r, 2.0),
                     held_back ? gateMax("the two arms' skins apart at the end, held back (mm; they must touch)", r.armsApartEnd * 1000.0, 4.0)
                               : info("the two arms' skins apart at the end [the hand went round and reached its cursor: not gated] (mm)",
                                      r.armsApartEnd * 1000.0),
                     info("the body holds the hand's target from the cursor (mm)", r.targetHeldBack * 1000.0),
                     held_back ? gateMax("worst single-tick jump (mm)", dragJumpMm(r), 100.0)
                               : info("worst single-tick jump [the hand went round the other: not gated] (mm)", dragJumpMm(r))});
    }
}

} // namespace ikharness
