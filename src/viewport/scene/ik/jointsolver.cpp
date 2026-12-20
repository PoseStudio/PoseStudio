// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file jointsolver.cpp
 * @brief The whole-body joint-space IK solver (see jointsolver.h): forward kinematics in the
 *        Armature's exact composition, the analytic task Jacobian, and the Levenberg-Marquardt
 *        loop in its dual (rows x rows) form with an active set on the channel limits.
 *
 * One linearization = the weighted residual vector r and its Jacobian J over the problem's
 * DoFs. The step minimizes |J d - r|^2 + sum s_i (d_i - pull_i)^2 + mu sum t_i d_i^2, pull_i
 * being the distance back to the posture reference and t_i the damping metric (1 per rad^2,
 * 25 per m^2: 20cm of translation is damped like a radian); with D = diag(s_i + mu t_i) that is
 *     d = d0 + D^-1 J^T (J D^-1 J^T + I)^-1 (r - J d0),   d0 = D^-1 S pull,
 * one Cholesky the size of the ROW count. A step is accepted only if the true (nonlinear,
 * limit-projected) cost went down; otherwise mu grows tenfold and it is retried. The damping
 * is ADDITIVE, not a multiple of the stiffness: near a singular configuration (a straight
 * pinned leg asked to give height) the linear model buys millimetres with radians, the hard
 * rows turn that into metres of true error, and only a mu that rivals J^T J — 1e4 and up, far
 * above any posture stiffness — shortens such a step; scaled with the stiffness it never bit.
 * Qt-free (std + GLM).
 */

#include "jointsolver.h"

#include "balancecontroller.h"
#include "ikmath.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace pose {

namespace {

/// The slack of a degenerate (one- or two-point) support: BalanceController's
/// kDegenerateSupportRadius, in the solver's double arithmetic (the float's promotion would
/// not be the same number).
constexpr double kDegenerateSupportRadius = 0.05;

// The solver's A/B and trace probes (env), read once; each is documented where it is read.
const bool kRetryOnBalance = std::getenv("IK_JS_RETRY_ON_BALANCE") != nullptr; // A/B probe
const bool kNoFoldRetry = std::getenv("IK_JS_NO_FOLD_RETRY") != nullptr;   // A/B probe
const bool kRetryHardOnly = std::getenv("IK_JS_RETRY_HARD_ONLY") != nullptr; // A/B probe
const bool kRetryTrace = std::getenv("IK_JS_RETRY_TRACE") != nullptr;
const bool kRetryOnCompliant = std::getenv("IK_JS_RETRY_ON_COMPLIANT") != nullptr; // A/B probe: the compliant rows' cost counts as a task unmet
const bool kRetryNoContinue = std::getenv("IK_JS_RETRY_NO_CONTINUE") != nullptr;   // A/B probe: a descent that ran out of iterations beside a contact is left as it stands
const bool kRetryAnyGain = std::getenv("IK_JS_RETRY_ANY_GAIN") != nullptr;         // A/B probe: beside a contact the retry is kept for a thousandth, as elsewhere
const bool kExactActiveSet = std::getenv("IK_JS_EXACT_ACTIVE_SET") != nullptr;
const bool kNoRowActive = std::getenv("IK_JS_NO_ROW_ACTIVE") != nullptr; // A/B probe
const bool kNoRatioStep = std::getenv("IK_JS_NO_RATIO_STEP") != nullptr;
const bool kStaleTrialPlanes = std::getenv("IK_JS_STALE_TRIAL_PLANES") != nullptr; // A/B probe
const bool kLmTrace = std::getenv("IK_JS_LM_TRACE") != nullptr;
/// A/B of cost alone: every pass of a step assembles its matrix afresh over every column, as
/// before the Gram cache (descend). The answers are the same to the bit.
const bool kDensePasses = std::getenv("IK_JS_DENSE_PASSES") != nullptr;
/// A/B of cost alone: every trial reads planeSource in full, as before a trial was read as
/// cheaply as its verdict allows (descend's trial loop). The answers are the same to the bit.
const bool kFullTrialPlanes = std::getenv("IK_JS_FULL_TRIAL_PLANES") != nullptr;
// Beside a skin contact (2026-12-04; each is the A/B of one rule — see solve() and descend()):
const bool kContactRetryEveryCall = std::getenv("IK_JS_CONTACT_RETRY_EVERY_CALL") != nullptr; // the fold retry never sits a call out
/// IK_JS_CONTACT_BOOKKEEPING_OLD: the A/B probe of three faults in the contact descent's memory,
/// mended 2026-12-07 — (1) a kicked descent that is DROPPED left its mark: the poses it stood at
/// were told to Problem::planesStoodAt (a wrist or an ankle then joined the solve for the rest of
/// the drag on the word of a pose the body never took: the leak the stood-at rule was made to
/// stop for refused trials) and its fresh-ladder and kink counters stood for the next call's;
/// (2) the fresh ladder's and the kink iteration's sit-outs, built up to 15 and 63 calls in a
/// still hold, were not ended when the target moved on (the fold retry's own sit-out is): the
/// first stalls of the next move got ten refused dampings each and no fresh ladder; (3) the fold
/// retry's give-up read its cost curve by ITERATION while the curve was pushed only by iterations
/// that reached the end of the loop — one that went on to a fresh ladder or a kink iteration
/// pushed nothing, so the window compared the wrong iterations (a winner given up: the limb left
/// on its saddle), and with four such iterations the read was past the curve's end.
const bool kContactBookkeepingOld = std::getenv("IK_JS_CONTACT_BOOKKEEPING_OLD") != nullptr;
const bool kContactRetryRunsOut = std::getenv("IK_JS_CONTACT_RETRY_RUNS_OUT") != nullptr;     // ... and its descent is never given up early
const bool kContactDampingFresh = std::getenv("IK_JS_CONTACT_DAMPING_FRESH") != nullptr;       // every descent starts its damping from nothing, and lowers it after every step
/// The most damping a descent beside a skin contact is STARTED at, or raised to in one go (the
/// working damping there is one to forty; a descent that ended in a crawl leaves hundreds behind).
constexpr double kContactDampingMost = 100.0;
const bool kContactDampingCarriesLast = std::getenv("IK_JS_CONTACT_DAMPING_CARRIES_LAST") != nullptr; // A/B: the last step's damping carried, not the next one's
const bool kContactKinkRows = std::getenv("IK_JS_CONTACT_KINK_ROWS") != nullptr;                      // opt-in (NOT the default): a ladder that ends kinked at the skin's cost is tried again with the kink's other rows
const bool kContactNoFreshLadder = std::getenv("IK_JS_CONTACT_NO_FRESH_LADDER") != nullptr;           // A/B: a remembered damping that finds no step is the descent's end
/// The damping every descent began at before a contact's was remembered, and the fresh ladder's first rung.
constexpr double kFreshDamping = 1e-4;
/// A ladder that began above this has rungs below it worth a second try (kFreshDamping, and three more at least).
constexpr double kFreshLadderAbove = 1.0;
/// A step taken only at this rung of a ladder or a later one — a hundred thousand times its first damping — that
/// took less than kTokenGain of the cost off it is a token: rounding's, not the descent's.
constexpr int    kTokenAttempt = 5;
constexpr double kTokenGain = 1e-5;
const std::vector<JointPlaneTask> kNoRows; ///< (a cost read before any one-sided row is counted)
std::vector<double> gDescentCosts; ///< IK_JS_RETRY_TRACE: the last descent's cost after each of its iterations (the kicked descent's curve)
/// IK_JS_TIME_TRACE: printed when the process ends — where a descent's time went (the plane
/// source at a linearization and at a trial, the linearization, the step's passes, a trial's own
/// kinematics and cost) and how often each ran. What to read before a solver change is made
/// for speed: the counts say which loop to shorten, the times which part of it.
struct SolverTimeTrace {
    const bool on = std::getenv("IK_JS_TIME_TRACE") != nullptr;
    enum Part { PlanesAtLinearization, Linearize, Passes, TrialKinematics, PlanesAtTrial, TrialCost, PartCount };
    double    seconds[PartCount] = {};
    long long epochs = 0, gramMisses = 0, gramHits = 0; ///< (of the passes: the D^-1 they stood on, the Gram rows made and kept)
    double    cholSeconds = 0.0;                         ///< (of the passes' time: the factorization and its two solves)
    long long descents = 0, iterations = 0, attempts = 0, passes = 0, unsettled = 0, trials = 0, refused = 0, unread = 0, activeRows = 0, rows = 0;
    using Clock = std::chrono::steady_clock;
    Clock::time_point began;
    void start() {
        if (on) {
            began = Clock::now();
        }
    }
    void stop(Part part) {
        if (on) {
            seconds[part] += std::chrono::duration<double>(Clock::now() - began).count();
        }
    }
    ~SolverTimeTrace() {
        if (!on) {
            return;
        }
        static const char* const names[PartCount] = {"the plane source at a linearization", "the linearization", "the step's passes (assembly, factor, active set)",
                                                     "a trial's kinematics", "the plane source at a trial", "a trial's cost"};
        double all = 0.0;
        for (const double s : seconds) {
            all += s;
        }
        for (int i = 0; i < PartCount; ++i) {
            std::fprintf(stderr, "[js-time] %-48s %9.1f ms  %4.1f%%\n", names[i], seconds[i] * 1000.0, all > 0.0 ? 100.0 * seconds[i] / all : 0.0);
        }
        std::fprintf(stderr, "[js-time] %lld descents, %lld iterations, %lld dampings tried, %lld passes (%lld sets of them unsettled at 16), %lld trials of which %lld refused (%lld of them unread)\n",
                     descents, iterations, attempts, passes, unsettled, trials, refused, unread);
        std::fprintf(stderr, "[js-time] of the passes: %.1f ms factoring; %lld times a new D^-1, %lld Gram rows made and %lld kept\n", cholSeconds * 1000.0, epochs,
                     gramMisses, gramHits);
        std::fprintf(stderr, "[js-time] rows in a pass: %.1f active of %.1f\n", passes > 0 ? static_cast<double>(activeRows) / static_cast<double>(passes) : 0.0,
                     passes > 0 ? static_cast<double>(rows) / static_cast<double>(passes) : 0.0);
    }
};
SolverTimeTrace gSolverTime;
const bool kTrialPlaneTrace = std::getenv("IK_JS_TRIAL_PLANE_TRACE") != nullptr;
const bool kAllNear = std::getenv("IK_JS_TRIAL_PLANE_TRACE_NEAR") != nullptr; // ... and the rows within 5mm of their surface
const bool kRowTrace = std::getenv("IK_JS_ROW_TRACE") != nullptr;
const bool kRowTraceFirst = std::getenv("IK_JS_ROW_TRACE_FIRST") != nullptr; // the FIRST rejected attempt, not the last
const int  kRowTraceAt = [] { // IK_JS_ROW_TRACE_AT=<n>: ... or the n-th damping's first attempt (a step of that size)
    const char* v = std::getenv("IK_JS_ROW_TRACE_AT");
    return v != nullptr && *v != 0 ? std::atoi(v) : -1;
}();
const char* const kGradTrace = std::getenv("IK_JS_GRAD_TRACE");
const bool kBlockedTrace = std::getenv("IK_JS_BLOCKED_TRACE") != nullptr; // the active set, once per descent
/// A/B probe: IK_JS_OLD_ASK=1 bounds a position row's ask at its full weight, as it used to be
/// (see residuals()).
const bool kAskKeepsGradient = std::getenv("IK_JS_OLD_ASK") == nullptr;

/// Right-handed rotation about principal axis @p axis — glm::rotate, as eulerMatrix composes.
glm::dmat3 axisRotation(int axis, double radians) {
    glm::dvec3 v(0.0);
    v[axis] = 1.0;
    return glm::dmat3(glm::rotate(glm::dmat4(1.0), radians, v));
}

/// The PER-AXIS orientation error of a task whose frame is (lateral, up, fore): the bone's
/// lateral axis (frame[0] at the target) must keep its HEADING (the error about `up`) and stay
/// LEVEL (the error about `fore`), and the rotation ABOUT it — the pitch — is measured as an
/// angle. Returned as (pitch, heading, level), each the rotation that takes the current frame
/// to the target about that axis, radians; @p lateralNow is the bone's lateral axis now.
///
/// Swing/twist about the lateral axis, NOT the rotation vector split into components: that
/// split is only meaningful while the whole error is small. A planted foot's pitch is nearly
/// free (weight 20) beside a hard heading (4e6), and in a kneel the foot stands pitched 90
/// degrees from the orientation it is held to — where one degree of ROLL reads as 0.8 of a
/// degree of heading in the rotation vector, and the rows' small-error Jacobian predicted the
/// opposite of what a step did: the solve accepted only 0.0002-radian steps, the hip crawled
/// 10-18cm behind the cursor through every kneel and jumped 10cm when a step finally broke out.
glm::dvec3 lateralAxisError(const glm::dmat3& target, const glm::dmat3& current, const glm::dmat3& frame,
                            glm::dvec3* lateralNow) {
    const glm::dmat3 delta = current * glm::transpose(target); // takes the target frame to now
    const glm::dvec3 a = delta * frame[0];
    const glm::dvec3 swing = glm::cross(a, frame[0]); // small angle: the rotation vector, off-axis
    // The pitch: the fore axis now, in the plane across the TARGET lateral axis.
    glm::dvec3 fore = delta * frame[2];
    fore -= frame[0] * glm::dot(fore, frame[0]);
    double pitch = 0.0;
    if (glm::dot(fore, fore) > 1e-12) {
        pitch = std::atan2(glm::dot(glm::cross(fore, frame[2]), frame[0]), glm::dot(fore, frame[2]));
    }
    if (lateralNow != nullptr) {
        *lateralNow = a;
    }
    return glm::dvec3(pitch, glm::dot(swing, frame[1]), glm::dot(swing, frame[2]));
}

/// Solves the symmetric positive-definite system A x = b in place (A is n x n row-major,
/// destroyed; b becomes x). Returns false if a pivot fails (A not positive definite).
/// The index of the lowest set bit of @p v (v != 0): a de Bruijn multiplication, no intrinsic.
inline int lowestBit(std::uint64_t v) {
    static const int kTable[64] = {0,  1,  48, 2,  57, 49, 28, 3,  61, 58, 50, 42, 38, 29, 17, 4,  62, 55, 59, 36, 53, 51,
                                   43, 22, 45, 39, 33, 30, 24, 18, 12, 5,  63, 47, 56, 27, 60, 41, 37, 16, 54, 35, 52, 21,
                                   44, 32, 23, 11, 46, 26, 40, 15, 34, 20, 31, 10, 25, 14, 19, 9,  13, 8,  7,  6};
    return kTable[((v & (~v + 1)) * 0x03f79d71b4cb0a89ULL) >> 58];
}

bool choleskySolve(std::vector<double>& A, std::vector<double>& b, int n) {
    for (int j = 0; j < n; ++j) {
        double d = A[static_cast<std::size_t>(j * n + j)];
        for (int k = 0; k < j; ++k) {
            const double l = A[static_cast<std::size_t>(j * n + k)];
            d -= l * l;
        }
        if (!(d > 1e-300)) {
            return false;
        }
        d = std::sqrt(d);
        A[static_cast<std::size_t>(j * n + j)] = d;
        for (int i = j + 1; i < n; ++i) {
            double v = A[static_cast<std::size_t>(i * n + j)];
            for (int k = 0; k < j; ++k) {
                v -= A[static_cast<std::size_t>(i * n + k)] * A[static_cast<std::size_t>(j * n + k)];
            }
            A[static_cast<std::size_t>(i * n + j)] = v / d;
        }
    }
    for (int i = 0; i < n; ++i) { // L y = b
        double v = b[static_cast<std::size_t>(i)];
        for (int k = 0; k < i; ++k) {
            v -= A[static_cast<std::size_t>(i * n + k)] * b[static_cast<std::size_t>(k)];
        }
        b[static_cast<std::size_t>(i)] = v / A[static_cast<std::size_t>(i * n + i)];
    }
    for (int i = n - 1; i >= 0; --i) { // L^T x = y
        double v = b[static_cast<std::size_t>(i)];
        for (int k = i + 1; k < n; ++k) {
            v -= A[static_cast<std::size_t>(k * n + i)] * b[static_cast<std::size_t>(k)];
        }
        b[static_cast<std::size_t>(i)] = v / A[static_cast<std::size_t>(i * n + i)];
    }
    return true;
}

/// choleskySolve, turned to run WIDE — and the same to the bit. choleskySolve builds each entry of
/// the factor as one sum that waits on itself (v -= L[i][k] L[j][k], k rising); here a column is
/// finished and at once taken out of everything to its right and below (the right-looking form),
/// so each entry receives the very same subtractions in the very same order — column 0's, then
/// column 1's ... — but the subtractions of one column go to different entries and none waits on
/// another. L y = b rides along (b[i] -= L[i][j] y[j] as each column is finished: the same sum,
/// the same order); L^T x = y is choleskySolve's own loop — turned, it would take its terms the
/// other way round. @p col is scratch (a column of the factor, laid out in a row).
bool choleskySolveWide(std::vector<double>& A, std::vector<double>& b, int n, std::vector<double>& col) {
    const std::size_t N = static_cast<std::size_t>(n);
    col.resize(N);
    // (No two of these reach the same number inside one loop — said to the compiler, so that it
    // may take two entries at a time: each is still its own multiply and its own subtract.)
    double* const a = A.data();
    double* const __restrict rhs = b.data();
    double* const __restrict c = col.data();
    for (std::size_t j = 0; j < N; ++j) {
        double d = a[j * N + j];
        if (!(d > 1e-300)) {
            return false;
        }
        d = std::sqrt(d);
        a[j * N + j] = d;
        for (std::size_t i = j + 1; i < N; ++i) {
            const double l = a[i * N + j] / d;
            a[i * N + j] = l;
            c[i] = l;
        }
        const double y = rhs[j] / d; // L y = b, this column's share of it
        rhs[j] = y;
        for (std::size_t i = j + 1; i < N; ++i) {
            rhs[i] -= c[i] * y;
        }
        for (std::size_t i = j + 1; i < N; ++i) {
            const double             l = c[i];
            double* const __restrict row = a + i * N;
            for (std::size_t k = j + 1; k <= i; ++k) {
                row[k] -= l * c[k];
            }
        }
    }
    for (int i = n - 1; i >= 0; --i) { // L^T x = y
        double v = b[static_cast<std::size_t>(i)];
        for (int k = i + 1; k < n; ++k) {
            v -= A[static_cast<std::size_t>(k * n + i)] * b[static_cast<std::size_t>(k)];
        }
        b[static_cast<std::size_t>(i)] = v / A[static_cast<std::size_t>(i * n + i)];
    }
    return true;
}

double dofValue(const JointSolver::Pose& pose, const JointSolverDof& dof) {
    const std::size_t b = static_cast<std::size_t>(dof.bone);
    return dof.axis < 3 ? pose.eulerDeg[b][dof.axis] * kDegToRad : pose.translation[b][dof.axis - 3];
}

void setDofValue(JointSolver::Pose& pose, const JointSolverDof& dof, double value) {
    const std::size_t b = static_cast<std::size_t>(dof.bone);
    if (dof.axis < 3) {
        pose.eulerDeg[b][dof.axis] = value * kRadToDeg;
    } else {
        pose.translation[b][dof.axis - 3] = value;
    }
}

/// A one-sided row's plane IN THE WORLD at @p frames: the point @p x the row keeps on the
/// normal's side, a point @p P on the plane and its normal @p nrm — the task's own for a plane
/// fixed in the world, carried by its reference bone for a plane that rides one. The one reading
/// of it for the residual, the Jacobian's terms and the trace.
void planeInWorld(const JointPlaneTask& task, const JointSolver::Frames& frames, glm::dvec3& x, glm::dvec3& P, glm::dvec3& nrm) {
    const std::size_t tb = static_cast<std::size_t>(task.bone);
    x = frames.pos[tb] + frames.rot[tb] * task.offset;
    P = task.planePoint;
    nrm = task.normal;
    if (task.refBone >= 0) {
        const std::size_t rb = static_cast<std::size_t>(task.refBone);
        P = frames.pos[rb] + frames.rot[rb] * task.planePoint;
        nrm = frames.rot[rb] * task.normal;
    }
}

} // namespace

void JointSolver::setSkeleton(std::vector<JointSolverBone> bones) {
    m_bones = std::move(bones);
    const std::size_t n = m_bones.size();
    m_order.assign(n * 3, -1);
    m_children.assign(n, {});
    for (std::size_t i = 0; i < n; ++i) {
        const std::string& order = m_bones[i].rotationOrder;
        int slot = 0;
        for (const char c : order) {
            const int axis = axisIndexOf(c);
            if (axis >= 0 && slot < 3) {
                m_order[i * 3 + static_cast<std::size_t>(slot++)] = axis;
            }
        }
        const int p = m_bones[i].parent;
        if (p >= 0 && static_cast<std::size_t>(p) < n) {
            m_children[static_cast<std::size_t>(p)].push_back(static_cast<int>(i));
        }
    }
    // DFS numbering for the ancestor test (iterative: figures nest a hundred bones deep).
    m_tin.assign(n, 0);
    m_tout.assign(n, 0);
    int clock = 0;
    std::vector<std::pair<int, std::size_t>> stack;
    for (std::size_t root = 0; root < n; ++root) {
        if (m_bones[root].parent >= 0) {
            continue;
        }
        stack.push_back({static_cast<int>(root), 0});
        m_tin[root] = clock++;
        while (!stack.empty()) {
            auto& [node, next] = stack.back();
            const auto& kids = m_children[static_cast<std::size_t>(node)];
            if (next < kids.size()) {
                const int child = kids[next++];
                m_tin[static_cast<std::size_t>(child)] = clock++;
                stack.push_back({child, 0});
            } else {
                m_tout[static_cast<std::size_t>(node)] = clock;
                stack.pop_back();
            }
        }
    }
}

glm::dmat3 JointSolver::localRotation(const Pose& pose, std::size_t i) const {
    const JointSolverBone& b = m_bones[i];
    glm::dmat3 euler(1.0);
    for (int k = 0; k < 3; ++k) {
        const int axis = m_order[i * 3 + static_cast<std::size_t>(k)];
        if (axis >= 0) {
            euler = euler * axisRotation(axis, pose.eulerDeg[i][axis] * kDegToRad);
        }
    }
    return b.orient * euler * glm::transpose(b.orient);
}

void JointSolver::placeBone(const Pose& pose, std::size_t i, const glm::dmat3& local, Frames& frames) const {
    const JointSolverBone& b = m_bones[i];
    const glm::dvec3 offset = b.bindOffset + pose.translation[i];
    if (b.parent >= 0) {
        const std::size_t p = static_cast<std::size_t>(b.parent);
        frames.rot[i] = frames.rot[p] * local;
        frames.pos[i] = frames.pos[p] + frames.rot[p] * offset;
    } else {
        frames.rot[i] = local;
        frames.pos[i] = offset;
    }
}

void JointSolver::forwardKinematics(const Pose& pose, Frames& frames) const {
    const std::size_t n = m_bones.size();
    frames.rot.resize(n);
    frames.pos.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        placeBone(pose, i, localRotation(pose, i), frames);
    }
}

glm::dvec3 JointSolver::dofAxis(const Pose& pose, const Frames& frames,
                                const JointSolverDof& dof) const {
    const std::size_t i = static_cast<std::size_t>(dof.bone);
    const JointSolverBone& b = m_bones[i];
    const glm::dmat3 parentRot =
        b.parent >= 0 ? frames.rot[static_cast<std::size_t>(b.parent)] : glm::dmat3(1.0);
    glm::dvec3 unit(0.0);
    if (dof.axis >= 3) {
        unit[dof.axis - 3] = 1.0;
        return parentRot * unit;
    }
    // The channel's axis rides the rotations composed BEFORE it in the rotation order.
    glm::dmat3 prefix(1.0);
    bool found = false;
    for (int k = 0; k < 3; ++k) {
        const int axis = m_order[i * 3 + static_cast<std::size_t>(k)];
        if (axis < 0) {
            continue;
        }
        if (axis == dof.axis) {
            found = true;
            break;
        }
        prefix = prefix * axisRotation(axis, pose.eulerDeg[i][axis] * kDegToRad);
    }
    if (!found) {
        return glm::dvec3(0.0); // a channel the rotation order never applies
    }
    unit[dof.axis] = 1.0;
    return parentRot * b.orient * prefix * unit;
}

double JointSolver::postureCost(const Pose& pose, const Problem& problem) const {
    double cost = 0.0;
    for (const JointSolverDof& dof : problem.dofs) {
        if (!std::isfinite(dof.stiffness)) {
            continue; // (frozen for the descent: see descend)
        }
        const double ref = dof.axis < 3 ? dof.reference * kDegToRad : dof.reference;
        const double d = dofValue(pose, dof) - ref;
        cost += dof.stiffness * d * d;
    }
    return cost;
}

JointSolver::ComModel JointSolver::buildComModel(const Problem& problem) const {
    ComModel model;
    buildComModel(problem, model);
    return model;
}

void JointSolver::buildComModel(const Problem& problem, ComModel& model) const {
    const std::size_t n = m_bones.size();
    model.coeff.assign(n, 0.0);
    model.total = 0.0;
    model.inset.polygon.clear();
    model.inset.valid = false;
    if (problem.masses == nullptr || problem.masses->size() != n || problem.supportHull == nullptr ||
        problem.supportHull->empty() || problem.balanceWeight <= 0.0) {
        return; // total 0 = the balance row is off
    }
    for (std::size_t i = 0; i < n; ++i) {
        const double m = (*problem.masses)[i];
        if (m <= 0.0) {
            continue;
        }
        model.total += m;
        const auto& kids = m_children[i];
        if (kids.empty()) {
            model.coeff[i] += m;
        } else {
            model.coeff[i] += 0.5 * m;
            const double share = 0.5 * m / static_cast<double>(kids.size());
            for (const int c : kids) {
                model.coeff[static_cast<std::size_t>(c)] += share;
            }
        }
    }
    // The support polygon shrunk by the margin — what the balanced point is the nearest point of —
    // once per descent: closestBalancedPoint rebuilt it at every residual (an O(hull^2) clip in the
    // innermost loop), and it depends on the hull and the margin alone.
    model.inset = BalanceController::insetPolygon(*problem.supportHull, static_cast<float>(problem.balanceMargin));
}

double JointSolver::balanceNeed(const Frames& frames, const Problem& problem, const ComModel& com,
                                glm::dvec2& direction) const {
    direction = glm::dvec2(0.0);
    if (com.total <= 0.0) {
        return 0.0;
    }
    glm::dvec3 sum(0.0);
    for (std::size_t i = 0; i < m_bones.size(); ++i) {
        sum += com.coeff[i] * frames.pos[i];
    }
    glm::dvec3 c = sum / com.total;
    c.x += problem.comShift.x;
    c.z += problem.comShift.y;
    const glm::vec2 comXZ(static_cast<float>(c.x), static_cast<float>(c.z));
    const glm::vec2 balanced = BalanceController::closestBalancedPoint(
        *problem.supportHull, com.inset, comXZ, static_cast<float>(problem.balanceMargin));
    glm::dvec2 need(static_cast<double>(balanced.x) - c.x, static_cast<double>(balanced.y) - c.z);
    if (glm::dot(problem.balanceAxis, problem.balanceAxis) > 0.5) {
        need = problem.balanceAxis * glm::dot(need, problem.balanceAxis);
    }
    double dist = glm::length(need);
    if (dist < 1e-7) {
        return 0.0;
    }
    direction = need / dist;
    if (problem.supportHull->size() < 3) {
        dist -= kDegenerateSupportRadius; // a point / a line of support: the foot-area slack
    }
    return std::max(dist - problem.balanceSlack, 0.0);
}

namespace {

/// A link's terms at @p frames (JointLinkTask): its two points, the unit vector @p n from B to A
/// (an arbitrary one where the points coincide), how far apart they are, and @p across — the share
/// of a change of D ACROSS n that the row's vector feels, 1 - distance / L. (Held to -4: the two
/// points collapsed to a fifth of their distance and less is no pose the row is linearized at in
/// earnest, and the share's only part in the gradient is nil — the residual lies along n.)
void linkTerms(const JointLinkTask& task, const JointSolver::Frames& frames, glm::dvec3& xA, glm::dvec3& xB,
               glm::dvec3& n, double& length, double& across) {
    const std::size_t a = static_cast<std::size_t>(task.boneA);
    const std::size_t b = static_cast<std::size_t>(task.boneB);
    xA = frames.pos[a] + frames.rot[a] * task.offsetA;
    xB = frames.pos[b] + frames.rot[b] * task.offsetB;
    const glm::dvec3 D = xA - xB;
    length = glm::length(D);
    if (length > 1.0e-9) {
        n = D / length;
        across = std::max(1.0 - task.distance / length, -4.0);
    } else {
        n = glm::dvec3(0.0, 1.0, 0.0);
        across = task.distance > 1.0e-9 ? -4.0 : 1.0;
    }
}

bool linkValid(const JointLinkTask& task, std::size_t bones) {
    return task.boneA >= 0 && task.boneB >= 0 && static_cast<std::size_t>(task.boneA) < bones &&
           static_cast<std::size_t>(task.boneB) < bones && task.boneA != task.boneB;
}

} // namespace

namespace {

/// A position row's target in the pose @p frames holds: the task's own, or — where it RIDES a bone
/// (JointPositionTask::rideBone) — that taken toward where the bone has carried it, by the share.
/// @p ride is the target in the bone's frame as the solve began (Workspace::posRide).
inline bool rides(const JointPositionTask& task, const std::vector<glm::dvec3>& ride, std::size_t p, std::size_t bones) {
    return task.rideBone >= 0 && task.rideShare > 0.0 && p < ride.size() && static_cast<std::size_t>(task.rideBone) < bones;
}
template <class FramesT>
inline glm::dvec3 targetOf(const JointPositionTask& task, const FramesT& frames, const std::vector<glm::dvec3>& ride, std::size_t p) {
    if (!rides(task, ride, p, frames.pos.size())) {
        return task.target;
    }
    const std::size_t rb = static_cast<std::size_t>(task.rideBone);
    return task.target + ((frames.pos[rb] + frames.rot[rb] * ride[p]) - task.target) * task.rideShare;
}

/// An orientation row's target and frame in the pose @p frames holds: the task's own, or — where
/// it RIDES a bone (JointOrientationTask::rideBone) — both turned by the turn that bone has made
/// since the solve began (@p ride: its rotation then, transposed), taken by the share.
inline bool rides(const JointOrientationTask& task, const std::vector<glm::dmat3>& ride, std::size_t o, std::size_t bones) {
    return task.rideBone >= 0 && task.rideShare > 0.0 && o < ride.size() && static_cast<std::size_t>(task.rideBone) < bones;
}
template <class FramesT>
inline void aimOf(const JointOrientationTask& task, const FramesT& frames, const std::vector<glm::dmat3>& ride, std::size_t o,
                  glm::dmat3& target, glm::dmat3& frame) {
    target = task.target;
    frame = task.frame;
    if (!rides(task, ride, o, frames.rot.size())) {
        return;
    }
    glm::dmat3 turned = frames.rot[static_cast<std::size_t>(task.rideBone)] * ride[o];
    if (task.rideShare < 1.0) {
        const glm::dvec3 v = rotationVector(turned) * task.rideShare;
        const double     angle = glm::length(v);
        turned = angle > 1e-12 ? glm::dmat3(glm::rotate(glm::dmat4(1.0), angle, v / angle)) : glm::dmat3(1.0);
    }
    target = turned * task.target;
    frame = turned * task.frame;
}

} // namespace

double JointSolver::residuals(const Pose& pose, const Frames& frames, const Problem& problem,
                              const std::vector<JointPlaneTask>& planes, const ComModel& com,
                              std::vector<double>& r, const Settings* stepBounds) const {
    // What a row ASKS of one linearized step: its miss, bounded (the cost is never bounded).
    const auto bounded = [stepBounds](double len, double Settings::*bound) {
        return (stepBounds != nullptr && len > stepBounds->*bound) ? stepBounds->*bound / len : 1.0;
    };
    const std::size_t rows = problem.positions.size() * 3 + problem.orientations.size() * 3 +
                             planes.size() + 1 + problem.couplings.size() + problem.links.size() * 3;
    r.assign(rows, 0.0);
    double cost = 0.0;
    std::size_t row = 0;
    for (std::size_t p = 0; p < problem.positions.size(); ++p) {
        const JointPositionTask& task = problem.positions[p];
        const std::size_t tb = static_cast<std::size_t>(task.bone);
        const glm::dvec3 x = frames.pos[tb] + frames.rot[tb] * task.offset;
        const glm::dvec3 e = (targetOf(task, frames, m_ws.posRide, p) - x) * task.axisScale;
        const double len = glm::length(e);
        double w = task.weight;
        if (task.huber > 0.0 && len > task.huber) {
            w = task.weight * task.huber / len;
            cost += task.weight * task.huber * (2.0 * len - task.huber);
        } else {
            cost += task.weight * len * len;
        }
        // A bounded ASK must not be a weaker PULL: the row asks for k of its miss at 1/k of its
        // weight (r = sqrt(w/k) k e, J = sqrt(w/k) J_geo — see linearize), so its gradient J^T r is
        // the true cost's, w J^T e, whatever the bound. Bounded at its full weight (r = sqrt(w) k e)
        // the model's pull was k of the true one — nothing beside a hard row, which wins either
        // way, but the CURSOR's row is soft once its Huber pull saturates, and it rests against
        // the posture terms: held 30cm out of reach the model pulled a sixth as hard as the cost
        // it was descending. The model's resting pose lay well short of the cost's, every step
        // back toward it was rejected, every tick of such a hold ended in ten rejected dampings
        // (the "out-of-reach hold" tick cost), and the pose stood wherever it had been between
        // the two: a figure sat on the floor and leaned back by the chest stopped with her chest
        // 44cm over its cursor.
        const double k = bounded(len, &Settings::maxTaskStep);
        const double sw = std::sqrt(w) * (kAskKeepsGradient ? std::sqrt(k) : k);
        r[row++] = e.x * sw;
        r[row++] = e.y * sw;
        r[row++] = e.z * sw;
    }
    for (std::size_t o = 0; o < problem.orientations.size(); ++o) {
        const JointOrientationTask& task = problem.orientations[o];
        const std::size_t tb = static_cast<std::size_t>(task.bone);
        glm::dmat3 aim, frame; // (the task's own target and frame, or as the bone it rides has turned them)
        aimOf(task, frames, m_ws.oriRide, o, aim, frame);
        // The weight matrix sum_k w_k a_k a_k^T, through its square root.
        glm::dvec3 weighted(0.0);
        double errorLen = 0.0;
        if (task.perAxis) {
            const glm::dvec3 err = lateralAxisError(aim, frames.rot[tb], frame, nullptr);
            for (int k = 0; k < 3; ++k) {
                cost += task.axisWeights[k] * err[k] * err[k];
                weighted += frame[k] * (err[k] * std::sqrt(task.axisWeights[k]));
            }
            errorLen = glm::length(err);
        } else {
            const glm::dvec3 e = rotationVector(aim * glm::transpose(frames.rot[tb]));
            cost += task.weight * glm::dot(e, e);
            weighted = e * std::sqrt(task.weight);
            errorLen = glm::length(e);
        }
        weighted *= bounded(errorLen, &Settings::maxOrientStep);
        r[row++] = weighted.x;
        r[row++] = weighted.y;
        r[row++] = weighted.z;
    }
    for (const JointPlaneTask& task : planes) {
        glm::dvec3 x, P, nrm;
        planeInWorld(task, frames, x, P, nrm);
        const double depth = glm::dot(nrm, P - x);
        if (depth > 0.0) {
            cost += task.weight * depth * depth;
            r[row] = depth * std::sqrt(task.weight) * bounded(depth, &Settings::maxTaskStep);
        }
        ++row;
    }
    {
        glm::dvec2 direction;
        const double need = balanceNeed(frames, problem, com, direction);
        if (need > 0.0) {
            cost += problem.balanceWeight * need * need;
            r[row] = need * std::sqrt(problem.balanceWeight) * bounded(need, &Settings::maxBalanceStep);
        }
        ++row;
    }
    // The couplings (joint space, linear): residual = target - value, as every row's.
    for (const JointCouplingTask& task : problem.couplings) {
        if (task.dofA >= 0 && task.dofB >= 0 && static_cast<std::size_t>(task.dofA) < problem.dofs.size() &&
            static_cast<std::size_t>(task.dofB) < problem.dofs.size()) {
            const double a = dofValue(pose, problem.dofs[static_cast<std::size_t>(task.dofA)]) - task.refA;
            const double b = dofValue(pose, problem.dofs[static_cast<std::size_t>(task.dofB)]) - task.refB;
            const double e = -(task.scaleA * a - task.scaleB * b);
            cost += task.weight * e * e;
            r[row] = e * std::sqrt(task.weight);
        }
        ++row;
    }
    // The links (JointLinkTask): the vector (L - distance) n held at zero, its ask bounded as a
    // position row's is.
    for (const JointLinkTask& task : problem.links) {
        if (linkValid(task, m_bones.size())) {
            glm::dvec3 xA, xB, n;
            double     length = 0.0, across = 0.0;
            linkTerms(task, frames, xA, xB, n, length, across);
            const double miss = length - task.distance;
            cost += task.weight * miss * miss;
            const double k = bounded(std::abs(miss), &Settings::maxTaskStep);
            const double sw = std::sqrt(task.weight) * (kAskKeepsGradient ? std::sqrt(k) : k);
            r[row + 0] = -miss * n.x * sw;
            r[row + 1] = -miss * n.y * sw;
            r[row + 2] = -miss * n.z * sw;
        }
        row += 3;
    }
    return cost;
}

/// A one-sided row is IN CONTACT when its joint is clear of the surface by less than this (m).
constexpr double kContactBand = 0.0005;

double JointSolver::linearize(const Pose& pose, const Frames& frames, const Problem& problem,
                              const std::vector<JointPlaneTask>& planes, const ComModel& com,
                              std::vector<double>& r, std::vector<double>& J,
                              const Settings* stepBounds, std::vector<double>* planeClear) const {
    const double cost = residuals(pose, frames, problem, planes, com, r, stepBounds);
    const std::size_t nDof = problem.dofs.size();
    const std::size_t rows = r.size();
    J.assign(rows * nDof, 0.0);
    // The balance row: d(CoM) = sum_k c_k d(p_k) / M over a DoF's subtree, so the subtree sums
    // of c_k and c_k p_k give every DoF's column in O(1).
    const std::size_t        balanceRow = rows - 1 - problem.couplings.size() - problem.links.size() * 3;
    glm::dvec2               balanceDir(0.0);
    std::vector<double>&     subCoeff = m_ws.subCoeff;
    std::vector<glm::dvec3>& subMoment = m_ws.subMoment;
    const bool balanceActive = r[balanceRow] != 0.0;
    if (balanceActive) {
        balanceNeed(frames, problem, com, balanceDir);
        const std::size_t n = m_bones.size();
        subCoeff.assign(n, 0.0);
        subMoment.assign(n, glm::dvec3(0.0));
        for (std::size_t i = n; i-- > 0;) { // children follow parents: accumulate upward
            subCoeff[i] += com.coeff[i];
            subMoment[i] += com.coeff[i] * frames.pos[i];
            const int p = m_bones[i].parent;
            if (p >= 0) {
                subCoeff[static_cast<std::size_t>(p)] += subCoeff[i];
                subMoment[static_cast<std::size_t>(p)] += subMoment[i];
            }
        }
    }

    // What every DoF's column of a row shares — a position row's point and weight, an orientation
    // row's error frame, a plane row's point, plane and normal — computed ONCE per row here, not
    // once per DoF per row as it was: the columns below are the same arithmetic on the same terms.
    Workspace& ws = m_ws;
    ws.posX.resize(problem.positions.size());
    ws.posSw.resize(problem.positions.size());
    ws.posRideX.resize(problem.positions.size());
    for (std::size_t p = 0; p < problem.positions.size(); ++p) {
        const JointPositionTask& task = problem.positions[p];
        const std::size_t tb = static_cast<std::size_t>(task.bone);
        const glm::dvec3 x = frames.pos[tb] + frames.rot[tb] * task.offset;
        const double len = glm::length((targetOf(task, frames, ws.posRide, p) - x) * task.axisScale);
        if (rides(task, ws.posRide, p, frames.pos.size())) {
            const std::size_t rb = static_cast<std::size_t>(task.rideBone);
            ws.posRideX[p] = frames.pos[rb] + frames.rot[rb] * ws.posRide[p]; // (where the bone has the target now)
        }
        double w = (task.huber > 0.0 && len > task.huber)
                       ? task.weight * task.huber / len
                       : task.weight;
        if (stepBounds != nullptr && len > stepBounds->maxTaskStep && kAskKeepsGradient) {
            w *= len / stepBounds->maxTaskStep; // (the bounded ask at 1/k of the weight: residuals())
        }
        ws.posX[p] = x;
        ws.posSw[p] = std::sqrt(w);
    }
    ws.ori.resize(problem.orientations.size());
    for (std::size_t o = 0; o < problem.orientations.size(); ++o) {
        const JointOrientationTask& task = problem.orientations[o];
        OrientationTerms& terms = ws.ori[o];
        glm::dmat3 aim;
        aimOf(task, frames, ws.oriRide, o, aim, terms.frame);
        terms.rides = rides(task, ws.oriRide, o, frames.rot.size());
        if (task.perAxis) {
            // The lateral axis as it stands, and the pitch's atan2(N, D) over the fore axis
            // projected across the target lateral axis (the rotation's part along that axis when
            // the lateral axis sits on its target).
            terms.lateralNow = glm::dvec3(0.0);
            lateralAxisError(aim, frames.rot[static_cast<std::size_t>(task.bone)], terms.frame, &terms.lateralNow);
            const glm::dmat3 delta = frames.rot[static_cast<std::size_t>(task.bone)] * glm::transpose(aim);
            terms.foreNow = delta * terms.frame[2];
            terms.f = terms.foreNow - terms.frame[0] * glm::dot(terms.foreNow, terms.frame[0]);
            terms.N = glm::dot(glm::cross(terms.f, terms.frame[2]), terms.frame[0]);
            terms.D = glm::dot(terms.f, terms.frame[2]);
            terms.norm2 = terms.N * terms.N + terms.D * terms.D;
            for (int k = 0; k < 3; ++k) {
                terms.sqrtW[k] = std::sqrt(task.axisWeights[k]);
            }
        } else {
            terms.sqrtW = glm::dvec3(std::sqrt(task.weight), 0.0, 0.0);
        }
    }
    ws.plX.resize(planes.size());
    ws.plP.resize(planes.size());
    ws.plN.resize(planes.size());
    ws.plSw.resize(planes.size());
    for (std::size_t a = 0; a < planes.size(); ++a) {
        planeInWorld(planes[a], frames, ws.plX[a], ws.plP[a], ws.plN[a]);
        ws.plSw[a] = std::sqrt(planes[a].weight);
    }
    const std::size_t linkRow0 = balanceRow + 1 + problem.couplings.size();
    ws.lkA.resize(problem.links.size());
    ws.lkB.resize(problem.links.size());
    ws.lkN.resize(problem.links.size());
    ws.lkT.resize(problem.links.size());
    ws.lkSw.assign(problem.links.size(), 0.0); // (0: a link that names no two bones has no row)
    for (std::size_t l = 0; l < problem.links.size(); ++l) {
        const JointLinkTask& task = problem.links[l];
        if (!linkValid(task, m_bones.size())) {
            continue;
        }
        double length = 0.0;
        linkTerms(task, frames, ws.lkA[l], ws.lkB[l], ws.lkN[l], length, ws.lkT[l]);
        const double miss = std::abs(length - task.distance);
        double       w = task.weight;
        if (stepBounds != nullptr && miss > stepBounds->maxTaskStep && kAskKeepsGradient) {
            w *= miss / stepBounds->maxTaskStep; // (the bounded ask at 1/k of the weight: residuals())
        }
        ws.lkSw[l] = std::sqrt(w);
    }
    // A plane row that is CLEAR of its surface (residual 0): its signed residual — negative, the
    // room it has, in the row's own scale — for the caller that asked (see the header), off the
    // terms just computed for every plane.
    if (planeClear != nullptr) {
        planeClear->assign(rows, 0.0);
        std::size_t row = 3 * problem.positions.size() + 3 * problem.orientations.size();
        for (std::size_t a = 0; a < planes.size(); ++a, ++row) {
            if (r[row] == 0.0) {
                (*planeClear)[row] = std::min(0.0, glm::dot(ws.plN[a], ws.plP[a] - ws.plX[a])) * ws.plSw[a];
            }
        }
    }

    for (std::size_t j = 0; j < nDof; ++j) {
        const JointSolverDof& dof = problem.dofs[j];
        const glm::dvec3 axis = dofAxis(pose, frames, dof);
        const bool translation = dof.axis >= 3;
        const glm::dvec3& pivot = frames.pos[static_cast<std::size_t>(dof.bone)];
        std::size_t row = 0;
        for (std::size_t p = 0; p < problem.positions.size(); ++p) {
            const JointPositionTask& task = problem.positions[p];
            if (isAncestorOrSelf(dof.bone, task.bone)) {
                const glm::dvec3 d = (translation ? axis : glm::cross(axis, ws.posX[p] - pivot)) *
                                     task.axisScale * ws.posSw[p];
                J[(row + 0) * nDof + j] = d.x;
                J[(row + 1) * nDof + j] = d.y;
                J[(row + 2) * nDof + j] = d.z;
            }
            // (A target that RIDES a bone goes with every channel that carries the bone: the miss
            // changes by the point's own travel LESS the target's, by the share.)
            if (rides(task, ws.posRide, p, frames.pos.size()) && isAncestorOrSelf(dof.bone, task.rideBone)) {
                const glm::dvec3 d = (translation ? axis : glm::cross(axis, ws.posRideX[p] - pivot)) *
                                     task.axisScale * (ws.posSw[p] * task.rideShare);
                J[(row + 0) * nDof + j] -= d.x;
                J[(row + 1) * nDof + j] -= d.y;
                J[(row + 2) * nDof + j] -= d.z;
            }
            row += 3;
        }
        for (std::size_t o = 0; o < problem.orientations.size(); ++o) {
            const JointOrientationTask& task = problem.orientations[o];
            // (A hold that RIDES a bone turns with every channel that carries the bone: the bone's
            // own turn LESS the target's, by the share — nothing at all, at a share of one, for a
            // channel that carries both.)
            const bool moves = isAncestorOrSelf(dof.bone, task.bone);
            const bool carries = ws.ori[o].rides && isAncestorOrSelf(dof.bone, task.rideBone);
            if (!translation && (moves || carries)) {
                const OrientationTerms& terms = ws.ori[o];
                glm::dvec3 d(0.0);
                if (task.perAxis) {
                    // d(error)/d(theta), negated like every row (r - J d): the lateral axis
                    // turns by axis x a, so the swing turns by (axis x a) x a_target — which is
                    // -(axis's part across a) when a sits on its target, the old row exactly —
                    // and the pitch by the rotation's part ALONG the target lateral axis.
                    const glm::dvec3 swingRate = -glm::cross(glm::cross(axis, terms.lateralNow), terms.frame[0]);
                    // The pitch's exact rate (the atan2's terms are the row's: OrientationTerms).
                    glm::dvec3 df = glm::cross(axis, terms.foreNow);
                    df -= terms.frame[0] * glm::dot(df, terms.frame[0]);
                    const double dN = glm::dot(glm::cross(df, terms.frame[2]), terms.frame[0]);
                    const double dD = glm::dot(df, terms.frame[2]);
                    const double pitchRate = terms.norm2 > 1e-12 ? -(terms.D * dN - terms.N * dD) / terms.norm2
                                                                 : glm::dot(axis, terms.frame[0]);
                    const glm::dvec3 rate(pitchRate, glm::dot(swingRate, terms.frame[1]),
                                          glm::dot(swingRate, terms.frame[2]));
                    for (int k = 0; k < 3; ++k) {
                        d += terms.frame[k] * (rate[k] * terms.sqrtW[k]);
                    }
                } else {
                    d = axis * terms.sqrtW.x;
                }
                if (carries) {
                    d *= (moves ? 1.0 : 0.0) - task.rideShare;
                }
                J[(row + 0) * nDof + j] = d.x;
                J[(row + 1) * nDof + j] = d.y;
                J[(row + 2) * nDof + j] = d.z;
            }
            row += 3;
        }
        for (std::size_t a = 0; a < planes.size(); ++a) {
            const JointPlaneTask& task = planes[a];
            const bool movesPoint = isAncestorOrSelf(dof.bone, task.bone);
            const bool movesPlane = task.refBone >= 0 && isAncestorOrSelf(dof.bone, task.refBone);
            if ((r[row] != 0.0 || planeClear != nullptr) && movesPoint != movesPlane) {
                // (A DoF that carries both the point and the plane changes nothing between them.)
                const glm::dvec3& x = ws.plX[a];
                const glm::dvec3& P = ws.plP[a];
                const glm::dvec3& nrm = ws.plN[a];
                // The row asks for MORE separation n.(x - P): its derivative over the DoF.
                double d = 0.0;
                if (movesPoint) {
                    d = glm::dot(nrm, translation ? axis : glm::cross(axis, x - pivot));
                } else if (translation) {
                    d = -glm::dot(nrm, axis);
                } else {
                    d = -glm::dot(nrm, glm::cross(axis, P - pivot)) -
                        glm::dot(glm::cross(axis, nrm), P - x);
                }
                J[row * nDof + j] = d * ws.plSw[a];
            }
            row += 1;
        }
        if (balanceActive) {
            const std::size_t b = static_cast<std::size_t>(dof.bone);
            const glm::dvec3 d =
                translation ? axis * (subCoeff[b] / com.total)
                            : glm::cross(axis, subMoment[b] - subCoeff[b] * pivot) / com.total;
            J[balanceRow * nDof + j] =
                (d.x * balanceDir.x + d.z * balanceDir.y) * std::sqrt(problem.balanceWeight);
        }
        for (std::size_t l = 0; l < problem.links.size(); ++l) {
            if (ws.lkSw[l] == 0.0) {
                continue;
            }
            const JointLinkTask& task = problem.links[l];
            const bool movesA = isAncestorOrSelf(dof.bone, task.boneA);
            const bool movesB = isAncestorOrSelf(dof.bone, task.boneB);
            if (!movesA && !movesB) {
                continue;
            }
            // d(xA - xB): each point's own velocity under the channel; one that carries both turns
            // the vector between them (axis x D) and a translation of both changes nothing.
            glm::dvec3 dD(0.0);
            if (movesA) {
                dD += translation ? axis : glm::cross(axis, ws.lkA[l] - pivot);
            }
            if (movesB) {
                dD -= translation ? axis : glm::cross(axis, ws.lkB[l] - pivot);
            }
            const glm::dvec3& n = ws.lkN[l];
            const glm::dvec3  along = n * glm::dot(n, dD);
            const glm::dvec3  d = (along + (dD - along) * ws.lkT[l]) * ws.lkSw[l];
            const std::size_t lrow = linkRow0 + 3 * l;
            J[(lrow + 0) * nDof + j] = d.x;
            J[(lrow + 1) * nDof + j] = d.y;
            J[(lrow + 2) * nDof + j] = d.z;
        }
    }
    for (std::size_t c = 0; c < problem.couplings.size(); ++c) {
        const JointCouplingTask& task = problem.couplings[c];
        if (task.dofA < 0 || task.dofB < 0 || static_cast<std::size_t>(task.dofA) >= nDof ||
            static_cast<std::size_t>(task.dofB) >= nDof) {
            continue;
        }
        const std::size_t row = balanceRow + 1 + c;
        J[row * nDof + static_cast<std::size_t>(task.dofA)] = task.scaleA * std::sqrt(task.weight);
        J[row * nDof + static_cast<std::size_t>(task.dofB)] = -task.scaleB * std::sqrt(task.weight);
    }
    return cost;
}

/// A row at or over this weight is one whose miss means the solve is STUCK (the cursor's 1e6, the
/// pins' 1e8, the floor's and the volumes' 1e7, balance's 1e4 are tallied apart); under it a row is
/// a preference - a heel's soft hold, a sole's pitch, a palm's pull - that rests unmet by design.
constexpr double kStallRowWeight = 1.0e5;

double JointSolver::softCost(const Pose& pose, const Problem& problem) const {
    Frames frames;
    forwardKinematics(pose, frames);
    double cost = 0.0;
    for (std::size_t p = 0; p < problem.positions.size(); ++p) {
        const JointPositionTask& task = problem.positions[p];
        if (task.weight >= kStallRowWeight) {
            continue;
        }
        const std::size_t tb = static_cast<std::size_t>(task.bone);
        const glm::dvec3 e = (targetOf(task, frames, m_ws.posRide, p) - (frames.pos[tb] + frames.rot[tb] * task.offset)) * task.axisScale;
        const double len = glm::length(e);
        cost += (task.huber > 0.0 && len > task.huber) ? task.weight * task.huber * (2.0 * len - task.huber)
                                                        : task.weight * len * len;
    }
    for (std::size_t o = 0; o < problem.orientations.size(); ++o) {
        const JointOrientationTask& task = problem.orientations[o];
        const std::size_t tb = static_cast<std::size_t>(task.bone);
        glm::dmat3 aim, frame;
        aimOf(task, frames, m_ws.oriRide, o, aim, frame);
        if (task.perAxis) {
            const glm::dvec3 err = lateralAxisError(aim, frames.rot[tb], frame, nullptr);
            for (int k = 0; k < 3; ++k) {
                if (task.axisWeights[k] < kStallRowWeight) {
                    cost += task.axisWeights[k] * err[k] * err[k];
                }
            }
        } else if (task.weight < kStallRowWeight) {
            const glm::dvec3 e = rotationVector(aim * glm::transpose(frames.rot[tb]));
            cost += task.weight * glm::dot(e, e);
        }
    }
    for (const JointCouplingTask& task : problem.couplings) {
        if (task.dofA >= 0 && task.dofB >= 0 && static_cast<std::size_t>(task.dofA) < problem.dofs.size() &&
            static_cast<std::size_t>(task.dofB) < problem.dofs.size()) {
            const double a = dofValue(pose, problem.dofs[static_cast<std::size_t>(task.dofA)]) - task.refA;
            const double b = dofValue(pose, problem.dofs[static_cast<std::size_t>(task.dofB)]) - task.refB;
            const double e = task.scaleA * a - task.scaleB * b;
            cost += task.weight * e * e;
        }
    }
    // (... and BALANCE, which rests a centimetre out by design wherever she leans on the edge of
    // her support: its pull meets the cursor's there. IK_JS_RETRY_ON_BALANCE counts it again.)
    if (!kRetryOnBalance) {
        glm::dvec2   direction;
        const double need = balanceNeed(frames, problem, buildComModel(problem), direction);
        if (need > 0.0) {
            cost += problem.balanceWeight * need * need;
        }
    }
    return cost;
}

void JointSolver::dofBounds(const Problem& problem, std::vector<double>& lo,
                            std::vector<double>& hi) const {
    const std::size_t nDof = problem.dofs.size();
    const double inf = std::numeric_limits<double>::infinity();
    lo.assign(nDof, -inf);
    hi.assign(nDof, inf);
    for (std::size_t j = 0; j < nDof; ++j) {
        const JointSolverDof& dof = problem.dofs[j];
        if (dof.axis >= 3) {
            continue;
        }
        const JointSolverBone& b = m_bones[static_cast<std::size_t>(dof.bone)];
        if (b.limited[dof.axis]) {
            lo[j] = b.minDeg[dof.axis] * kDegToRad;
            hi[j] = b.maxDeg[dof.axis] * kDegToRad;
        }
        if (dof.minDeg > -1.0e29) {
            lo[j] = std::max(lo[j], dof.minDeg * kDegToRad);
        }
        if (dof.maxDeg < 1.0e29) {
            hi[j] = std::min(hi[j], dof.maxDeg * kDegToRad);
        }
        if (lo[j] > hi[j]) {
            lo[j] = hi[j]; // contradictory bounds: the authored limit wins its side
        }
    }
}

void JointSolver::forgetContactMemory() const {
    m_ws.contactDamping = 0.0;
    m_ws.retryLosses = 0;
    m_ws.retrySitsOut = 0;
    m_ws.freshLosses = 0;
    m_ws.freshSitsOut = 0;
    m_ws.kinkLosses = 0;
    m_ws.kinkSitsOut = 0;
    m_ws.retryKicked = 0;
    m_ws.retryTaskCost = 0.0;
}

JointSolver::Result JointSolver::solve(Pose& pose, const Problem& problem,
                                       const Settings& settings) const {
    // The targets that RIDE a bone (JointPositionTask::rideBone): each in its bone's frame as the
    // pose stands now — where the solve begins. (No such row: nothing is read, nothing kept.)
    m_ws.posRide.clear();
    for (std::size_t p = 0; p < problem.positions.size(); ++p) {
        const JointPositionTask& task = problem.positions[p];
        if (task.rideBone < 0 || task.rideShare <= 0.0) {
            continue;
        }
        if (m_ws.posRide.empty()) {
            m_ws.posRide.assign(problem.positions.size(), glm::dvec3(0.0));
            forwardKinematics(pose, m_ws.rideFrames);
        }
        const std::size_t rb = static_cast<std::size_t>(task.rideBone);
        if (rb < m_ws.rideFrames.pos.size()) {
            m_ws.posRide[p] = glm::transpose(m_ws.rideFrames.rot[rb]) * (task.target - m_ws.rideFrames.pos[rb]);
        }
    }
    m_ws.oriRide.clear();
    for (std::size_t o = 0; o < problem.orientations.size(); ++o) {
        const JointOrientationTask& task = problem.orientations[o];
        if (task.rideBone < 0 || task.rideShare <= 0.0) {
            continue;
        }
        if (m_ws.oriRide.empty()) {
            m_ws.oriRide.assign(problem.orientations.size(), glm::dmat3(1.0));
            if (m_ws.posRide.empty()) {
                forwardKinematics(pose, m_ws.rideFrames);
            }
        }
        const std::size_t rb = static_cast<std::size_t>(task.rideBone);
        if (rb < m_ws.rideFrames.rot.size()) {
            m_ws.oriRide[o] = glm::transpose(m_ws.rideFrames.rot[rb]);
        }
    }
    Result result = descend(pose, problem, settings);
    int    work = result.work; // (Result::work: every descent's passes and trials, kept or not)
    // The FOLD retry (see JointSolverDof::foldSign): a fold channel the descent left NEARLY
    // STRAIGHT while a task is still unmet is tried a few degrees into flexion, and the cheaper
    // pose kept. "Nearly straight", not "pinned at its bound": a knee a hair off its bound is on
    // the same saddle (a softly started pelvis drag asked a perfectly straight-legged rig for a
    // fraction of a millimetre, a micro-step moved the knees 1e-5 rad off the bound, and the
    // crouch then never began). An unreachable cursor keeps a straight arm retrying every tick —
    // one extra descent, whose result must beat the first by a real margin to be taken, so two
    // descents that land in the same minimum never trade places.
    constexpr double kFoldKick = 6.0 * kDegToRad;
    constexpr double kFoldNearStraight = 3.0 * kDegToRad;
    constexpr double kFoldTaskCost = 1.0e-2;
    constexpr double kFoldKeepInContact = 0.05; // beside a skin contact the retry must cost this share less (see where it is kept)
    // ("A task still unmet" counts the SOFT rows too - a heel's hold, a sole's pitch, the couplings,
    // balance at rest on the support's edge - and so the retry fires on most ticks a knee or an
    // elbow stands near straight. Narrowed to the hard rows (IK_JS_RETRY_HARD_ONLY: softCost) it
    // was tried and put back: a foot lifted, carried and set down had been unlocking its straight
    // knee early and gently on exactly such a soft row, 49mm in its worst tick, and unlocked it
    // late and all at once without, 125mm. What must not be kicked says so: JointSolverDof::foldRetry.)
    // (... and never what the COMPLIANT rows cost — the skin shell's, JointPlaneTask::compliant:
    // a contact that rests a fraction of a millimetre pressed is a task MET, and at the shell's
    // weight a single row pressed a fifth of a millimetre already costs more than kFoldTaskCost:
    // counted, a hand lying on a thigh would run the retry on every tick a knee or an elbow stood
    // near straight. IK_JS_RETRY_ON_COMPLIANT counts them again.)
    bool       compliantRows = false; // a compliant row stands within its margin at the pose the descent ended in
    const auto unmet = [&]() {
        double task = result.cost - postureCost(pose, problem) - (kRetryHardOnly ? softCost(pose, problem) : 0.0);
        compliantRows = false;
        if (task > kFoldTaskCost && problem.planeSource && !kRetryOnCompliant) {
            Frames frames;
            forwardKinematics(pose, frames);
            std::vector<JointPlaneTask>& planes = m_ws.retryPlanes;
            planes.clear();
            problem.planeSource(frames, planes);
            for (const JointPlaneTask& row : planes) {
                if (!row.compliant) {
                    continue;
                }
                compliantRows = true;
                glm::dvec3 x, P, nrm;
                planeInWorld(row, frames, x, P, nrm);
                const double depth = glm::dot(nrm, P - x);
                if (depth > 0.0) {
                    task -= row.weight * depth * depth;
                }
            }
        }
        return task;
    };
    // A DESCENT THAT RAN OUT OF ITERATIONS BESIDE A SKIN CONTACT IS CONTINUED, ONCE — in the tick
    // it ran out, and before anything is kicked. A contact between two curved skins is a curved
    // constraint: a step that slides a hand a few millimetres round another is off its tangent
    // plane by a second-order hair, which the true cost refuses at this cost's scale, so the
    // descent goes in half steps and now and then ends its sixteen iterations short of where it
    // was going. Two things came of that, both on the character sweep with the wrists tied and the
    // hands against each other. (1) Left for the next tick, the shortfall ADDED UP over a run of
    // such ticks and was paid in the one that converged: 13-35mm at a fingertip in the first
    // tick of a still hold. (2) With a few hundredths of cost still standing on the HARD rows the
    // pose read as "a task unmet" — no saddle, but the retry below kicked the straight knees of a
    // standing figure, and the kicked descent, converged, came out cheaper with the arms in
    // another of their poses: 7-10cm in a tick. Continued from where it stood, the descent
    // converges where it is. Only with a compliant row within its margin at that pose (one more
    // reading of the plane source on a tick that did not converge): every drag without skin
    // contact solves exactly as it did. IK_JS_RETRY_NO_CONTINUE is the A/B.
    if (!kRetryNoContinue && !result.converged && problem.planeSource) {
        Frames frames;
        forwardKinematics(pose, frames);
        std::vector<JointPlaneTask>& planes = m_ws.retryPlanes;
        planes.clear();
        problem.planeSource(frames, planes);
        bool contact = false;
        for (const JointPlaneTask& row : planes) {
            contact = contact || row.compliant;
        }
        if (contact) {
            const int spent = result.iterations;
            result = descend(pose, problem, settings);
            work += result.work;
            result.iterations += spent;
            if (kRetryTrace) {
                std::fprintf(stderr, "[js-retry] continued a descent that ran out of iterations beside a contact: %d iterations, %s\n",
                             result.iterations, result.converged ? "converged" : "still not converged");
            }
        }
    }
    const double taskCost = kNoFoldRetry ? 0.0 : unmet();
    if (!kNoFoldRetry && taskCost > kFoldTaskCost) {
        if (kRetryTrace) {
            Frames frames;
            forwardKinematics(pose, frames);
            std::fprintf(stderr, "[js-retry] cost %.4f posture %.4f soft %.4f:", result.cost, postureCost(pose, problem), softCost(pose, problem));
            for (std::size_t p = 0; p < problem.positions.size(); ++p) {
                const JointPositionTask& task = problem.positions[p];
                const std::size_t tb = static_cast<std::size_t>(task.bone);
                const glm::dvec3 e = (targetOf(task, frames, m_ws.posRide, p) - (frames.pos[tb] + frames.rot[tb] * task.offset)) * task.axisScale;
                if (task.weight >= kStallRowWeight && task.weight * glm::dot(e, e) > 1.0e-3) {
                    std::fprintf(stderr, " pos[bone %d w %.0e miss %.2fmm]", task.bone, task.weight, glm::length(e) * 1000.0);
                }
            }
            for (const JointOrientationTask& task : problem.orientations) {
                if (!task.perAxis && task.weight >= kStallRowWeight) {
                    const glm::dvec3 e = rotationVector(task.target * glm::transpose(frames.rot[static_cast<std::size_t>(task.bone)]));
                    if (task.weight * glm::dot(e, e) > 1.0e-3) {
                        std::fprintf(stderr, " orient[bone %d w %.0e err %.3fdeg]", task.bone, task.weight, glm::length(e) * kRadToDeg);
                    }
                }
            }
            std::fputc('\n', stderr);
        }
        // (The workspace's buffers: most ticks that come here kick nothing, and none of them
        // should allocate. `kicked` is the pose only once a channel is kicked; the descent below
        // refills lo and hi for itself.)
        std::vector<double>& lo = m_ws.lo;
        std::vector<double>& hi = m_ws.hi;
        dofBounds(problem, lo, hi);
        Pose& kicked = m_ws.kicked;
        bool  any = false;
        for (std::size_t j = 0; j < problem.dofs.size(); ++j) {
            const JointSolverDof& dof = problem.dofs[j];
            if (dof.foldSign == 0 || !dof.foldRetry) {
                continue;
            }
            const double bound = dof.foldSign > 0 ? lo[j] : hi[j];
            const double flexed = (dofValue(pose, dof) - bound) * dof.foldSign;
            if (flexed < kFoldNearStraight) {
                if (!any) {
                    kicked = pose;
                }
                setDofValue(kicked, dof, glm::clamp(bound + dof.foldSign * kFoldKick, lo[j], hi[j]));
                if (kRetryTrace) {
                    std::fprintf(stderr, "[js-retry]   kicks bone %d axis %d (flexed %.2f deg)\n", dof.bone, dof.axis, flexed * kRadToDeg);
                }
                any = true;
            }
        }
        // BESIDE A SKIN CONTACT THE RETRY IS RATIONED (2026-12-04). It must win by a twentieth
        // there (below), and it all but never does: on the base rig, over the whole harness,
        // 1,301 kicked descents beside a contact, sixteen iterations most of them, not one kept
        // — while in a drag with the wrists and the ankles tied it was three fifths of every
        // tick (17.8 ms a tick, 7.4 without it, the same poses to the last digit). A straight
        // limb's saddle can still stand beside a contact — on the rig whose knees stand a
        // little behind straight the skin phases keep seven of 392 — so the retry stays and is
        // made cheap: (1) its descent is GIVEN UP from its kRetryGiveUpAfter-th iteration on
        // (descend's DescentLimit), once it stands above the cost it has to beat at a pace that
        // will not bring it under: the RATIO its cost has fallen by over its last three
        // iterations, kept up for every iteration it has left. A kicked descent that comes back
        // to the basin it left crawls by then; one on its way somewhere cheaper is still
        // falling by tenths. MEASURED on 1,460 kicked descents of five bodies, thirty of them
        // kept (IK_JS_RETRY_TRACE prints each one's cost iteration by iteration): this rule
        // gives up none of the thirty and saves a third of the others' iterations. The two
        // before it each lost winners, and a lost winner is a limb left on its saddle until
        // the pull has built up: given up outright at the sixth iteration, one rig's were cut
        // off at 0.76 on their way from 1.1 to 0.32, against 0.35 to beat; and given up where
        // the cost stood four times over the mark at the sixth, or where the LAST step's gain
        // repeated would not cover the distance (a straight line under a curve that falls
        // geometrically), seven of the thirty — a crouch with wrists and ankles tied stood on
        // straight knees for fifteen ticks on one character, the hips 5cm behind their
        // cursor, and then folded 22cm at the shins in one tick;
        // (2) UNDER A TARGET THAT STANDS STILL a run of losses SITS CALLS OUT — one, three,
        // seven, fifteen at most — and the run is forgotten when the channels to kick are other
        // channels, when the unmet tasks cost a quarter more than at the last retry (a pull
        // building against a saddle), when no retry is called for at all, and with every new
        // drag (forgetContactMemory). Without a compliant row nothing here is read or written.
        constexpr int    kRetryGiveUpAfter = 4;
        constexpr int    kRetrySitsOutMost = 15;      // ... under a target that stands still
        constexpr int    kRetrySitsOutMostMoving = 0; // ... under one that moves: none (below)
        constexpr double kRetryTaskGrowth = 1.25;
        bool          sitsOut = false;
        std::uint64_t kickedKey = 1469598103934665603ull;
        if (any && compliantRows) {
            for (std::size_t j = 0; j < problem.dofs.size(); ++j) {
                const JointSolverDof& dof = problem.dofs[j];
                if (dof.foldSign != 0 && dof.foldRetry && dofValue(kicked, dof) != dofValue(pose, dof)) {
                    kickedKey = (kickedKey ^ (static_cast<std::uint64_t>(dof.bone) * 8u + static_cast<std::uint64_t>(dof.axis))) * 1099511628211ull;
                }
            }
            if (kickedKey != m_ws.retryKicked || taskCost > m_ws.retryTaskCost * kRetryTaskGrowth) {
                m_ws.retryLosses = 0;
                m_ws.retrySitsOut = 0;
            }
            if (!problem.targetStill) {
                m_ws.retrySitsOut = std::min(m_ws.retrySitsOut, kRetrySitsOutMostMoving); // (a long sit begun in a hold ends when the target moves on)
            }
            if (!kContactRetryEveryCall && m_ws.retrySitsOut > 0) {
                --m_ws.retrySitsOut;
                sitsOut = true;
                if (kRetryTrace) {
                    std::fprintf(stderr, "[js-retry]   sits this call out (%d losses running, %d more calls)\n", m_ws.retryLosses, m_ws.retrySitsOut);
                }
            }
        }
        if (!(any && compliantRows)) {
            m_ws.retryLosses = 0;
            m_ws.retrySitsOut = 0;
            m_ws.retryKicked = 0;
        }
        if (any && !sitsOut) {
            const double mustGainHere = compliantRows && !kRetryAnyGain ? kFoldKeepInContact : 1.0e-3;
            DescentLimit limit;
            limit.giveUpAfter = compliantRows && !kContactRetryRunsOut ? kRetryGiveUpAfter : 0;
            limit.giveUpAbove = result.cost * (1.0 - mustGainHere) - 1.0e-9;
            limit.deferStoodAt = !kContactBookkeepingOld;
            m_ws.stoodDeferred.clear();
            const double dampingBefore = m_ws.contactDamping;
            const int    freshLossesBefore = m_ws.freshLosses, freshSitsOutBefore = m_ws.freshSitsOut;
            const int    kinkLossesBefore = m_ws.kinkLosses, kinkSitsOutBefore = m_ws.kinkSitsOut;
            const Result retry = descend(kicked, problem, settings, &limit);
            work += retry.work;
            // (BESIDE A CONTACT THE KICKED DESCENT MUST WIN BY A REAL SHARE, kFoldKeepInContact.
            // Without one the pose is a function of its targets and two descents that differ by a
            // thousandth differ in nothing a user sees. With two skins against each other there are
            // many poses a hair apart in cost — tied hands lie against each other this way or that
            // — and under a cursor held out of reach, where the retry runs every tick, a kicked
            // descent that came out 0.66% cheaper had a tied hand turned 30 degrees about its
            // wrist: 67mm at a fingertip in one tick. A straight limb's saddle left behind is worth
            // far more than a twentieth of the cost.)
            const double mustGain = compliantRows && !kRetryAnyGain ? kFoldKeepInContact : 1.0e-3;
            const bool   won = retry.cost < result.cost * (1.0 - mustGain) - 1.0e-9;
            if (kRetryTrace) {
                std::fprintf(stderr, "[js-retry]   kicked descent: %d iterations, cost %.6f against %.6f (%s): %s\n", retry.iterations, retry.cost,
                             result.cost, compliantRows ? "beside a contact" : "no contact", won ? "KEPT" : "dropped");
                std::fprintf(stderr, "[js-retry]   its cost, iteration by iteration (the bar %.6g):", limit.giveUpAbove);
                for (const double c : gDescentCosts) {
                    std::fprintf(stderr, " %.5g", c);
                }
                std::fputc(10, stderr);
            }
            if (compliantRows) {
                m_ws.retryKicked = kickedKey;
                m_ws.retryTaskCost = taskCost;
                m_ws.retryLosses = won ? 0 : m_ws.retryLosses + 1;
                // (Under a MOVING target a loss says nothing about the next call — the problem is
                // another one, a pull building against a saddle — and no call is sat out: on the
                // newest rig a hand pushed into a thigh unlocked its knees 53mm in one tick, the
                // retry that would have let them go 27 a few ticks sooner sat out; and it costs
                // next to nothing, since a kicked descent that is going nowhere is given up at
                // its sixth iteration: the tied bench reads the same times with and without.)
                m_ws.retrySitsOut = won ? 0 : std::min(problem.targetStill ? kRetrySitsOutMost : kRetrySitsOutMostMoving, (1 << std::min(m_ws.retryLosses, 4)) - 1);
            }
            if (!won) {
                // (A kicked descent that is dropped leaves NOTHING behind — not the damping it came
                // to either: carried into the next call's descent it made that one step a hair
                // otherwise, and a held pose twitched a tenth of a millimetre every sixteenth tick,
                // each time the retry's sit ended — enough to keep it from ever being at rest.)
                m_ws.contactDamping = dampingBefore;
                if (!kContactBookkeepingOld) {
                    m_ws.freshLosses = freshLossesBefore; // (a dropped descent leaves nothing behind)
                    m_ws.freshSitsOut = freshSitsOutBefore;
                    m_ws.kinkLosses = kinkLossesBefore;
                    m_ws.kinkSitsOut = kinkSitsOutBefore;
                }
            } else if (problem.planesStoodAt && !m_ws.stoodDeferred.empty()) {
                problem.planesStoodAt(m_ws.stoodDeferred); // (kept: the poses it stood at are poses the body takes)
            }
            m_ws.stoodDeferred.clear();
            if (won) {
                const int spent = result.iterations;
                pose = kicked;
                result = retry;
                result.iterations += spent;
            }
        }
    } else {
        m_ws.retryLosses = 0; // (no task unmet: nothing to retry, and no run of losses)
        m_ws.retrySitsOut = 0;
        m_ws.retryKicked = 0;
    }
    result.work = work;
    return result;
}

JointSolver::Result JointSolver::descend(Pose& pose, const Problem& problem, const Settings& settings, const DescentLimit* limit) const {
    Result result;
    const std::size_t nDof = problem.dofs.size();
    if (nDof == 0 || m_bones.empty()) {
        result.converged = true;
        return result;
    }
    ++gSolverTime.descents;
    Workspace&           ws = m_ws;
    std::vector<double>& lo = ws.lo;
    std::vector<double>& hi = ws.hi;
    std::vector<double>& ref = ws.ref;
    ref.assign(nDof, 0.0);
    dofBounds(problem, lo, hi);
    for (std::size_t j = 0; j < nDof; ++j) {
        const JointSolverDof& dof = problem.dofs[j];
        ref[j] = dof.axis < 3 ? dof.reference * kDegToRad : dof.reference;
    }

    ComModel& com = ws.com;
    buildComModel(problem, com);
    // THE FK CACHE. The solver's skeleton is ALL the figure's bones, and between the trials of one
    // descent only the bones that own an Euler DoF of the problem turn in their parent's frame:
    // every other bone's local rotation — three trig rotations and the orient sandwich — is the
    // value the same expression gives again on the same pose. `local` holds the descent's pose's,
    // filled here; a trial recomputes the DoF bones' alone into `trialLocal`, and an accepted
    // trial hands those over. Refilled at every descent, so the fold retry's kicked pose and the
    // next tick's pose are covered; the chain products are what they were.
    const std::size_t        nBones = m_bones.size();
    std::vector<char>&       eulerDof = ws.eulerDof;
    std::vector<glm::dmat3>& local = ws.local;
    std::vector<glm::dmat3>& trialLocal = ws.trialLocal;
    eulerDof.assign(nBones, 0);
    for (const JointSolverDof& dof : problem.dofs) {
        if (dof.axis < 3) {
            eulerDof[static_cast<std::size_t>(dof.bone)] = 1;
        }
    }
    local.resize(nBones);
    trialLocal.resize(nBones);
    Frames& frames = ws.frames;
    frames.rot.resize(nBones);
    frames.pos.resize(nBones);
    for (std::size_t i = 0; i < nBones; ++i) {
        local[i] = localRotation(pose, i);
        placeBone(pose, i, local[i], frames);
    }
    std::vector<double>&         r = ws.r;
    std::vector<double>&         rTrial = ws.rTrial;
    std::vector<double>&         J = ws.J;
    std::vector<double>&         planeClear = ws.planeClear;
    std::vector<char>&           rowOff = ws.rowOff;
    std::vector<char>&           rowEntered = ws.rowEntered;
    std::vector<JointPlaneTask>& planes = ws.planes;
    planes = problem.planes;
    std::vector<JointPlaneTask>& trialPlanes = ws.trialPlanes;
    double cost0 = residuals(pose, frames, problem, planes, com, r) + postureCost(pose, problem);

    std::vector<double>& q = ws.q;
    std::vector<double>& pull = ws.pull;
    std::vector<double>& dInv = ws.dInv;
    std::vector<double>& step = ws.step;
    std::vector<double>& d0 = ws.d0;
    std::vector<double>& M = ws.M;
    std::vector<double>& rhs = ws.rhs;
    q.assign(nDof, 0.0);
    pull.assign(nDof, 0.0);
    dInv.assign(nDof, 0.0);
    step.assign(nDof, 0.0);
    d0.assign(nDof, 0.0);
    std::vector<char>& blocked = ws.blocked;
    blocked.assign(nDof, 0);
    // A DoF WHOSE STIFFNESS IS NOT FINITE IS FROZEN for the descent (blocked in every pass, and
    // left out of the posture cost). One such DoF used to inert the WHOLE solve, silently: its
    // step is inf / inf = NaN, a NaN step makes a NaN trial cost, no trial is ever accepted, and
    // the descent "converges" where it stands — a posture stiffness divided by a share of zero
    // once did exactly that to every lifted-foot drag. A caller's bug either way: it is said once
    // on stderr (and at every descent under IK_JS_LM_TRACE), and the other channels still solve.
    std::vector<char>& frozen = ws.frozen;
    frozen.assign(nDof, 0);
    for (std::size_t j = 0; j < nDof; ++j) {
        if (!std::isfinite(problem.dofs[j].stiffness)) {
            frozen[j] = 1;
            static bool said = false;
            if (!said || kLmTrace) {
                said = true;
                std::fprintf(stderr, "[js] bone %d axis %d: a posture stiffness that is not finite - the channel is frozen for this solve\n",
                             problem.dofs[j].bone, problem.dofs[j].axis);
            }
        }
    }
    Pose& trial = ws.trial;
    trial = pose;
    Frames& trialFrames = ws.trialFrames;
    double mu = 1e-4;
    // THE DAMPING BESIDE A SKIN CONTACT (2026-12-04; IK_JS_CONTACT_DAMPING_FRESH is the A/B). A
    // descent starts its damping at 1e-4 and lowers it a fifth after every step it takes at
    // first try. Beside a skin contact the damping that WORKS is one to forty — a contact
    // between two curved skins refuses every longer step — so each descent climbed there
    // through four to eight refused dampings (each of them a whole run of the passes and two
    // trials), and, once there, lowered it after every step and was refused again: three
    // trials an accepted step, in each of a tick's three descents. So, where the descent's
    // first rows hold a compliant one: it STARTS at the damping the last such descent was
    // working at (the solver's own memory, from call to call: forgetContactMemory); a damping
    // that is refused goes straight up to that one before it goes up by tens; it is lowered —
    // by a third — only after two steps running were taken at first try; and a step taken only
    // in part (its half, its ratio step) doubles it. Without a compliant row every line below
    // is what it was.
    bool   contactDescent = false;
    int    firstTries = 0;       // steps running that were taken whole at the first damping tried
    double dampingWorked = 0.0;  // the damping of the last step taken (what the next descent starts at)
    int    crawled = 0;          // steps running that took next to nothing off the cost
    // THE FRESH LADDER (2026-12-04). A remembered damping makes a descent short-sighted on
    // purpose, and there is a place where short sight finds nothing: a KINK of the skin's cost.
    // A cluster's row is on its deepest probe, and where two probes of one cluster stand equally
    // deep with their skins facing different ways — which is exactly where a descent on the
    // greater of two depths comes to rest — the model has one of them and every small step it
    // proposes sinks the other: refused at every damping from the remembered one up, while the
    // undamped step the descent used to begin with crosses the kink and is taken. (A hand joined at the wrist
    // to the other and taken up across the body stood 21cm from its cursor on one small
    // character, every tick a ladder of ten refusals from a damping of 100: IK_JS_LM_TRACE, a
    // wall of REJECTs whose cost rises in proportion to the step; IK_JS_TRIAL_PLANE_TRACE with
    // IK_JS_ROW_TRACE_AT named the row.) So a ladder that began above kFreshLadderAbove and
    // found no step — or a token one, at its sixth rung or later — is followed by ONE iteration
    // from kFreshDamping up to where it began, by tens: the rungs the memory skipped. A fresh
    // ladder that is refused too (a true rest) sits the next one, three, seven, fifteen out
    // while the target stands still. IK_JS_CONTACT_NO_FRESH_LADDER is the A/B.
    bool   freshNext = false;    // the next iteration climbs the fresh ladder
    double freshCeiling = 0.0;   // ... as far as this damping (where the remembered ladder began)
    // THE KINK'S OTHER ROWS — BUILT, MEASURED, AND NOT THE DEFAULT (2026-12-04, the same day;
    // IK_JS_CONTACT_KINK_ROWS=1 turns it on). What it is follows; why it is off: it was built
    // for a stall the in-app tied gallery showed (below), and by the time it worked the stall's
    // other causes had been found — a breast that never rested against the tied forearms, the
    // hand lay's reading — and with those mended the gallery passes without it (the worst tick
    // of its last gesture 62 mm without, 74 with). On the eight reference rigs it helps one
    // tied gesture and hurts another; on the 23 custom characters it makes four of them worse
    // in the joined and wrist-point phases (wrist points jumping 65-69 mm on three against gates of 30 to 50
    // that they pass without it, a tied hold that creeps for its whole two seconds on one, the
    // solver's work through a tied move 243 passes and trials against 175 on another: nine
    // failing rows where there are four without it) and costs a tenth to a third more work
    // through a tied move. A model that is told more proposes other steps, and on a knife edge
    // other is not better.
    // WHAT IT IS: the fresh ladder crosses a kink with one long step — and where the long steps are refused too
    // (they break the hard rows: a hand tied to the other and dragged over a thigh, every pin and
    // tie in the way of an undamped step) the descent stood still: every step from a tenth of a
    // micron to thirty centimetres refused for two ticks running while the target went on, and
    // the body caught up eleven centimetres at once when the kink let go. What the model lacks at
    // a kink is THE OTHER ROW: the probe that stands as deep as the cluster's deepest, a
    // centimetre from it, facing another way — the pose's rows have one of the two, and the rows
    // of any trial across the kink have the other. So an iteration whose ladder ends KINKED beside
    // a contact (refused, a token step, a step taken far up it: `kinked`, below) is followed by
    // ONE iteration — three times a descent at most — that linearizes with the
    // pose's rows AND the compliant rows the smallest refused trial made that the pose's set has
    // no twin of (the same bone against the same bone, a millimetre apart at most): a model
    // with both rows proposes a step that sinks neither, and the step is judged, as every step
    // is, by the cost of the pose it leads to under that pose's OWN rows — the cost is what it
    // was, the model alone is told more. Tried before the fresh ladder (one iteration against
    // six rungs of three trials); refused too, it sits the next one, three, seven, fifteen out
    // while the target stands still, as the fresh ladder does.
    std::vector<JointPlaneTask>& refusedRows = ws.refusedRows;
    std::vector<JointPlaneTask>& kinkRows = ws.kinkRows;
    bool   kinkNext = false;     // the next iteration linearizes with the kink's other rows
    double kinkDamping = 0.0;    // ... from this damping (where the refused ladder began)
    int    kinkTaken = 0;        // how many such iterations this descent has had
    bool   refusedHave = false;  // refusedRows holds a refused trial's rows, read in this iteration
    double refusedStep = 0.0;    // ... the step that trial took (the smallest read is kept)

    bool planesArePoses = false; // the planes are already this pose's own: the accepted trial's
    // (A pose the descent STANDS AT is told to whoever remembers its contacts — at once, or, for a
    // kicked descent that may yet be dropped, through the caller: DescentLimit::deferStoodAt.)
    const auto stoodAt = [&](const std::vector<JointPlaneTask>& rows) {
        if (!problem.planesStoodAt) {
            return;
        }
        if (limit != nullptr && limit->deferStoodAt) {
            for (const JointPlaneTask& row : rows) {
                if (row.compliant) {
                    ws.stoodDeferred.push_back(row);
                }
            }
            return;
        }
        problem.planesStoodAt(rows);
    };
    if (!kContactBookkeepingOld) {
        if (!problem.targetStill) {
            ws.freshSitsOut = 0; // (a sit-out begun in a hold ends when the target moves on, as the fold retry's does)
            ws.kinkSitsOut = 0;
        }
        if (limit != nullptr && limit->giveUpAfter > 0) {
            ws.costCurve.clear(); // (this descent's own curve, whichever iteration first reaches its give-up)
        }
    }
    for (int it = 0; it < settings.maxIterations; ++it) {
        if (problem.planeSource && !planesArePoses) {
            // Fresh tangent planes for this linearization, the reference cost read under them:
            // a pose's cost is the cost under ITS rows (a trial's too — see the halving loop,
            // which hands an accepted trial's rows on to the next linearization).
            gSolverTime.start();
            planes.clear();
            problem.planeSource(frames, planes);
            stoodAt(planes);
            cost0 = residuals(pose, frames, problem, planes, com, r) + postureCost(pose, problem);
            gSolverTime.stop(SolverTimeTrace::PlanesAtLinearization);
        }
        planesArePoses = false;
        const double costAtLinearization = cost0;
        const bool freshLadder = freshNext;
        freshNext = false;
        if (!contactDescent && !kContactDampingFresh) {
            // (A contact, not a neighbour: a compliant row in its skin or within kContactTouch of it.
            // A hand that hangs beside its thigh stands within the rows' two-centimetre margin for
            // as long as it hangs, and is no contact. Asked at every linearization until it is one:
            // a descent that COMES to touch on its way — a trunk bowed down onto tied hands — is a
            // contact descent from there on, and keeps the damping it had come to.)
            constexpr double kContactTouch = 0.001;
            for (const JointPlaneTask& plane : planes) {
                if (plane.compliant && !contactDescent) {
                    glm::dvec3 x, P, nrm;
                    planeInWorld(plane, frames, x, P, nrm);
                    contactDescent = glm::dot(nrm, P - x) > -kContactTouch;
                }
            }
            if (it == 0 && contactDescent && ws.contactDamping > 0.0) {
                mu = std::min(std::max(ws.contactDamping, 1e-4), kContactDampingMost);
            }
        }
        if (freshLadder) {
            mu = kFreshDamping;
            if (kLmTrace) {
                std::fprintf(stderr, "[lm] it=%d: the fresh ladder, as far as mu=%.3g\n", it, freshCeiling);
            }
        }
        const bool        kinkIteration = kinkNext;
        const std::size_t ownPlanes = planes.size();
        kinkNext = false;
        refusedHave = false;
        if (kinkIteration) {
            // (After cost0, which is the pose's cost under its OWN rows: the kink's other rows are
            // the model's alone.)
            planes.insert(planes.end(), kinkRows.begin(), kinkRows.end());
            mu = kinkDamping;
            if (kLmTrace) {
                std::fprintf(stderr, "[lm] it=%d: with the kink's other rows (%zu), from mu=%.3g\n", it, kinkRows.size(), mu);
            }
        }
        const double ladderStart = mu;
        int          acceptedAt = -1; // the rung a step was taken at
        gSolverTime.start();
        linearize(pose, frames, problem, planes, com, r, J, &settings, &planeClear);
        gSolverTime.stop(SolverTimeTrace::Linearize);
        ++gSolverTime.iterations;
        const std::size_t rows = r.size();
        // A ONE-SIDED row costs and asks nothing until its joint is THROUGH the surface, so the
        // linear model cannot see a surface a joint is resting exactly ON. Under load that never
        // happens (a pressed contact sits a micron inside: visible) — but a joint that comes to
        // rest AT a surface with nothing pressing it is a trap: every step the model proposes
        // goes through, the true cost rises by 1e7 x depth^2 against a cursor's bounded pull, and
        // only steps far smaller than ten dampings reach are downhill — the solve "converges"
        // where it stands. A flat foot slid along the floor (its ankle and eight toe joints
        // exactly at their clearances) stopped dead 4cm short of a cursor it could reach; a knee
        // resting on the other thigh's capsule held a crossing foot 5cm short. So a row IN
        // CONTACT (clear by less than kContactBand) comes INTO the model when the step would
        // cross it, with the room it has (a negative residual): the step may use the room and
        // no more. Rows further out stay out, as ever — a capsule's tangent plane centimetres
        // from its surface is a poor stand-in for it, and brought in from there it held joints off
        // volumes they were sliding along.
        const std::size_t planeRow0 = 3 * problem.positions.size() + 3 * problem.orientations.size();
        std::vector<double>& rLinear = ws.rLinear;
        rLinear = r;
        // THE PASSES' ARITHMETIC, MADE TO RUN WIDE (2026-12-03; IK_JS_DENSE_PASSES is the A/B of the
        // cost — the answers are the same to the bit, and that is the whole point of how this is
        // written). A damping takes up to sixteen passes, each of which used to build
        // M = J D^-1 J^T + I afresh, pair of rows by pair of rows, as dot products — sums that
        // wait on themselves, one addition every four cycles — and to factor it the same way:
        // three fifths of a drag's time where skin presses on skin. Three things, none of which
        // changes a single operation or the order any one number is built in:
        //   - A ROW OF J TOUCHES ITS OWN CHAIN'S CHANNELS AND NO OTHER (a hand's row knows no
        //     leg): the columns a row has are kept as bits, and a product with a column it has
        //     not — an exact zero, which a sum begun at +0.0 does not notice — is not made;
        //   - A GRAM ROW AT A TIME, A COLUMN OF J AT A TIME: row a's products with every row
        //     b <= a are built together, each still taking its terms in the columns' order, so
        //     the additions of one column go to different numbers and do not wait on each other;
        //   - AN EPOCH: a row's products stand for as long as the Jacobian and D^-1 do, and
        //     most passes change WHICH rows are in the model and nothing else.
        // The factorization is turned the same way (choleskySolveWide).
        const std::size_t           nzWords = (nDof + 63) / 64;
        std::vector<std::uint64_t>& nz = ws.nz;
        std::vector<std::uint64_t>& freeCols = ws.freeCols;
        std::vector<double>&        gram = ws.gram;
        std::vector<std::uint32_t>& gramStamp = ws.gramStamp;
        std::vector<double>&        Jt = ws.Jt; // J by columns: column j is Jt[j * rows ..)
        if (!kDensePasses) {
            Jt.resize(nDof * rows);
            for (std::size_t a = 0; a < rows; ++a) {
                const double* Ja = J.data() + a * nDof;
                for (std::size_t j = 0; j < nDof; ++j) {
                    Jt[j * rows + a] = Ja[j];
                }
            }
            nz.assign(rows * nzWords, 0);
            for (std::size_t a = 0; a < rows; ++a) {
                const double* Ja = J.data() + a * nDof;
                for (std::size_t j = 0; j < nDof; ++j) {
                    if (Ja[j] != 0.0) {
                        nz[a * nzWords + (j >> 6)] |= std::uint64_t(1) << (j & 63);
                    }
                }
            }
            freeCols.assign(nzWords, 0);
            if (gram.size() != rows * rows || gramStamp.size() != rows || ws.gramEpoch > 0xfffffff0u) {
                gram.assign(rows * rows, 0.0);
                gramStamp.assign(rows, 0);
                ws.gramEpoch = 0;
            }
        }
        // (What a pass asks of a linearization and a damping is worked out ONCE for each — a
        // one-sided row's entry band here, a channel's D^-1 and posture step at the damping's
        // start: the same expressions, so the same numbers, not made sixteen times over.)
        std::vector<double>& planeBand = ws.planeBand;
        planeBand.resize(planes.size());
        for (std::size_t p = 0; p < planes.size(); ++p) {
            planeBand[p] = std::max(kContactBand, planes[p].reach) * std::sqrt(planes[p].weight);
        }
        std::vector<double>& dInvFree = ws.dInvFree;
        std::vector<double>& d0Free = ws.d0Free;
        dInvFree.resize(nDof);
        d0Free.resize(nDof);
        bool dofsBlockedLastPass = false;
        for (std::size_t j = 0; j < nDof; ++j) {
            q[j] = dofValue(pose, problem.dofs[j]);
            pull[j] = ref[j] - q[j];
        }
        bool accepted = false;
        double appliedMax = 0.0;
        double firstStep = 0.0; // the step the ladder's first trial took (what a step taken far up it is measured against)
        for (int attempt = 0; attempt < 10 && !accepted && !(freshLadder && mu >= freshCeiling); ++attempt) {
            blocked = frozen; // (nothing blocked but what is frozen for the whole descent: all zeros on finite input)
            r = rLinear;
            rowOff.assign(rows, 0);
            rowEntered.assign(rows, 0);
            for (std::size_t a = planeRow0; a < planeRow0 + planes.size(); ++a) {
                rowOff[a] = r[a] == 0.0 ? 1 : 0;
            }
            ++gSolverTime.attempts;
            gSolverTime.start();
            for (std::size_t j = 0; j < nDof; ++j) {
                const double s = std::max(problem.dofs[j].stiffness, 1e-9);
                const double d = s + mu * (problem.dofs[j].axis < 3 ? 1.0 : 25.0);
                dInvFree[j] = 1.0 / d;
                d0Free[j] = pull[j] * s / d;
            }
            for (int pass = 0; pass < 16; ++pass) {
                ++result.work; // (a pass: one factorization)
                ++gSolverTime.passes;
                gSolverTime.unsettled += pass == 15 ? 1 : 0;
                for (std::size_t j = 0; j < nDof; ++j) {
                    dInv[j] = blocked[j] ? 0.0 : dInvFree[j];
                    d0[j] = blocked[j] ? 0.0 : d0Free[j];
                }
                // rhs = r - J d0;  M = J D^-1 J^T + I — over the ACTIVE rows alone. (A row out
                // of the model used to stand in M as an identity row with a zero ask, factored
                // with the rest: its pivot is 1 and its every product with the active block is
                // +0.0, so the block's factorization — and the multipliers — are the same to the
                // last bit, at rows^3 for the whole where the active rows are often a third of it;
                // the plane rows are many and mostly out.) The multipliers are scattered back by
                // row (rhs: the active-set tests below read them by the full index).
                std::vector<std::size_t>& act = ws.act;
                act.clear();
                for (std::size_t a = 0; a < rows; ++a) {
                    if (!rowOff[a]) {
                        act.push_back(a);
                    }
                }
                const std::size_t nAct = act.size();
                gSolverTime.activeRows += static_cast<long long>(nAct);
                gSolverTime.rows += static_cast<long long>(rows);
                std::vector<double>& Jd = ws.Jd; // J D^-1 over the active rows, formed once a pass
                std::vector<double>& rhsAct = ws.rhsAct;
                rhsAct.assign(nAct, 0.0);
                if (kDensePasses) {
                    M.assign(nAct * nAct, 0.0);
                } else if (M.size() < nAct * nAct) {
                    M.resize(nAct * nAct); // (every entry of the block is written below: nothing to clear)
                }
                if (!kDensePasses) {
                    // (A new epoch where D^-1 is new: a damping's first pass, and the pass after
                    // channels were frozen at their limits.)
                    if (pass == 0 || dofsBlockedLastPass) {
                        ++ws.gramEpoch;
                        ++gSolverTime.epochs;
                        for (std::size_t w = 0; w < nzWords; ++w) {
                            freeCols[w] = 0;
                        }
                        for (std::size_t j = 0; j < nDof; ++j) {
                            if (!blocked[j]) {
                                freeCols[j >> 6] |= std::uint64_t(1) << (j & 63);
                            }
                        }
                    }
                    const std::uint32_t epoch = ws.gramEpoch;
                    // rhs = r - J d0, every row at once and a column of J at a time: each row's
                    // sum takes its terms in the columns' order, as the row-by-row loop does.
                    std::vector<double>& rhsAll = ws.rhsAll;
                    rhsAll.assign(r.begin(), r.begin() + static_cast<std::ptrdiff_t>(rows));
                    {
                        double* const __restrict out = rhsAll.data();
                        for (std::size_t j = 0; j < nDof; ++j) {
                            const double                   dj = d0[j];
                            const double* const __restrict col = Jt.data() + j * rows;
                            for (std::size_t a = 0; a < rows; ++a) {
                                out[a] -= col[a] * dj;
                            }
                        }
                    }
                    for (std::size_t i = 0; i < nAct; ++i) {
                        const std::size_t a = act[i];
                        rhsAct[i] = rhsAll[a];
                        double* const __restrict G = gram.data() + a * rows; // row a . D^-1 . row b, for b <= a
                        if (gramStamp[a] != epoch) {
                            const double*        Ja = J.data() + a * nDof;
                            const std::uint64_t* nzA = nz.data() + a * nzWords;
                            for (std::size_t b = 0; b <= a; ++b) {
                                G[b] = 0.0;
                            }
                            for (std::size_t w = 0; w < nzWords; ++w) {
                                for (std::uint64_t bits = nzA[w] & freeCols[w]; bits != 0; bits &= bits - 1) {
                                    const std::size_t              j = (w << 6) + static_cast<std::size_t>(lowestBit(bits));
                                    const double                   jd = Ja[j] * dInv[j];
                                    const double* const __restrict col = Jt.data() + j * rows;
                                    for (std::size_t b = 0; b <= a; ++b) {
                                        G[b] += jd * col[b];
                                    }
                                }
                            }
                            gramStamp[a] = epoch;
                            ++gSolverTime.gramMisses;
                        } else {
                            ++gSolverTime.gramHits;
                        }
                        double* const Mi = M.data() + i * nAct;
                        for (std::size_t bi = 0; bi <= i; ++bi) {
                            const double m = G[act[bi]];
                            Mi[bi] = m;
                            M[bi * nAct + i] = m;
                        }
                        Mi[i] += 1.0;
                    }
                } else {
                Jd.resize(nAct * nDof);
                for (std::size_t i = 0; i < nAct; ++i) {
                    const double* Ja = J.data() + act[i] * nDof;
                    double*       Jdi = Jd.data() + i * nDof;
                    double acc = r[act[i]];
                    for (std::size_t j = 0; j < nDof; ++j) {
                        acc -= Ja[j] * d0[j];
                        Jdi[j] = Ja[j] * dInv[j];
                    }
                    rhsAct[i] = acc;
                    for (std::size_t bi = 0; bi <= i; ++bi) {
                        const double* Jb = J.data() + act[bi] * nDof;
                        double m = 0.0;
                        for (std::size_t j = 0; j < nDof; ++j) {
                            m += Jdi[j] * Jb[j];
                        }
                        M[i * nAct + bi] = m;
                        M[bi * nAct + i] = m;
                    }
                    M[i * nAct + i] += 1.0;
                }
                } // (the dense passes: IK_JS_DENSE_PASSES)
                const auto cholBegan = gSolverTime.on ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
                const bool cholOk = nAct == 0 || (kDensePasses ? choleskySolve(M, rhsAct, static_cast<int>(nAct))
                                                               : choleskySolveWide(M, rhsAct, static_cast<int>(nAct), ws.cholCol));
                if (gSolverTime.on) {
                    gSolverTime.cholSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - cholBegan).count();
                }
                if (!cholOk) {
                    std::fill(rhsAct.begin(), rhsAct.end(), 0.0); // posture-only step
                }
                rhs.assign(rows, 0.0);
                for (std::size_t i = 0; i < nAct; ++i) {
                    rhs[act[i]] = rhsAct[i];
                }
                if (!kDensePasses) {
                    // (J^T times the multipliers, row by row: each channel's sum takes its terms in
                    // the rows' own order, as the column-by-column loop below does, and the
                    // channels no longer wait on one another.)
                    std::vector<double>& lift = ws.lift;
                    lift.assign(nDof, 0.0);
                    double* const __restrict up = lift.data();
                    for (std::size_t i = 0; i < nAct; ++i) {
                        const double* const __restrict Ja = J.data() + act[i] * nDof;
                        const double                   m = rhsAct[i];
                        for (std::size_t j = 0; j < nDof; ++j) {
                            up[j] += Ja[j] * m;
                        }
                    }
                    for (std::size_t j = 0; j < nDof; ++j) {
                        step[j] = d0[j] + dInv[j] * lift[j];
                    }
                } else {
                for (std::size_t j = 0; j < nDof; ++j) {
                    double acc = 0.0;
                    for (std::size_t i = 0; i < nAct; ++i) {
                        acc += J[act[i] * nDof + j] * rhsAct[i];
                    }
                    step[j] = d0[j] + dInv[j] * acc;
                }
                }
                // Active set: a channel AT its limit whose step points outward is frozen.
                bool grew = false;
                dofsBlockedLastPass = false;
                for (std::size_t j = 0; j < nDof; ++j) {
                    if (blocked[j]) {
                        continue;
                    }
                    // ... and so is a channel a HAIR inside its limit whose step would go far past
                    // it (its room under a fiftieth of the step): the projection below clamps such
                    // a step to nothing, the model has counted on all of it, and — the pose
                    // unchanged by a rejected step — no damping ever makes the step small enough
                    // to fit: a wall of REJECTs for good. A custom character's shin, its side-bend
                    // channel 0.0004 degrees inside its 5-degree limit after the first tick of a
                    // crouch, locked both legs straight: the hips did not come down a millimetre
                    // under a cursor half a metre below them. (IK_JS_EXACT_ACTIVE_SET is the A/B.)
                    const double hair = kExactActiveSet ? 0.0 : 0.02 * std::abs(step[j]);
                    if ((q[j] <= lo[j] + std::max(1e-9, hair) && step[j] < 0.0) ||
                        (q[j] >= hi[j] - std::max(1e-9, hair) && step[j] > 0.0)) {
                        blocked[j] = 1;
                        grew = true;
                        dofsBlockedLastPass = true;
                    }
                }
                // ... and a clear one-sided row the step would cross comes into the model — and
                // goes back out if, with the others in, it ends up PULLING its joint toward the
                // surface (its residual after the step is the row's multiplier: negative = the
                // joint ends clear and the row is an attraction, which a surface is not). ONE
                // change of a kind per pass, drops first: out, a pulling row's joint can only end
                // further from its surface — but only with every other row as it was (dropped
                // together, or dropped while others entered, rows came straight back across, ran
                // out of entries, and the step went through the floor: every attempt rejected, a
                // "converged" pose 2cm short of the one the solve had always found).
                if (!grew && !kNoRowActive) {
                    std::size_t drop = rows;
                    for (std::size_t a = planeRow0; a < planeRow0 + planes.size(); ++a) {
                        if (!rowOff[a] && rowEntered[a] && rhs[a] < -1e-9 && (drop == rows || rhs[a] < rhs[drop])) {
                            drop = a;
                        }
                    }
                    if (drop != rows) {
                        rowOff[drop] = 1;
                        r[drop] = 0.0;
                        grew = true;
                    }
                }
                if (!grew && !kNoRowActive) {
                    for (std::size_t a = planeRow0; a < planeRow0 + planes.size(); ++a) {
                        const double band = planeBand[a - planeRow0];
                        if (!rowOff[a] || rowEntered[a] >= 4 || planeClear[a] < -band) {
                            continue;
                        }
                        double predicted = planeClear[a];
                        if (!kDensePasses) {
                            // (The row's own channels alone, in their order: a column the row has
                            // not is a product of exactly zero, and a blocked channel's term was
                            // a literal zero — neither moves the sum. freeCols is this pass's
                            // `blocked`: no channel was blocked in a pass that gets here.)
                            const double* const  Ja = J.data() + a * nDof;
                            const std::uint64_t* nzA = nz.data() + a * nzWords;
                            for (std::size_t w = 0; w < nzWords; ++w) {
                                for (std::uint64_t bits = nzA[w] & freeCols[w]; bits != 0; bits &= bits - 1) {
                                    const std::size_t j = (w << 6) + static_cast<std::size_t>(lowestBit(bits));
                                    predicted -= Ja[j] * step[j];
                                }
                            }
                        } else {
                            for (std::size_t j = 0; j < nDof; ++j) {
                                predicted -= blocked[j] ? 0.0 : J[a * nDof + j] * step[j];
                            }
                        }
                        if (predicted > 1e-9) {
                            rowOff[a] = 0;
                            ++rowEntered[a];
                            r[a] = planeClear[a];
                            grew = true;
                        }
                    }
                }
                if (!grew) {
                    break;
                }
                if (kLmTrace && pass == 15) {
                    std::fprintf(stderr, "[lm] the active set did not settle in 16 passes (%zu plane rows)", planes.size());
                    std::fputc(10, stderr);
                }
            }
            gSolverTime.stop(SolverTimeTrace::Passes);
            // (... or a compliant row the step's model has had to take IN: a skin the step would
            // cross is a skin the descent is working against, however far off it stood when the
            // descent began — a trunk bowed down onto tied hands ran its sixteen iterations and
            // sixteen more with a hundred and thirty rows in the band, none of them within the
            // millimetre, every second damping refused.)
            if (!contactDescent && !kContactDampingFresh) {
                for (std::size_t a = planeRow0; a < planeRow0 + planes.size() && !contactDescent; ++a) {
                    contactDescent = planes[a - planeRow0].compliant && !rowOff[a];
                }
            }
            // Trust bound: the whole step scaled (direction kept) to the per-iteration caps.
            double scale = 1.0;
            for (std::size_t j = 0; j < nDof; ++j) {
                if (blocked[j]) {
                    step[j] = 0.0;
                    continue;
                }
                const double cap =
                    problem.dofs[j].axis < 3 ? settings.maxStepRad : settings.maxStepMeters;
                const double mag = std::abs(step[j]);
                if (mag * scale > cap) {
                    scale = cap / mag;
                }
            }
            // ... and the RATIO TEST (2026-09-22): the largest fraction of the step that keeps every
            // channel inside its box. The trial clamps each channel to its limit, and a channel
            // the model counts on — a compensator: the toes' pitch keeping the toe tips on the
            // floor while a tucked foot rolls onto its ball, asked 20 degrees with 7 left — is
            // then clamped ALONE, the rest of the step taken in full, and the model's prediction
            // broken by exactly the part it lost: seven rejected dampings a tick, the solve out
            // of iterations, a kneeling knee stalled 13cm behind its goal (a half-size character's
            // half kneel found its height through 85 degrees of thigh abduction instead, the foot
            // flung above the knee). The hair rule above blocks a channel with under 2% of its
            // ask; one with more is taken to its bound and no further, the whole step scaled so
            // the model holds for it, and blocked at the next pass. Tried THIRD, after the full
            // and the half step have failed clamped: where the clamped channel was not
            // load-bearing the full step is the faster one. IK_JS_NO_RATIO_STEP is the A/B.
            double ratio = 1.0;
            for (std::size_t j = 0; j < nDof && !kNoRatioStep; ++j) {
                if (blocked[j] || std::abs(step[j]) < 1e-12) {
                    continue;
                }
                const double asked = step[j] * scale;
                const double room = asked > 0.0 ? hi[j] - q[j] : q[j] - lo[j];
                if (room < std::abs(asked)) {
                    ratio = std::min(ratio, std::max(0.0, room) / std::abs(asked));
                }
            }
            // Backtracking along the step: a Gauss-Newton direction descends for a short
            // enough step, and halving it is cheaper than re-solving at a higher damping (which
            // barely shortens a step the hard rows dictate).
            for (int halving = 0; halving < 3 && !accepted; ++halving) {
                if (halving == 2 && (kNoRatioStep || ratio >= 0.5 || ratio <= 0.0)) {
                    break; // (the half step was already inside the box, or nothing is)
                }
                ++result.work; // (a trial: the pose's kinematics and its cost)
                const double factor = halving < 2 ? scale * std::pow(0.5, halving) : scale * ratio;
                gSolverTime.start();
                trial = pose;
                double maxApplied = 0.0;
                for (std::size_t j = 0; j < nDof; ++j) {
                    const double v = glm::clamp(q[j] + step[j] * factor, lo[j], hi[j]);
                    maxApplied = std::max(maxApplied, std::abs(v - q[j]));
                    setDofValue(trial, problem.dofs[j], v);
                }
                // (The trial's frames, through the FK cache: see the top of this function.)
                trialFrames.rot.resize(nBones);
                trialFrames.pos.resize(nBones);
                for (std::size_t i = 0; i < nBones; ++i) {
                    if (eulerDof[i]) {
                        trialLocal[i] = localRotation(trial, i);
                    }
                    placeBone(trial, i, eulerDof[i] ? trialLocal[i] : local[i], trialFrames);
                }
                // A TRIAL IS JUDGED BY THE ROWS IT MAKES (2026-09-28; IK_JS_STALE_TRIAL_PLANES is
                // the A/B). The one-sided rows are regenerated per linearization, within a margin
                // of each surface — and a step of 20 degrees at a shoulder moves its elbow 9cm:
                // from outside the margin, where there is no row, to 15mm INSIDE the chest. Judged
                // by the rows of the pose it left, that trial cost 211 against 245 and was taken;
                // the next linearization read the same pose at 4900, threw the arm back out past
                // the margin, and the one after took it in again — a two-cycle, sixteen iterations
                // a tick, the pose left wherever the count ran out (a custom character's prone
                // descent: her upper arms wedged between the chest and hands that had let go, the
                // head thrown 258mm when the cycle broke). The true cost of a pose is the cost
                // under ITS rows.
                gSolverTime.stop(SolverTimeTrace::TrialKinematics);
                // ... AND IS READ AS CHEAPLY AS ITS VERDICT ALLOWS (2026-12-03; IK_JS_FULL_TRIAL_PLANES
                // is the cost's A/B, the verdicts being the same to the bit). Two trials in three
                // are refused in a drag that presses skin on skin, and each used to pay for a
                // whole reading of the rows — every probe within the margin of every skin. A
                // cost is a sum of terms none of which is negative, so: (1) a trial that costs
                // more than the pose it would replace BEFORE a single one-sided row is counted is
                // refused unread (the 1e-9 is a million times what the two sums' rounding can
                // differ by); (2) any other is judged by the rows its cost is made of
                // (Problem::planeCostSource: the rows it is inside, in their own order — a row a
                // pose stands clear of adds nothing to the sum, so the sum is the same sum), and
                // (3) only a trial that is ACCEPTED is read in full, for the linearization that
                // follows and for whoever remembers its contacts (Problem::planesStoodAt).
                const std::vector<JointPlaneTask>* judgedBy = &planes;
                bool   refusedUnread = false;
                bool   costRowsOnly = false; // trialPlanes holds planeCostSource's rows
                double bare = 0.0;
                if (problem.planeSource && !kStaleTrialPlanes) {
                    const bool lean = !kFullTrialPlanes && !problem.trialsReadInFull && !kTrialPlaneTrace && !kRowTrace;
                    if (lean) {
                        gSolverTime.start();
                        bare = residuals(trial, trialFrames, problem, kNoRows, com, rTrial) + postureCost(trial, problem);
                        refusedUnread = bare >= cost0 * (1.0 + 1.0e-9);
                        gSolverTime.stop(SolverTimeTrace::TrialCost);
                    }
                    if (!refusedUnread) {
                        gSolverTime.start();
                        trialPlanes.clear();
                        // (An iteration's FIRST trial is read in full: four in five of them are
                        // accepted, and an accepted trial judged by its cost rows is read twice.)
                        costRowsOnly = lean && static_cast<bool>(problem.planeCostSource) && !(attempt == 0 && halving == 0);
                        if (costRowsOnly) {
                            problem.planeCostSource(trialFrames, trialPlanes);
                        } else {
                            problem.planeSource(trialFrames, trialPlanes);
                        }
                        judgedBy = &trialPlanes;
                        gSolverTime.stop(SolverTimeTrace::PlanesAtTrial);
                    }
                }
                gSolverTime.start();
                const double costTrial =
                    refusedUnread ? bare : residuals(trial, trialFrames, problem, *judgedBy, com, rTrial) + postureCost(trial, problem);
                gSolverTime.stop(SolverTimeTrace::TrialCost);
                ++gSolverTime.trials;
                gSolverTime.refused += costTrial < cost0 ? 0 : 1;
                gSolverTime.unread += refusedUnread ? 1 : 0;
                if (kBlockedTrace && it == 0 && attempt == 0 && halving == 0) {
                    for (std::size_t j = 0; j < blocked.size(); ++j) {
                        if (blocked[j]) {
                            std::fprintf(stderr, "[js-blocked] bone %d axis %d [%.1f, %.1f]\n", problem.dofs[j].bone, problem.dofs[j].axis,
                                         problem.dofs[j].minDeg, problem.dofs[j].maxDeg);
                        }
                    }
                }
                if (kLmTrace) {
                    int nBlocked = 0;
                    for (const char b : blocked) {
                        nBlocked += b ? 1 : 0;
                    }
                    std::fprintf(stderr,
                                 "[lm] it=%d try=%d/%d mu=%.3g factor=%.3g blocked=%d step=%.3g cost %.9g -> %.9g%s\n",
                                 it, attempt, halving, mu, factor, nBlocked, maxApplied, cost0, costTrial,
                                 costTrial < cost0 ? " ok" : refusedUnread ? " REJECT (before its rows were read)" : " REJECT");
                }
                if (kTrialPlaneTrace && costTrial >= cost0 && judgedBy == &trialPlanes && (kRowTraceAt >= 0 ? attempt == kRowTraceAt : attempt == 0 || attempt == 9) && halving == 0) {
                    traceTrialPlanes(attempt, cost0, costTrial, trial, problem, com, planes, trialPlanes, frames, trialFrames);
                }
                if (kRowTrace && costTrial >= cost0 &&
                    ((attempt == 9 && halving == 1 && kRowTraceAt < 0) || (kRowTraceFirst && attempt == 0 && halving == 0) || (attempt == kRowTraceAt && halving == 0))) {
                    traceRows(pose, trial, problem, com, planes, frames, trialFrames, J, q, step, factor, lo, hi, blocked, rows);
                }
                if (attempt == 0 && halving == 0) {
                    firstStep = maxApplied;
                }
                if (!(costTrial < cost0) && judgedBy == &trialPlanes && contactDescent && !kinkIteration && kContactKinkRows &&
                    (!refusedHave || maxApplied < refusedStep)) {
                    refusedRows = trialPlanes; // (the smallest refused trial that was read: where a kink's other rows are found)
                    refusedStep = maxApplied;
                    refusedHave = true;
                }
                if (costTrial < cost0) {
                    if (judgedBy == &trialPlanes) {
                        if (costRowsOnly) {
                            gSolverTime.start();
                            trialPlanes.clear();
                            problem.planeSource(trialFrames, trialPlanes); // (the rows in full: the next linearization's)
                            gSolverTime.stop(SolverTimeTrace::PlanesAtTrial);
                        }
                        stoodAt(trialPlanes);
                    }
                    // (The accepted trial SWAPPED in, not copied: `trial` is reassigned from the pose
                    // before its next use, and `trialFrames` recomputed.)
                    pose.eulerDeg.swap(trial.eulerDeg);
                    pose.translation.swap(trial.translation);
                    frames.rot.swap(trialFrames.rot);
                    frames.pos.swap(trialFrames.pos);
                    for (std::size_t i = 0; i < nBones; ++i) {
                        if (eulerDof[i]) {
                            local[i] = trialLocal[i]; // (the pose's local rotations are the trial's now)
                        }
                    }
                    cost0 = costTrial;
                    accepted = true;
                    acceptedAt = attempt;
                    appliedMax = maxApplied;
                    if (judgedBy == &trialPlanes) {
                        planes.swap(trialPlanes); // (the next linearization's: no second reading)
                        planesArePoses = true;
                    }
                    if (contactDescent) {
                        dampingWorked = mu;
                        if (halving == 0 && attempt == 0) {
                            // (... or at once after a step that took a tenth off the cost: far from rest.)
                            if (++firstTries >= 2 || costAtLinearization - cost0 > 0.1 * costAtLinearization) {
                                mu = std::max(mu / 3.0, 1e-6);
                                firstTries = 0;
                            }
                        } else {
                            firstTries = 0;
                            if (halving > 0) {
                                mu = std::min(mu * 2.0, kContactDampingMost * 1.0e6);
                            }
                        }
                    } else if (halving == 0) {
                        mu = std::max(mu * 0.2, 1e-6);
                    }
                }
            }
            if (!accepted) {
                if (contactDescent && attempt == 0 && !freshLadder) {
                    firstTries = 0;
                    mu = std::max(mu * 3.0, std::min(ws.contactDamping, kContactDampingMost));
                } else {
                    mu = std::max(mu * 10.0, 1e-6);
                }
            }
        }
        // (What is carried to the next descent is the damping this one would have tried NEXT —
        // lowered where two steps running went through at the first try — not the one its last
        // step was taken at. A descent that the crawl ends after two small steps never lowers
        // its own damping, and carried as it stood the damping never came down from one tick to
        // the next either: a foot held out of reach against tied ankles crept toward its rest
        // at a millimetre a tick for two seconds, each tick's two steps a thirtieth of what an
        // undamped one would have been — it is at rest in a quarter of a second.)
        if (contactDescent && accepted) {
            ws.contactDamping = kContactDampingCarriesLast ? dampingWorked : mu;
        }
        result.iterations = it + 1;
        if (kRetryTrace) {
            if (it == 0) {
                gDescentCosts.clear();
            }
            gDescentCosts.push_back(cost0);
        }
        // (A ladder that found no step, or a token one: what the kink iteration and the fresh ladder answer.)
        const bool stalled = contactDescent && (!accepted || (acceptedAt >= kTokenAttempt && costAtLinearization - cost0 < kTokenGain * costAtLinearization));
        // (For the kink iteration a ladder has also found nothing when its step was taken at the
        // THIRD damping or later (kKinkRung: thirty times the damping it began with, and more), or
        // is under a hundredth of the one it first proposed: at a kink the working step is refused
        // rung after rung, and what is taken in the end — a few millionths of a radian — is worth
        // a ten-thousandth of the cost, which is no token by the fresh ladder's measure and no
        // progress by the hand's: micron steps for two ticks while the target moved on. The rung
        // is the surer sign of the two — far up the ladder the first step proposed is small
        // itself, and "a hundredth of it" is never reached: a descent that had climbed to a
        // damping of 600,000 took steps of five millionths for the rest of its tick, each a
        // fifth of what it had proposed, and a tied hand caught up 52 mm in the next.)
        constexpr double kKinkStepShare = 0.01;
        constexpr int    kKinkRung = 2;
        const bool       kinked = stalled ||
                                  (contactDescent && accepted && (acceptedAt >= kKinkRung || (acceptedAt > 0 && appliedMax < kKinkStepShare * firstStep)));
        // A STEP OF NOTHING, UNDER A STILL TARGET, IS A LOSS TOO (kStillGain; the kink iteration's
        // and the fresh ladder's alike). At rest against a kink there is always one more step
        // across it worth a thousandth of the cost — a millimetre or two at a fingertip — and an
        // escalation that "wins" it is tried again at once: a pose held with the wrists tied
        // twitched by that much five times a second for as long as it was held, and never came to
        // rest. The step is kept; the escalation that found it sits out as for a refusal, and
        // LONGER (three calls, fifteen, sixty-three: past the forty-five quiet ticks a held drag's
        // rest asks for), since unlike a refusal it moves the body each time it is tried.
        constexpr double kStillGain = 5.0e-3;
        const bool       stepOfNothing = accepted && problem.targetStill && costAtLinearization - cost0 < kStillGain * costAtLinearization;
        const auto       sitsOutFor = [](int losses, bool tookAStep) {
            return tookAStep ? std::min(63, (1 << std::min(2 * losses, 6)) - 1) : std::min(15, (1 << std::min(losses, 4)) - 1);
        };
        if (kinkIteration) {
            if (!accepted) {
                planes.resize(ownPlanes); // (the pose's own rows again: an accepted step swapped them for its own)
            }
            // (How it went: taken, nothing is remembered; refused, it sits out — see stepOfNothing.)
            const bool lost = kinked || stepOfNothing;
            ws.kinkLosses = lost ? ws.kinkLosses + 1 : 0;
            ws.kinkSitsOut = !lost || !problem.targetStill ? 0 : sitsOutFor(ws.kinkLosses, stepOfNothing && !kinked);
        }
        if (freshLadder) {
            // (How the fresh ladder went: taken, the memory is the damping it found; refused, it sits out.)
            const bool lost = !accepted || stepOfNothing;
            ws.freshLosses = lost ? ws.freshLosses + 1 : 0;
            ws.freshSitsOut = !lost || !problem.targetStill ? 0 : sitsOutFor(ws.freshLosses, accepted);
        } else {
            if (kinked && !kinkIteration && kContactKinkRows && refusedHave && it + 1 < settings.maxIterations) {
                // The compliant rows of the refused trial that the pose's rows have no twin of —
                // and, where the ladder did take its micron of a step, those of the pose it LEFT
                // (the accepted trial's rows were swapped in: the old pose's stand in trialPlanes):
                // a step that small can already stand across the kink, with the other row for its
                // deepest and the one the old pose had gone from its set.
                constexpr double      kTwinApart = 1.0e-3; // (two probes of one cluster stand a centimetre apart)
                constexpr std::size_t kKinkRowsMost = 16;
                kinkRows.clear();
                const auto twinIn = [&](const std::vector<JointPlaneTask>& set, const JointPlaneTask& row) {
                    for (const JointPlaneTask& other : set) {
                        if (other.bone == row.bone && other.refBone == row.refBone && glm::length(other.offset - row.offset) < kTwinApart) {
                            return true;
                        }
                    }
                    return false;
                };
                const auto otherRowsOf = [&](const std::vector<JointPlaneTask>& set) {
                    for (const JointPlaneTask& row : set) {
                        if (row.compliant && kinkRows.size() < kKinkRowsMost && !twinIn(planes, row) && !twinIn(kinkRows, row)) {
                            kinkRows.push_back(row);
                        }
                    }
                };
                otherRowsOf(refusedRows);
                if (accepted && planesArePoses) {
                    otherRowsOf(trialPlanes);
                }
                // (THREE such iterations a descent at most — IK_JS_CONTACT_KINK_MOST is the lever. The
                // first is what gets a stalled descent across a kink; past the third the descent is
                // crawling along one, each kink iteration buying a ladder's worth of trials for a
                // thousandth of the cost: uncapped, a tied hand taken to the side cost a third more
                // work a tick through its move on two rigs — 157 and 165 passes and trials where
                // three give 120 and 126 — for jumps no smaller. One, two, three, four and no cap
                // were each run on the tied gestures: the work falls with the cap, and the jumps
                // do not follow it either way.)
                static const int kKinkMost = std::getenv("IK_JS_CONTACT_KINK_MOST") != nullptr ? std::atoi(std::getenv("IK_JS_CONTACT_KINK_MOST")) : 3;
                if (!kinkRows.empty() && kinkTaken < kKinkMost) {
                    if (ws.kinkSitsOut > 0) {
                        --ws.kinkSitsOut;
                    } else {
                        ++kinkTaken;
                        kinkNext = true;
                        kinkDamping = ladderStart;
                        continue;
                    }
                }
            }
            if (stalled && !kContactNoFreshLadder && ladderStart > kFreshLadderAbove && it + 1 < settings.maxIterations) {
                if (ws.freshSitsOut > 0) {
                    --ws.freshSitsOut;
                } else {
                    freshNext = true;
                    freshCeiling = ladderStart;
                    continue;
                }
            }
        }
        // BESIDE A SKIN CONTACT A DESCENT THAT CRAWLS IS AT REST (2026-12-04; Problem::crawlShare,
        // the caller's: nothing while its target stands still). The cost of skin against skin is
        // rough at a ten-thousandth of itself (which
        // probe of a patch stands deepest changes with every small turn), so past its first five
        // or six steps a descent there neither converges nor gets anywhere: steps of a hundredth
        // of a degree, each worth a few parts in 100,000 of the cost, for as long as it has
        // iterations — and then once more, continued (solve()). Twenty-six of a tick's thirty-two
        // iterations bought a two-thousandth of the cost. Two steps running that each take less
        // than that share of the cost off it end the descent, converged: what is left of the
        // valley is the next tick's, which starts where this one stopped.
        if (contactDescent && accepted && problem.crawlShare > 0.0) {
            crawled = costAtLinearization - cost0 < problem.crawlShare * cost0 ? crawled + 1 : 0;
            // (... but not before the descent has had the iterations its SIZE affords,
            // Problem::crawlBudget over its one-sided rows: an iteration costs as the rows in the
            // band, so a hundred and thirty of them are cut at the sixth and thirty run to the
            // end. Cut whatever their size, the light ones — a foot or a knee drawn out against
            // tied ankles, two milliseconds a tick either way — left the rest of the body
            // centimetres behind where it rests, and it went on arriving for a second and more
            // after the cursor had stopped: at rest 30 to 83 ticks into a hold where the same
            // holds rested after 8.)
            const int least = problem.crawlBudget > 0.0
                                  ? std::clamp(static_cast<int>(problem.crawlBudget / std::max(static_cast<double>(planes.size()), 1.0)), 2, 16)
                                  : 0;
            if (crawled >= 2 && it + 1 >= least) {
                result.converged = true;
                break;
            }
        }
        if (!accepted) {
            result.converged = true; // no step improves the cost: a (local) minimum
            break;
        }
        if (appliedMax < settings.stepTolerance) {
            result.converged = true;
            break;
        }
        // (GIVEN UP — the fold retry's kicked descent beside a skin contact: from its
        // giveUpAfter-th iteration on, still above what it has to beat, and not going to get
        // there: the ratio its cost has fallen by over its last kGiveUpWindow iterations, kept
        // up for the iterations it has left, does not bring it under. See solve(), where the
        // rule's numbers and the two rules before it are.)
        if (limit != nullptr && limit->giveUpAfter > 0) {
            constexpr int kGiveUpWindow = 3;
            std::vector<double>& curve = ws.costCurve;
            if (kContactBookkeepingOld) {
                if (it == 0) {
                    curve.clear();
                }
            } else {
                // (An iteration that went on to a fresh ladder or a kink iteration never came
                // here: its place in the curve is the cost it left standing.)
                while (curve.size() < static_cast<std::size_t>(it)) {
                    curve.push_back(curve.empty() ? cost0 : curve.back());
                }
            }
            curve.push_back(cost0);
            if (it + 1 >= limit->giveUpAfter && it >= kGiveUpWindow && cost0 >= limit->giveUpAbove) {
                const std::size_t at = static_cast<std::size_t>(it - kGiveUpWindow);
                const double      before = at < curve.size() ? curve[at] : cost0; // (never past the curve's end, also under the A/B probe)
                const double ratio = before > 0.0 ? std::cbrt(cost0 / before) : 1.0; // per iteration, over the window
                if (ratio >= 1.0 || cost0 * std::pow(ratio, static_cast<double>(settings.maxIterations - (it + 1))) > limit->giveUpAbove) {
                    break; // (not converged, and not under what it had to beat)
                }
            }
        }
    }
    if (kGradTrace != nullptr) {
        traceGradient(std::atoi(kGradTrace), pose, problem, com, frames, planes, ref);
    }
    result.cost = cost0;
    return result;
}

// ---- descend's TRACES (each behind its env probe; they read the descent's state and change none
// of it but, for the gradient trace, the plane set a finished descent no longer needs).

// IK_JS_TRIAL_PLANE_TRACE: for a REJECTED trial, its cost under the linearization's rows beside its
// own, and every row of either set that costs at the trial — which surface the step ran into that
// the model had no row for.
void JointSolver::traceTrialPlanes(int attempt, double cost0, double costTrial, const Pose& trial, const Problem& problem,
                                   const ComModel& com, const std::vector<JointPlaneTask>& planes,
                                   const std::vector<JointPlaneTask>& trialPlanes, const Frames& frames,
                                   const Frames& trialFrames) const {
    std::vector<double> rStale;
    const double costStale = residuals(trial, trialFrames, problem, planes, com, rStale) + postureCost(trial, problem);
    std::fprintf(stderr, "[trial-planes] attempt %d: cost %.6g at the pose, %.6g at the trial under its own rows, %.6g under the pose's (%zu rows, %zu at the pose)\n",
                 attempt, cost0, costTrial, costStale, trialPlanes.size(), planes.size());
    const auto dump = [&](const char* label, const std::vector<JointPlaneTask>& set, const Frames& at) {
        for (const JointPlaneTask& plane : set) {
            glm::dvec3 point, onPlane, normal;
            planeInWorld(plane, at, point, onPlane, normal);
            const double depth = -glm::dot(point - onPlane, normal);
            if (depth > 1.0e-4 || (kAllNear && depth > -5.0e-3)) {
                std::fprintf(stderr, "[trial-planes]   %s: bone %d (offset %.3f %.3f %.3f) against %d, %.2fmm through, weight %.3g\n", label, plane.bone,
                             plane.offset.x, plane.offset.y, plane.offset.z, plane.refBone, depth * 1000.0, plane.weight);
            }
        }
    };
    dump("the pose's rows, at the pose", planes, frames);
    dump("the pose's rows, at the trial", planes, trialFrames);
    dump("the trial's rows, at the trial", trialPlanes, trialFrames);
}

// IK_JS_ROW_TRACE: which row did the model get wrong? For a rejected step, each row's true move
// against the model's, and the channels the trial clamped.
void JointSolver::traceRows(const Pose& pose, const Pose& trial, const Problem& problem, const ComModel& com,
                            const std::vector<JointPlaneTask>& planes, const Frames& frames, const Frames& trialFrames,
                            const std::vector<double>& J, const std::vector<double>& q, const std::vector<double>& step,
                            double factor, const std::vector<double>& lo, const std::vector<double>& hi,
                            const std::vector<char>& blocked, std::size_t rows) const {
    const std::size_t nDof = problem.dofs.size();
    // Which row did the model get wrong? Per row: its residual, what the model
    // predicted for it after this (tiny) step, and what it came to.
    const double p0 = postureCost(pose, problem), p1 = postureCost(trial, problem);
    std::fprintf(stderr, "[rows] posture %.9g -> %.9g; rows %zu (pos %zu, ori %zu, planes %zu)\n", p0, p1, rows,
                 problem.positions.size(), problem.orientations.size(), planes.size());
    for (std::size_t j = 0; j < nDof; ++j) {
        const double asked = q[j] + step[j] * factor;
        const double got = glm::clamp(asked, lo[j], hi[j]);
        if (std::abs(asked - got) > 1e-6) {
            std::fprintf(stderr, "[rows]   clamped: bone %d axis %d at %.4f asked %+.4f got %+.4f%s\n", problem.dofs[j].bone, problem.dofs[j].axis, q[j], step[j] * factor, got - q[j], blocked[j] ? " BLOCKED" : "");
        }
    }
    std::vector<double> rNow, rTrial; // (the trace's own: the descent's buffers are left as they are)
    residuals(pose, frames, problem, planes, com, rNow);
    residuals(trial, trialFrames, problem, planes, com, rTrial); // (row for row with the model's: the linearization's planes)
    for (std::size_t a = 0; a < rows && a < rTrial.size() && a < rNow.size(); ++a) {
        double moved = 0.0;
        for (std::size_t j = 0; j < nDof; ++j) {
            moved -= J[a * nDof + j] * step[j] * factor;
        }
        const double trueMoved = rTrial[a] - rNow[a];
        const double dTrue = rTrial[a] * rTrial[a] - rNow[a] * rNow[a];
        if (std::abs(trueMoved - moved) > 0.2 * std::abs(moved) + 1e-7 || std::abs(dTrue) > 1e-5) {
            const std::size_t posRows = problem.positions.size() * 3;
            const std::size_t oriRows = problem.orientations.size() * 3;
            const int rowBone = a < posRows ? problem.positions[a / 3].bone
                                : a < posRows + oriRows ? problem.orientations[(a - posRows) / 3].bone
                                : a < posRows + oriRows + planes.size() ? planes[a - posRows - oriRows].bone : -1;
            std::fprintf(stderr, "[rows]   row %zu (task %zu bone %d): r %.6g -> %.6g (model moved %+.3g, true %+.3g) cost %+.3g\n", a, a < posRows ? a / 3 : a, rowBone, rNow[a],
                         rTrial[a], moved, trueMoved, dTrue);
        }
    }
}

// IK_JS_GRAD_TRACE=<bone index>: at the end of a descent, what each row and the posture term ask
// of that bone's channels (the true gradient's terms, J^T r with r unbounded). @p planes is
// regenerated at the pose where the problem has a plane source.
void JointSolver::traceGradient(int bone, const Pose& pose, const Problem& problem, const ComModel& com, const Frames& frames,
                                std::vector<JointPlaneTask>& planes, const std::vector<double>& ref) const {
    const std::size_t nDof = problem.dofs.size();
    std::vector<double> rTrue, Jt;
    if (problem.planeSource) {
        planes.clear();
        problem.planeSource(frames, planes);
    }
    linearize(pose, frames, problem, planes, com, rTrue, Jt, nullptr, nullptr);
    for (std::size_t j = 0; j < nDof; ++j) {
        if (problem.dofs[j].bone != bone) {
            continue;
        }
        const double q0 = dofValue(pose, problem.dofs[j]);
        std::fprintf(stderr, "[grad] bone %d axis %d: value %.4f ref %.4f stiffness %.4g -> posture pull %+.4g (rows: pos %zu, ori %zu, planes %zu)\n",
                     bone, problem.dofs[j].axis, q0, ref[j], problem.dofs[j].stiffness,
                     problem.dofs[j].stiffness * (ref[j] - q0), problem.positions.size(), problem.orientations.size(),
                     planes.size());
        for (std::size_t a = 0; a < rTrue.size(); ++a) {
            const double g = Jt[a * nDof + j] * rTrue[a];
            if (std::abs(g) > 1e-3) {
                std::fprintf(stderr, "[grad]   row %zu: r %+.5g, J %+.5g -> asks %+.4g\n", a, rTrue[a], Jt[a * nDof + j], g);
            }
        }
    }
}

double JointSolver::jacobianError(const Pose& pose, const Problem& problem, int* worstRow, int* worstDof) const {
    const ComModel com = buildComModel(problem);
    Frames frames;
    forwardKinematics(pose, frames);
    std::vector<double> r, J;
    linearize(pose, frames, problem, problem.planes, com, r, J);
    const std::size_t nDof = problem.dofs.size();
    const std::size_t rows = r.size();
    double worst = 0.0;
    const double h = 1e-6;
    for (std::size_t j = 0; j < nDof; ++j) {
        Pose plus = pose, minus = pose;
        setDofValue(plus, problem.dofs[j], dofValue(pose, problem.dofs[j]) + h);
        setDofValue(minus, problem.dofs[j], dofValue(pose, problem.dofs[j]) - h);
        Frames fp, fm;
        forwardKinematics(plus, fp);
        forwardKinematics(minus, fm);
        std::vector<double> rp, rm;
        residuals(plus, fp, problem, problem.planes, com, rp);
        residuals(minus, fm, problem, problem.planes, com, rm);
        for (std::size_t a = 0; a < rows; ++a) {
            // The residual is (target - value): its derivative is MINUS the Jacobian's row.
            const double numeric = -(rp[a] - rm[a]) / (2.0 * h);
            if (std::abs(numeric - J[a * nDof + j]) > worst) {
                worst = std::abs(numeric - J[a * nDof + j]);
                if (worstRow != nullptr) {
                    *worstRow = static_cast<int>(a);
                }
                if (worstDof != nullptr) {
                    *worstDof = static_cast<int>(j);
                }
            }
        }
    }
    return worst;
}

} // namespace pose
