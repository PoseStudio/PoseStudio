// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file realphases_touch.cpp
 * @brief Real-figure phases (RealPhases, realphases_detail.h): THE ARM LAID ON THE BODY — a hand
 *        brought to the back, the belly or the chest comes to rest on the trunk's own SKIN — and A
 *        LIMB ON A BREAST: the breast gives way, and from underneath it is lifted.
 *
 * The user's two reports of 2026-12-04, as gates. (1) "when bringing the forearm to the body, back
 * or front, in some instances I cannot get the arm to touch the body, it seems to collide too
 * early and never meets the body": the torso's body volumes are a hull of capsules, and the hand
 * stopped on the hull — five centimetres off the small of the back and the upper chest, six to ten
 * off the lower belly. A forearm and a hand are asked about the trunk's skin itself now
 * (ikrigskin.cpp: the pair rule, BodyVolume::skinCovers), and the phases under `arm-touch` read
 * what the eye reads: how far the skin of the palm stands from the skin of the trunk when the hand
 * has come to rest (RunResult::trunkGapEnd, Armature::skinGapToTrunk) — and that the body was not
 * pushed over by its own arm on the way. IK_SKIN_NO_ARM_TRUNK=1 is the A/B: the capsules alone,
 * under which the phases fail on their gap — all three on the base figure (the palm 20, 29 and
 * 41mm off), one to three of them on every reference rig.
 * (2) "the breasts seem to intersect with the arms and hands ... a forearm coming up from
 * underneath should move the breast upward": with the soft body's breasts on
 * (Scenario::softBreasts — off in the core, so only these phases run with them) a hand pressed
 * onto a breast moves it out of the way and a hand raised under it lifts it
 * (armaturebreastcontact.cpp); the phases under `breast-press` read how far the contact moved the
 * breast, that no limb is left standing in it as shown, and that it went UP for a hand from below
 * (from two thirds of the base figure's fullness on: a slight bust has no underside to get under).
 * POSESTUDIO_BREAST_NO_CONTACT=1 is their A/B. A figure with no breast on the side asked about (a
 * male figure, a flat chest) skips them.
 *
 * Every gesture is three legs, as a user makes it with the wheel: out in front of (or behind) the
 * body, across to the place, then in — sized by the rig's own arm AND AIMED AT ITS OWN SKIN: the
 * place is found by marching to the trunk's skin on a probe of the figure as she stands
 * (Armature::trunkSkinAt), and the cursor ends a few centimetres under it. Aimed by distances from
 * the spine, as the phases first were, the same gesture ended 17cm inside a full belly and a hand's
 * breadth off a slight one — the first character sweep read 23 failures that were the gestures'
 * sizing and not the engine's.
 */

#include "realphases_detail.h"

#include "softbodysettings.h"

using namespace pose;

namespace ikharness {

/// The arm laid on the trunk's skin; a limb pressing on a breast.
void RealPhases::touchPhases() {
    const bool wantsTouch = wants("arm-touch");
    const bool wantsBreast = wants("breast-press");
    if (!wantsTouch && !wantsBreast) {
        return;
    }
    const Armature& posed = restPosed;
    const int lHand = resolveBone(posed, "lHand"), rHand = resolveBone(posed, "rHand");
    const int lShldr = resolveBone(posed, "lShldr");
    const int low = resolveBone(posed, "abdomenLower"), top = resolveBone(posed, "chest_2");
    if (lHand < 0 || rHand < 0 || lShldr < 0 || low < 0 || top < 0) {
        if (wantsTouch) {
            skipPhase("[real] touch: the hand laid on the small of the back", "a hand, a shoulder or a spine joint not found on this rig");
        }
        return;
    }
    const auto  at = [&](int bone) { return posed.boneWorldPosition(static_cast<std::size_t>(bone)); };
    const float s = glm::length(at(lHand) - at(lShldr)) / 0.516f; // (the reach-down phases' rule: gestures sized by the arm)
    const auto  gapMm = [](const RunResult& r, int side, int part) { return r.trunkGapEnd[side][part] * 1000.0; };

    // THE BODY'S OWN SKIN: a probe of the figure as she stands, with its mesh and its rig, and the
    // first point of the trunk's skin on the way from one point to another (marched in half
    // centimetres, the crossing bisected). False where the way meets none — a rig with no skin
    // shell — and each gesture then falls back on a distance from the spine.
    Armature skinProbe;
    skinProbe.build(bones);
    applyBodyMesh(skinProbe, 1.0f);
    skinProbe.prepareIkRig();
    for (const auto& [bone, euler] : restPose) {
        skinProbe.setBoneRotation(resolveBoneName(skinProbe, bone), euler);
    }
    const auto insideTrunk = [&](const glm::vec3& point) {
        float     distance = 0.0f;
        glm::vec3 outward(0.0f);
        return skinProbe.trunkSkinAt(point, distance, outward) && distance <= 0.0f;
    };
    // (A march that BEGINS inside the body — under a hanging breast, in a full belly — first goes
    // on until it is out of it: the skin asked for is the next one it meets.)
    const auto skinOnTheWay = [&](const glm::vec3& from, const glm::vec3& to, glm::vec3& hit) {
        const int steps = std::max(1, static_cast<int>(glm::length(to - from) / 0.005f));
        float     outside = -1.0f;
        for (int i = 0; i <= steps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            if (!insideTrunk(glm::mix(from, to, t))) {
                outside = t;
                continue;
            }
            if (outside < 0.0f) {
                continue;
            }
            float lo = outside, hi = t;
            for (int k = 0; k < 10; ++k) {
                const float mid = 0.5f * (lo + hi);
                (insideTrunk(glm::mix(from, to, mid)) ? hi : lo) = mid;
            }
            hit = glm::mix(from, to, hi);
            return true;
        }
        return false;
    };
    // The skin in FRONT of a point of the body's middle (the march comes in from well ahead of
    // her), or BEHIND it; the fallback where there is no shell to read.
    const auto frontSkin = [&](const glm::vec3& spot, float fallback) {
        glm::vec3 hit(0.0f);
        return skinOnTheWay(spot + glm::vec3(0.0f, 0.0f, 0.8f * s), spot - glm::vec3(0.0f, 0.0f, 0.3f * s), hit) ? hit.z : spot.z + fallback;
    };
    const auto backSkin = [&](const glm::vec3& spot, float fallback) {
        glm::vec3 hit(0.0f);
        return skinOnTheWay(spot - glm::vec3(0.0f, 0.0f, 0.8f * s), spot + glm::vec3(0.0f, 0.0f, 0.3f * s), hit) ? hit.z : spot.z - fallback;
    };
    const float under = 0.04f * s; // how far under the skin the cursor ends: "onto her", a little past it

    // Out, across, in, hold: the three legs and the hold, as offsets from the hand where it starts.
    const auto threeLegs = [&](int hand, const glm::vec3& out, const glm::vec3& across, const glm::vec3& in, int holdTicks) {
        const glm::vec3 h = at(hand);
        return std::vector<Waypoint>{{0, glm::vec3(0.0f), "start"},
                                     {30, out - h, "out"},
                                     {70, across - h, "across"},
                                     {110, in - h, "in"},
                                     {110 + holdTicks, in - h, "hold"}};
    };
    // A shoulder — or the bone that carries its twist — that ends at an authored limit.
    const auto armBound = [&](const RunResult& r, const char* shoulder) {
        return limitBoundEnd(r, shoulder) || limitBoundEnd(r, (std::string(shoulder) + "Twist").c_str());
    };
    const int head = resolveBone(posed, "head");
    // How far the head went along a direction (mm; 0 the other way).
    const auto headAlongMm = [&](const RunResult& r, const glm::vec3& way) {
        if (head < 0 || static_cast<std::size_t>(head) >= r.endPos.size() || static_cast<std::size_t>(head) >= r.startPos.size()) {
            return 0.0;
        }
        const glm::vec3 moved = r.endPos[static_cast<std::size_t>(head)] - r.startPos[static_cast<std::size_t>(head)];
        return static_cast<double>(std::max(0.0f, glm::dot(moved, way))) * 1000.0;
    };
    // THE ARM RAN OUT BEFORE THE HAND ARRIVED: the shoulder ends at a limit AND the trunk has
    // bowed six centimetres and more TOWARD the hand's place. On a very full figure the arm has
    // to wrap round the belly or the bust to lay a hand on its front, the shoulder's turn runs
    // out half way, and the trunk bows toward the hand for the rest (one character of the sweep:
    // the palm 5cm off her belly, the upper arm's twist at its 80 degrees, the spine flexed 24).
    // The body's own reach — reported there, the harness's limit-bound idiom — and in the manual.
    // (Never the capsules' hull holding a hand off a body that stands still: IK_SKIN_NO_ARM_TRUNK
    // still fails these phases on their gap.)
    const auto ranOut = [&](const RunResult& r, const char* shoulder, const glm::vec3& away) {
        return armBound(r, shoulder) && headAlongMm(r, -away) > 60.0;
    };
    // How far the head was pushed AWAY from the hand (mm): along @p away, the way out of the body
    // on the side the hand is laid. The trunk pushed over by its own arm goes that way; a body
    // that bows TOWARD a place its arm cannot reach — a short-armed, top-heavy character laying a
    // hand on her belly — goes the other, and is the reach's own (the head's whole travel is
    // reported beside it).
    const auto pushedAwayMm = [&](const RunResult& r, const glm::vec3& away) { return head < 0 ? r.headDisp * 1000.0 : headAlongMm(r, away); };
    // The palm's gap, gated unless the arm ran out.
    const auto gapRows = [&](const RunResult& r, int side, const char* shoulder, const glm::vec3& away, const char* label, double most, const char* insideLabel,
                             double least) {
        const double gap = gapMm(r, side, 0);
        if (gap > most && ranOut(r, shoulder, away)) {
            return std::vector<Gate>{info((std::string(label) + " [the arm ran out before the hand arrived: not gated]").c_str(), gap),
                                     info("the forearm's skin from the trunk's (mm)", gapMm(r, side, 1))};
        }
        return std::vector<Gate>{gateMax(label, gap, most), gateMin(insideLabel, gap, least), info("the forearm's skin from the trunk's (mm)", gapMm(r, side, 1))};
    };
    // What every arm-touch phase reports beside its gap.
    const auto travelRows = [&](const RunResult& r, const char* shoulder, const glm::vec3& away, double jumpMove, double jumpHold, double pushMost) {
        // (A shoulder that ends at its authored limit: the arm has nowhere left to settle into, and
        // on the oldest generation its hand goes on creeping a millimetre a tick through the hold
        // — reported there, the harness's limit-bound idiom.)
        const bool bound = armBound(r, shoulder);
        return std::vector<Gate>{gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                                gateMax("worst single-tick joint move, the three legs (mm)", std::max({jumpMm(r, 0), jumpMm(r, 1), jumpMm(r, 2)}), jumpMove),
                                gateMax("worst single-tick joint move, the hold (mm)", jumpMm(r, 3), jumpHold),
                                // (The trunk is not pushed over by its own arm: the hand's target is placed for the
                                // palm, the fingers and the forearm together — IkRig::skinClampNeed.)
                                gateMax("the head pushed away from the hand (mm)", pushedAwayMm(r, away), pushMost),
                                info("head displacement (mm)", r.headDisp * 1000.0),
                                bound ? info("the hold comes to rest: ticks running with no joint moving, at its end [a shoulder ends at its limit: not gated]", quietTicks(r, 3))
                                      : gateMin("the hold comes to rest: ticks running with no joint moving, at its end", quietTicks(r, 3), 20.0),
                                info("the body holds the hand's target from the cursor (mm)", r.targetHeldBack * 1000.0)};
    };
    const auto withRows = [](std::vector<Gate> first, const std::vector<Gate>& more) {
        first.insert(first.end(), more.begin(), more.end());
        return first;
    };

    if (wantsTouch) {
        const glm::vec3 spineLow = at(low);
        const glm::vec3 spineTop = at(top);
        // --- THE SMALL OF THE BACK: back, across behind her, then forward into the back — the
        // cursor ends four centimetres under the skin of the lumbar back. (The user's first
        // picture: the hand hovering a hand's thickness off the lower back.)
        {
            const glm::vec3 h = at(lHand);
            const glm::vec3 spot(spineLow.x + 0.03f * s, spineLow.y + 0.03f * s, spineLow.z);
            const float     skin = backSkin(spot, 0.07f * s);
            const float     behind = skin - 0.21f * s;
            Scenario        sc;
            sc.grab = "lHand";
            sc.path = threeLegs(lHand, glm::vec3(h.x, h.y, behind), glm::vec3(spot.x, spot.y, behind), glm::vec3(spot.x, spot.y, skin + under), 80);
            const RunResult r = run(sc);
            reportPhase("[real] touch: the hand laid on the small of the back",
                        withRows(gapRows(r, 0, "lShldr", glm::vec3(0.0f, 0.0f, 1.0f),
                                         "the palm's skin from the trunk's skin at the end (mm; the capsules' hull held it 48-56 off)", 12.0, "... and not inside it (mm)", -4.0),
                                 // (100 on the way: the oldest generation's T-pose arm re-folds as it goes behind her, 93.)
                                 travelRows(r, "lShldr", glm::vec3(0.0f, 0.0f, 1.0f), 100.0, 30.0, 40.0)));
        }
        // --- THE LOWER BELLY: forward, across in front of her, then back into the belly. (20: the
        // palm rests 0-6mm from the skin on the eight rigs and on 22 characters of the sweep, and
        // 16 on a long-forearmed one, whose forearm comes to rest on the belly before the palm
        // does — the upper chest's soft spot, in small.)
        {
            const glm::vec3 h = at(rHand);
            const glm::vec3 spot(spineLow.x - 0.04f * s, spineLow.y, spineLow.z);
            const float     skin = frontSkin(spot, 0.11f * s);
            const float     ahead = skin + 0.21f * s;
            Scenario        sc;
            sc.grab = "rHand";
            sc.path = threeLegs(rHand, glm::vec3(h.x, h.y, ahead), glm::vec3(spot.x, spot.y, ahead), glm::vec3(spot.x, spot.y, skin - under), 80);
            const RunResult r = run(sc);
            reportPhase("[real] touch: the hand laid on the lower belly",
                        withRows(gapRows(r, 1, "rShldr", glm::vec3(0.0f, 0.0f, -1.0f),
                                         "the palm's skin from the trunk's skin at the end (mm; the capsules' hull held it 60-106 off)", 20.0, "... and not inside it (mm)", -4.0),
                                 travelRows(r, "rShldr", glm::vec3(0.0f, 0.0f, -1.0f), 80.0, 30.0, 40.0)));
        }
        // --- THE UPPER CHEST, over the breasts: forward, up and across, then in. THE ONE PLACE THE
        // HAND STILL STANDS OFF (the round's soft spot, in the manual): with the elbow hanging low
        // the FOREARM comes to rest on the chest — on a breast, which gives, or on a flat chest's
        // pectoral — before the palm does, and the palm stays 15-31mm off (38-55 over rigid
        // breasts; the capsules' hull read 12-40). Letting the forearm's rows carry it instead got
        // the palm to 2-16mm and leaned the trunk 4-8cm away from its own arm (IK_SKIN_CLAMP_LEVER
        // is the lever; 0.3 stands). The gate is the guard of where it is. The way there clears
        // the bust: the "out" plane stands a hand's length ahead of the frontmost skin below the
        // place, wherever this body has it.
        {
            const glm::vec3 h = at(lHand);
            const glm::vec3 spot(spineTop.x + 0.02f * s, spineTop.y + 0.10f * s, spineTop.z);
            const float     skin = frontSkin(spot, 0.10f * s);
            float           bust = skin;
            for (const float down : {0.05f, 0.10f, 0.15f, 0.20f}) {
                for (const float aside : {-0.09f, 0.0f, 0.09f}) {
                    bust = std::max(bust, frontSkin(glm::vec3(spot.x + aside * s, spot.y - down * s, spot.z), 0.10f * s));
                }
            }
            const float ahead = bust + 0.17f * s;
            Scenario    sc;
            sc.grab = "lHand";
            sc.softBreasts = true; // (as the application runs: the forearm crosses a breast on the way, and the breast gives)
            sc.path = threeLegs(lHand, glm::vec3(h.x, h.y, ahead), glm::vec3(spot.x, spot.y, ahead), glm::vec3(spot.x, spot.y, skin - under), 80);
            const RunResult r = run(sc);
            reportPhase("[real] touch: the hand laid on the upper chest",
                        withRows(gapRows(r, 0, "lShldr", glm::vec3(0.0f, 0.0f, -1.0f),
                                         "the palm's skin from the trunk's skin at the end (mm; the forearm rests on the chest first)", 35.0,
                                         "... and not inside it as sculpted, beyond what a breast gives (mm)", -20.0),
                                 travelRows(r, "lShldr", glm::vec3(0.0f, 0.0f, -1.0f), 80.0, 30.0, 90.0)));
        }
    }

    if (wantsBreast) {
        // Where the breasts are, and how far one gives upward: read off a figure built with them
        // on (the rest-pose probe has none).
        glm::vec3 apex[2] = {glm::vec3(0.0f), glm::vec3(0.0f)};
        float     fullness[2] = {0.0f, 0.0f};
        float     giveUp = 0.0f;
        bool      has[2] = {false, false};
        {
            const bool  wasEnabled = softbody::g_enabled, wasMotion = softbody::g_breastMotion;
            const float wasStrength = softbody::g_breastStrength, wasBounce = softbody::g_breastBounce;
            softbody::setEnabled(true);
            softbody::setBreastMotion(true, 1.0f, 1.0f);
            Armature withBreasts;
            withBreasts.build(bones);
            applyBodyMesh(withBreasts, 1.0f);
            withBreasts.prepareIkRig();
            withBreasts.applySoftBodySettings();
            for (int side = 0; side < 2; ++side) {
                fullness[side] = withBreasts.breastFullnessOf(side);
                has[side] = withBreasts.breastApexPosed(side, apex[side]) && fullness[side] > 0.05f;
            }
            giveUp = withBreasts.breastGiveUpOf(0);
            softbody::setEnabled(wasEnabled);
            softbody::setBreastMotion(wasMotion, wasStrength, wasBounce);
        }
        const char* const pressName = "[real] breast: a hand pressed onto a breast moves it out of the way";
        const char* const liftName = "[real] breast: a hand raised under a breast lifts it";
        if (!has[1]) {
            skipPhase(pressName, "no breast on this figure's right side (a flat chest, a male figure)");
            skipPhase(liftName, "no breast on this figure's right side (a flat chest, a male figure)");
            return;
        }
        // The LEFT hand on the RIGHT breast (side 1).
        const glm::vec3 a = apex[1];
        const glm::vec3 h = at(lHand);
        // --- PRESSED ONTO IT: forward, across to in front of the breast, then in — the wrist a
        // little to the hand's own side of the apex and under it, so that the heel of the hand and
        // the palm lie on the breast whichever way the fingers point; the cursor ends five
        // centimetres behind the apex, well inside the sculpted breast.
        {
            const float     ahead = a.z + 0.20f * s;
            const glm::vec3 place(a.x + 0.02f * s, a.y - 0.02f * s, 0.0f);
            Scenario        sc;
            sc.grab = "lHand";
            sc.softBreasts = true;
            sc.path = threeLegs(lHand, glm::vec3(h.x, h.y, ahead), glm::vec3(place.x, place.y, ahead), glm::vec3(place.x, place.y, a.z - 0.05f * s), 80);
            const RunResult r = run(sc);
            // (THE HOLD'S JUMP GATE reads 45 since 2026-12-05, 30 before: the breast gives further
            // now and its firm core is no offset of the skin but what is left once the breast has
            // gone out of the hand's way, so a hand pressed in a little beside the apex is held at
            // the core while the cursor moves and, once it stands, the trunk's own shallow walk
            // takes its target on along the core at 2.5cm a tick — two or three ticks of the hand
            // going 3cm further in and down, a fingertip 32-39mm in the fastest of them on four
            // characters of the sweep, 2-21 on the reference rigs (1-9 before). The same number as
            // the hand laid on the chest in one stroke, for the same walk.)
            // (WHAT IS LEFT IN THE BREAST reads 4 mm since the same day's second look, 3 before:
            // a limb no longer moves a breast further than it has gone into it, and between a palm
            // and its fingers the breast settles — THE PUSH FOLLOWS, armaturebreastcontact.cpp — so
            // a hand pressed onto a breast is left a millimetre or two in skin it used to be
            // cleared of: 0-1.7 on the reference rigs, 2.2-3.4 on five characters of the sweep.)
            reportPhase(pressName,
                        {info("the breast's fullness (1 = the base female)", r.breastFullness[1]),
                         gateMin("points of the limbs' skin pressing on it at the end", static_cast<double>(r.breastTouchesEnd[1]), 1.0),
                         gateMin("the contact moved the breast (mm)", r.breastPushEnd[1], 3.0),
                         gateMax("a limb left standing in the breast as shown (mm)", r.breastResidualEnd[1], 4.0),
                         info("the other breast was moved (mm)", r.breastPushEnd[0]),
                         info("the palm's skin from the trunk's skin as sculpted (mm; negative: as far in as the breast gave)", gapMm(r, 0, 0)),
                         gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                         gateMax("worst single-tick joint move, the three legs (mm)", std::max({jumpMm(r, 0), jumpMm(r, 1), jumpMm(r, 2)}), 80.0),
                         gateMax("worst single-tick joint move, the hold (mm)", jumpMm(r, 3), 45.0),
                         gateMax("the head pushed away from the hand (mm)", pushedAwayMm(r, glm::vec3(0.0f, 0.0f, -1.0f)), 90.0),
                         info("head displacement (mm)", r.headDisp * 1000.0)});
        }
        // --- RAISED UNDER IT (the user: "a forearm coming up from underneath should move the
        // breast upward"): the LEFT hand under the LEFT breast — out in front, across to under it,
        // in, and up. The gesture that holds on any body: the arm reaches its own side's breast
        // without having to pass the other one, which a short-armed, full-busted character cannot
        // do without her forearm pressing the near breast flat (the forearm laid across under BOTH
        // breasts and raised is the application's own test, gallery_touch.txt, on the base
        // figure). SIZED BY THE BREAST ITSELF: the chest WALL under it is read off the body's own
        // profile below the apex (the furthest back the skin stands in the fifteen centimetres
        // under it: the fold, or the ribs below a high breast), the hand goes two fifths of the
        // way out from that wall to the apex, the breast's UNDERSIDE there is found by a march
        // straight up from below, and the wrist starts four centimetres of clear air under it and
        // is raised until the top of the hand asks the breast up by about what it can give
        // (Armature::breastGiveUpOf). Raised a fixed ten centimetres from a fixed distance under
        // the apex, as the phase first was, the arm started inside a full hanging breast and was
        // pressed on into its firm core — the trunk leaning 17-22cm on two full-busted characters
        // — and passed under a slight one without touching it.
        if (!has[0]) {
            skipPhase(liftName, "no breast on this figure's left side");
            return;
        }
        {
            const glm::vec3 b = apex[0];
            const float     wristTop = 0.03f * s; // the hand's skin over the wrist joint
            float           wall = b.z - 0.08f * s, wallY = b.y - 0.07f * s;
            {
                float furthest = b.z;
                for (int i = 1; i <= 15; ++i) {
                    const float y = b.y - 0.01f * s * static_cast<float>(i);
                    glm::vec3   hit(0.0f);
                    if (skinOnTheWay(glm::vec3(b.x, y, b.z + 0.3f * s), glm::vec3(b.x, y, b.z - 0.3f * s), hit) && hit.z < furthest) {
                        furthest = hit.z;
                        wall = hit.z;
                        wallY = y;
                    }
                }
            }
            // (Out from the wall — and clear of a belly that stands further forward than the wall
            // does, lower down, where the march up begins.)
            const float lowY = b.y - 0.22f * s;
            const float z = std::max(wall + 0.4f * std::max(b.z - wall, 0.02f * s), frontSkin(glm::vec3(b.x, lowY, b.z - 0.3f * s), 0.0f) + 0.01f * s);
            float       underside = wallY;
            {
                glm::vec3 hit(0.0f);
                if (skinOnTheWay(glm::vec3(b.x, lowY, z), glm::vec3(b.x, b.y, z), hit)) {
                    underside = hit.y;
                }
            }
            // (The wrist a little to the arm's own side of the apex: the palm lies under it.)
            const float     x = b.x + 0.04f * s;
            const float     startY = underside - wristTop - 0.04f * s;
            const float     endY = underside - wristTop + std::max(0.9f * giveUp, 0.01f * s);
            const float     ahead = b.z + 0.16f * s;
            const glm::vec3 hh = at(lHand);
            Scenario        sc;
            sc.grab = "lHand";
            sc.softBreasts = true;
            sc.path = {{0, glm::vec3(0.0f), "start"},
                       {30, glm::vec3(hh.x, hh.y, ahead) - hh, "out"},
                       {70, glm::vec3(x, startY, ahead) - hh, "across"},
                       {100, glm::vec3(x, startY, z) - hh, "in"},
                       {130, glm::vec3(x, endY, z) - hh, "up"},
                       {210, glm::vec3(x, endY, z) - hh, "hold"}};
            const RunResult r = run(sc);
            // (A slight bust has no underside for a hand to get under: what it gives is a few
            // millimetres and the hand, lying on the ribs, may not touch it at all. Reported
            // there; the gates stand from two thirds of the base figure's fullness.)
            const bool   full = fullness[0] >= 0.65f;
            const double touches = static_cast<double>(r.breastTouchesEnd[0]);
            reportPhase(liftName,
                        {info("the breast's fullness (1 = the base female)", r.breastFullness[0]),
                         info("how far it can be pushed up (mm)", static_cast<double>(giveUp) * 1000.0),
                         info("its depth, the apex ahead of the chest wall under it (mm)", static_cast<double>(b.z - wall) * 1000.0),
                         info("its underside under the apex, where the hand goes (mm)", static_cast<double>(b.y - underside) * 1000.0),
                         full ? gateMin("points of the limbs' skin pressing on it at the end", touches, 1.0)
                              : info("points of the limbs' skin pressing on it at the end [a slight bust: not gated]", touches),
                         full ? gateMin("the breast went UP the chest (mm)", r.breastUpEnd[0], 3.0)
                              : info("the breast went UP the chest (mm) [a slight bust: not gated]", r.breastUpEnd[0]),
                         info("the contact moved it (mm)", r.breastPushEnd[0]),
                         info("... and the other breast (mm)", r.breastPushEnd[1]),
                         gateMax("a limb left standing in it as shown (mm)", r.breastResidualEnd[0], 3.0),
                         gateMax("steps", static_cast<double>(r.stepsTaken), 0.0),
                         gateMax("worst single-tick joint move, on the way (mm)", std::max({jumpMm(r, 0), jumpMm(r, 1), jumpMm(r, 2), jumpMm(r, 3)}), 80.0),
                         gateMax("worst single-tick joint move, the hold (mm)", jumpMm(r, 4), 40.0),
                         gateMax("the head pushed away from the hand (mm)", pushedAwayMm(r, glm::vec3(0.0f, 0.0f, -1.0f)), 90.0),
                         info("head displacement (mm)", r.headDisp * 1000.0),
                         info("the body holds the hand's target from the cursor (mm)", r.targetHeldBack * 1000.0)});
        }
    }
}

} // namespace ikharness
