// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file scenariorun.h
 * @brief ScenarioRun: one Scenario run to completion on the real Armature and measured — what
 *        runScenario (simulator.h) is. Included by the simulator's own files only; the phases
 *        call runScenario.
 *
 * The run is the viewport's own sequence, in the viewport's order (run() reads top to bottom):
 *
 *   the pose the drag starts from    pre-pose, hover, user pins, the prelude drags
 *   the press                        selection, grab point, group, beginIkDrag
 *   one tick, until the path ends    the scripted cursor -> IkCursorFilter -> ONE dragIkTo,
 *                                    then the tick's measurements
 *   mouse-up                         the settle (settleIkTick until it says it is done)
 *   the end                          endIkDrag, and what is read off the final pose
 *
 * Everything between those Armature calls is a const read of the pose. Until 2026-12-01 this was
 * one 970-line function, its measurements lambdas over some forty locals; the members below are
 * those locals under the names they had, and each method is a piece of that function, verbatim.
 *
 * WHAT A CHANGE HERE MUST NOT MOVE (the harness's output is compared byte for byte):
 *  - the sequence of calls INTO the Armature — which ones, in which order, and what is read
 *    before and after beginIkDrag (a press can move the pose) and before and after endIkDrag;
 *  - the order of every floating-point accumulation: each max / min chain's operands and loop
 *    order, the sums in tick order, the float -> double conversions where they stand;
 *  - the cursor noise line (advanceCursor): one expression, as written.
 */

#ifndef IKHARNESS_SCENARIORUN_H
#define IKHARNESS_SCENARIORUN_H

#include "simulator.h"

#include "armature.h"
#include "cursorfilter.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <random>
#include <vector>

namespace pose {
class IkRig;
}

namespace ikharness {

class ScenarioRun {
public:
    /// Builds the armature from @p baseBones (scaled by sc.scale), fits its rig to the body mesh
    /// sample (applyBodyMesh) and sizes the result; nothing is posed yet.
    ScenarioRun(const std::vector<pose::ArmatureBone>& baseBones, const Scenario& sc, bool verbose);
    /// Runs the scenario and returns every measurement (RunResult::ok false, with an error, for a
    /// bone the rig lacks or a drag that would not begin). Call once.
    RunResult run();

private:
    /// One leg, for the leg diagnostics (RunResult::kneeTwistMaxDeg and its neighbours): its hip
    /// socket, its thigh twist bone (whose one free channel — the widest authored range — is the
    /// leg's twist about its own length), its knee and its ankle; and the knee's running tremble.
    struct Leg {
        int       socket = -1, twist = -1, knee = -1, ankle = -1, twistAxis = 1;
        float     twistStart = 0.0f;
        glm::vec3 prevKnee{0.0f}, prevKneeStep{0.0f};
        double    osc = 0.0;
    };

    // --- Before the measured drag (each `bool` is false, with r.error set, when the run cannot go on)
    /// The scenario's FK pre-pose, in list order.
    bool applyPrePose();
    /// Scenario::hover: the figure lifted by the hips' pose translation.
    void applyHover();
    /// Pins the scenario's user pins (select + toggle, as P does).
    bool applyUserPins();
    /// Where every joint sits before the preludes (Scenario::toRest).
    void captureRest();
    /// The drags made and released before the measured one (Scenario::before), each through a
    /// fresh cursor filter and settled; nothing of them is measured.
    bool runPreludes();
    /// The selection, the grab point (a share of the segment, an offset, a face bone's place) and
    /// the group.
    bool takeGrab();
    /// What is read BEFORE the press (the grab point, r.startEuler), the press itself, and what
    /// is read right after it (the rig, the standing contacts, r.startPos, the path).
    bool beginDrag();
    /// The state every tick is measured against: the channels and contacts after the press, the
    /// user pins, the named joints, the bind heights, the body nodes, the legs.
    void captureDragStart();
    /// The left/right asymmetry at the start, the rig's own at rest, and whether the scenario is
    /// a symmetric problem (RunResult::symmetricGesture).
    void noteSymmetry();
    /// The two legs (Leg), found by canonical names.
    void findLegs();
    /// The cursor filter seeded at the grab point, and the previous-tick state.
    void seedTickState();

    // --- One tick of the measured drag
    /// Advances the cursor, solves once, measures; false once the path has ended (mouse-up).
    bool dragTick();
    /// The scripted cursor at this tick (raw), cursor noise included; @p seg is the path segment
    /// the tick belongs to. False past the last waypoint.
    bool advanceCursor(std::size_t& seg);
    /// The grabbed point against the cursor the app can serve: lag, its motion profile, its tremble.
    void measureEffector(PhaseStats& ph, const glm::vec3& eff);
    /// Every joint's step: the worst jump, the head's, the lowest joint, the floor rule.
    void measureJoints(PhaseStats& ph, const glm::vec3& eff);
    /// IK_HARNESS_POSE_TRACE: the pose at a tick a joint jumped.
    void dumpJump(double tickJump, std::size_t tickJumpJoint, const glm::vec3& eff);
    /// The standing contacts: drift, lowest point, heel rise.
    void measureContacts();
    /// Body-volume penetration of the solved joints and of the hands' riders (and the per-tick
    /// asymmetry and volume traces, which print here).
    void measureVolumes();
    void traceAsymmetry() const; ///< IK_HARNESS_ASYMMETRY_TRACE=2
    /// The user pins: distance from the pin's place, rotation off the pin's.
    void measureUserPins();
    /// The rig's pins: suspension, steps, the live contacts (count, slide, lift-offs).
    void measurePins();
    void traceArm() const;                       ///< IK_HARNESS_ARM_TRACE
    void traceTrunk(const glm::vec3& eff) const; ///< IK_HARNESS_TRUNK_TRACE
    /// The legs: twist, inward offset, the knees' step and tremble.
    void measureLegs();
    void traceLeg(const Leg& leg, const glm::vec3& knee) const; ///< IK_HARNESS_LEG_TRACE (+ _EULER_TICKS)

    // --- Mouse-up, the settle, the end
    /// What is read at mouse-up: the knees' tremble, the grab, the pins, the pose, the resting miss.
    void atMouseUp();
    /// The release settle: settleIkTick until it reports nothing left (guarded), measured per tick.
    void runSettle();
    /// What is read off the settled pose BEFORE endIkDrag: the hold's drift, the channels, the
    /// gaze, the asymmetry, the legs' end values, the feet's rotation.
    void measureEnd();
    void traceEulers() const; ///< IK_HARNESS_EULER_TRACE
    /// What is read AFTER endIkDrag: positions, palms, the centre of mass, the volumes at the
    /// end, and the displacements of the named joints.
    void assembleResult();
    /// --verbose: the per-segment motion profile and the settle line.
    void printProfile() const;

    // --- The measurements (each reads the armature's current pose)
    /// A joint's position is NaN or infinite: the run has FAILED (r.error says where; the first
    /// time only). Every running maximum drops a NaN silently - std::max(a, nan) is a - so a solve
    /// that blew up would otherwise hand back measurements that look fine.
    void notePoseBroke(std::size_t bone);
    /// The elevation over the horizon (degrees) of the head's @p local axis; -999 without a head.
    double headAxisElevation(const glm::vec3& local) const;
    /// Bone @p i's distance (m) from its left/right twin reflected across the hips' plane
    /// (mirrorAsymmetry), in the run's own armature.
    double asymmetryOf(std::size_t i) const;
    /// The worst asymmetryOf over the bones below the hips.
    double asymmetryNow() const;
    /// The lower hand's world height (1e9 without hands).
    double handsNow() const;
    /// From @p socket toward the OTHER leg's socket (zero with one leg).
    glm::vec3 towardOtherSocket(const Leg& leg, const glm::vec3& socket) const;
    /// The leg's twist about its own length, away from the drag's start (degrees; 0 without a twist bone).
    double kneeTwist(const Leg& leg) const;
    /// The knee's offset from its socket-to-ankle line TOWARD the midline (m; valgus).
    double kneeInward(const Leg& leg) const;
    /// The knee's OUTBOARD offset from its socket along the socket-to-socket line (m; the splay).
    double kneeSplay(const Leg& leg) const;
    /// The knee's position OUTBOARD of its own foot along the socket-to-socket line (m).
    double kneeOverFoot(const Leg& leg) const;
    /// The cursor the app can SERVE: @p cursor pushed out of the body volumes as the Armature
    /// clamps its drag goal.
    glm::vec3 servable(const glm::vec3& cursor) const;
    /// The deepest solved joint inside a body volume now (m); notes volumeWorstNode / -Volume.
    double volumeDepth();
    /// The same for the hands' riders (RunResult::riderPenetrationMax); notes riderWorstNode.
    double riderDepth();
    /// The skin shell's measure of the pose as it stands, into r.skinPenetrationMax (and its pair and tick).
    void measureSkin(int atTick);
    /// The worst world-rotation deviation (degrees) of a standing contact from its drag-start rotation.
    double footRotNow() const;

    // --- The inputs
    const std::vector<pose::ArmatureBone>& baseBones;
    const Scenario&                        sc;
    const bool                             verbose;

    /// Scenario::softBreasts: the soft body's breasts on from before the armature is built (its
    /// mesh sets the breasts up) to the run's end.
    struct SoftBreasts {
        explicit SoftBreasts(bool want);
        ~SoftBreasts();
        SoftBreasts(const SoftBreasts&) = delete;
        SoftBreasts& operator=(const SoftBreasts&) = delete;
        bool  on = false;
        bool  wasEnabled = true, wasMotion = false;
        float wasStrength = 1.0f, wasBounce = 1.0f;
    };
    const SoftBreasts                      softBreasts;

    // --- The figure
    RunResult                              r;
    pose::Armature                         arm;
    const std::vector<pose::ArmatureBone>  scaled; ///< (declared before `bones`, which may refer to it)
    const std::vector<pose::ArmatureBone>& bones;  ///< the list the armature is built from
    std::size_t                            n = 0;  ///< arm.boneCount()
    const pose::IkRig*                     rig = nullptr; ///< the armature's rig, from the measured drag's press on

    // --- Before the measured drag
    std::vector<glm::vec3> restPos;              ///< every joint before the preludes (Scenario::toRest)
    glm::vec3              grabPointStart{0.0f}; ///< the grabbed point BEFORE the press

    // --- The measured drag's start (constant once it has begun)
    std::vector<Waypoint>  path;            ///< sc.path, its offsets replaced under Scenario::toRest
    /// Every channel AFTER the press. Not r.startEuler, which is read BEFORE it: a press can move
    /// the pose (a hovering figure's set-down), so the two are different poses on purpose.
    std::vector<glm::vec3> startEuler;
    std::vector<glm::vec3> contactStart;    ///< the standing contacts' positions ...
    std::vector<glm::mat3> contactStartRot; ///< ... and rotations (r.contactPins' order)
    std::vector<int>       userPinIdx;      ///< the user pins (sc.userPins' order): bone,
    std::vector<glm::vec3> userPinPos;      ///< position
    std::vector<glm::mat3> userPinRot;      ///< and rotation at the press
    std::vector<std::pair<int, int>> joinedIdx; ///< the joined pins (sc.joined's order): the two bones,
    std::vector<int>       joinedPin;       ///< the Armature's pin where the scenario moved its PIN POINTS (else -1: the joints are the points),
    std::vector<float>     joinedDist;      ///< and how far apart the two points stood at the press
    float joinedDistanceNow(std::size_t k) const; ///< pair k's two points as the pose has them
    void measureJoinedPins();               ///< r.joinedDevMax, from the pose as it stands
    int                    hip = -1, head = -1, chest = -1;
    std::vector<int>       feet, hands;
    /// Every joint's bind height, summed root -> child. (r.contactBindMinY sums the same chain
    /// child -> root: the two are not bit-equal, and each stays as it is.)
    std::vector<float>     bindY;
    std::vector<char>      bodyNode;  ///< below the rig root: the floor rule applies
    std::vector<char>      belowHips; ///< below the hips: the left/right asymmetry is measured
    double                 asymmetryRest = 0.0; ///< what the rig itself is lopsided by at its bind (restAsymmetry; m)
    std::vector<Leg>       legs;

    // --- Running, per tick
    pose::IkCursorFilter                  filter;
    std::mt19937                          rng{12345u};
    std::uniform_real_distribution<float> noise{-1.0f, 1.0f};
    std::vector<glm::vec3>                prev;     ///< every joint at the last tick
    std::vector<glm::vec3>                prevPrev; ///< ... and the tick before (the pose trace's step column)
    glm::vec3                             prevEff{0.0f}, prevEffStep{0.0f}, prevCursor{0.0f}, raw{0.0f};
    double                                prevEffSpeed = 0.0, prevCursorSpeed = 0.0;
    int                                   tick = 0;
    int                                   livePrev = -1; ///< live contacts at the previous tick: lift-offs are counted from drops
    glm::vec3                             stanceBookStart{0.0f};  ///< the rig's reference root less its stance shift at the drag's first tick ...
    bool                                  haveStanceBookStart = false; ///< ... once that tick has been read (RunResult::stanceBookErrMax)
    int                                   volumeWorstNode = -1, volumeWorstVolume = -1, riderWorstNode = -1;
};

} // namespace ikharness

#endif // IKHARNESS_SCENARIORUN_H
