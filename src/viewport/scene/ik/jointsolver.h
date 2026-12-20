// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file jointsolver.h
 * @brief Whole-body JOINT-SPACE inverse kinematics: the pose is solved directly in the engine's
 *        own representation — the per-joint Euler channels plus the solve root's translation —
 *        as one regularized nonlinear least-squares problem, converged every tick.
 *
 * Why it exists. The position-space solver it replaced (a multi-chain FABRIK, deleted on
 * 2026-09-18) placed joint POSITIONS, and the Armature then had to turn those back into Euler
 * channels (the rotation extraction), where the authored limits, the unwitnessed twist and the
 * capped fits all left residuals; because that loop was iterative, redundant and ill-posed, its
 * per-tick output was kept calm by DAMPING (under-relaxation, movement caps, a settle-freeze, a
 * cursor filter), and damping is lag. The two complaints — tremble and lag — were the two ends
 * of that one trade-off.
 *
 * Here there is no trade-off to make, because the problem is WELL-POSED:
 *
 *   minimize   sum_tasks  w_t * |task_t(theta)|^2          (the cursor, the pins, balance)
 *            + sum_dofs   s_i * (theta_i - reference_i)^2   (the posture term)
 *   subject to the authored per-channel limits (a box).
 *
 * The posture term — every channel pulled toward the drag-start pose with a per-channel
 * stiffness — makes the minimizer UNIQUE, so the pose is a (locally) continuous FUNCTION of the
 * targets: a still cursor gives the same pose every tick (nothing to tremble, no freeze to
 * need), a cursor that returns brings the body back, and pixel noise passes through about 1:1
 * instead of being amplified by an iteration that never settles. And since each tick is solved
 * to convergence from the previous tick's pose (a warm start a few Gauss-Newton steps away),
 * the result is applied in FULL: no relaxation, no caps, no lag. The limits are exact because
 * the unknowns ARE the limited channels; there is no extraction.
 *
 * Method: Levenberg-Marquardt on the weighted residuals with an analytic Jacobian (a channel's
 * world axis crossed with the lever to the task point), solved in the DUAL form — the posture
 * term is diagonal and positive, so each step costs one (rows x rows) Cholesky, a few dozen
 * rows, not a (dofs x dofs) one — with the box handled as an active set (a channel at its limit
 * whose step points outward is frozen for that step) and a projected, cost-checked step. The
 * effector row is HUBER-weighted: past a few centimetres of miss its pull stops growing, so an
 * unreachable cursor stretches the body as far as it goes without buying pin slip or posture
 * distortion in proportion to the cursor's distance.
 *
 * All math in double (hard rows weigh 1e7 against posture terms of order one). Qt-free
 * (std + GLM).
 */

#ifndef JOINTSOLVER_H
#define JOINTSOLVER_H

#include "balancecontroller.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace pose {

/// One bone of the solver's skeleton: exactly the data the Armature composes a pose from
/// (poseLocal = T(bindOffset + translation) * orient * R(euler, order) * orient^-1).
struct JointSolverBone {
    int         parent = -1;            ///< Parents precede children.
    glm::dvec3  bindOffset{0.0};        ///< The rest transform's translation (parent frame).
    glm::dmat3  orient{1.0};            ///< The oriented rotation frame (columns).
    std::string rotationOrder = "XYZ";
    glm::dvec3  minDeg{0.0};            ///< Authored per-channel limits (degrees) ...
    glm::dvec3  maxDeg{0.0};
    glm::bvec3  limited{false, false, false}; ///< ... and which channels carry them.
};

/// One unknown: an Euler channel of a bone (axis 0-2, the pose's degrees) or a component of a
/// bone's pose translation (axis 3-5 = x/y/z, metres, parent frame).
struct JointSolverDof {
    int    bone = -1;
    int    axis = 0;
    double stiffness = 1.0;  ///< Posture cost per rad^2 (per m^2 for a translation).
    double reference = 0.0;  ///< Posture reference (degrees / metres): the drag-start value.
    /// Bounds TIGHTER than the bone's authored limits (degrees; the defaults leave them).
    double minDeg = -1.0e30;
    double maxDeg = 1.0e30;
    /// A FOLD channel (a knee's or an elbow's flexion): +1 / -1 = the sign of flexion, 0 = not
    /// one. A straight limb is a singular configuration — to first order neither way of bending
    /// it brings its end closer, so the linear model picks a side by noise, and the wrong side
    /// (hyperextension) is a dead end a few degrees deep. The caller bounds such a channel at
    /// straight (minDeg / maxDeg); when a solve ends with such a channel within a few degrees
    /// of straight and a task still unmet, the solver retries from a few degrees of flexion and
    /// keeps whichever pose costs less.
    int    foldSign = 0;
    /// False: bounded at straight like any fold channel, but never KICKED by the retry. The arm of
    /// a hand that has just come down on the floor stands near straight by right - the hand is
    /// rolling onto its palm under a shoulder still on its way down - and kicked there the pose
    /// hopped basins: 17cm at the brow in the tick a figure's hands landed.
    bool   foldRetry = true;
};

/// A point rigidly attached to @p bone (its joint, or @p offset from it in the bone's frame)
/// held at @p target.
struct JointPositionTask {
    int        bone = -1;
    glm::dvec3 offset{0.0};
    glm::dvec3 target{0.0};
    double     weight = 1.0;   ///< Per m^2.
    double     huber = 0.0;    ///< > 0: the row's pull saturates past this miss (metres).
    /// Per world axis multiplier on the miss (0 = that axis is not held): a UNILATERAL contact
    /// holds its place on the floor (x, z) and leaves the height to the floor's one-sided row.
    glm::dvec3 axisScale{1.0};
    /// THE TARGET RIDES A BONE (rideBone >= 0, by rideShare 0..1): the target is a place ON THE
    /// BODY — a hand's target put on the head's own skin — and goes with that bone as the pose
    /// changes: where the bone carries the point @p target stood at when the solve began, by the
    /// share. A row that ignored it credits a lean of the trunk — which carries the hand AND the
    /// head it lies on — with bringing the hand nearer its place (the plane rows' own lesson:
    /// JointPlaneTask::refBone): for one step the lean does, the target is then read off the
    /// moved head, and the body walks itself over a tick at a time.
    int    rideBone = -1;
    double rideShare = 0.0;
};

/// @p bone's world rotation held at @p target — uniformly, or with a weight PER AXIS of a world
/// frame (a planted sole: hard in yaw, softer in roll, nearly free in pitch about the ball of
/// the foot — a heel lift).
struct JointOrientationTask {
    int        bone = -1;
    glm::dmat3 target{1.0};
    double     weight = 1.0;          ///< Per rad^2 (the uniform hold).
    bool       perAxis = false;       ///< Use @p frame / @p axisWeights instead of @p weight.
    glm::dmat3 frame{1.0};            ///< Orthonormal world axes (columns) ...
    glm::dvec3 axisWeights{1.0};      ///< ... and the hold's weight about each, per rad^2.
    /// THE HOLD RIDES A BONE (rideBone >= 0, by rideShare 0..1): the target is an orientation
    /// AGAINST THE BODY — a palm laid flat on the head's skin — and it, and the frame its weights
    /// are given in, turn with that bone as the pose changes (by the turn the bone has made since
    /// the solve began, taken by the share). The position rows' lesson (JointPositionTask::
    /// rideBone) for a rotation: a row that ignored it credits a tilt of the trunk — which turns
    /// the hand AND the head it lies on — with turning the palm onto its lie.
    int    rideBone = -1;
    double rideShare = 0.0;
};

/// A ONE-SIDED row: the point on @p bone (its joint + @p offset in the bone's frame) must not
/// sit behind the plane through @p planePoint with outward @p normal — the floor, a body
/// volume's tangent plane. Costs only while violated (a C1 penalty, so the pose stays a
/// continuous function of the targets as the row engages). The plane is fixed in the world, or
/// RIDES @p refBone (its point and normal then given in that bone's frame): a body volume
/// moves with the body, and a row that ignored it would credit a spine rotation — which
/// carries the arm AND the chest it is inside — with resolving the penetration.
struct JointPlaneTask {
    int        bone = -1;
    glm::dvec3 offset{0.0};
    int        refBone = -1;
    glm::dvec3 planePoint{0.0};
    glm::dvec3 normal{0.0, 1.0, 0.0};
    double     weight = 1.0;   ///< Per m^2.
    /// A COMPLIANT row: one that is MEANT to rest a little pressed (the skin shell's — a hand
    /// lying against a thigh gives a fraction of a millimetre), so what it costs at rest is no
    /// "task still unmet" for the fold retry (JointSolver::solve).
    bool   compliant = false;
    /// From how far out a CLEAR row comes into a step's model when the step would cross it (m).
    /// 0 = the contact band alone (jointsolver.cpp's kContactBand: a capsule's tangent plane
    /// centimetres from its surface is a poor stand-in for it). A row made from a skin field —
    /// the tangent of the surface nearest the very point it holds — is a fair one from its
    /// whole margin, and left out of the model there, a step the hard rows dictate (which no
    /// damping shortens) carried its point straight through: refused at every damping.
    double     reach = 0.0;
};

/// A soft COUPLING of two channels, in joint space: scaleA (a - refA) is held equal to
/// scaleB (b - refB), a and b being problem.dofs[dofA] and [dofB] (radians). The spine's joints
/// bend TOGETHER with it — each by the same share of its range — where left to themselves they
/// are four independent hinges, and an S-curve (the lower spine flexed, the chest extended
/// against it) is as cheap as any other way to put the chest where it is asked.
struct JointCouplingTask {
    int    dofA = -1;
    int    dofB = -1;
    double scaleA = 1.0;
    double scaleB = 1.0;
    double refA = 0.0;   ///< Radians.
    double refB = 0.0;
    double weight = 1.0; ///< Per unit^2 of the scaled difference.
};

/// TWO points, each rigidly attached to a bone (its joint, or an offset from it in the bone's
/// frame), held a fixed DISTANCE apart: joints pinned TO EACH OTHER and to nothing in the world
/// (the Armature's joined pins — wrists tied together, a hand kept on a knee). Three rows, the
/// vector e = (L - distance) n with D = xA - xB, L = |D|, n = D / L, held at zero: its cost is
/// weight (L - distance)^2 and its exact derivative is [n n^T + (1 - distance / L)(1 - n n^T)] dD
/// — the distance's own row along n, and across it a share that is nothing while the distance is
/// kept and the whole of dD for a distance of zero (two points held on each other: a plain
/// scalar row has no direction there, and a model that cannot see the row is a trap — every
/// step it proposes is refused by the true cost). A channel that carries both points turns D
/// without changing its length and costs nothing.
struct JointLinkTask {
    int        boneA = -1;
    glm::dvec3 offsetA{0.0};
    int        boneB = -1;
    glm::dvec3 offsetB{0.0};
    double     distance = 0.0; ///< Metres.
    double     weight = 1.0;   ///< Per m^2.
};

/**
 * @class JointSolver
 * @brief The solver: set the skeleton once, then solve() a Problem per tick on a Pose.
 */
class JointSolver {
public:
    struct Pose {
        std::vector<glm::dvec3> eulerDeg;     ///< Per bone (degrees, per world channel).
        std::vector<glm::dvec3> translation;  ///< Per bone pose translation (parent frame).
    };
    struct Frames {
        std::vector<glm::dmat3> rot;          ///< Per bone world rotation.
        std::vector<glm::dvec3> pos;          ///< Per bone world joint position.
    };
    struct Problem {
        std::vector<JointSolverDof>       dofs;
        std::vector<JointPositionTask>    positions;
        std::vector<JointOrientationTask> orientations;
        std::vector<JointPlaneTask>       planes;
        std::vector<JointCouplingTask>    couplings; ///< (their rows come after the balance row)
        std::vector<JointLinkTask>        links;     ///< (three rows each, last of all)
        /// Added to the centre of mass (x, z) before the balance row measures it: what the caller
        /// knows about the weight that the pose does not say (Armature: the idle arms' hang).
        glm::dvec2                        comShift{0.0};
        /// Optional: REGENERATES the plane rows from the current frames at every linearization
        /// (a body volume's tangent plane, the contact normal, follows the joint around the
        /// capsule); `planes` is then only the rows' initial set.
        std::function<void(const Frames&, std::vector<JointPlaneTask>&)> planeSource;
        /// Optional, beside planeSource: the rows a pose's COST is made of and no other — every
        /// row of planeSource's that the pose is inside, or within a hair of, in planeSource's
        /// own order (it may give more of them, never fewer, and never another row). The descent
        /// judges a TRIAL by these — a row the pose stands clear of costs nothing — and reads
        /// planeSource itself only for a trial it accepts. Unset: planeSource judges the trials.
        std::function<void(const Frames&, std::vector<JointPlaneTask>&)> planeCostSource;
        /// Optional: handed the rows of every pose the descent STANDS AT — where it starts, and
        /// each trial it accepts — and never a refused trial's. What a caller remembers of the
        /// contacts a solve was in is read here, not in planeSource: which trials planeSource is
        /// asked about is the descent's own business (a trial may be refused before it is read).
        std::function<void(const std::vector<JointPlaneTask>&)> planesStoodAt;
        /// Every trial is read through planeSource, in full, refused or not — for a caller whose
        /// planeSource REMEMBERS what it is asked (an A/B of the Armature's: the contact flags
        /// set at every reading, as they were before planesStoodAt). Costs what the lean trials save.
        bool trialsReadInFull = false;
        /// BESIDE A SKIN CONTACT (a compliant row among planeSource's at the descent's start) a
        /// descent ends, converged, once two steps running each took less than this share off
        /// the cost: at rest by its cost, the rest of the valley left to the next call. 0: it
        /// runs to its step tolerance or out of iterations, as every other descent does — what a
        /// caller asks for when the target stands still and the pose is to come to rest.
        double crawlShare = 0.0;
        /// ... and no sooner than after crawlBudget / (its one-sided rows) iterations, between two
        /// and sixteen: a small problem, whose iterations are cheap, runs on to where it rests.
        /// 0: no such floor (the crawl ends a descent whenever it is seen).
        double crawlBudget = 0.0;
        /// The caller's word that the target it is solving for stands where it stood at the last
        /// call (a held drag). Beside a skin contact the fold retry sits out longer runs of calls
        /// then: the problem it lost on is the problem it would be asked again (solve()).
        bool targetStill = false;
        // BALANCE (optional): the centre of mass' ground projection kept inside the support
        // polygon (counter-clockwise, x = X, y = Z), inset by the margin. One row, one-sided
        // like a plane row: the distance outside the polygon, nothing while balanced.
        const std::vector<float>*     masses = nullptr;  ///< Per bone segment mass.
        const std::vector<glm::vec2>* supportHull = nullptr;
        double                        balanceMargin = 0.0;
        double                        balanceWeight = 0.0; ///< Per m^2 (0 = off).
        /// When non-zero (a unit vector in the floor's plane, x and z): the centre of mass is
        /// balanced ALONG THIS AXIS only — the part of its way back into the support that lies
        /// along it. (A pelvis drag balances fore and aft, with its trunk: sideways is the hip
        /// sway's, whose level chest a sideways lean fights.)
        glm::dvec2                    balanceAxis{0.0, 0.0};
        /// How far outside the polygon the centre of mass may sit for free (metres): the
        /// caller RAMPS a balance requirement in with it when the support changes (a foot
        /// lifted: the polygon shrinks under a body that was balanced a tick ago).
        double                        balanceSlack = 0.0;
    };
    struct Settings {
        int    maxIterations = 12;
        double stepTolerance = 1e-6;     ///< Converged when no DoF moves more (rad / m).
        double maxStepRad = 0.35;        ///< Per-iteration trust bound on a channel's step.
        double maxStepMeters = 0.08;     ///< ... and on a translation's.
        // Per-iteration bounds on what one LINEARIZED step is asked for: a row whose miss is
        // larger asks for this much of it (the linear model is only good over centimetres;
        // asking it for a 20cm balance shift at once produced steps no damping could save).
        double maxTaskStep = 0.05;       ///< Position and plane rows (metres).
        double maxOrientStep = 0.3;      ///< Orientation rows (radians).
        double maxBalanceStep = 0.03;    ///< The balance row (metres).
    };
    struct Result {
        int    iterations = 0;
        double cost = 0.0;
        bool   converged = false;
        /// What the call COST, in a number that is the same on every machine (a time is not):
        /// the passes of the step's active set — one factorization each — and the trials — a
        /// pose's kinematics and cost each — of EVERY descent it ran: the first, one continued
        /// beside a contact, and the fold retry's kicked one whether or not it was kept. The two
        /// are nine tenths of a solve's time (Armature::ikTickWork; the harness gates on it).
        int    work = 0;
    };

    void setSkeleton(std::vector<JointSolverBone> bones);

    /// Forward kinematics of @p pose — the Armature's composition, in double.
    void forwardKinematics(const Pose& pose, Frames& frames) const;

    /// Forgets what solve() remembers from call to call beside a skin contact (the working damping,
    /// the fold retry's run of losses): a new drag starts from nothing.
    void forgetContactMemory() const;

    /// Solves @p problem on @p pose in place (the warm start) and leaves the result there.
    Result solve(Pose& pose, const Problem& problem, const Settings& settings) const;

    /// Self-test: the largest difference between the analytic Jacobian and a central finite
    /// difference of the residuals at @p pose, over every row and DoF of @p problem (weights
    /// included; the Huber and one-sided rows are differentiated where they are smooth).
    double jacobianError(const Pose& pose, const Problem& problem, int* worstRow = nullptr, int* worstDof = nullptr) const;

    /// True when @p ancestor is @p bone or one of its ancestors.
    bool isAncestorOrSelf(int ancestor, int bone) const {
        return ancestor >= 0 && bone >= 0 &&
               m_tin[static_cast<std::size_t>(ancestor)] <= m_tin[static_cast<std::size_t>(bone)] &&
               m_tin[static_cast<std::size_t>(bone)] < m_tout[static_cast<std::size_t>(ancestor)];
    }

private:
    /// The centre of mass as a linear function of the joint positions (BalanceController's
    /// definition: each bone weighs in at its segment midpoint): per bone, its joint position's
    /// coefficient in the sum, and the total mass.
    struct ComModel {
        std::vector<double>      coeff;
        double                   total = 0.0;
        BalanceController::Inset inset; ///< The support polygon shrunk by the margin, once per descent (balanceNeed reads it).
    };
    ComModel buildComModel(const Problem& problem) const;
    void     buildComModel(const Problem& problem, ComModel& model) const; ///< ... into a reused model.
    /// The balance row: how far (metres) the centre of mass' ground projection sits outside
    /// the inset support polygon, and the unit XZ direction back in (0 when balanced / off).
    double balanceNeed(const Frames& frames, const Problem& problem, const ComModel& com,
                       glm::dvec2& direction) const;

    /// Fills the weighted residuals @p r at @p frames and returns the TASK cost (the Huber
    /// rows at their true cost, which is not their squared weighted residual). With
    /// @p stepBounds the residuals are what one linearized step is ASKED for (each row's miss
    /// bounded, see Settings::maxTaskStep); the returned cost is the true one either way.
    double residuals(const Pose& pose, const Frames& frames, const Problem& problem,
                     const std::vector<JointPlaneTask>& planes, const ComModel& com,
                     std::vector<double>& r, const Settings* stepBounds = nullptr) const;
    /// residuals() plus the Jacobian @p J over problem.dofs (row-major, rows x dofs).
    /// With @p planeClear, a plane row that is CLEAR of its surface (residual 0) gets its Jacobian
    /// row too, and its signed residual (negative: the room it has, in the row's own scale) is
    /// written there, indexed like r (0 for every other row) — what solve() needs to bring a row
    /// in contact into the linear model when a step would cross it.
    double linearize(const Pose& pose, const Frames& frames, const Problem& problem,
                     const std::vector<JointPlaneTask>& planes, const ComModel& com,
                     std::vector<double>& r, std::vector<double>& J,
                     const Settings* stepBounds = nullptr, std::vector<double>* planeClear = nullptr) const;
    double postureCost(const Pose& pose, const Problem& problem) const;
    /// The cost of the problem's SOFT rows: position and orientation rows under kStallRowWeight,
    /// and the couplings - preferences, which rest unmet by design and say nothing of a stall.
    double softCost(const Pose& pose, const Problem& problem) const;
    /// The box of @p problem's DoFs in their own units (radians / metres).
    void dofBounds(const Problem& problem, std::vector<double>& lo, std::vector<double>& hi) const;
    /// One Levenberg-Marquardt descent from @p pose (see solve).
    /// What a descent may be held to beyond its settings: given up after @p giveUpAfter iterations
    /// while its cost still stands at or above @p giveUpAbove (the fold retry's kicked descent,
    /// beside a skin contact: see solve()).
    struct DescentLimit {
        int    giveUpAfter = 0;      ///< 0: never given up
        double giveUpAbove = 0.0;
        bool   deferStoodAt = false; ///< The poses this descent stands at are told to Problem::planesStoodAt by the CALLER, and only if it keeps the descent (Workspace::stoodDeferred).
    };
    Result descend(Pose& pose, const Problem& problem, const Settings& settings, const DescentLimit* limit = nullptr) const;
    // descend's traces, each behind its env probe (jointsolver.cpp says what each prints).
    void traceTrialPlanes(int attempt, double cost0, double costTrial, const Pose& trial, const Problem& problem,
                          const ComModel& com, const std::vector<JointPlaneTask>& planes,
                          const std::vector<JointPlaneTask>& trialPlanes, const Frames& frames, const Frames& trialFrames) const;
    void traceRows(const Pose& pose, const Pose& trial, const Problem& problem, const ComModel& com,
                   const std::vector<JointPlaneTask>& planes, const Frames& frames, const Frames& trialFrames,
                   const std::vector<double>& J, const std::vector<double>& q, const std::vector<double>& step, double factor,
                   const std::vector<double>& lo, const std::vector<double>& hi, const std::vector<char>& blocked,
                   std::size_t rows) const;
    void traceGradient(int bone, const Pose& pose, const Problem& problem, const ComModel& com, const Frames& frames,
                       std::vector<JointPlaneTask>& planes, const std::vector<double>& ref) const;
    /// Bone @p i's rotation in its parent's frame under @p pose: orient · euler · orient^T, the
    /// Euler channels composed in the bone's rotation order (the Armature's composition).
    glm::dmat3 localRotation(const Pose& pose, std::size_t i) const;
    /// Bone @p i's world frame in @p frames from its parent's — already placed: parents precede
    /// children — its @p local rotation and its bind offset plus @p pose's translation.
    void placeBone(const Pose& pose, std::size_t i, const glm::dmat3& local, Frames& frames) const;
    glm::dvec3 dofAxis(const Pose& pose, const Frames& frames, const JointSolverDof& dof) const;

    /// A per-axis orientation row's error frame at the linearization's pose: what every DoF's
    /// column of the row shares (linearize computes it once per row, not once per DoF per row).
    struct OrientationTerms {
        glm::dvec3 lateralNow{0.0};
        glm::dvec3 foreNow{0.0};
        glm::dvec3 f{0.0};
        double     N = 0.0;
        double     D = 0.0;
        double     norm2 = 0.0;
        glm::dvec3 sqrtW{0.0}; ///< per axis: sqrt(axisWeights); .x = sqrt(weight) for a uniform row
        glm::dmat3 frame{1.0}; ///< the row's frame as it stands (the task's own, or turned with the bone it rides)
        bool       rides = false; ///< the row rides a bone (JointOrientationTask::rideBone)
    };
    /// The descent's scratch, kept across descents (mutable: a solver serves one descent at a time,
    /// and the Armature's solve is single-threaded). Every buffer is assigned before it is read;
    /// what persists between calls is their capacity, so a tick's dozen descents allocate nothing.
    struct Workspace {
        std::vector<double>           lo, hi, ref, r, rTrial, rLinear, J, planeClear, q, pull, dInv, step, d0, M, rhs;
        std::vector<std::size_t>      act;       ///< descend: the rows IN the model this pass (M and rhsAct are theirs)
        std::vector<double>           Jd, rhsAct; ///< descend: one active row of J D^-1; the active rows' multipliers
        /// descend's GRAM CACHE (see the passes there): row a . D^-1 . row b for a >= b, each ROW
        /// good while its stamp is the epoch's — an epoch being one Jacobian and one D^-1.
        std::vector<double>           gram;
        std::vector<std::uint32_t>    gramStamp;  ///< (per ROW: the epoch its products were made in)
        std::vector<double>           Jt;         ///< descend: J by columns
        std::vector<double>           rhsAll;     ///< descend: r - J d0, every row
        std::vector<double>           cholCol;    ///< choleskySolveWide's scratch
        /// WHAT THE SOLVER REMEMBERS FROM CALL TO CALL, beside a skin contact (forgetContactMemory()
        /// clears it; a problem with no compliant row neither reads nor writes it): the damping
        /// the last descent was working at, and the fold retry's run of losses — how many in a
        /// row, how many calls it sits out for them, which channels it kicked and what the unmet
        /// tasks cost when it last ran.
        double                        contactDamping = 0.0;
        int                           retryLosses = 0, retrySitsOut = 0;
        int                           freshLosses = 0, freshSitsOut = 0; ///< The fresh ladder's (descend): refused runs, and descents it still sits out.
        int                           kinkLosses = 0, kinkSitsOut = 0;   ///< The kink iteration's (descend), likewise.
        std::vector<JointPlaneTask>   refusedRows; ///< descend: the rows of the smallest REFUSED trial an iteration read (where the kink's other rows are found).
        std::vector<JointPlaneTask>   kinkRows;    ///< descend: the compliant rows a refused trial made that the pose's own set has no twin of.
        std::vector<double>           costCurve; ///< A limited descent's cost after each of its iterations (what its give-up reads its pace off).
        std::vector<JointPlaneTask>   stoodDeferred; ///< The compliant rows of the poses a KICKED descent stood at: handed to Problem::planesStoodAt only if that descent is kept (DescentLimit::deferStoodAt).
        std::uint64_t                 retryKicked = 0;
        double                        retryTaskCost = 0.0;
        std::uint32_t                 gramEpoch = 0;
        /// descend: per row of J the columns that are not exactly zero, as bits (nzWords words a
        /// row), and the columns that are free this pass.
        std::vector<std::uint64_t>    nz, freeCols;
        std::vector<double>           lift;      ///< descend: J^T times the multipliers, per channel
        std::vector<double>           dInvFree, d0Free; ///< descend: a damping's D^-1 and posture step, per channel, before any is blocked
        std::vector<double>           planeBand; ///< descend: each one-sided row's entry band, per linearization
        std::vector<char>             rowOff, rowEntered, blocked;
        std::vector<char>             frozen;    ///< descend: the DoFs out of the whole descent (a non-finite stiffness)
        std::vector<JointPlaneTask>   planes, trialPlanes;
        std::vector<JointPlaneTask>   retryPlanes; ///< solve: the rows at the pose a descent ended in (the fold retry's reading of the compliant ones)
        Pose                          trial;
        Pose                          kicked;    ///< solve: the fold retry's starting pose
        Frames                        frames, trialFrames;
        /// descend's FK CACHE: each bone's local rotation at the descent's pose, the bones that own
        /// an Euler DoF of the problem, and a trial's local rotations for those bones alone.
        std::vector<glm::dmat3>       local, trialLocal;
        std::vector<char>             eulerDof;
        ComModel                      com;
        std::vector<double>           subCoeff;  ///< linearize: the balance row's subtree sums ...
        std::vector<glm::dvec3>       subMoment;
        std::vector<glm::dvec3>       posRide;   ///< solve: per position row whose target rides a bone, the target in that bone's frame at the solve's start
        std::vector<glm::dvec3>       posRideX;  ///< linearize: ... and where the bone has it now
        Frames                        rideFrames; ///< solve: the pose it began in, for posRide
        std::vector<glm::dmat3>       oriRide;   ///< solve: per orientation row that rides a bone, the bone's rotation at the solve's start, transposed
        std::vector<glm::dvec3>       posX;      ///< linearize: each position row's point ...
        std::vector<double>           posSw;     ///< ... and its weight's root (the Huber and the bounded ask folded in)
        std::vector<OrientationTerms> ori;       ///< linearize: each orientation row's terms
        std::vector<glm::dvec3>       plX, plP, plN; ///< linearize: each plane row's point, plane point and normal
        std::vector<double>           plSw;      ///< ... and its weight's root
        std::vector<glm::dvec3>       lkA, lkB, lkN; ///< linearize: each link's two points and the unit vector between them
        std::vector<double>           lkT, lkSw; ///< ... its share across that vector, and its weight's root
    };
    mutable Workspace m_ws;

    std::vector<JointSolverBone>  m_bones;
    std::vector<int>              m_order;    ///< Per bone: 3 axis indices of the rotation order.
    std::vector<int>              m_tin;      ///< DFS entry / exit numbering (ancestor tests).
    std::vector<int>              m_tout;
    std::vector<std::vector<int>> m_children;
};

} // namespace pose

#endif // JOINTSOLVER_H
