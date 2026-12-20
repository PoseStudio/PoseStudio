// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file realphases_matrix.cpp
 * @brief Real-figure phases (RealPhases, realphases_detail.h): THE TOUCH MATRIX — every kind of
 *        body part brought to every other, and what the eye would read at the end: do the two
 *        SKINS TOUCH, does the moved part stop SHORT of the other, or does it sink INTO it.
 *
 * WHY. Four times a user reported "it collides before it touches" — a forearm five centimetres
 * off the back, thighs that would not close, wrists five millimetres apart — and each time one
 * pair of parts was found still governed by a coarse body volume (a capsule) where the skin shell
 * should answer, fixed, and the next pair left for the next report. This family asks the question
 * of EVERY pair at once, with one measure that reads the same whatever rule holds the pair
 * (Armature::skinGapOfParts: the least distance between the two parts' skins as built, the trunk
 * and the head counted as limbs), so a pair nobody has looked at cannot hide.
 *
 * A GESTURE is aimed at the body's own skin, as the arm-touch phases are: the place is found by
 * marching to the target part's skin on a probe of the figure as she stands
 * (Armature::limbSkinAt), the moved joint goes out clear of the body, across to a point above the
 * place, and in — the cursor ending three centimetres UNDER the skin. So where the gesture ends
 * the body is holding the cursor's target back (RunResult::targetHeldBack), and what holds it
 * must be the other part's skin, touched:
 *   - a GAP of more than a few millimetres with the target held back is a collision BEFORE touch;
 *   - a gap well below zero is a part that passes THROUGH the other;
 *   - a gap with the target NOT held back is a part the body simply could not bring there (the
 *     arm's reach, a joint limit) and says nothing about collision.
 * Each phase reports the three numbers and gates the first two where the pair is one the shell
 * holds; where it is a pair that is deliberately not held (a thigh against the belly) the rows are
 * information. Sized by the rig's own arm and aimed at its own skin: runs on any body.
 */

#include "realphases_detail.h"

#include <cstdlib>
#include <string>

using namespace pose;

namespace ikharness {

namespace {

/// What a gesture's end reads as: +1 the moved part stops SHORT of the other (a gap, the target
/// held back), -1 it has sunk INTO it, 0 neither.
double verdictOf(double gapMm, double heldBackMm, double shortMm, double sunkMm) {
    if (gapMm < -sunkMm) {
        return -1.0;
    }
    return gapMm > shortMm && gapMm < 1.0e5 && heldBackMm > 8.0 ? 1.0 : 0.0;
}

} // namespace

/// The touch matrix: every part brought to every other.
void RealPhases::matrixPhases() {
    if (!wants("touch-matrix")) {
        return;
    }
    const Armature& posed = restPosed;
    const int       lHand = resolveBone(posed, "lHand"), rHand = resolveBone(posed, "rHand");
    const int       lShldr = resolveBone(posed, "lShldr"), rShldr = resolveBone(posed, "rShldr");
    const int       lFore = resolveBone(posed, "lForeArm"), rFore = resolveBone(posed, "rForeArm");
    const int       head = resolveBone(posed, "head"), neck = resolveBone(posed, "neck");
    const int       hip = resolveBone(posed, "hip"), low = resolveBone(posed, "abdomenLower"), top = resolveBone(posed, "chest_2");
    const int       lThigh = resolveBone(posed, "lThigh"), lShin = resolveBone(posed, "lShin"), lFoot = resolveBone(posed, "lFoot");
    if (lHand < 0 || rHand < 0 || lShldr < 0 || rShldr < 0 || lFore < 0 || rFore < 0 || head < 0 || hip < 0 || low < 0 || top < 0 || lThigh < 0 ||
        lShin < 0 || lFoot < 0) {
        skipPhase("[real] matrix: every part brought to every other", "an arm, a leg, the head or a spine joint not found on this rig");
        return;
    }
    const auto  at = [&](int bone) { return posed.boneWorldPosition(static_cast<std::size_t>(bone)); };
    const float s = glm::length(at(lHand) - at(lShldr)) / 0.516f; // (gestures sized by the arm)
    const float upperArm = glm::length(at(lFore) - at(lShldr));
    const float thigh = glm::length(at(lShin) - at(lThigh));

    // THE BODY'S OWN SKIN: a probe of the figure as she stands, with its mesh and its rig.
    Armature skinProbe;
    skinProbe.build(bones);
    applyBodyMesh(skinProbe, 1.0f);
    skinProbe.prepareIkRig();
    for (const auto& [bone, euler] : restPose) {
        skinProbe.setBoneRotation(resolveBoneName(skinProbe, bone), euler);
    }
    // THE OTHER ARM'S UPPER ARM BY ITS ROLE: on a rig that names its bones otherwise the reference
    // figure's name for it resolves to the collar, which is the trunk's (the newest generation: a
    // "hand to the other shoulder" then read the moved arm's own skin against its own collar).
    int         otherUpper = rShldr;
    std::string otherUpperName = "rShldr";
    if (skinProbe.ikRig() != nullptr && skinProbe.ikRig()->roles().built()) {
        const int byRole = skinProbe.ikRig()->roles().find(RigRole::UpperArm, RigSide::Right);
        if (byRole >= 0) {
            otherUpper = byRole;
            otherUpperName = skinProbe.boneName(static_cast<std::size_t>(byRole));
        }
    }
    // The first point of @p limbBone's limb's skin on the way from one point to another (a march
    // that begins inside goes on until it is out: the skin asked for is the next one it meets).
    const auto skinOnTheWay = [&](int limbBone, const glm::vec3& from, const glm::vec3& to, glm::vec3& hit) {
        const auto inside = [&](const glm::vec3& point) {
            float     distance = 0.0f;
            glm::vec3 outward(0.0f);
            return skinProbe.limbSkinAt(limbBone, point, distance, outward) && distance <= 0.0f;
        };
        const int steps = std::max(1, static_cast<int>(glm::length(to - from) / 0.004f));
        float     outside = -1.0f;
        for (int i = 0; i <= steps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            if (!inside(glm::mix(from, to, t))) {
                outside = t;
                continue;
            }
            if (outside < 0.0f) {
                continue;
            }
            float lo = outside, hi = t;
            for (int k = 0; k < 10; ++k) {
                const float mid = 0.5f * (lo + hi);
                (inside(glm::mix(from, to, mid)) ? hi : lo) = mid;
            }
            hit = glm::mix(from, to, hi);
            return true;
        }
        return false;
    };

    // ONE GESTURE: the joint @p grab taken out to @p out (a place clear of the body, world), across
    // to a point above the skin of @p target's limb that lies on the way in to @p seed from
    // @p from's side, and in to three centimetres under that skin; held. What is read: the gap
    // between the two parts' skins (@p gap), how far the body holds the target from the cursor,
    // and the worst single tick. @p shortMost / @p sunkMost (mm): the gates, or negative = the
    // rows are information (a pair nothing holds, on purpose).
    struct Touch {
        const char*       name;
        const char*       grab;
        int               target;
        glm::vec3         seed;
        glm::vec3         from;
        glm::vec3         out;
        Scenario::GapPair gap;
        double            shortMost = 6.0;
        double            sunkMost = 6.0;
        bool              soft = false;
        std::vector<PreludeDrag> before;
        const char*       reported = "a pair nothing holds: reported"; ///< (shortMost < 0: why the rows are information)
    };
    const float under = 0.03f * s;
    // (IK_HARNESS_MATRIX_ONLY=<text>: only the gestures whose name contains the text, or with a
    // leading '=' the one whose name IS the text — one gesture's traces, where the sixteen together
    // print a hundred thousand lines.)
    const char* const onlyNamed = std::getenv("IK_HARNESS_MATRIX_ONLY");
    const auto        touch = [&](const Touch& t) {
        if (onlyNamed != nullptr && (onlyNamed[0] == '=' ? std::string(t.name) != onlyNamed + 1 : std::string(t.name).find(onlyNamed) == std::string::npos)) {
            return;
        }
        const int       grab = resolveBone(posed, t.grab);
        const glm::vec3 h = at(grab);
        const glm::vec3 way = glm::normalize(t.from);
        glm::vec3       skin(0.0f);
        const std::string name = std::string("[real] matrix: ") + t.name;
        if (!skinOnTheWay(t.target, t.seed + way * (0.45f * s), t.seed - way * (0.06f * s), skin)) {
            skipPhase(name, "no skin of the target part on the way in (a rig with no skin shell there)");
            return;
        }
        Scenario sc;
        sc.grab = t.grab;
        sc.before = t.before;
        sc.softBreasts = t.soft;
        sc.gapPairs = {t.gap};
        // WHAT ELSE THE MOVED ARM RESTS AGAINST (2026-12-07). A hand that stops short of the part it
        // is aimed at has met a collision before touch only if it rests against NOTHING: on a
        // full-busted character the hand taken to the other upper arm stops two centimetres off
        // it with its FOREARM lying on the breast it crosses — a real contact, and the right
        // place to stop. So beside the pair the gesture is about, the moved arm's forearm and
        // hand are read against the trunk, the head and both legs; where one of those touches,
        // the short gap is reported with what holds the arm, and not gated.
        // ... AND ITS FINGERS: against the trunk a dragged hand's target is placed for its fingers
        // too (they go where the hand goes), so a hand whose thumb stands out of the palm's plane
        // — a toon's — comes to rest on the thumb with the palm a centimetre and a half off, which
        // the gesture's own measure, fingers left out, reads as a gap. Touching by a finger is
        // touching.
        if (std::string(t.grab) == "lHand") {
            sc.gapPairs.push_back({"lForeArm", "chest", true, 0.0f});
            sc.gapPairs.push_back({"lHand", "chest", true, 0.0f, true});
            sc.gapPairs.push_back({"lForeArm", "head", true, 0.0f});
            sc.gapPairs.push_back({"lHand", "head", true, 0.0f, true});
            sc.gapPairs.push_back({"lForeArm", "lThigh", false, 0.0f});
            sc.gapPairs.push_back({"lForeArm", "rThigh", false, 0.0f});
            sc.gapPairs.push_back({t.gap.a, t.gap.b, t.gap.partsOnly, t.gap.clearOfA, true});
        }
        const glm::vec3 across = skin + way * (0.16f * s);
        const glm::vec3 in = skin - way * under;
        sc.path = {{0, glm::vec3(0.0f), "start"}, {30, t.out - h, "out"}, {70, across - h, "across"}, {110, in - h, "in"}, {190, in - h, "hold"}};
        const RunResult r = run(sc);
        const double    gap = r.gapPairsEnd.empty() ? 1.0e9 : r.gapPairsEnd[0] * 1000.0;
        const double    held = r.targetHeldBack * 1000.0;
        const std::string who = r.gapPairsWho.empty() || r.gapPairsWho[0].empty() ? std::string("nothing within reach") : r.gapPairsWho[0];
        const bool      gated = t.shortMost >= 0.0;
        double          otherGap = 1.0e9;
        std::string     otherWho;
        for (std::size_t k = 1; k < r.gapPairsEnd.size(); ++k) {
            if (r.gapPairsEnd[k] * 1000.0 < otherGap) {
                otherGap = r.gapPairsEnd[k] * 1000.0;
                otherWho = k < r.gapPairsWho.size() ? r.gapPairsWho[k] : std::string();
            }
        }
        const bool      restsElsewhere = otherGap <= 6.0; // (the moved arm lies against something else: that is what stops it)
        const double    verdict = verdictOf(gap, restsElsewhere && gap > 0.0 ? 0.0 : held, gated ? t.shortMost : 6.0, gated ? t.sunkMost : 6.0);
        const std::string gapLabel = "the two skins apart at the end (mm) [" + who + "]";
        std::vector<Gate> rows;
        if (gated && gap > 1.0e5) {
            // (Nothing of the other part within the measure's reach: the part was not brought
            // there at all — a T-pose generation's arm that cannot cross to the other shoulder —
            // and that says nothing about collision.)
            rows.push_back(info((gapLabel + " [the part did not come near: not gated]").c_str(), gap));
        } else if (gated) {
            // (Short of the skin counts only where the body holds the target back: then something
            // stops the part, and that must be the other skin, touched.)
            if (held > 8.0 && restsElsewhere && gap > t.shortMost) {
                rows.push_back(info((gapLabel + " [the arm rests against another part — " + otherWho + ": not gated]").c_str(), gap));
            } else {
                rows.push_back(held > 8.0 ? gateMax(gapLabel.c_str(), gap, t.shortMost)
                                          : info((gapLabel + " [the target was reached: not gated]").c_str(), gap));
            }
            rows.push_back(gateMin("... and not through it (mm)", gap, -t.sunkMost));
        } else {
            rows.push_back(info((gapLabel + " [" + t.reported + "]").c_str(), gap));
        }
        rows.push_back(info("verdict: +1 stops short of the skin, -1 sunk into it, 0 neither", verdict));
        rows.push_back(info("the body holds the target from the cursor (mm)", held));
        if (r.gapPairsEnd.size() > 1) {
            rows.push_back(info(("the moved arm's nearest other contact (mm) [" + (otherWho.empty() ? std::string("nothing within reach") : otherWho) + "]").c_str(), otherGap));
        }
        rows.push_back(info("worst single-tick joint move, the way there (mm)", std::max({jumpMm(r, 0), jumpMm(r, 1), jumpMm(r, 2)})));
        rows.push_back(info("worst single-tick joint move, the hold (mm)", jumpMm(r, 3)));
        // A PART HELD AGAINST ANOTHER COMES TO REST (2026-12-07): once the button is let go of,
        // nothing moves any more. Before the lie's rest rule (ikHandLayRows) a hand held on the
        // chin went on swinging 2-4cm a tick through the settle's whole 120 ticks on two of the
        // reference rigs and seven characters of the sweep, and a hand held on the other upper
        // arm on one — which every row above passed. With IK_JS_HAND_LAY_SHARE_FREE=1
        // IK_JS_HAND_LAY_NORMAL_FREE=1 this row fails on them.
        rows.push_back(gateMax("after the mouse-up: worst single-tick step (mm)", r.settleMaxStep * 1000.0, 1.0));
        // HER OWN HAND DOES NOT PUSH HER HEAD AWAY (2026-12-07). Until the drag target rode the head
        // (ikCursorRows) every one of the five touches of the head and the neck ended with the
        // head 16-128mm from where it had been on the reference rigs — the body leaning away from
        // its own hand until the hand reached a cursor that had been INSIDE the head — and every
        // row above passed: the hand was on the skin, at rest. 0.0-2.0mm now (8 and 12mm at the
        // top of the head on the two oldest generations, whose arm runs out). Gated where the
        // body holds the target back from the cursor (the hand has come to the head); where the
        // target was reached the arm did not get there, and a head that moved has leaned TOWARD
        // the hand (the oldest generation's forehead and neck: reported). With
        // IK_JS_TARGET_RIDES_NOTHING=1 the row fails on every rig.
        if (t.gap.b == "head" && held > 8.0) {
            rows.push_back(gateMax("head displacement (mm): her own hand does not push her head away", r.headDisp * 1000.0, 30.0));
        } else {
            rows.push_back(info("head displacement (mm)", r.headDisp * 1000.0));
        }
        reportPhase(name, rows);
    };

    const int       pelvisBone = resolveBone(posed, "pelvis") >= 0 ? resolveBone(posed, "pelvis") : low; // (the hips carry no skin of their own)
    const glm::vec3 H = at(head);
    const glm::vec3 N = neck >= 0 ? at(neck) : H - glm::vec3(0.0f, 0.08f * s, 0.0f);
    const glm::vec3 lh = at(lHand);
    const glm::vec3 front(0.0f, 0.0f, 1.0f), left(1.0f, 0.0f, 0.0f), up(0.0f, 1.0f, 0.0f);
    const glm::vec3 handOutFront = lh + glm::vec3(0.05f, 0.25f, 0.32f) * s;

    // --- THE HAND TO THE HEAD AND THE NECK (an arm against the head: the head's capsule) ---
    touch({"the hand to the cheek", "lHand", head, H + glm::vec3(0.0f, 0.06f, 0.035f) * s, glm::vec3(0.85f, 0.0f, 0.52f), handOutFront,
           {"lHand", "head", false, 0.0f}});
    touch({"the hand to the forehead", "lHand", head, H + glm::vec3(0.0f, 0.125f, 0.04f) * s, glm::vec3(0.0f, 0.15f, 0.99f), handOutFront,
           {"lHand", "head", false, 0.0f}});
    touch({"the hand to the chin", "lHand", head, H + glm::vec3(0.0f, 0.02f, 0.05f) * s, glm::vec3(0.0f, -0.35f, 0.94f), handOutFront,
           {"lHand", "head", false, 0.0f}});
    touch({"the hand to the side of the neck", "lHand", head, N + glm::vec3(0.0f, 0.035f, 0.0f) * s, glm::vec3(0.9f, 0.0f, 0.43f), handOutFront,
           {"lHand", "head", false, 0.0f}});
    touch({"the hand to the top of the head", "lHand", head, H + glm::vec3(0.0f, 0.10f, 0.0f) * s, glm::vec3(0.25f, 0.97f, 0.0f),
           lh + glm::vec3(0.22f, 0.45f, 0.12f) * s, {"lHand", "head", false, 0.0f}});

    // --- THE HAND TO THE OTHER ARM (two arms: the hand's skin; the rest capsules) ---
    // (12, both ways: the other arm HANGS IDLE here, and a hanging arm is none of the solve's skin
    // rows — its capsule is what keeps the hand out of it, a few millimetres off its skin on some
    // figures and a few in on others: 10.5mm off the upper arm on the newest generation and 8 in
    // on one of its characters, under 2 on the rest. The gate is the guard against the
    // centimetres a coarse volume used to stand off.)
    for (const bool shoulder : {true, false}) {
        Touch t{shoulder ? "the hand to the other shoulder" : "the hand to the other upper arm", "lHand", otherUpper,
                shoulder ? at(otherUpper) + glm::vec3(-0.015f, -0.035f, 0.0f) * s : glm::mix(at(otherUpper), at(rFore), 0.55f),
                shoulder ? glm::vec3(0.25f, 0.2f, 0.94f) : glm::vec3(0.2f, 0.0f, 0.98f), handOutFront, {"lHand", otherUpperName, false, 0.0f}};
        t.shortMost = 12.0;
        t.sunkMost = 12.0;
        touch(t);
    }

    // --- THE HAND TO THE TRUNK, where the arm-touch phases do not go ---
    touch({"the hand to the buttock", "lHand", pelvisBone, at(hip) + glm::vec3(0.075f, -0.07f, -0.02f) * s, glm::vec3(0.2f, 0.0f, -0.98f),
           lh + glm::vec3(0.06f, 0.0f, -0.26f) * s, {"lHand", "pelvis", true, 0.0f}});
    {
        // (12: the forearm is carried by its lever about the elbow — skin nearer the elbow than
        // three tenths of the way to the wrist is the solve's rows', not the target's — and comes
        // to rest 7-9mm off the belly on three of the reference rigs, on it on the others.)
        Touch t{"the hand to the other side of the waist (the forearm across the belly)", "lHand", low,
                at(low) + glm::vec3(-0.07f, 0.02f, 0.0f) * s, glm::vec3(-0.45f, 0.0f, 0.89f), handOutFront, {"lForeArm", "abdomenLower", true, 0.0f}};
        t.shortMost = 12.0;
        touch(t);
    }

    // --- THE ELBOW AND THE UPPER ARM TO THE TRUNK (an upper arm against the trunk: the hull) ---
    {
        const glm::vec3 e = at(lFore);
        // (THE UPPER ARM AGAINST THE TRUNK IS THE BODY VOLUMES' STILL: its skin runs into the
        // chest's at the armpit, so the two are no pair of the skin shell, and the capsules that
        // hold them let the upper arm 1-5cm into the side of the chest on the reference rigs —
        // flesh against flesh, read here so that the day the pair is given to the skin has its
        // number to beat.)
        const char* volumes = "the body volumes' pair, not the skin's: reported";
        Touch       side{"the elbow drawn in against the side of the waist", "lForeArm", low, glm::vec3(at(low).x, e.y, at(low).z), left,
                         e + glm::vec3(0.06f, 0.0f, 0.0f) * s, {"lShldr", "chest", true, 0.5f * upperArm}};
        Touch       back{"the elbow drawn in behind the back", "lForeArm", low, glm::vec3(at(low).x + 0.05f * s, e.y, at(low).z), glm::vec3(0.55f, 0.0f, -0.83f),
                         e + glm::vec3(0.05f, 0.0f, -0.12f) * s, {"lShldr", "chest", true, 0.5f * upperArm}};
        Touch       across{"the elbow brought across the front of the chest (the upper arm on the chest)", "lForeArm", top,
                           glm::vec3(at(top).x + 0.02f * s, at(lShldr).y - 0.15f * s, at(top).z), glm::vec3(0.3f, -0.1f, 0.95f),
                           e + glm::vec3(0.02f, 0.05f, 0.28f) * s, {"lShldr", "chest", true, 0.5f * upperArm}};
        for (Touch* t : {&side, &back, &across}) {
            t->shortMost = -1.0;
            t->reported = volumes;
            touch(*t);
        }
    }

    // --- ARMS CROSSED: the right hand laid on the left upper arm first, then the left hand taken
    // to the right upper arm over it (forearm over forearm; an upper arm against the other forearm).
    {
        // (The gap is the two ARMS' nearest skins, and where the forearms cross it is forearm
        // against upper arm: the skin's pair where an arm is moved since 2026-12-07 — it was the
        // body volumes', 7-10mm in on four of the reference rigs and 13-32 on eight characters
        // of the sweep, and reads under a millimetre on every one now. With
        // IK_SKIN_ARMS_NO_UPPER=1 the row fails on them.)
        Touch t{"arms crossed: the hand to the other upper arm over the other forearm", "lHand", otherUpper, glm::mix(at(otherUpper), at(rFore), 0.6f),
                glm::vec3(0.15f, 0.0f, 0.99f), handOutFront, {"lHand", "rHand", false, 0.0f}};
        const glm::vec3 rh = at(rHand);
        const glm::vec3 place = glm::mix(at(lShldr), at(lFore), 0.6f) + glm::vec3(0.0f, 0.0f, 0.07f) * s;
        t.before = {PreludeDrag{"rHand", glm::vec3(-0.05f, 0.25f, 0.32f) * s, 40, 10}, PreludeDrag{"rHand", place - (rh + glm::vec3(-0.05f, 0.25f, 0.32f) * s), 60, 30}};
        touch(t);
    }

    // --- THE LEG TO THE TRUNK (a thigh against the belly: nothing holds it; a foot against the
    // buttock: the foot's skin against the trunk's) ---
    {
        // (The knee asked past where the thigh's flexion ends: a thigh's length and a half up, most
        // of one forward.)
        Scenario sc;
        sc.grab = "lShin";
        sc.gapPairs = {{"lThigh", "abdomenLower", true, 0.35f * thigh}};
        sc.path = pullPath(glm::vec3(0.0f, 1.5f * thigh, 0.6f * thigh), 70, 60);
        const RunResult r = run(sc);
        const double    gap = r.gapPairsEnd.empty() ? 1.0e9 : r.gapPairsEnd[0] * 1000.0;
        reportPhase("[real] matrix: the knee raised to the chest (the thigh against the belly)",
                    {info(("the thigh's skin from the trunk's at the end (mm) [" + (r.gapPairsWho.empty() ? std::string() : r.gapPairsWho[0]) +
                           "; a pair nothing holds: reported]").c_str(), gap),
                     info("the knee's rise (mm)", roseMm(r, lShin)), info("worst single-tick joint move (mm)", dragJumpMm(r))});
    }
    touch({"the heel brought up to the buttock", "lFoot", pelvisBone, at(lThigh) + glm::vec3(0.0f, -0.06f, -0.06f) * s, glm::vec3(0.0f, -0.55f, -0.83f),
           at(lFoot) + glm::vec3(0.0f, 0.15f, -0.25f) * s, {"lFoot", "pelvis", true, 0.0f}});

    // --- A CROUCH INTO THE HANGING ARMS (an arm that hangs idle is not held: reported) ---
    {
        Scenario sc;
        sc.grab = "hip";
        sc.gapPairs = {{"lHand", "lThigh", false, 0.0f}, {"lHand", "hip", false, 0.5f * upperArm}};
        sc.path = pullPath(glm::vec3(0.0f, -0.38f * s, 0.0f), 70, 60);
        const RunResult r = run(sc);
        reportPhase("[real] matrix: a crouch by the hips, the arms hanging",
                    {info(("the hanging arm's skin from the leg's at the end (mm) [" + (r.gapPairsWho.empty() ? std::string() : r.gapPairsWho[0]) +
                           "; a hanging arm is not held: reported]").c_str(), r.gapPairsEnd.empty() ? 1.0e9 : r.gapPairsEnd[0] * 1000.0),
                     info(("the hanging arm's skin from the trunk's at the end (mm) [" + (r.gapPairsWho.size() < 2 ? std::string() : r.gapPairsWho[1]) + "]").c_str(),
                          r.gapPairsEnd.size() < 2 ? 1.0e9 : r.gapPairsEnd[1] * 1000.0),
                     info("worst single-tick joint move (mm)", dragJumpMm(r))});
    }
}

} // namespace ikharness
