// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureiksolvepins.cpp
 * @brief The solve's PIN ROWS (see armatureiksolve.cpp for the map): what holds the body to the world
 *        — user pins, the standing foot's contact model (ball, heel, sole, toes), a kneeling foot
 *        lying flat, live contacts and their fading hold, a landed hand's palm and fingertip, the
 *        ceilings, and a dragged knee's letting-go foot with its hang.
 *
 * A closed family over five translation units. HERE: ikPinRowsBegin resets the tick's shared state,
 * ikPinRows builds ONE pin's rows in parts over an IkPinRowState, and the two small parts —
 * ikPinRowFootFree (the prone release; the place row pushed) and ikPinRowHold (a user pin's hold, the
 * seat's rock). The larger parts, each in the file named after it, in the order ikPinRows calls them:
 *
 *   armatureiksolvepinsflatfoot.cpp   ikPinRowFlatFoot     A KNEELING FOOT LIES FLAT
 *   armatureiksolvepinscontact.cpp    ikPinRowLiveContact  live contacts, the hand's unload, the ceilings
 *   armatureiksolvepinsfoot.cpp       ikPinRowFootModel    the STANDING foot's model (ball, heel, sole, toes)
 *   armatureiksolvepinsknee.cpp       ikPinRowsEnd         the rows that need every pin known, and the
 *                                                          dragged knee's hanging foot
 *
 * Every stage is a member function over the tick's IkSolveScratch (armatureiksolvestate.h) and begins
 * by naming the members it reads and writes. Qt-free (std + GLM).
 */

#include "armature.h"
#include "armatureiksolvegeometry.h" // frameSquareTo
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

/// The PIN ROWS, part one: the per-tick state the pins' rows share, reset — the eased pin targets'
/// storage, what a bone that is no live contact this tick forgets (its rise base, its re-base, its
/// hand unload), the knees held down, the fingertip holds, the freed and lying feet, the contacts'
/// unload flags, and the rise positions. (The hand and knee CEILINGS, s.handCeilings, are not reset
/// here: ikPinRowLiveContact appends to a list the scratch begins the tick with empty.)
void Armature::ikPinRowsBegin(IkSolveScratch& s) {
    const std::size_t n = s.n;
    const std::vector<IkEffector>& pins = s.pins;

    // --- The tasks ------------------------------------------------------------------------
    // Pins: the rig's targets, approached at kPinEaseStep when the rig moves one.
    if (m_jsPinTarget.size() != n) {
        m_jsPinTarget.assign(n, glm::vec3(0.0f));
        m_jsPinTargetValid.assign(n, 0);
    }
    s.pinned.assign(n, 0);
    // (A bone that is no live contact this tick forgets the rise it formed under — see
    // m_jsContactRiseBase; the base is taken afresh when it next lands.)
    if (m_jsContactRiseBase.size() != n) {
        m_jsContactRiseBase.assign(n, -1.0f);
    }
    {
        std::vector<char> livePin(n, 0);
        for (std::size_t p = 0; p < pins.size(); ++p) {
            if (pins[p].node >= 0 && static_cast<std::size_t>(pins[p].node) < n && s.rig.pinIsLive(p)) {
                livePin[static_cast<std::size_t>(pins[p].node)] = 1;
            }
        }
        if (m_jsContactRebased.size() != n) {
            m_jsContactRebased.assign(n, 0);
        }
        if (m_jsHandUnload.size() != n) {
            m_jsHandUnload.assign(n, 0.0f);
        }
        for (std::size_t i = 0; i < n; ++i) {
            if (!livePin[i]) {
                m_jsContactRiseBase[i] = -1.0f;
                m_jsContactRebased[i] = 0;
                m_jsHandUnload[i] = 0.0f;
            }
        }
    }
    s.pinsEasing = false;
    s.kneePlaceRow = static_cast<std::size_t>(-1); // (the dragged knee's foot has no place row yet)
    s.kneeHangMerged = false;
    s.lyingKneeFoot = false;
    s.lyingFootPitchExcessDeg = 0.0f;
    s.flatEasing = false;
    if (m_jsKneeHeldDown.size() == n) {
        m_jsKneeHeldDownPrev = m_jsKneeHeldDown;
        m_jsKneeHeldDown.assign(n, 0);
    }
    s.handTipHeld.assign(n, 0); // (hands whose fingertip hold stands this tick: see the live contacts)
    s.footFreed.assign(pins.size(), 0); // (see THE FEET COME UP: their floor rows return)
    s.footLying.assign(pins.size(), 0); // (A KNEELING FOOT LIES FLAT: the ankle's and mid-foot's floor rows off)
    m_jsContactUnloaded.assign(n, 0);
    m_jsContactRiseUnloaded.assign(n, 0);
    jointPositions(s.risePositions); // (the pose as it stands: what a live contact has risen by)
}


/// The PIN ROWS of ONE pin, in parts over an IkPinRowState: the pin's eased target and its place row, the
/// flat-foot model (ikPinRowFlatFoot), a landing knee's soft place, the live contact's fading hold and the
/// landed hand's palm (ikPinRowLiveContact), the prone release and the place row's push (ikPinRowFootFree),
/// then a standing foot's rows (ikPinRowFootModel) or a user pin's / a seat's hold (ikPinRowHold).
void Armature::ikPinRows(IkSolveScratch& s, std::size_t p) {
    IkRig& rig = s.rig;
    const std::size_t n = s.n;
    const std::vector<IkEffector>& pins = s.pins;
    int& kneeFootPin = s.kneeFootPin;
    JointSolver::Problem& problem = s.problem;
    std::vector<char>& pinned = s.pinned;
    bool& pinsEasing = s.pinsEasing;
    std::array<std::size_t, 4>& kneeFootRows = s.kneeFootRows;

    if (static_cast<int>(p) == kneeFootPin) {
        kneeFootRows[0] = problem.positions.size();
        kneeFootRows[2] = problem.orientations.size();
    } else if (kneeFootPin >= 0 && static_cast<int>(p) == kneeFootPin + 1) {
        kneeFootRows[1] = problem.positions.size();
        kneeFootRows[3] = problem.orientations.size();
    }
    const IkEffector& pin = pins[p];
    if (pin.node < 0 || static_cast<std::size_t>(pin.node) >= n) {
        return;
    }
    const std::size_t node = static_cast<std::size_t>(pin.node);
    pinned[node] = 1;
    if (!m_jsPinTargetValid[node]) {
        m_jsPinTarget[node] = glm::vec3(m_poseGlobal[node][3]); // from where the joint is
        m_jsPinTargetValid[node] = 1;
    }
    const glm::vec3 gap = pin.target - m_jsPinTarget[node];
    const float len = glm::length(gap);
    if (len > kPinEaseStep) {
        m_jsPinTarget[node] += gap * (kPinEaseStep / len);
        pinsEasing = true;
    } else {
        m_jsPinTarget[node] = pin.target;
    }
    const double weight = kPinWeight * (rig.pinIsUser(p) ? kUserPinScale : 1.0);
    const int ball = m_jsBall[node];
    static const double kHeel = envOr("IK_JS_HEEL", kHeelHoldWeight);
    IkPinRowState      st;
    JointPositionTask& task = st.task;
    task.bone = pin.node;
    task.target = glm::dvec3(m_jsPinTarget[node]);
    task.weight = ball >= 0 ? kHeel : weight; // a foot with a ball: the heel is the SOFT row
    // The foot below a dragged knee TURNS ON ITS HEEL: the ankle keeps its place (hard, in
    // the floor's plane — its height stays the soft heel's), and the ball bears in height
    // only, free to swing about it. (Pivoting on the ball instead — every other planted
    // foot's hard point — the solve found the cheap way to take a knee outward: carry the
    // ANKLE out under it, 9cm, the toes turning IN.)
    // (... and the foot below one of THE GROUP's secondary knees turns on its heel the same way —
    // its knee never lifts it, so it keeps the planted model in full: both knees pushed forward
    // together swing over both feet, where the standing model lifted the second heel 12mm and the
    // pose came out lopsided. The primary's foot alone has the knee drag's lift and hang rows.)
    const bool primaryKneeFoot = static_cast<int>(p) == kneeFootPin && ball >= 0;
    const bool kneeFoot = ball >= 0 && (primaryKneeFoot || (rig.pinUnderAnyEffector(p) && !rig.pinUnderEffector(p)));
    if (kneeFoot) {
        task.axisScale = glm::dvec3(0.0, 1.0, 0.0);
    }
    st.p = p;
    st.pin = &pin;
    st.node = node;
    st.weight = weight;
    st.ball = ball;
    st.primaryKneeFoot = primaryKneeFoot;
    st.kneeFoot = kneeFoot;
    ikPinRowFlatFoot(s, st);
    // A knee COMING DOWN over its planted foot (the rig's HARD live pin: a kneel) is held hard in
    // its HEIGHT — that is what brings it onto the floor — and only SOFTLY to its place
    // (kKneeLandingHold: enough that it does not wander, a knee left free drifted 12cm inward
    // on 25 degrees of thigh twist) until it has landed, and is planted where it lands
    // (dragIkTick re-seats it then). It was nailed, in full, to the spot it
    // HOVERED over when it crossed the 5cm band: brought 4.5cm straight down there, a tucked
    // foot already at its ankle's limits cannot follow, the knee's pin and the ball's — two
    // 1e8 rows — pulled the leg apart with a force of 47,000 against the cursor's 1,000, and
    // the hips were thrown 20cm down and back in one tick to relieve it, where they stayed.
    if (!kKneeLandingHeld && rig.pinIsLive(p) && pin.hard && !rig.pinUnderEffector(p)) {
        const float above = m_poseGlobal[node][3].y - pin.target.y;
        const float landed = 1.0f - glm::smoothstep(0.003f * rig.sizeScale(), 0.012f * rig.sizeScale(), above);
        static const double kLandingHold = envOr("IK_JS_KNEELANDHOLD", kKneeLandingHold);
        // (The miss's scale: the square root of the weight's. A friction-like hold once landed —
        // a place hold that gives at the pelvis drag's full pull, so hips pushed lower than rigid
        // thighs allow would slide the knees — was tried and did nothing: the tilt was never
        // about reach or sliding, and a landed knee is nailed.)
        const double place = std::sqrt(glm::mix(kLandingHold, weight, static_cast<double>(landed)) / weight);
        st.task.axisScale = glm::dvec3(place, 1.0, place);
        if (landed < 1.0f && node < m_jsContactLanding.size()) {
            m_jsContactLanding[node] = 1;
        }
    }
    ikPinRowLiveContact(s, st);
    ikPinRowFootFree(s, st);
    if (st.ball >= 0) {
        ikPinRowFootModel(s, st); // the standing foot's rows: the ball, the heel, the sole, the toes
        return;
    }
    ikPinRowHold(s, st); // a user pin's or a seat's orientation hold
}

/// THE FEET COME UP as she lies forward off her knees (the foot's rows let go), and the pin's place row
/// is pushed — the soft heel of a foot, the hard place of a hand or a knee — with the knee-drag foot's.
void Armature::ikPinRowFootFree(IkSolveScratch& s, IkPinRowState& st) {
    IkRig& rig = s.rig;
    const int root = s.root;
    const int effector = s.effector;
    const std::vector<IkEffector>& pins = s.pins;
    JointSolver::Problem& problem = s.problem;
    std::size_t& kneePlaceRow = s.kneePlaceRow;
    std::vector<char>& footFreed = s.footFreed;
    const std::size_t p = st.p;
    const IkEffector& pin = *st.pin;
    const std::size_t node = st.node;
    const double weight = st.weight;
    const int ball = st.ball;
    const bool primaryKneeFoot = st.primaryKneeFoot;
    const bool kneeFoot = st.kneeFoot;
    JointPositionTask& task = st.task;
    float& flat = st.flat;
    bool& unrolling = st.unrolling;
    bool& toLying = st.toLying;
    double& footFree = st.footFree;

    // THE FEET COME UP AS SHE LIES FORWARD OFF HER KNEES. A standing foot behind a PLANTED KNEE
    // is no support once the hips have gone ahead of that knee (a pelvis drag from a kneel or
    // all fours toward the floor in front): the knee is, and a body lowered onto its belly
    // folds its shins up behind it. Held on the floor by the foot's rows, the shin lay along
    // the floor and the KNEE'S 155-degree limit stopped the thigh 25 degrees short of flat —
    // the hips 22-35cm up, whatever the cursor asked. The foot's rows fade with the hips'
    // travel AHEAD of its knee (kProneFootFreeFrom .. Full, figure-scaled); the floor's rows
    // keep it from sinking, and nothing else holds it down. Not under a limb's drag.
    // (... and NOT a LYING foot, 2026-09-26: the rule is a tucked foot's, whose shin must fold up
    // behind as the thigh lays forward — a lying foot's shin stays where it lies and the knee
    // OPENS as the hips go ahead of it, the legs straightening into a flat prone. Let go of
    // outright, the lying ankle's one hold — the soft heel row at its lying place — went in a
    // tick, the thigh's twist relaxed 9 degrees toward its reference and swung the lying leg up
    // and sideways: 140mm at a toe, and both legs pointing up in the prone. A/B: IK_JS_NO_KNEEL_FLAT.)
    if (!kneeFoot && !toLying && !rig.pinIsUser(p) && !rig.pinIsLive(p) && ball >= 0 && effector == root && m_jsProneShare > 0.0f) {
        for (std::size_t q = 0; q < pins.size(); ++q) {
            if (q == p || !rig.pinIsLive(q) || pins[q].node < 0) {
                continue;
            }
            bool above = false;
            for (int cur = m_bones[node].parent; cur >= 0 && cur != root; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
                above = above || cur == pins[q].node;
            }
            if (above) {
                // (Let go OUTRIGHT, not faded: a hard row given up through its weight does nothing
                // for nine tenths of the fade and goes in the last — the feet flipped 16cm in a
                // tick. Nothing pulls a resting foot up the tick its rows go; it rises as the
                // thigh comes forward and the knee opens, at the drag's pace.)
                footFree = 1.0;
                break;
            }
        }
    }
    task.weight *= 1.0 - footFree;
    if (footFree > 0.0) {
        footFreed[p] = 1; // (... and the floor's rows take over its height: see floorExempt)
    }
    if (unrolling) {
        // (A KNEELING FOOT LIES FLAT: the ankle rides its shin while the foot rolls back onto its
        // toes. After the handover the row is back in full, its target measured from the tucked
        // foot as it stands — see m_jsFlatRiseBase.)
        task.weight *= std::pow(10.0, -kKneelFlatRowDecades * static_cast<double>(flat));
    }
    st.heelTask = problem.positions.size(); // (the place row's index: its target is finished by the foot rows, ikPinRowFootModel)
    problem.positions.push_back(task);
    if (kneeFoot) {
        if (primaryKneeFoot) {
            kneePlaceRow = problem.positions.size(); // (the knee drag's lift fades THIS row: the primary's alone)
        }
        JointPositionTask place;
        place.bone = pin.node;
        place.target = glm::dvec3(m_jsPinTarget[node]);
        place.weight = weight;
        place.axisScale = glm::dvec3(1.0, 0.0, 1.0);
        problem.positions.push_back(place);
    }
}

/// A USER PIN's six-degree hold, and THE SEAT's rock: a pinned pelvis keeps its heading and its level and
/// pitches under a trunk drag.
void Armature::ikPinRowHold(IkSolveScratch& s, IkPinRowState& st) {
    IkRig& rig = s.rig;
    const int root = s.root;
    JointSolver::Problem& problem = s.problem;
    std::vector<char>& inSpine = s.inSpine;
    const std::size_t p = st.p;
    const IkEffector& pin = *st.pin;
    const double weight = st.weight;

    for (std::size_t k = 0; k < m_ikFlatNodes.size(); ++k) {
        // (A foot mid-STEP keeps its orientation hold: it swings pointing where it pointed.
        // Released for the swing, the leg found the thigh's TWIST the cheapest way to carry
        // a bent leg's foot sideways: 50-60 degrees of knee roll mid-stride.)
        if (m_ikFlatNodes[k] == pin.node && m_ikFlatOwner[k] == pin.node) {
            JointOrientationTask hold;
            hold.bone = pin.node;
            hold.target = glm::dmat3(m_ikFlatRot[k]);
            hold.weight = weight * kPinOrientScale * kPinOrientScale;
            // THE SEAT ROCKS: a pinned pelvis keeps its place, its heading and its level, and
            // PITCHES under a trunk drag (m_jsTrunkHinge: the root's pitch is an unknown there,
            // one more link of the spine's chain). Held in full — six degrees, as any user pin
            // is — a seated figure's chest leaned 15cm forward was the spine's alone to reach,
            // a 90-degree curl it rightly refused: 27mm short, trailing the cursor all the way.
            // (The pelvis itself or a trunk bone of the girdle; a pinned THIGH is a thigh that
            // rests on the seat, and stays as it is.)
            static const bool kNoSeatRock = std::getenv("IK_JS_NO_SEAT_ROCK") != nullptr; // A/B probe
            if (!kNoSeatRock && static_cast<int>(p) == rig.seatPin() && m_jsTrunkHinge > 1.0e-3f &&
                (pin.node == root || inSpine[static_cast<std::size_t>(pin.node)] || rig.isPelvisBone(pin.node))) {
                const glm::dvec3 lateral = glm::normalize(hold.target * glm::dvec3(1.0, 0.0, 0.0));
                hold.perAxis = true;
                hold.frame = frameSquareTo(lateral);
                hold.axisWeights = glm::dvec3(0.0, hold.weight, hold.weight); // pitch, heading, level
            }
            problem.orientations.push_back(hold);
            break;
        }
    }
}

} // namespace pose
