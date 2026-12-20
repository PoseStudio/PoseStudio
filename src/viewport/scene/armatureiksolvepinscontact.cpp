// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureiksolvepinscontact.cpp
 * @brief The solve's PIN ROWS, the part for a LIVE CONTACT (ikPinRowLiveContact): a hand or a knee
 *        that came down on the floor mid-drag, or lay there when the drag began — its unilateral
 *        hold, the ceilings that keep a slack hand and a loaded knee down, a landed hand's fingertip
 *        and palm rows, and the fade of the hold as the joint or the body rises (the hand's unload by
 *        its arm's taut share, the arm and the trunk re-based where the unload finds them).
 *
 * The second of the parts ikPinRows calls for a pin (armatureiksolvepins.cpp has the family's map).
 * Qt-free (std + GLM).
 */

#include "armature.h"
#include "armatureiksolvegeometry.h"
#include "armatureiksolvestate.h"
#include "armatureiksolvetuning.h"

#include "ikrig.h"
#include "jointsolver.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <tuple>

namespace pose {

// A hand contact's TAUT share (kHandTautReachBand): 0 while its arm is slack by both measures — the
// limb's own stretch (IkRig::liveContactStretch, 1 = a straight arm) and the junction's reach over the
// chain's span — 1 once the arm is dead straight by its stretch, or past kHandSlackShare by the reach.
// A continuous function of the pose: the hold a hand keeps under a rise fades as the arm straightens,
// and comes back if the hand's rise folds it. (IK_JS_HAND_UNLOAD_SWITCH: the switch it replaced.)
static float handTautShare(float stretch, float reachSpan) {
    if (kHandUnloadSwitch) {
        return stretch < kHandSlackShare && reachSpan < kHandSlackShare ? 0.0f : 1.0f;
    }
    const float byStretch = glm::smoothstep(kHandSlackShare, 1.0f, stretch);
    const float byReach = glm::smoothstep(kHandSlackShare - kHandTautReachBand, kHandSlackShare, reachSpan);
    return std::max(byStretch, byReach);
}

/// The arm of a hand contact the rise is UNLOADING is referred to where the unload finds it (the
/// fade block): EVERY TICK the unload is in progress, the channels from the hand up to the limb's
/// junction — in this tick's dofs, and through m_jsPostStepTurned for the rest of the drag. Once
/// per contact it stored strain instead: over the three ticks the hold faded the shoulder pulled
/// the arm dead straight and twisted 23 degrees against references fixed at the first of them,
/// and the tick the pin went the arm sprang back by that much — 131mm at a fingertip. An arm
/// whose hand is letting go has no pose of its own to spring to: it is where the body left it,
/// and the hang takes it from there. (IK_JS_HAND_UNLOAD_SWITCH keeps the drag-start references.)
void Armature::ikRebaseContactArm(IkSolveScratch& s, std::size_t hand) {
    IkRig& rig = s.rig;
    const std::size_t n = s.n;
    const int root = s.root;
    const int effector = s.effector;
    JointSolver::Problem& problem = s.problem;

    if (kHandUnloadSwitch || hand >= m_jsContactRebased.size()) {
        return;
    }
    m_jsContactRebased[hand] = 1;
    const int junction = rig.limbJunction(static_cast<int>(hand));
    for (int cur = static_cast<int>(hand); cur >= 0 && cur != junction && cur != root;
         cur = m_bones[static_cast<std::size_t>(cur)].parent) {
        const std::size_t b = static_cast<std::size_t>(cur);
        if (b < m_jsPostStepEuler.size() && b < m_jsPostStepTurned.size()) {
            m_jsPostStepEuler[b] = m_boneEuler[b];
            m_jsPostStepTurned[b] = 1;
        }
        for (JointSolverDof& dof : problem.dofs) {
            if (dof.bone == cur) {
                dof.reference = m_boneEuler[b][dof.axis];
            }
        }
    }
    // ... AND THE TRUNK THE HAND HAS HOLD OF, under a pelvis drag (2026-10-28): the hand's path
    // to the root runs through the spine, which is among the unknowns while the hand is pinned,
    // and the nailed hand curled it against its drag-start references as the hips rose — 5-10
    // degrees over three joints priced 87/rad2, a spring weaker than a 100/m2 row at a 2cm miss
    // on the arm's lever, so no fade of the hold can release it — and the pin's going let it go
    // in one tick: 144-341mm at a fingertip, 101 at the brow, standing up off all fours by the
    // hips. Re-based as the arm is (the spine chain and the root's rotation), nothing springs,
    // and the trunk comes home at kTrunkHomeStep from where the hands left it: ikPostureModel
    // and ikSpineCoupling measure the home from the re-based value (m_jsPostStepEuler).
    // IK_JS_HAND_UNLOAD_NO_TRUNK_REBASE is the A/B.
    // (... and only while the body is GETTING UP (s.rising: a drag that began low), which gives a
    // re-based trunk its way home — the trunk-home share. A drag that began STANDING and dipped
    // has no rise mode: re-based there the trunk kept whatever the nailed hands had made of it,
    // and the pre-posed all-fours rise ended with the trunk still curled, the hands 18cm up where
    // they hang at 40; un-rebased it springs back to the drag-start fold as it always did.)
    static const bool kNoTrunkRebase = std::getenv("IK_JS_HAND_UNLOAD_NO_TRUNK_REBASE") != nullptr; // A/B probe
    // (... and while the trunk LIES DOWN under a prone descent — THE FACE LIFT's share, which gives
    // the trunk its way home as the rise does, 2026-10-29: the hands had held the chest BACK as a
    // leash, and when their trailing release let go the strain the spine and the root had stored
    // against it sprang in one tick — the root pitched 5 degrees, a brow 77mm, the solve out of
    // iterations.)
    // (THE HOME IS RE-BASED, NOT THIS TICK'S REFERENCE, 2026-10-29: the trunk's reference is
    // mix(home, upright-or-lying, the paced share), and the home — m_jsPostStepEuler, read by the
    // posture model at the NEXT tick — is where the hands leave the trunk; overwriting the
    // reference with the current value as well, as this did for a day, left the trunk with no
    // reference at all for as long as a hand's hold was fading, which under the prone is the
    // whole drag: the trailing hands' unload never ends while they stand, so the root's lying
    // reference never reached the solver and the pelvis dived 32 degrees past flat after the
    // cursor. The rise's hands are unloaded with the share frozen at zero, so there the stale
    // home is the current value to within one tick's move, as it was.)
    // (... and NOT under the prone, 2026-10-29: the re-base's FIRST tick moves the home from the
    // drag-start value to the current one — on the base rig from 56 to 77 degrees of pelvis
    // pitch, the lying reference with it by 16 at a share of 0.29 — and the posture term took
    // 8 of them in one tick, 93mm at the brow. The trailing hands' leash is let go of through
    // its own eased unload (the fade block), and the lying references take the trunk from
    // where the leash leaves it at the posture term's pace.)
    if (!kNoTrunkRebase && effector == root && s.rising > 0.0f) {
        const auto rebase = [&](int bone) {
            if (bone < 0 || static_cast<std::size_t>(bone) >= n) {
                return;
            }
            const std::size_t b = static_cast<std::size_t>(bone);
            if (b < m_jsPostStepEuler.size() && b < m_jsPostStepTurned.size()) {
                m_jsPostStepEuler[b] = m_boneEuler[b];
                m_jsPostStepTurned[b] = 1;
            }
        };
        for (std::size_t k = 1; k < m_jsSpineChain.size(); ++k) {
            rebase(m_jsSpineChain[k]);
        }
        rebase(root);
    }
}

/// A LIVE CONTACT (a hand, a knee come down on the floor): its unilateral hold, the ceilings, the landed
/// hand's palm and fingertip rows, and the fade of the hold as the joint or the body rises.
void Armature::ikPinRowLiveContact(IkSolveScratch& s, IkPinRowState& st) {
    IkRig& rig = s.rig;
    const std::size_t n = s.n;
    const int root = s.root;
    const int effector = s.effector;
    JointSolver::Problem& problem = s.problem;
    std::vector<char>& handTipHeld = s.handTipHeld;
    std::vector<std::tuple<int, float, float>>& handCeilings = s.handCeilings;
    std::vector<glm::vec3>& risePositions = s.risePositions;
    // (This call's own: a landed hand's palm pull and fingertip height, made where the hand is found and
    // added once the contact's fade is known.)
    std::vector<JointOrientationTask> palmRows;
    std::vector<JointPositionTask>    tipRows;
    const glm::vec3& fore = s.fore;
    const std::size_t p = st.p;
    const IkEffector& pin = *st.pin;
    const std::size_t node = st.node;
    JointPositionTask& task = st.task;


    if (rig.pinIsLive(p) && !pin.hard) {
        // A LIVE contact (a hand, a knee come down onto the floor) is UNILATERAL: the floor
        // holds its place and stops it sinking (the floor's row, below), and nothing holds
        // it DOWN — a rising body lifts it off, which is what the rig's lift-off rule then
        // sees. (Held in full, the hard row kept a rising figure's hands nailed to the floor.)
        task.axisScale = glm::dvec3(1.0, 0.0, 1.0);
        // (... but A KNEE ON THE FLOOR KEEPS IT UNDER A LIMB DRAG, 2026-10-28;
        // IK_JS_KNEE_RISES_UNDER_LIMB_DRAG: the rise the unilateral hold is for is the BODY's, and
        // a hand slid forward from under a prone chest lifts nothing — yet on a heavy body the
        // sphinx it made arched the trunk and carried both knees 3cm up, past the hold's fade,
        // and the hips-up that followed found no knee within the seed band: she planked on her
        // toes and the cursor with her hands in the air. Under a hand's or an elbow's drag, the
        // body neither rising nor suspended, a live knee gets a CEILING at its planted height at
        // full weight — it may settle, not rise. The dragged limb's own contacts, the hard pins
        // and every trunk and pelvis drag are as they were.)
        static const bool kKneeRisesUnderLimbDrag = std::getenv("IK_JS_KNEE_RISES_UNDER_LIMB_DRAG") != nullptr; // A/B probe
        const bool limbDrag = effector >= 0 && effector != root && !rig.effectorIsTrunk() &&
                              (s.elbowDrag || (m_jsWristOf.size() == n && static_cast<std::size_t>(effector) < n &&
                                               m_jsWristOf[static_cast<std::size_t>(effector)] == effector));
        if (!kKneeRisesUnderLimbDrag && limbDrag && m_jsRootRise <= 1.0e-4f && !rig.suspended() && !rig.pinIsShadow(p) &&
            !rig.pinUnderEffector(p) && rig.isLegJointAboveFoot(pin.node)) {
            handCeilings.emplace_back(pin.node, pin.target.y, 1.0f);
        }
        // (... except a HAND whose arm still has length to give: it stays DOWN, in full, while the
        // body rises and the arm straightens — a push-up — and is unilateral only once the arm is
        // taut, where the lift-off takes over. Free in its height from the first centimetre, a
        // hand under a trunk swinging up off the floor rose with it, its own hold faded with
        // its rise, and a figure got up off her belly into a kneeling plank with both hands in
        // the air. IK_JS_HANDS_UNILATERAL restores it.)
        static const bool kHandsUnilateral = std::getenv("IK_JS_HANDS_UNILATERAL") != nullptr; // A/B probe
        if (!kHandsUnilateral && !rig.pinIsShadow(p) && m_jsKneelUpRise < 0.5f && m_jsWristOf.size() == n && m_jsWristOf[node] == static_cast<int>(node)) { // (the wrist's own contact; a carpal's rides it)
            const float reachSpan = glm::length(glm::vec3(m_poseGlobal[static_cast<std::size_t>(rig.limbJunction(pin.node))][3]) - pin.target) / std::max(rig.liveSpan(p), 1.0e-4f);
            const float tautShare = rig.liveSpan(p) > 0.0f ? handTautShare(rig.liveContactStretch(p, risePositions), reachSpan) : 1.0f;
            if (rig.liveSpan(p) > 0.0f && tautShare < 0.999f) {
                // (A CEILING at its planted height, not a hold: the hand may still go DOWN — a
                // hand that lands on its fingertips rolls onto its palm 13cm lower — only not up.
                // Held in y it stayed on its fingertips, the palm roll blocked.)
                // (... and NOT under a body COMING DOWN, 2026-09-23; IK_JS_HAND_CEILING_ALWAYS:
                // the ceiling is for a body pushing UP off its belly, whose hands must stay
                // loaded as the arms straighten. Kept under a descent it stopped the PRONE
                // descent dead — from all fours the hips taken a thigh's length forward and
                // down need the arms to FOLD under the body, the wrists pitching up off the
                // palm-flat height on their planted fingertips, and capped at 3.5cm they could
                // not: the hips stood 45cm up, 43cm from their cursor, on every rig (15cm and
                // 11 before the ceiling came), which the phase's rows — all informational — had
                // not said since the ceiling's own round. The share goes with the target's
                // downward travel, m_jsTargetDown: a function of the target.)
                // (Released for EVERY arm: a release only for an arm that is folding — by its
                // reach over its span — was tried for a day and dropped. Both kinds of arm end
                // taut, and from the half-released band the strut-armed rigs' hands rose with
                // the rearing trunk and let go, a 41cm collapse; what keeps such a body from
                // collapsing is the rig holding its contacts under a descent — no lift-off,
                // IkRig::updateContacts.)
                // (LET GO OF THROUGH ITS SLACK, NOT ITS WEIGHT, 2026-09-28; IK_JS_HAND_CEILING_FADES
                // is the weight's fade, as it was: the ceiling RISES with the target's descent,
                // kHandCeilingSlack at the last of it, and is gone once it stands that high. A hard
                // row barely reads its weight until the rest of the cost rivals it — at a
                // sixteenth of 1e7 this one still held a wrist 12mm under where it was going, 85
                // of a solve's cost of 135 — and the last of the fade let the hand go at once: on
                // one character the freed arm turned 28 degrees at the shoulder in that tick,
                // 130mm at a fingertip. Under a rising ceiling the wrist comes up at the
                // ceiling's pace.)
                static const bool kCeilingAlways = std::getenv("IK_JS_HAND_CEILING_ALWAYS") != nullptr; // A/B probe
                static const bool kCeilingFades = std::getenv("IK_JS_HAND_CEILING_FADES") != nullptr;   // A/B probe
                if (kCeilingAlways) {
                    handCeilings.emplace_back(pin.node, pin.target.y, 1.0f);
                } else if (kCeilingFades) {
                    if (1.0f - m_jsTargetDown > 1.0e-3f) {
                        handCeilings.emplace_back(pin.node, pin.target.y, 1.0f - m_jsTargetDown);
                    }
                } else {
                    // (... and through its slack as the arm STRAIGHTENS too, 2026-10-27: the ceiling
                    // rises with the hand's taut share — handTautShare — so a hand under an arm going
                    // dead straight may come up off the floor by the slack before its hold is gone,
                    // instead of being nailed down one tick and free the next.)
                    // (... and no faster than the hold fades: the EASED unload, as the last tick left
                    // it — m_jsHandUnload, kHandUnloadStep — not the raw taut share.)
                    const float eased = node < m_jsHandUnload.size() ? std::min(tautShare, m_jsHandUnload[node]) : tautShare;
                    const float lift = std::max(m_jsTargetDown, eased);
                    if (lift < 0.999f) {
                        handCeilings.emplace_back(pin.node, pin.target.y + kHandCeilingSlack * rig.sizeScale() * lift, 1.0f);
                    }
                }
                // (Tried and taken out the same day, 2026-09-26: the held arm's posture references
                // FOLLOWING the pose while the ceiling holds, so that the arm would not spring back
                // to "folded under the chest" when the ceiling let go. It did not stop the prone
                // push-up's hand shooting up at the release — 247mm where it read 196 — and added a
                // 104mm finger pop to the prone descent's hold: what springs at that release is the
                // TRUNK the arm strut was holding down, not the arm.)
            }
        }
        // A HAND ON THE FLOOR LIES ON ITS PALM. Its place is held where the rig holds it - at the
        // joint that touched, in the floor's plane - and what was missing was only the pull onto
        // the palm: a hanging arm's hand comes down fingers first, the wrist a hand's length up,
        // and with nothing to say which way a loaded hand lies the solve bent the ELBOW instead as
        // the body came on down - a figure going onto all fours stood on her fingertips, her back
        // rounding and her head tucking under. Two rows: the FINGERTIP is held to the floor in
        // its HEIGHT (the hand's longest rider, as it landed), and a soft pull turns the hand
        // PALM DOWN, fingers along the heading they landed with - so the hand can only lie down
        // by bringing its WRIST down, as far as the shoulder lets it, the fingers sliding forward
        // under it. (Each half alone was tried: the fingertip held in PLACE too, the roll carried
        // the wrist a hand's length BACK while the body came forward - the arm went taut, held
        // the chest 3-6cm off its cursor and was kicked by the fold retry every tick; and with
        // nothing on the fingertip's height the pull was answered by swinging the whole arm UP,
        // the hands half a metre off the floor.) One pair of rows a HAND, whichever of its joints
        // touched (m_jsWristOf: on some generations the carpals are real joints, and land).
        static const bool kNoPalm = std::getenv("IK_JS_NO_PALM_FLAT") != nullptr; // A/B probe
        ensureHandMaps();
        const int         wrist = (kNoPalm || m_jsWristOf.size() != n) ? -1 : m_jsWristOf[node];
        const std::size_t hnode = wrist >= 0 ? static_cast<std::size_t>(wrist) : node;
        const int         tip = wrist >= 0 ? m_jsHandTip[hnode] : -1;
        if (tip >= 0 && !handTipHeld[hnode]) {
            handTipHeld[hnode] = 1;
            if (m_jsHandTipValid.size() != n) {
                m_jsHandTipValid.assign(n, 0);
            }
            if (m_jsPalmFrom.size() != n) {
                m_jsPalmFrom.assign(n, glm::mat3(1.0f));
                m_jsPalmEase.assign(n, 0.0f);
                m_jsHandHeading.assign(n, glm::vec3(0.0f, 0.0f, 1.0f));
            }
            const glm::vec3 tipAt(m_poseGlobal[static_cast<std::size_t>(tip)][3]);
            const glm::vec3 handAt(m_poseGlobal[hnode][3]);
            if (!m_jsHandTipValid[hnode]) {
                m_jsHandTipValid[hnode] = 1;
                if (m_jsHandTipTarget.size() != n) {
                    m_jsHandTipTarget.assign(n, glm::vec3(0.0f));
                }
                m_jsHandTipTarget[hnode] = tipAt;
                m_jsHandTipTarget[hnode].y = std::max(tipAt.y, -m_transform[3][1] + rig.floorClearance(tip));
                m_jsPalmFrom[hnode] = glm::mat3(m_poseGlobal[hnode]);
                m_jsPalmEase[hnode] = 0.0f;
                // (The fingers' heading along the floor AS THE HAND LANDED - FORWARD for a hand
                // that lands ahead of the hips, whatever its fingers did on the way down: hands
                // under a body on all fours point where it faces, and a hanging hand's point
                // straight down and have no heading. A hand behind her, propping a recline,
                // keeps the way it came down.)
                glm::vec3 along = tipAt - handAt;
                along.y = 0.0f;
                const float     reach = glm::length(tipAt - handAt);
                const glm::vec3& lateralNow = s.lateral;
                // (Not the scratch's fore axis: the normalized cross product differs from it in the last bit.)
                const glm::vec3 forward = glm::normalize(glm::cross(lateralNow, glm::vec3(0.0f, 1.0f, 0.0f)));
                const float     ahead = glm::dot(handAt - glm::vec3(m_poseGlobal[static_cast<std::size_t>(root)][3]), forward);
                const bool      foundHeading = reach > 1.0e-4f && glm::length(along) > 0.35f * reach;
                m_jsHandHeading[hnode] = (ahead > 0.10f * rig.sizeScale() || !foundHeading) ? forward : glm::normalize(along);
            }
            // Fingers' line and palm normal are the BIND's (every bind is translation-only: the
            // bone's local axes are the world's there): wrist to longest fingertip, and the part
            // of DOWN across it (palms face down in a T-pose, down and in in an A-pose).
            const glm::vec3 fingers = m_ikBindPos[static_cast<std::size_t>(tip)] - m_ikBindPos[hnode];
            const float     fingersReach = glm::length(fingers);
            if (fingersReach > 1.0e-4f) {
                glm::vec3 f(0.0f);
                glm::vec3 palm(0.0f);
                if (handBindFrame(fingers, f, palm)) {
                    const glm::vec3 h = m_jsHandHeading[hnode];
                    const glm::vec3 down(0.0f, -1.0f, 0.0f);
                    const glm::mat3 local(f, palm, glm::cross(f, palm));
                    const glm::mat3 world(h, down, glm::cross(h, down));
                    const glm::mat3 lieRot = world * glm::transpose(local);
                    // (The fingertip's height: a row of its own, finished with the contact's fade.)
                    JointPositionTask tipDown;
                    tipDown.bone = wrist;
                    tipDown.offset = glm::dvec3(glm::transpose(glm::mat3(m_poseGlobal[hnode])) * (tipAt - handAt));
                    tipDown.target = glm::dvec3(m_jsHandTipTarget[hnode]);
                    tipDown.axisScale = glm::dvec3(0.0, 1.0, 0.0);
                    tipRows.push_back(tipDown);
                    static const double kPitch = envOr("IK_JS_PALMPITCH", kPalmPitchWeight);
                    static const double kLevel = envOr("IK_JS_PALMLEVEL", kPalmLevelWeight);
                    static const double kHeading = envOr("IK_JS_PALMHEADING", kPalmHeadingWeight);
                    // (Eased in from the rotation the hand landed with, kPalmTurnStepDeg a tick -
                    // a hand that hung palm-to-thigh has a quarter turn of the forearm to make -
                    // and the ease only ever LEADS: a hand already further along is met there.)
                    glm::mat3 targetRot = lieRot;
                    if (m_jsPalmEase[hnode] < 1.0f) {
                        const LeadingEase ends = advanceLeadingEase(m_jsPalmFrom[hnode], lieRot, glm::mat3(m_poseGlobal[hnode]),
                                                                    kPalmTurnStepDeg, m_jsPalmEase[hnode]);
                        targetRot = glm::mat3_cast(glm::slerp(ends.from, ends.to, m_jsPalmEase[hnode]));
                    }
                    // (... and never more than kPalmLeadDeg ahead of the hand: an arm folded under a prone chest
                    // cannot turn its pinned hand, and the target sailing on to flat snapped the arm into another
                    // basin — the one-tick unfold as the hips rose off the belly.)
                    targetRot = capPalmLead(glm::mat3(m_poseGlobal[hnode]), targetRot);
                    JointOrientationTask flat;
                    flat.bone = wrist;
                    flat.target = glm::dmat3(targetRot);
                    flat.perAxis = true;
                    const glm::dvec3 up(0.0, 1.0, 0.0);
                    const glm::dvec3 headingAxis(h);
                    flat.frame = glm::dmat3(glm::cross(up, headingAxis), up, headingAxis);
                    flat.axisWeights = glm::dvec3(kPitch, kHeading, kLevel);
                    palmRows.push_back(flat);
                }
            }
        }
        // ... and its hold on the joint's PLACE lets go as the joint leaves the floor (read
        // off the pose the tick begins with): a contact is friction, and an unloading joint
        // has less and less of it. The weight falls by SIX DECADES over the first 2cm of
        // rise — a linear fade does nothing here: half of 1e8 is as rigid as all of it, and a
        // kneeling shin cannot rise without its knee sliding (the knee rides a circle about
        // the ankle), so held "half" it rose 1.5cm and deadlocked: for a third of a second
        // the body stood still under a leaving cursor, then popped 5cm in a tick.
        float contactGone = 0.0f;
        static const bool kNoFade = std::getenv("IK_JS_NO_CONTACT_FADE") != nullptr; // A/B probe
        if (!kNoFade) {
            const float scale = rig.sizeScale();
            // (Its rise over where its FLESH rests now, not over the height it was planted at: a
            // pelvis rolled back from a sit goes over the buttocks, the hip joint 3.5cm higher
            // on the way, resting all the while — read as a rise, its seat let go of it halfway
            // down, and the hold came and went on alternate ticks.)
            const float rise = rig.liveContactRise(p, risePositions);
            float gone = glm::smoothstep(0.002f * scale, 0.02f * scale, rise);
            // (EASED over the ticks: the rise is read off the pose the LAST solve left, so the
            // hold is a switch thrown a tick late — a hand whose hold lifts it 2cm lets go, the
            // arm relaxes, the hand is back on the floor, the hold returns: a relaxation
            // oscillator, 3-4cm at the fingertips on alternate ticks under a held sit. Eased,
            // it settles where the two agree.)
            // (... AND UNDER A STILL TARGET THE SEAT'S STEP IS HALVED EACH TIME ITS FADE REVERSES,
            // 2026-12-03; IK_JS_FADE_STEP_FIXED is the A/B. The ease is an under-relaxed fixed-point
            // iteration — the hold decides the pose, the pose decides the hold — and it settles
            // only where the pose answers the hold gently. Where it answers steeply it does not, at
            // any fixed step: a figure sitting on the floor with BOTH HANDS PINNED, her chest pulled
            // back past what the arms give, hangs between her pinned hands and her feet with the
            // seat a centimetre or three off the floor — the middle of the fade's six decades — and
            // swings on her taut arms as the seat's hold comes and goes: a five-tick cycle under a
            // still cursor, the rise 10-29mm, the hold 600-6000/m^2, 14mm at a knee every tick and
            // the solves out of iterations (found with the pins that hold under a trunk drag: until
            // then such pins sat the drag out and nothing held a seated body up). A reversal under
            // a target that stands still is that cycle and nothing else, so each one halves the
            // step: the swings shrink geometrically and she comes to rest — a still cursor gives a
            // still figure. The step is whole again the moment the target moves, so nothing about a
            // MOVING drag changes, and a hold whose fade goes one way never meets it. And the same
            // cycle was older than those pins: a sit reclined by the chest with nothing pinned kept
            // a knee trembling 3-27mm a tick through its hold on five of the eight reference rigs,
            // and on through the settle to its 120-tick cap.
            // THE SEAT ALONE (the pelvis girdle's contact: IkRig::isGirdleJoint): it is the contact
            // a body SWINGS on. For every contact, as it stood for an hour, the floor gallery's
            // prone-up — hands on the floor under a rising chest, the documented knife edge —
            // landed in another basin and she stood up from it with an arm held out behind her;
            // a hand's fade keeps its fixed step and that chain is pixel for pixel what it was.)
            static const bool kNoFadeEase = std::getenv("IK_JS_NO_FADE_EASE") != nullptr; // A/B probe
            static const bool kFadeStepFixed = std::getenv("IK_JS_FADE_STEP_FIXED") != nullptr; // A/B probe: as before 2026-12-03
            if (!kNoFadeEase && node < m_jsContactGone.size()) {
                float step = kContactFadeStep;
                if (!kFadeStepFixed && node < m_jsContactFadeStep.size() && node < m_jsContactFadeWent.size() &&
                    (static_cast<int>(node) == root || rig.isGirdleJoint(pin.node))) {
                    float&       kept = m_jsContactFadeStep[node];
                    signed char& went = m_jsContactFadeWent[node];
                    if (!m_jsGoalStill) {
                        kept = kContactFadeStep;
                        went = 0;
                    } else {
                        const float       want = gone - m_jsContactGone[node];
                        const signed char way = want > kContactFadeReversal ? 1 : want < -kContactFadeReversal ? -1 : 0;
                        if (way != 0 && went != 0 && way != went) {
                            kept *= 0.5f;
                        }
                        if (way != 0) {
                            went = way;
                        }
                    }
                    step = kept;
                }
                gone = glm::mix(m_jsContactGone[node], gone, step);
                m_jsContactGone[node] = gone;
            }
            // ... and as the BODY gets up (m_jsRootRise: a function of the cursor alone). Read off
            // the joint's own rise the hold is a switch with a memory: it keeps a kneeling knee
            // down until the rising hips leave it no way to stay within 2cm of the floor, and
            // then lets go of all of it at once — the knee swung 16cm in ONE tick on a character
            // rig getting up out of a kneel (2-9cm on the others: the gate had been 11). A body
            // that is getting up is UNLOADING what it kneels or leans on from the first
            // centimetre: the hold goes with the rise, and the knee leaves the floor as the
            // cursor takes the hips up.
            // (... and out of the low the DRAG ITSELF went to, whether or not it began low - the
            // room a drag that began standing has is none, so m_jsRootRise is 0 through a dip
            // and its return: see m_jsContactRise.)
            static const bool kNoRiseUnload = std::getenv("IK_JS_NO_RISE_UNLOAD") != nullptr; // A/B probe
            static const bool kNoDipUnload = std::getenv("IK_JS_NO_DIP_UNLOAD") != nullptr;   // A/B probe
            // (... but not a HAND whose arm still has length to give: a body pushed up off its
            // belly or off all fours keeps its hands on the floor while the arms straighten — a
            // push-up — and lets go of them when they are taut (the lift-off). Unloaded by the
            // rise from its first centimetre, the hands left the floor as the trunk swung up with
            // the pelvis, and a figure got up off her belly into a kneeling plank with her hands
            // in the air. IK_JS_RISE_UNLOADS_HANDS restores it.)
            static const bool kRiseUnloadsHands = std::getenv("IK_JS_RISE_UNLOADS_HANDS") != nullptr; // A/B probe
            bool  armSlack = false;
            float handTaut = 1.0f; // (a hand's: 0 slack, 1 taut — handTautShare; everything else unloads in full)
            if (!kRiseUnloadsHands && m_jsWristOf.size() == n && m_jsWristOf[node] >= 0) {
                const float stretch = rig.liveContactStretch(p, risePositions); // (1 = a straight arm)
                const float reachSpan = glm::length(glm::vec3(m_poseGlobal[static_cast<std::size_t>(rig.limbJunction(pin.node))][3]) - pin.target) / std::max(rig.liveSpan(p), 1.0e-4f);
                // (The hand HANGS FROM ITS STRAIGHT ARM: held down while the arm is slack, let go of
                // as it straightens, held again as the hand's rise folds it — so it follows the
                // shoulder at kHandSlackShare of the arm's STRETCH (IkRig::liveContactStretch), and stays on the floor under a
                // push-up whose shoulders stop at the arm's length. The share sits ABOVE the rig's
                // taut test (kLiveContactTaut 0.95): at the same 0.95 a hand following its shoulder
                // read taut and slack on alternate ticks, never three taut ticks running, and never
                // lifted off — a figure stood up off all fours by the chest with one hand still a
                // contact, the arm the solve's, and the wrist flipped under the palm's rows, 27cm at
                // a fingertip in one tick. A hand taut for the drag once taut was tried instead:
                // it left the push-up in a plank, the hands in the air the moment the arms were
                // straight.)
                // (SLACK by BOTH measures: the limb's own stretch (IkRig::liveContactStretch: bend
                // left in the arm) AND the junction's reach over the chain's span (the body still
                // within the limb's reach, the lift-off's test). Neither alone is right on every
                // rig: by the junction's reach the two oldest generations' straight arms read 0.85
                // (their collars run sideways from the chest) and a hand under a kneel-up never
                // let go; by the stretch alone the main family's hands, landed with 30 degrees of
                // elbow, were held under a hip rising to standing while the solve folded the trunk
                // rather than straighten the arms — the reach had released them at 1.05.)
                handTaut = rig.liveSpan(p) > 0.0f ? handTautShare(stretch, reachSpan) : 1.0f;
                armSlack = handTaut < 1.0e-3f;
                static const bool kHandTrace = std::getenv("IK_JS_HAND_CEILING_TRACE") != nullptr;
                if (kHandTrace) {
                    std::fprintf(stderr, "[hand-ceiling] %s: stretch %.3f reach/span %.3f slack=%d shadow=%d", m_boneNames[node].c_str(), stretch,
                                 reachSpan, armSlack ? 1 : 0, rig.pinIsShadow(p) ? 1 : 0);
                    std::fputc(10, stderr);
                }
            }
            // (... nor a KNEE the hips are still not up over: a body getting up off its belly by
            // the hips comes up onto all fours first, the thighs swinging back to upright over
            // knees that stay where they are — unloaded from the rise's first 20cm, the knees
            // let go and the shins swung 14-16cm in a tick. A knee is a support until the hips
            // stand kKneeUnloadHeight of the thigh's length over it. IK_JS_RISE_UNLOADS_KNEES.)
            static const bool kRiseUnloadsKnees = std::getenv("IK_JS_RISE_UNLOADS_KNEES") != nullptr; // A/B probe
            bool  kneeBelowHips = false;
            bool  kneeCeiling = false;    // (a loaded knee may not rise either: its ceiling is added below, by its hold)
            float kneeHoldRelease = 1.0f; // (a knee the hips were low over: how far its hold has been let go of, 0..1)
            if (!kRiseUnloadsKnees && m_jsWristOf.size() == n && m_jsWristOf[node] < 0 && !rig.isGirdleJoint(pin.node)) {
                if (rig.isLegJointAboveFoot(pin.node)) { // (a knee: a foot-class joint below it)
                    const int socket = m_bones[node].parent;
                    const float thigh = socket >= 0 ? glm::length(m_ikBindPos[node] - m_ikBindPos[static_cast<std::size_t>(socket)]) : 0.0f;
                    // (The SOCKET's height over the knee, not the root's: the hip joint sits a hand above
                    // the thigh's socket, and read from it a kneeling thigh was already 'past' its length.)
                    // (AS THE DRAG FOUND THEM — a constant of the drag, never a mode off the pose it
                    // changes: read live, a kneeling figure's hips passed the thigh's height, the knees
                    // unloaded, and the ceiling came back the tick they dipped — she could not get up
                    // out of a kneel at all. A drag that begins with the hips low over the knees — off
                    // the belly — keeps its knees for the whole drag: it comes up onto all fours; to
                    // stand from there is the next drag's.)
                    const std::size_t socketIndex = socket >= 0 ? static_cast<std::size_t>(socket) : static_cast<std::size_t>(root);
                    const float over = socketIndex < m_jsStartPos.size() && node < m_jsStartPos.size()
                                           ? m_jsStartPos[socketIndex].y - m_jsStartPos[node].y
                                           : thigh;
                    const bool belowAtPress = thigh > 0.0f && over < kKneeUnloadHeight * thigh;
                    // (... LET GO OF once the TARGET rises past what a planted knee can serve, 2026-10-28:
                    // the hips' height the target asks for — the root's start plus the target's rise over
                    // the effector's — over the knee's planted height, against the ROOT'S STANDING HEIGHT
                    // OVER THE KNEE at bind, of which a tall kneel is 1.0 (the thigh vertical):
                    // kKneeHoldReleaseFrom..To of it, a function of the target; the last value kept
                    // through the release's settle. Held for the whole drag, a figure sat back on her
                    // heels could not be pulled up off her knees: the hips rose to a tall kneel and
                    // stopped against a pull of 75cm. (Sized by `thigh` above — the PARENT bone's length,
                    // the thigh's twist bone on this generation, 25cm — a first cut let the belly's
                    // prone-up go at 25cm of rise.) IK_JS_KNEE_HOLD_FOR_DRAG.)
                    static const bool kHoldForDrag = std::getenv("IK_JS_KNEE_HOLD_FOR_DRAG") != nullptr; // A/B probe
                    float kneeHold = belowAtPress ? 1.0f : 0.0f;
                    if (belowAtPress && !kHoldForDrag && node < m_jsKneeHold.size()) {
                        const std::size_t rootIndex = static_cast<std::size_t>(root);
                        if (s.dragTarget != nullptr && static_cast<std::size_t>(effector) < m_jsStartPos.size() && rootIndex < m_jsStartPos.size() &&
                            rootIndex < m_ikBindPos.size()) {
                            const float standingOverKnee = m_ikBindPos[rootIndex].y - m_ikBindPos[node].y;
                            const float hipsTargetY = m_jsStartPos[rootIndex].y + (s.dragTarget->y - m_jsStartPos[static_cast<std::size_t>(effector)].y);
                            const float overKnee = hipsTargetY - pin.target.y;
                            kneeHold = standingOverKnee > 1.0e-3f
                                           ? 1.0f - glm::smoothstep(kKneeHoldReleaseFrom * standingOverKnee, kKneeHoldReleaseTo * standingOverKnee, overKnee)
                                           : 1.0f;
                            m_jsKneeHold[node] = kneeHold;
                        } else {
                            kneeHold = m_jsKneeHold[node];
                        }
                    }
                    kneeBelowHips = belowAtPress && kneeHold > 0.5f;
                    kneeHoldRelease = belowAtPress ? 1.0f - kneeHold : 1.0f; // (the rise's unload comes in with the release)
                    if (kneeBelowHips && node < m_jsKneeHeldDown.size()) {
                        m_jsKneeHeldDown[node] = 1; // (its lying foot stays lying: the flat block)
                    }
                    // (Tried and taken out, 2026-09-26: holding a knee down while the lying foot below it
                    // rolled back onto its toes, so the weight would stay on the knees while the toes
                    // tucked under. It stalled the rise — the grab 47mm behind its cursor — and let go of
                    // everything in one tick at the handover: 240-260mm jumps on every rig. The unroll's
                    // foot is held by its BALL instead, hard in place: the leg straightens over it.)
                    static const bool kKneeCeilingTrace = std::getenv("IK_JS_KNEE_CEILING_TRACE") != nullptr;
                    if (kKneeCeilingTrace) {
                        std::fprintf(stderr, "[knee-ceiling] node=%zu socket=%d over=%.3f thigh=%.3f below=%d rise=%.2f", node, socket, over, thigh, kneeBelowHips ? 1 : 0, m_jsRootRise);
                        std::fputc(10, stderr);
                    }
                    // (... and such a knee may not RISE either: free in its height, the solve lifted
                    // it under the rising hips — the thigh swinging up from the knee instead of the
                    // hips coming up over it — and the lift-off let it go: 14-16cm at the shins.)
                    // (Whatever the hips' height: a knee that is still a support keeps its height,
                    // and slides if it must — pulled by hips rising up and back off a prone body,
                    // free in its height, the knee rose 13cm toward them, lifted off and re-planted:
                    // a 15cm pop at the shins. The rise's own fade, below, is what unloads it.)
                    // (Only such a knee: one a drag found its hips UP over — a kneel — keeps the free
                    // height it always had, and rises with the rise's own fade; a ceiling on it, even
                    // one fading with the hold, lagged the hips 22mm and let go 9cm at once.)
                    if (kneeBelowHips && !pin.hard) {
                        kneeCeiling = true;
                    }
                    // (ON HER KNEES under a trunk drag: the knees stay down while the trunk can
                    // give what is asked — see m_jsKneelHold, dragIkTick. IK_JS_NO_KNEEL_HOLD.)
                    static const bool kNoKneelHold = std::getenv("IK_JS_NO_KNEEL_HOLD") != nullptr; // A/B probe
                    if (!kNoKneelHold && !pin.hard && m_jsKneelHold > 1.0e-3f) {
                        handCeilings.emplace_back(pin.node, pin.target.y, m_jsKneelHold);
                    }
                }
            }
            // (A SHADOW — a contact that has lifted, kept only for the support it lends — holds
            // nothing: its rows have faded with the joint's own rise by the time it is one, and
            // no ceiling comes back on it (below), whatever its arm's slack says: kept on the
            // shadow, the ceiling nailed a lifted hand to the floor at the arm's length while
            // the other hand hung. Set to gone outright here instead, the rows went in one tick:
            // 88mm at a fingertip. IkRig::pinIsShadow.)
            // (A KNEEL-UP is the trunk LEAVING its hands: a chest lifted off all fours has no rise
            // of its own — the trunk comes up about the hips, the knees held down — and the hands
            // were left to the fade of their own rise, which a hand standing on its fingertips
            // cannot make: the oldest generation's, the carpals its contact joints 13cm up and no
            // pitch left in the wrist, held its trunk down 17cm short by the fingertip's row and
            // the palm's — a deadlock, the row that would let the wrist rise waiting on the rise.
            // The HAND contacts of a kneel-start trunk drag unload by its upward travel,
            // m_jsKneelUpRise — a function of the target, as m_jsRootRise is — whatever their arms
            // read; the knees keep their hold. IK_JS_NO_KNEELUP_UNLOAD.)
            static const bool kNoKneelUpUnload = std::getenv("IK_JS_NO_KNEELUP_UNLOAD") != nullptr; // A/B probe
            if (!kNoKneelUpUnload && m_jsWristOf.size() == n && m_jsWristOf[node] >= 0) {
                gone = std::max(gone, m_jsKneelUpRise);
            }
            // THE RISE SINCE THE CONTACT FORMED (m_jsContactRiseBase; IK_JS_RISE_UNLOAD_ABSOLUTE is the
            // drag's whole rise, as before): a contact that lands under a body already risen holds in
            // full, and is unloaded by what the body rises from there.
            static const bool kAbsoluteRise = std::getenv("IK_JS_RISE_UNLOAD_ABSOLUTE") != nullptr; // A/B probe
            const float riseNow = std::max(m_jsRootRise, kNoDipUnload ? 0.0f : m_jsContactRise);
            if (node < m_jsContactRiseBase.size() && m_jsContactRiseBase[node] < 0.0f) {
                m_jsContactRiseBase[node] = riseNow;
            }
            const float riseSince = (kAbsoluteRise || node >= m_jsContactRiseBase.size())
                                        ? riseNow
                                        : std::max(0.0f, riseNow - m_jsContactRiseBase[node]);
            // (A HAND's unload comes in with its arm's TAUT share — handTautShare, 2026-10-27 — never
            // at once: "slack" had been a switch, and thrown with the body's rise already complete
            // it took the hold from 1e8 to nothing in one solve. And the arm the pin has stretched
            // is REFERRED TO WHERE THE UNLOAD FINDS IT — its channels re-based as a post-step's are,
            // ikRebaseContactArm — so the fading hold leaves the arm as it stands for the hang to take,
            // instead of snapping it back toward the fold the drag began in: 219mm at a thumb, the
            // collar 13 degrees, the shoulder 15 and the forearm 20 in one tick — the prone-up's pop.)
            float unloadRise = riseSince * handTaut;
            // THE TRAILING HAND LETS GO UNDER A DESCENT (2026-10-29; kHandTrailFrom/Full): under a
            // pelvis drag going down, a hand the body has slid forward OVER — its arm taut, its
            // wrist behind its shoulder along the heading by that share of the arm's span — is a
            // leash, not a support (the prone's arms: straight, horizontal, the chest held back
            // against the cursor by their length), and is unloaded as the rise unloads a taut hand:
            // the same eased fade, the arm re-based, the rig's lift-off — which the descent's
            // no-lift-off rule stands down for (the 4 bit below: IkRig::trailReleased).
            static const bool kNoHandTrail = std::getenv("IK_JS_NO_HAND_TRAIL") != nullptr; // A/B probe
            bool trailing = false;
            float trailRead = 0.0f; // (the trace's)
            glm::vec3 socketRead(0.0f);
            if (!kNoHandTrail && effector == root && m_jsTargetDown > 0.0f && m_jsWristOf.size() == n && m_jsWristOf[node] >= 0 &&
                rig.liveSpan(p) > 0.0f) {
                const int socket = armSocketOf(static_cast<int>(node));
                if (socket >= 0) {
                    const glm::vec3 behind = glm::vec3(m_poseGlobal[static_cast<std::size_t>(socket)][3]) - glm::vec3(m_poseGlobal[node][3]);
                    const float trail = glm::dot(behind, fore) / rig.liveSpan(p);
                    trailRead = trail;
                    socketRead = glm::vec3(m_poseGlobal[static_cast<std::size_t>(socket)][3]);
                    // (By the trail alone, not the arm's taut share: a hand 0.75 of its span behind the
                    // shoulder is a leash whatever the elbow reads — by the share the base rig's release
                    // stalled at 0.28 with the elbow straight and the hand 0.9 spans behind.)
                    const float unloadTrail = m_jsTargetDown * glm::smoothstep(kHandTrailFrom, kHandTrailFull, trail);
                    if (unloadTrail > unloadRise) {
                        unloadRise = unloadTrail;
                        trailing = true;
                    }
                }
            }
            // ... AND UNDER THE PRONE THE HANDS ARE LEASHES BY THE SHARE (2026-10-29; m_jsProneLie, a
            // function of the target: a kneel-start pelvis drag's target ahead of the planted knees and
            // down toward the belly). The trail alone read the base rig's arms but not the third
            // generation's: its hands stood 22cm behind the shoulders and 41cm below them at the
            // press, the arms folded back to the shoulder's extension limit, and the hips stuck
            // dead for thirty ticks (0.3mm a tick against a cursor 27cm ahead) at a trail of 0.32,
            // then paid the backlog off in 5cm jumps as the hold fell six decades — a leash released
            // by weight releases geometrically. By the share the hands let go as the body lies down
            // — through the same eased unload — before any backlog forms.
            if (!kNoHandTrail && effector == root && m_jsProneLie > unloadRise && m_jsWristOf.size() == n && m_jsWristOf[node] >= 0) {
                unloadRise = m_jsProneLie;
                trailing = true;
            }
            if (m_jsWristOf.size() == n && m_jsWristOf[node] >= 0 && node < m_jsHandUnload.size()) {
                // (EASED IN TIME, kHandUnloadStep a tick — a hand's hold fades over ten ticks however
                // fast its arm crosses the taut band: at a drag's pace the band is two ticks, and the
                // trunk the hand had been holding down sprang 122mm at the brow in the one tick the
                // hold went. IK_JS_HAND_UNLOAD_SWITCH: unlimited, as before.)
                if (!kHandUnloadSwitch) {
                    const float prev = m_jsHandUnload[node];
                    static const float kStep = envOr("IK_JS_HANDUNLOADSTEP", kHandUnloadStep); // (A/B lever)
                    unloadRise = glm::clamp(unloadRise, prev - kStep, prev + kStep);
                }
                m_jsHandUnload[node] = unloadRise;
            }
            unloadRise *= kneeHoldRelease; // (a held knee's unload comes in with the release: the knee-hold block)
            if (!kNoRiseUnload && (!kneeBelowHips || kneeHoldRelease > 1.0e-4f) && unloadRise > 1.0e-4f) {
                // (A TRAILING hand's hold goes at the trail's EASED pace and no faster, 2026-10-29: its
                // rise is the leash's own doing — held in x/z, free in y, a hand behind a shoulder
                // moving away is lifted by the arm's length the moment the arm is taut, and the
                // joint's own two-centimetre fade let the leash go in three ticks: the trunk sprang
                // into its lying reference, 90mm at the brow. The leash is let go of through the
                // unload, which is eased for exactly this.)
                gone = trailing ? unloadRise : std::max(gone, unloadRise);
                if (m_jsWristOf.size() == n && m_jsWristOf[node] >= 0) {
                    ikRebaseContactArm(s, node);
                }
                // (A HAND the rise has unloaded outright is TAUT to the rig's lift-off — see
                // m_jsContactRiseUnloaded: its arm has no length to give by the solve's measure,
                // and left to the rig's — the junction's reach — a straight arm on a shrugged
                // collar never read taut, its hand riding the rising chest 17cm into the air
                // weightless with its pin standing.)
                // (... and a hand whose hold the rise has taken OUTRIGHT (the rise term at 1: the
                // row's weight is zero) is let go of by the rig AT ONCE, whatever its height —
                // 2026-10-27: a prone-up's hand pressed to the floor under a rising chest, its
                // arm folded beneath, was never 2cm up for the three ticks the lift-off asks,
                // held nothing, and the torso's volume rows threw the weightless arm out from
                // under the chest in one tick, 219mm at a thumb.)
                // (... and while the unload is still EASING IN — under kRiseUnloadedShare — the rig is
                // told so (3, IkRig::riseUnloading): its lift-off by the junction's reach WAITS for
                // the hold to fade. Released on the reach alone with the hold still at 1e5, the trunk
                // the hand had been holding down sprang 83mm at the brow in the tick the pin went.)
                if (m_jsWristOf.size() == n && m_jsWristOf[node] >= 0 && node < m_jsContactRiseUnloaded.size()) {
                    m_jsContactRiseUnloaded[node] = static_cast<char>((unloadRise >= kRiseUnloadedOutrightShare ? 2
                                                                       : unloadRise >= kRiseUnloadedShare       ? 1
                                                                                                                : 3) |
                                                                      (trailing ? 4 : 0)); // (4: the descent lets it go — IkRig::trailReleased)
                }
            }
            // (The six decades end at 100/m2 — `gone` eases toward 1 and never reaches it — and a
            // contact kept past its band holds that much however far its joint rises: a hand riding
            // the rising shoulder through its eased unload, a knee whose lift-off waits for its
            // foot's handover. A TAIL taking the hold on down to nothing by the joint's rise was
            // tried on 2026-10-28 and removed the same day: a hand rolling onto its fingertips in
            // the prone raises its WRIST 6cm with the tips still down, and let go outright there the
            // arm was thrown 140-238mm (two rigs' prone failing). What the phantom spring strains is
            // answered where it is stored instead — see ikRebaseContactArm.)
            task.weight *= gone >= 1.0f ? 0.0 : std::pow(10.0, -6.0 * static_cast<double>(gone));
            // A TRAILING HAND IS A FRICTION CONTACT (2026-10-29; kHandTrailPull): its pull is BOUNDED
            // while its weight fades. Released by weight alone the leash let go GEOMETRICALLY — the
            // third generation's hips stood dead for thirty ticks against a cursor 29cm ahead (the
            // arm folded back to its limits, the hold still 1e5) and paid the backlog off in one
            // 112mm tick when the weight fell below what the pull could stretch. Bounded, the hand
            // slides along the floor behind the body by what the cursor's pull exceeds the bound,
            // from the trail's first tick, and the fade takes the rest.
            // (... and the BOUND fades with the unload — kHandTrailPull x (1 - gone): kept at 300 while the
            // weight fell six decades, the leash was as strong at gone 0.99 as at 0.1 and went in the one
            // tick the weight reached zero — 140mm at a shoulder on the third generation.)
            if (trailing && task.weight > 0.0) {
                task.huber = kHandTrailPull * static_cast<double>(1.0f - gone) / (2.0 * task.weight);
            }
            contactGone = gone;
            static const bool kFadeTrace = std::getenv("IK_JS_CONTACT_FADE_TRACE") != nullptr; // which contact is letting go, and why
            if (kFadeTrace && (gone > 1.0e-3f || trailRead > 0.0f)) {
                std::fprintf(stderr, "[fade] node=%zu hard=%d rise=%.4f gone=%.3f rootRise=%.2f contactRise=%.2f kneelUp=%.2f armSlack=%d kneeBelowHips=%d trailing=%d trail=%.2f span=%.3f socket(%.3f %.3f %.3f) hand(%.3f %.3f %.3f) hips(%.3f %.3f %.3f) target.y=%.4f", node, pin.hard ? 1 : 0, rise, gone, m_jsRootRise, m_jsContactRise, m_jsKneelUpRise, armSlack ? 1 : 0, kneeBelowHips ? 1 : 0, trailing ? 1 : 0, trailRead, rig.liveSpan(p), socketRead.x, socketRead.y, socketRead.z, m_poseGlobal[node][3].x, m_poseGlobal[node][3].y, m_poseGlobal[node][3].z, m_poseGlobal[static_cast<std::size_t>(root)][3].x, m_poseGlobal[static_cast<std::size_t>(root)][3].y, m_poseGlobal[static_cast<std::size_t>(root)][3].z, pin.target.y);
                std::fputc(10, stderr);
            }
            // (The KNEEL-UP's unload only: a hand's rows fade to nothing for a tick as it bobs
            // under a held prone too, and handed to the hang for that tick the arm turned 4
            // degrees and re-planted against its palm rows — a 224mm pop on the newest rig.)
            if (m_jsKneelUpRise >= 0.999f && gone >= 0.999f && node < m_jsContactUnloaded.size() &&
                m_jsWristOf.size() == n && m_jsWristOf[node] >= 0) {
                m_jsContactUnloaded[node] = 1;
            }
            // (The knee's ceiling FADES with its hold — held to the floor until the rise was complete
            // and let go of at once, the knees of a figure getting up out of a kneel jumped 21cm.)
            if (kneeCeiling && gone < 0.999f) {
                handCeilings.emplace_back(pin.node, pin.target.y, static_cast<float>(std::pow(10.0, -6.0 * static_cast<double>(gone))));
            }
            // THE KNEE LIFTS AS ITS FOOT ROLLS ONTO ITS TOES (A KNEELING FOOT LIES FLAT, 2026-09-26): a
            // knee whose lying foot is still rolling back gets a ceiling that RISES with the roll's
            // progress (kKneeUnrollLift), so the knee comes up as the toes tuck under and no faster.
            // Held down outright until the foot had handed over, the rise stalled (the grab 47mm behind
            // its cursor) and let go of everything in one tick — 260mm; free, the knee lifted with the
            // hips while the foot still hung in the air on its soft spring, and where the foot hung when
            // its rows returned decided the pop: 52 to 275mm, rig by rig and variant by variant.
            // (The ceiling itself is made in ikPinRowsEnd, from the planted height recorded here —
            // so it SURVIVES the knee pin's lift-off, 2026-10-28: tied to the pin, it went the tick the
            // knee rose 2cm off the floor, a third of the way through the roll, and a knee under a
            // cursor yanked 70cm up caught up in one tick, 375mm at the shin.)
            if (rig.isLegJointAboveFoot(pin.node) && m_jsFootUnrollProgress.size() == n && m_jsKneeUnrollBaseY.size() == n) {
                for (std::size_t f = 0; f < m_jsFootKnee.size() && f < m_jsFootWasFlat.size() && f < m_jsFootUnrolled.size(); ++f) {
                    if (m_jsFootKnee[f] == static_cast<int>(node) && m_jsFootWasFlat[f] && !m_jsFootUnrolled[f]) {
                        m_jsKneeUnrollBaseY[f] = pin.target.y;
                        m_jsKneeUnrollBaseValid[f] = 1;
                    }
                }
            }
        }
        // (The palm's pull goes as the hand unloads: a hand coming off the floor hangs as it will.)
        for (JointPositionTask& tipDown : tipRows) {
            static const double kTipHold = envOr("IK_JS_FINGERTIPHOLD", kFingertipHold);
            tipDown.weight = std::min(task.weight, kTipHold); // (soft, and gone with the contact's fade)
            // (... and NOT a TRAILING hand's, 2026-10-29: held down by its fingertips while its arm was
            // JAMMED — the third generation's collar at two of its limits, its wrist at 80 — the hand
            // was a strut from the floor to the chest that no bound on its x/z hold could shorten (a
            // hand may slide, but sliding lowers nothing): the hips stood dead for thirty ticks and
            // dropped 11cm when the row had faded to 4e4 and the hand popped up. A leash's hand lifts
            // as its arm pivots.)
            // (BOUNDED, not cut: cut at the trail's onset the hands popped up at once — 158-165mm on
            // two rigs. A friction contact's hold on the fingertips is the hand's weight on the floor,
            // kHandTrailPull as the x/z hold's: the hand lifts as the body's pull exceeds it.)
            if (node < m_jsContactRiseUnloaded.size() && (m_jsContactRiseUnloaded[node] & 4) != 0 && tipDown.weight > 0.0) { // (the fade block's `trailing`)
                tipDown.huber = kHandTrailPull * static_cast<double>(1.0f - contactGone) / (2.0 * tipDown.weight);
            }
            problem.positions.push_back(tipDown);
        }
        for (JointOrientationTask& flat : palmRows) {
            flat.axisWeights *= static_cast<double>(1.0f - contactGone);
            problem.orientations.push_back(flat);
        }
    }
}

} // namespace pose
