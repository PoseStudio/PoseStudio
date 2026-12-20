// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file realphases_detail.h
 * @brief What the files of the real-figure phases share: the RealPhases class (one object, its
 *        eighteen phase families defined across realphases_*.cpp), the leg-diagnostic gates
 *        every phase appends, and the measures several phases read off a RunResult.
 *
 * Private to tools/ikharness/realphases*.cpp — the rest of the harness sees realphases.h alone.
 * Everything here is inline or a class declaration, so each definition exists once.
 */

#ifndef IKHARNESS_REALPHASES_DETAIL_H
#define IKHARNESS_REALPHASES_DETAIL_H

#include "realphases.h"

#include "armature.h"
#include "balancecontroller.h"
#include "ikmath.h"
#include "ikrig.h"
#include "rigroles.h"
#include "report.h"
#include "simulator.h"

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <functional>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace ikharness {

/// THE WEIGHT over a standing foot: how far the centre of mass stands OUTSIDE that foot's footprint
/// — the hull of the ankle and every joint below it, in the floor plane, at the end of a run (mm;
/// 0 inside). A body on one leg stands over its foot (the weight shift in Armature::ikPostureModel);
/// the ankle alone is no measure of it, since a raised knee carries the weight forward over the
/// toes, still inside. 0 without the ankle.
inline double comOutsideFootMm(const RunResult& r, int ankle, const std::vector<pose::ArmatureBone>& bones) {
    if (ankle < 0 || static_cast<std::size_t>(ankle) >= r.endPos.size() || bones.size() != r.endPos.size()) {
        return 0.0;
    }
    std::vector<glm::vec2> points;
    for (std::size_t i = 0; i < bones.size(); ++i) {
        bool under = static_cast<int>(i) == ankle;
        for (int cur = bones[i].parent; cur >= 0 && !under; cur = bones[static_cast<std::size_t>(cur)].parent) {
            under = cur == ankle;
        }
        if (under) {
            points.emplace_back(r.endPos[i].x, r.endPos[i].z);
        }
    }
    const std::vector<glm::vec2> hull = pose::BalanceController::supportPolygon(points);
    if (hull.empty()) {
        return 0.0;
    }
    const glm::vec2 at(r.comEnd.x, r.comEnd.z);
    return static_cast<double>(glm::length(pose::BalanceController::closestBalancedPoint(hull, at, 0.0f) - at)) * 1000.0;
}

/// The joints whose tremble a hand drag's idle pass measures (Scenario::idleJoints), and a head drag's.
inline const std::vector<std::string> kIdleForHandDrag{"head", "rHand", "rFoot", "lFoot", "hip"};
inline const std::vector<std::string> kIdleForHeadDrag{"lHand", "rHand", "rFoot", "lFoot"};

// The leg diagnostics every real-figure phase reports under --verbose (see RunResult): the
// knees' fold-plane twist, their inward (valgus) offset, their tremble, and the planted feet's
// orientation — the measurements behind the "knees twist inward / feet mangled" complaints.
// Limits for the leg diagnostics a phase GATES (negative = an info row only). The trunk phases
// gate all three of twist / inward / foot rotation: before the knee-and-feet round every
// crouch, walk and chest lean ran the thigh twist to its 75° limit, knocked the knees 10-20cm
// inward and rotated the planted feet 45°, and the position-only gates never saw it.
struct LegGates {
    double twistDeg = -1.0;   // knee twist max
    double inwardMm = -1.0;   // knee inward max
    double footRotDeg = -1.0; // planted foot rotation at the end
    double trembleMm = -1.0;  // knee tremble
};

inline std::vector<Gate> legInfo(const RunResult& r, const LegGates& g) {
    const auto row = [](const char* name, double value, double limit) {
        return limit >= 0.0 ? gateMax(name, value, limit) : info(name, value);
    };
    return {row("knee twist max (deg)", r.kneeTwistMaxDeg, g.twistDeg),
            info("knee twist at end (deg)", r.kneeTwistEndDeg),
            row("knee inward max (mm)", r.kneeInwardMax * 1000.0, g.inwardMm),
            info("knee inward at end (mm)", r.kneeInwardEnd * 1000.0),
            info("knee splay at end, outboard of the socket (mm)", r.kneeSplayEnd * 1000.0),
            info("knee outboard of its foot at end (mm)", r.kneeOverFootEnd * 1000.0),
            row("knee tremble (mm)", r.kneeOscMax * 1000.0, g.trembleMm),
            info("knee worst step (mm)", r.kneeStepMax * 1000.0),
            info("planted foot rotation max (deg)", r.footRotMaxDeg),
            row("planted foot rotation at end (deg)", r.footRotEndDeg, g.footRotDeg),
            // (Where the head LOOKS, on every phase: nothing gated it until a rig threw its head
            // back to the sky under a head pull and every number was green.)
            info("gaze over the horizon at the end (deg)", r.gazeEndDeg),
            info("the head's sideways tilt at the end (deg)", r.headRollEndDeg),
            // (And how LOPSIDED the pose came out, on every phase: see RunResult::asymmetryStart.)
            // GATED, by construction, on every SYMMETRIC gesture that takes no step: a centre joint
            // dragged in the sagittal plane from a symmetric pose has a symmetric answer, and what
            // the pose gains instead is one degree of freedom standing in for a dearer one - legs
            // folded over to one side, a corkscrewed spine - which a side view cannot show.)
            info("left/right asymmetry at the start (mm)", r.asymmetryStart * 1000.0),
            row("left/right asymmetry gained (mm)", (r.asymmetryEnd - r.asymmetryStart) * 1000.0,
                r.symmetricGesture && r.stepsTaken == 0 ? r.asymmetryGateMm : -1.0)};
}

// The trunk-phase limits: crouches (feet planted under the hips) and leans/walks (a lean rolls
// the knee a few centimetres; a walk's landing foot re-flattens within a tick or two).
constexpr LegGates kCrouchLegs{10.0, 30.0, 8.0, -1.0};
// (The thigh's twist channel while a leg swings out to a step: a hip that is abducted AND flexed needs
// real rotation to keep the foot's heading — 14° mid-step on the stepping chest drag, 1-6° elsewhere.)
constexpr LegGates kLeanLegs{16.0, 40.0, 8.0, -1.0};
constexpr LegGates kHandLegs{5.0, 20.0, 5.0, -1.0}; // a hand drag never moves the legs

// --- What several phases measured with a lambda of their own, once ---
/// A joint's displacement from the measured drag's start to its end (mm; 0 for a missing bone).
inline double movedMm(const RunResult& r, int bone) {
    return bone >= 0 ? static_cast<double>(glm::length(r.endPos[static_cast<std::size_t>(bone)] -
                                                       r.startPos[static_cast<std::size_t>(bone)])) * 1000.0
                     : 0.0;
}
/// How far a joint ROSE from the measured drag's start to its end (mm; 0 for a missing bone).
inline double roseMm(const RunResult& r, int bone) {
    return bone >= 0 ? static_cast<double>(r.endPos[static_cast<std::size_t>(bone)].y -
                                           r.startPos[static_cast<std::size_t>(bone)].y) * 1000.0
                     : 0.0;
}
/// The worst single-tick joint move through one segment of the path (mm; 0 without it): segment 0
/// is the move of a pullPath, segment 1 its hold.
inline double jumpMm(const RunResult& r, std::size_t phase = 0) {
    return r.phases.size() > phase ? r.phases[phase].maxJump * 1000.0 : 0.0;
}
/// ... and through the move AND the hold of a pullPath (mm).
inline double dragJumpMm(const RunResult& r) {
    return std::max(r.phases.empty() ? 0.0 : r.phases[0].maxJump, r.phases.size() > 1 ? r.phases[1].maxJump : 0.0) * 1000.0;
}
/// The solver's work through one segment of the path (PhaseStats::workSum / workMax: passes and
/// trials a tick, every descent's — the same on every machine): the mean, and the worst tick's.
inline double workMean(const RunResult& r, std::size_t phase) { return r.phases.size() > phase ? r.phases[phase].workMean() : 0.0; }
inline double workWorst(const RunResult& r, std::size_t phase) {
    return r.phases.size() > phase ? static_cast<double>(r.phases[phase].workMax) : 0.0;
}
/// At a segment's end: for how many ticks running no joint has moved (PhaseStats::quietRun), and
/// for how many the solver has done nothing at all (idleRun: the drag at rest).
inline double quietTicks(const RunResult& r, std::size_t phase) {
    return r.phases.size() > phase ? static_cast<double>(r.phases[phase].quietRun) : 0.0;
}
inline double idleTicks(const RunResult& r, std::size_t phase) {
    return r.phases.size() > phase ? static_cast<double>(r.phases[phase].idleRun) : 0.0;
}
/// How far the grabbed point travelled from the press to the end of the drag (mm).
inline double grabTravelMm(const RunResult& r) { return static_cast<double>(glm::length(r.grabEnd - r.grabStart)) * 1000.0; }
/// The grabbed joint's reversal overlap through the second segment, the hold (mm).
inline double holdOscMm(const RunResult& r) { return r.phases.size() > 1 ? r.phases[1].effOsc * 1000.0 : 0.0; }
/// How much LOPSIDED the pose came out (mm): RunResult::asymmetryStart.
inline double asymmetryGainedMm(const RunResult& r) { return (r.asymmetryEnd - r.asymmetryStart) * 1000.0; }
/// A bone's first Euler channel at the end (degrees; 0 for a missing bone).
inline double endPitchDeg(const RunResult& r, int bone) {
    return bone >= 0 && static_cast<std::size_t>(bone) < r.endEuler.size() ? static_cast<double>(r.endEuler[static_cast<std::size_t>(bone)].x) : 0.0;
}
/// ... and what that channel GAINED over the measured drag (degrees; 0 for a missing bone): a pitch.
inline double pitchGainedDeg(const RunResult& r, int bone) {
    const std::size_t at = static_cast<std::size_t>(bone);
    return bone >= 0 && at < r.endEuler.size() ? static_cast<double>(r.endEuler[at].x - r.startEuler[at].x) : 0.0;
}
/// A bone's LARGEST Euler channel at the end, as an angle (degrees; 0 for a missing bone): how far
/// a hinge is bent, whichever channel its fold is on.
inline double endBendDeg(const RunResult& r, int bone) {
    double most = 0.0;
    for (int a = 0; bone >= 0 && a < 3; ++a) {
        most = std::max(most, static_cast<double>(std::abs(r.endEuler[static_cast<std::size_t>(bone)][a])));
    }
    return most;
}

/// THE REAL-FIGURE PHASES as one object: what every phase shared as a local of the one function
/// they used to live in — the report, the rig, the T-pose rest pre-pose, a rest-pose probe
/// armature, the floor scenarios' sizing — and the helpers they call. Each phase FAMILY is a
/// member function holding its `if (wants("..."))` blocks exactly as they were written,
/// run in runAll()'s order; the families are defined in realphases_basic.cpp, _arm.cpp, _floor.cpp,
/// _legs.cpp and _trunk.cpp, the rest of the class in realphases.cpp. A phase reads the members by the names the function's
/// locals had (report, bones, v, restPose, run, runIdle, limitBoundEnd, phaseLegs, indexOf, the
/// sizing values), so its text is the text that set its gates.
class RealPhases {
public:
    /// Cheap: nothing is built until a phase is wanted (wants).
    RealPhases(Report& report, const std::vector<pose::ArmatureBone>& bones);
    /// Every family in order; each phase block asks wants("<its key>") and runs if it is.
    void runAll();

private:
    Report&                                report;
    const std::vector<pose::ArmatureBone>& bones;
    const bool                             v; ///< --verbose
    /// REST-POSE normalization: the older generations rest in a T-POSE (arms horizontal, the
    /// hand above the shoulder), and every scenario here is a gesture from the base rig's A-pose
    /// (arms hanging) — "+60cm up" from a horizontal arm is beyond any reach, and "+25cm out"
    /// from one is a full-body strain. Such a rig gets its arms lowered by a shoulder pre-pose
    /// before every scenario, so the phases measure the same gestures on every generation.
    std::vector<std::pair<std::string, glm::vec3>> restPose;
    /// The rig at REST (never posed): bone indices by canonical name (indexOf), rest positions
    /// (boneWorldPosition), the parents. A phase that poses a probe of its own calls it `posedProbe`.
    pose::Armature probe;
    /// The figure as every scenario STARTS: the bind with the rest pre-pose (restPose) applied —
    /// where a phase reads the positions its gesture is sized from. Built by findRestPose, with
    /// neither the body mesh nor a rig (positions and names are all that is read off it), and
    /// never posed further: a phase that needs to pose a probe builds its own.
    pose::Armature restPosed;
    /// What went wrong since the last phase was reported, as the rows to print: the scenarios that
    /// FAILED TO RUN (run() records "run failed: <error>") and the bones a measure could not do
    /// without (need(): "bone not found: <name>"). The next phase reported - by
    /// phaseLegs, reportPhase or skipPhase - is the one they belong to: it FAILS, and they are
    /// forgotten (reportFailure).
    mutable std::vector<std::string> failures;

    // --- The floor scenarios' sizing (sizeFloorScenarios) ---
    const std::vector<std::pair<std::string, glm::vec3>> kAllFoursPose{
        {"hip", glm::vec3(45.0f, 0.0f, 0.0f)},          {"lThigh", glm::vec3(-45.0f, 0.0f, 0.0f)},
        {"rThigh", glm::vec3(-45.0f, 0.0f, 0.0f)},      {"abdomenLower", glm::vec3(20.0f, 0.0f, 0.0f)},
        {"chest", glm::vec3(20.0f, 0.0f, 0.0f)},        {"lShldr", glm::vec3(0.0f, -90.0f, 0.0f)},
        {"rShldr", glm::vec3(0.0f, 90.0f, 0.0f)}};
    float allFoursDrop = 0.0f; // hip descent that plants the hands, 0 = not on this rig
    float sitDrop = 0.0f;      // hip descent to 15cm above the floor (a sit on the floor)
    float kneelDrop = 0.0f;    // hip descent the kneel DRAGS to (past the kneeling height)
    float kneelNatural = 0.0f; // hip descent to the kneeling height itself (a vertical thigh)
    float kneeClearance = 0.015f; // the knee joint's floor clearance on this rig, kneeling
    float seatClearance = 0.015f; // ... and the hip joint's, sitting
    float chestBackClearance = 0.10f; // ... and the upper chest's, lying on her back
    float kneelForward = 0.0f; // hip travel forward that puts the knees under the hips

    // --- The helpers every phase calls ---
    /// A scenario run on the rig, the rest pre-pose prepended (runScenario). A run that fails — a
    /// bone this rig lacks, a drag that would not begin — is recorded: its phase fails (phaseLegs).
    RunResult   run(Scenario sc) const;
    /// The idle-joint tremble pass of the same scenario (runIdleMetrics).
    IdleMetrics runIdle(Scenario sc) const;
    /// Whether a limited channel of @p canonical (any with real range) ended within 5 deg of a
    /// limit: a limb that cannot serve a gesture leans on the trunk instead, and the gates
    /// that assume the limb served it turn informational.
    bool limitBoundEnd(const RunResult& r, const char* canonical) const;
    /// A phase report with the leg diagnostics appended (info rows: verbose only). A phase whose
    /// run @p r — or any other run since the last report — failed is reported as FAILED, with the
    /// run's error for its one gate: its measures are all zeros, and gates on zeros say nothing.
    void phaseLegs(const std::string& name, std::vector<Gate> gates, const RunResult& r,
                   const LegGates& lg = LegGates{});
    /// A phase reported without leg diagnostics (report.phase) — FAILED instead, like phaseLegs,
    /// when a scenario failed to run since the last report.
    void reportPhase(const std::string& name, const std::vector<Gate>& gates);
    /// A phase that cannot run on this rig (report.skip) — FAILED instead when a scenario failed
    /// to run since the last report: the failure is often WHY there is nothing to measure (a
    /// failed run hands back zeros), and left behind it was charged to the next phase.
    void skipPhase(const std::string& name, const char* why);
    /// If anything failed since the last report: reports @p name as FAILED with the first failure
    /// for its one gate, forgets them all, and returns true.
    bool reportFailure(const std::string& name);
    /// The angle (degrees) between straight DOWN and the direction from bone @p from to bone
    /// @p to (canonical names) at the end of @p r; -1 without them (and the phase fails: need()).
    double fromDownDeg(const RunResult& r, const char* from, const char* to) const;
    /// The bone the phases call @p canonical on this rig, or -1 (resolveBone on the rest probe).
    int  indexOf(const char* canonical) const { return resolveBone(probe, canonical); }
    /// indexOf for a bone a MEASURE cannot do without: a miss is recorded as a failure of the
    /// phase being measured ("bone not found: <name>", reportFailure). A measure that hands back
    /// its "nothing" value for a missing bone - 0, or -1 under a gateMax - passes its gate on any
    /// rig that lacks the bone, and a gate that cannot fire says nothing.
    int  need(const char* canonical) const;
    /// Whether the phase block keyed @p key is to run (Report::wants) - and, the first time one
    /// is, what the phases share is MADE: the rest probe with its rig, the rest pre-pose
    /// (findRestPose), and from the floor families on the floor scenarios' sizing. A run that
    /// selects no real phase (`--only "[unit]"`, `--list`) builds none of it.
    bool wants(const char* key);
    /// Whether the block of phases keyed @p key runs: wanted (wants) and its scenario
    /// could be SIZED on this rig (@p size, one of the floor sizing values below, is positive - a
    /// reference, read once wants() has had the sizing made). A wanted block that cannot be
    /// sized says so with ONE [SKIP] row: it used to print nothing, and the run's phase count was
    /// simply lower.
    bool wantsSized(const char* key, const float& size, const char* why);
    /// @p node is @p ancestor or hangs below it.
    bool under(int node, int ancestor) const;
    /// THE PELVIS BONE - the girdle joint both legs hang from, what a click on the hips finds -
    /// or -1. By structure, since the generations name it differently: the hips' child over BOTH
    /// feet. Over one leg alone that child is a THIGH: a game-engine rig hangs its thighs straight
    /// off the hips and keeps the pelvis bone as a leaf beside them, and there the rig standard's
    /// Pelvis role answers ("pelvis" through the alias layer). The one rule for every phase.
    int  findPelvisBone() const;

    void findRestPose();
    void sizeFloorScenarios();
    bool prepared = false;       ///< the probe and the rest pre-pose are made (wants)
    bool floorSizingDue = false; ///< runAll has reached the families that read the floor sizing
    bool floorSized = false;     ///< ... and sizeFloorScenarios has run
    // --- The families, in the order runAll runs them (each line: the --only keys of its phases) ---
    void rigPhases();             ///< rig-roles
    void handPhases();            ///< bench, gentle, depth
    void utilityPhases();         ///< utilities, transform-dials
    void armPhases();             ///< arm-raise, tiptoe, arm-swing, group, group-release, scoped, hand-lay, girdle
    void liftPhases();            ///< suspension, suspend-lower, walk-lift-land, hips-liftoff, head-liftoff, hang-feet, lift-after-steps
    void crouchPhases();          ///< crouch-push, stand-up, hip-crouch
    void contactPhases();         ///< hands-plant, hands-rise, kneel
    void kneelPhases();           ///< kneel-allfours, allfours-up, prone, kneel-heels, kneel-limb, repeat, lunge, kneel-stand, kneel-foot-up, sit-stand
    void collisionPhases();       ///< arm-across, leg-across, legs-cross, arm-vs-arm, shin-across, fk-collide
    void skinPhases();            ///< skin-collide
    void tiedPhases();            ///< tied-both, hold-rest
    void touchPhases();           ///< arm-touch, breast-press
    void matrixPhases();          ///< touch-matrix
    void sitPhases();             ///< sit, floor-seat
    void stancePhases();          ///< deep-crouch, hover-heal, strained-release, foot-lift, foot-place
    void limbDragPhases();        ///< knee-drag, elbow-drag
    void pelvisPhases();          ///< hip-sway, hip-hinge, girdle-grab, hip-back-walk, walk, chest-step
    void trunkPhases();           ///< reach-down, lifted-foot, limb-grab, crouch-lean, posed-start, seated, trunk-bow, trunk-bow-up, head-right, trunk-follow
    void pinPhases();             ///< pin-hand-drag, pin-hand-crouch, pin-foot-chest, tremble-slow, tremble-med
    void grabPhases();            ///< eye-grab, pectoral-grab, digit
    void softBodyPhases();        ///< fold-weights, thigh-field
    void tailPhases();            ///< head-straighten, child, landing, hold-still
};

} // namespace ikharness

#endif // IKHARNESS_REALPHASES_DETAIL_H
