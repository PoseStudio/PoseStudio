// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureiksolvetrace.cpp
 * @brief The per-tick IK solve's PROBES (see armatureiksolve.cpp for the map): what a solve can print
 *        about itself under an environment variable. None of them changes the pose.
 *
 *   ikTraceStartCosts   IK_JS_START_COST_TRACE=<n>  the position rows that BEGIN a solve costing more than n
 *   ikTraceTasks        IK_JS_TASK_TRACE            the problem's rows by task and bone, before the solve
 *   ikSolveTraces       POSESTUDIO_IK_TRACE         the [js] line per solve (dofs, rows, iterations, cost, miss)
 *                       IK_JS_JACOBIAN_CHECK[=all]  a numeric check of the Jacobian at a solve that did not converge
 *                       IK_JS_FAR_ROWS[=mm]         the rows that end a solve far from their targets
 *                       IK_JS_COST_TRACE=<n>        the rows that END a solve costing more than n
 *                       IK_JS_POSE_TRACE            the posture bill: every unknown off its reference
 *
 * The stage files keep the traces that print a stage's own working values (IK_JS_KNEE_TRACE,
 * IK_JS_FOLLOW_TRACE, ...); the solver's own are in scene/ik/jointsolver.cpp. Qt-free (std + GLM).
 */

#include "armature.h"
#include "armatureiksolvestate.h"
#include "armatureiksolvetuning.h"

#include "jointsolver.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace pose {

/// IK_JS_START_COST_TRACE=<n>: the position rows that BEGIN a solve costing more than n — weight x miss^2 on
/// the pose as the last tick left it: which row a tick's rows have moved away from the pose, where
/// IK_JS_COST_TRACE shows what a solve ENDS fighting. Called by ikSolve before the solve.
void Armature::ikTraceStartCosts(const IkSolveScratch& s) const {
    static const char* kStartCost = std::getenv("IK_JS_START_COST_TRACE");
    if (kStartCost == nullptr) {
        return;
    }
    const JointSolver::Problem& problem = s.problem;
    static const double kFrom = std::max(1.0, std::atof(kStartCost));
    for (const JointPositionTask& task : problem.positions) {
        const std::size_t tb = static_cast<std::size_t>(task.bone);
        const glm::dvec3  at = glm::dvec3(glm::vec3(m_poseGlobal[tb][3])) + glm::dmat3(glm::mat3(m_poseGlobal[tb])) * task.offset;
        const glm::dvec3  e = (task.target - at) * task.axisScale;
        const double      cost = task.weight * glm::dot(e, e);
        if (cost > kFrom) {
            std::fprintf(stderr, "[js-start] position %s: (%.1f %.1f %.1f) mm off, weight %.4g, cost %.1f", m_boneNames[tb].c_str(), e.x * 1000.0,
                         e.y * 1000.0, e.z * 1000.0, task.weight, cost);
            std::fputc(10, stderr);
        }
    }
}

/// IK_JS_TASK_TRACE: the problem's rows by task, before the solve (which bone each position and
/// orientation row is on, and at what weight). Called by ikSolve at the top of the continuation.
void Armature::ikTraceTasks(const IkSolveScratch& s) const {
    static const bool kTaskTrace = std::getenv("IK_JS_TASK_TRACE") != nullptr;
    if (!kTaskTrace) {
        return;
    }
    const JointSolver::Problem& problem = s.problem;
    for (std::size_t i = 0; i < problem.positions.size(); ++i) {
        const JointPositionTask& pt = problem.positions[i];
        std::fprintf(stderr, "[js-task] position %zu bone %d (%s) weight %.3g huber %.3g axes(%.0f %.0f %.0f)", i, pt.bone,
                     pt.bone >= 0 && static_cast<std::size_t>(pt.bone) < m_boneNames.size() ? m_boneNames[static_cast<std::size_t>(pt.bone)].c_str() : "?",
                     pt.weight, pt.huber, pt.axisScale.x, pt.axisScale.y, pt.axisScale.z);
        std::fputc(10, stderr);
    }
    for (std::size_t i = 0; i < problem.orientations.size(); ++i) {
        const JointOrientationTask& ot = problem.orientations[i];
        std::fprintf(stderr, "[js-task] orientation %zu bone %d (%s) weight %.3g perAxis %d axisWeights(%.3g %.3g %.3g)", i, ot.bone,
                     ot.bone >= 0 && static_cast<std::size_t>(ot.bone) < m_boneNames.size() ? m_boneNames[static_cast<std::size_t>(ot.bone)].c_str() : "?",
                     ot.weight, ot.perAxis ? 1 : 0, ot.axisWeights.x, ot.axisWeights.y, ot.axisWeights.z);
        std::fputc(10, stderr);
    }
}

/// The solve's TRACES (POSESTUDIO_IK_TRACE, IK_JS_JACOBIAN_CHECK, IK_JS_FAR_ROWS, IK_JS_COST_TRACE, IK_JS_POSE_TRACE): probes only, no effect on the pose.
void Armature::ikSolveTraces(IkSolveScratch& s) {
    const int effector = s.effector;
    const JointSolver& solver = s.solver;
    const std::vector<IkEffector>& pins = s.pins;
    JointSolver::Problem& problem = s.problem;
    const glm::vec3*& goal = s.goal;
    JointSolver::Pose& pose = s.pose;
    JointSolver::Result& result = s.result;
    int& iterations = s.iterations;
    float& changed = s.changed;

    if (kIkTrace) {
        float pinErr = 0.0f;
        for (const IkEffector& pin : pins) {
            if (pin.node < 0 || static_cast<std::size_t>(pin.node) >= m_jsPinTarget.size()) {
                continue; // (a pin with no node holds nothing: every other reader of the pins skips it)
            }
            const std::size_t node = static_cast<std::size_t>(pin.node);
            pinErr = std::max(pinErr, glm::length(glm::vec3(m_poseGlobal[node][3]) - m_jsPinTarget[node]));
        }
        const float miss =
            goal != nullptr
                ? glm::length(glm::vec3(m_poseGlobal[static_cast<std::size_t>(effector)][3]) - *goal)
                : 0.0f;
        std::fprintf(stderr,
                     "[js] dofs=%zu rows=%zu it=%d conv=%d cost=%.6g miss=%.2fmm pin=%.3fmm moved=%.4f\n",
                     problem.dofs.size(),
                     problem.positions.size() * 3 + problem.orientations.size() * 3 + 1, iterations,
                     result.converged ? 1 : 0, result.cost, miss * 1000.0f, pinErr * 1000.0f, changed);
    }
    static const bool kJacobianCheck = std::getenv("IK_JS_JACOBIAN_CHECK") != nullptr;
    static const bool kJacobianCheckAll = kJacobianCheck && std::string(std::getenv("IK_JS_JACOBIAN_CHECK")) == "all";
    if (kJacobianCheck && (!result.converged || kJacobianCheckAll)) {
        // A solve that ran out of iterations or stalled: is a row's Jacobian wrong HERE?
        JointSolver::Problem fixedPlanes = problem;
        fixedPlanes.planeSource = nullptr;
        int row = -1, dofIndex = -1;
        const double worst = solver.jacobianError(pose, fixedPlanes, &row, &dofIndex);
        if (dofIndex >= 0) {
            const JointSolverDof& d = problem.dofs[static_cast<std::size_t>(dofIndex)];
            std::fprintf(stderr, "[js-jac] worst Jacobian error %.4g at row %d (pos rows %zu, ori rows %zu), dof %s axis %d",
                         worst, row, problem.positions.size() * 3, problem.orientations.size() * 3,
                         m_boneNames[static_cast<std::size_t>(d.bone)].c_str(), d.axis);
            std::fputc(10, stderr);
            if (row >= 0 && static_cast<std::size_t>(row) < problem.positions.size() * 3) {
                const JointPositionTask& task = problem.positions[static_cast<std::size_t>(row) / 3];
                std::fprintf(stderr, "[js-jac]   task on %s: weight %.4g huber %.4g axisScale (%.2f %.2f %.2f) offset (%.3f %.3f %.3f)",
                             m_boneNames[static_cast<std::size_t>(task.bone)].c_str(), task.weight, task.huber, task.axisScale.x,
                             task.axisScale.y, task.axisScale.z, task.offset.x, task.offset.y, task.offset.z);
                std::fputc(10, stderr);
            }
        }
    }
    static const bool kFarTrace = std::getenv("IK_JS_FAR_ROWS") != nullptr;
    if (kFarTrace) {
        // The position rows that end a solve further from their targets than a step's bounded ask
        // (5cm): the rows whose pull the ask's bound used to weaken (JointSolver::residuals).
        for (const JointPositionTask& task : problem.positions) {
            const std::size_t tb = static_cast<std::size_t>(task.bone);
            const glm::dvec3 at = glm::dvec3(glm::vec3(m_poseGlobal[tb][3])) +
                                  glm::dmat3(glm::mat3(m_poseGlobal[tb])) * task.offset;
            const double len = glm::length((task.target - at) * task.axisScale);
            static const double kFarFrom = std::max(1.0, std::atof(std::getenv("IK_JS_FAR_ROWS"))) * 0.001;
            if (len > (kFarFrom > 0.0015 ? kFarFrom : 0.05)) {
                std::fprintf(stderr, "[js-far] %s: %.1fmm from its target, weight %.4g, huber %.4g\n",
                             m_boneNames[tb].c_str(), len * 1000.0, task.weight, task.huber);
            }
        }
    }
    static const bool kCostTrace = std::getenv("IK_JS_COST_TRACE") != nullptr;
    if (kCostTrace) {
        // The rows that end a solve COSTING more than IK_JS_COST_TRACE (a number): weight x miss^2 for
        // the position rows, weight x angle^2 for the orientation rows - which row a solve is
        // fighting, when the far-rows trace (misses over 5cm) shows nothing.
        static const double kCostFrom = std::max(1.0, std::atof(std::getenv("IK_JS_COST_TRACE")));
        for (const JointPositionTask& task : problem.positions) {
            const std::size_t tb = static_cast<std::size_t>(task.bone);
            const glm::dvec3 at = glm::dvec3(glm::vec3(m_poseGlobal[tb][3])) +
                                  glm::dmat3(glm::mat3(m_poseGlobal[tb])) * task.offset;
            const glm::dvec3 e = (task.target - at) * task.axisScale;
            const double cost = task.weight * glm::dot(e, e);
            if (cost > kCostFrom) {
                std::fprintf(stderr, "[js-cost] position %s: %.1fmm off, weight %.4g, cost %.1f", m_boneNames[tb].c_str(), glm::length(e) * 1000.0, task.weight, cost);
                std::fputc(10, stderr);
            }
        }
        for (const JointOrientationTask& task : problem.orientations) {
            const std::size_t tb = static_cast<std::size_t>(task.bone);
            const glm::dmat3 nowRot = glm::dmat3(glm::mat3(m_poseGlobal[tb]));
            const glm::dmat3 targetT = glm::transpose(task.target);
            const glm::dmat3 err = targetT * nowRot;
            const double     tr = glm::clamp((err[0][0] + err[1][1] + err[2][2] - 1.0) * 0.5, -1.0, 1.0);
            const double     angle = std::acos(tr);
            const double     w = task.perAxis ? std::max(task.axisWeights.x, std::max(task.axisWeights.y, task.axisWeights.z)) : task.weight;
            const double     cost = w * angle * angle;
            if (cost > kCostFrom) {
                std::fprintf(stderr, "[js-cost] orientation %s: %.2f deg off, weight %.4g (%s), cost <= %.1f", m_boneNames[tb].c_str(), glm::degrees(angle), w, task.perAxis ? "per-axis max" : "uniform", cost);
                std::fputc(10, stderr);
            }
        }
    }
    static const bool kPoseTrace = std::getenv("IK_JS_POSE_TRACE") != nullptr;
    if (kPoseTrace) {
        // The posture bill: every unknown more than half a degree (2mm) off its reference.
        std::fprintf(stderr, "[js-pose]");
        for (const JointSolverDof& dof : problem.dofs) {
            const std::size_t b = static_cast<std::size_t>(dof.bone);
            const double v = dof.axis < 3 ? pose.eulerDeg[b][dof.axis] : pose.translation[b][dof.axis - 3];
            const double d = v - dof.reference;
            if (std::abs(d) > (dof.axis < 3 ? 0.5 : 0.002)) {
                std::fprintf(stderr, " %s.%c%s=%+.2f(s%.2f)", m_boneNames[b].c_str(), "xyzXYZ"[dof.axis],
                             dof.axis < 3 ? "" : "t", dof.axis < 3 ? d : d * 1000.0, dof.stiffness);
            }
        }
        std::fprintf(stderr, "\n");
    }
}

} // namespace pose
