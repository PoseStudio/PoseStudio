// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file unitphases.cpp
 * @brief The unit phases (see unitphases.h): synthetic inputs, exact expectations.
 */

#include "unitphases.h"

#include "armature.h"
#include "balancecontroller.h"
#include "ikmath.h"
#include "ikrig.h"
#include "jointsolver.h"
#include "namerules.h"
#include "report.h"
#include "rigroles.h"
#include "skeletongraph.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace pose;

namespace ikharness {

void testEulerRoundTrip(Report& report) {
    const char* orders[] = {"XYZ", "XZY", "YXZ", "YZX", "ZXY", "ZYX"};
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> angle(-170.0f, 170.0f);
    double worst = 0.0;
    double worstGimbal = 0.0;
    for (const char* order : orders) {
        for (int trial = 0; trial < 200; ++trial) {
            const glm::vec3 e(angle(rng), angle(rng), angle(rng));
            const glm::mat4 m = eulerMatrix(e, order);
            const glm::vec3 back = eulerFromMatrix(glm::mat3(m), order);
            const glm::mat4 m2 = eulerMatrix(back, order);
            double err = 0.0;
            for (int c = 0; c < 3; ++c) {
                for (int r = 0; r < 3; ++r) {
                    err = std::max(err, static_cast<double>(std::abs(m[c][r] - m2[c][r])));
                }
            }
            worst = std::max(worst, err);
        }
        // Gimbal lock: the middle-applied angle at ±90 must still reproduce the matrix.
        for (const float mid : {90.0f, -90.0f}) {
            glm::vec3 e(angle(rng), angle(rng), angle(rng));
            e[order[1] == 'X' ? 0 : order[1] == 'Y' ? 1 : 2] = mid;
            const glm::mat4 m = eulerMatrix(e, order);
            const glm::vec3 back = eulerFromMatrix(glm::mat3(m), order);
            const glm::mat4 m2 = eulerMatrix(back, order);
            double err = 0.0;
            for (int c = 0; c < 3; ++c) {
                for (int r = 0; r < 3; ++r) {
                    err = std::max(err, static_cast<double>(std::abs(m[c][r] - m2[c][r])));
                }
            }
            worstGimbal = std::max(worstGimbal, err);
        }
    }
    report.phase("[unit] euler round-trip (6 orders)",
                 {gateMax("worst matrix error", worst, 1e-4),
                  gateMax("worst gimbal-lock error", worstGimbal, 1e-3)});
}

void testSkeletonGraph(Report& report) {
    // 0 -> 1 -> 2 -> 3, 1 -> 4 -> 5 (a Y-shaped tree).
    const std::vector<int> parents{-1, 0, 1, 2, 1, 4};
    SkeletonGraph graph;
    graph.build(parents);
    const bool rootedOk = graph.root() == 0 && graph.parentOf(3) == 2;
    graph.setRoot(5);
    const bool rerooted = graph.parentOf(4) == 5 && graph.parentOf(1) == 4 &&
                          graph.parentOf(0) == 1 && graph.parentOf(2) == 1 &&
                          graph.traversalOrder().front() == 5;
    const std::vector<char> active = graph.markActivePaths({3});
    const bool marks = active[3] && active[2] && active[1] && active[4] && active[5] && !active[0];
    report.phase("[unit] skeleton graph re-rooting",
                 {gateMin("initial rooting", rootedOk ? 1.0 : 0.0, 1.0),
                  gateMin("re-rooted at a leaf", rerooted ? 1.0 : 0.0, 1.0),
                  gateMin("active path marking", marks ? 1.0 : 0.0, 1.0)});
}

void testBalance(Report& report) {
    const std::vector<glm::vec2> pts{{0, 0}, {1, 0}, {1, 1}, {0, 1}, {0.5f, 0.5f}};
    const std::vector<glm::vec2> hull = BalanceController::supportPolygon(pts);
    const bool inside = BalanceController::insidePolygon(hull, glm::vec2(0.5f, 0.5f));
    const bool outside = !BalanceController::insidePolygon(hull, glm::vec2(1.5f, 0.5f));
    const glm::vec2 fixed = BalanceController::closestBalancedPoint(hull, glm::vec2(1.5f, 0.5f), 0.05f);
    report.phase("[unit] support polygon",
                 {gateMax("hull vertex count error", std::abs(static_cast<double>(hull.size()) - 4.0), 0.0),
                  gateMin("inside test", inside ? 1.0 : 0.0, 1.0),
                  gateMin("outside test", outside ? 1.0 : 0.0, 1.0),
                  gateMax("balanced point x error", std::abs(fixed.x - 0.95), 1e-3)});
}

void testZeroEulerIsBind(Report& report) {
    // A three-bone chain with oriented frames: pose a joint, bring it back to exactly zero, and
    // every world matrix must equal the freshly built armature's to the last bit (the frame
    // product OR * I * OR^-1 is the identity only to a rounding, and a solve that starts a few
    // 1e-7 off ends elsewhere: the determinism phase's cause).
    std::vector<ArmatureBone> bones(3);
    bones[0].name = "root";
    bones[1].name = "mid";
    bones[1].parent = 0;
    bones[1].localBindTranslation = glm::vec3(0.1f, 0.4f, 0.02f);
    bones[1].orientation = glm::vec3(23.0f, -71.0f, 8.5f);
    bones[1].rotationOrder = "YZX";
    bones[2].name = "tip";
    bones[2].parent = 1;
    bones[2].localBindTranslation = glm::vec3(-0.03f, 0.35f, 0.01f);
    bones[2].orientation = glm::vec3(-40.0f, 12.0f, 33.0f);
    bones[2].rotationOrder = "ZYX";
    Armature fresh;
    fresh.build(bones);
    Armature posed;
    posed.build(bones);
    posed.setBoneRotation("mid", glm::vec3(31.0f, -17.0f, 42.0f));
    posed.setBoneRotation("tip", glm::vec3(-12.0f, 55.0f, 9.0f));
    posed.setBoneRotation("mid", glm::vec3(0.0f));
    posed.setBoneRotation("tip", glm::vec3(0.0f));
    double worst = 0.0;
    for (std::size_t b = 0; b < bones.size(); ++b) {
        const glm::mat4 a = fresh.poseGlobal(b);
        const glm::mat4 z = posed.poseGlobal(b);
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                worst = std::max(worst, static_cast<double>(std::abs(a[col][row] - z[col][row])));
            }
        }
    }
    report.phase("[unit] a zero Euler composes to the bind exactly",
                 {gateMax("worst world-matrix difference after a pose and back (it read 1e-7 as a frame product)", worst, 0.0)});
}

void testJointSolver(Report& report) {
    // Two limbs off a three-bone trunk, random oriented frames, every rotation order.
    const char* orders[] = {"XYZ", "XZY", "YXZ", "YZX", "ZXY", "ZYX"};
    std::mt19937 rng(11);
    std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
    struct Spec { int parent; glm::vec3 offset; };
    const std::vector<Spec> specs = {
        {-1, {0.0f, 1.0f, 0.0f}},                                     // 0 root
        {0, {0.0f, 0.15f, 0.0f}},  {1, {0.0f, 0.15f, 0.01f}},          // 1-2 trunk
        {2, {0.18f, 0.10f, 0.0f}}, {3, {0.28f, 0.0f, 0.0f}}, {4, {0.26f, 0.0f, 0.02f}}, // 3-5 arm
        {0, {0.09f, -0.05f, 0.0f}}, {6, {0.0f, -0.42f, 0.02f}}, {7, {0.0f, -0.40f, -0.02f}}, // 6-8 leg
    };
    std::vector<JointSolverBone> bones(specs.size());
    for (std::size_t i = 0; i < specs.size(); ++i) {
        bones[i].parent = specs[i].parent;
        bones[i].bindOffset = glm::dvec3(specs[i].offset);
        const glm::vec3 axis = glm::normalize(glm::vec3(unit(rng), unit(rng), unit(rng)) + glm::vec3(0.01f));
        bones[i].orient = glm::dmat3(glm::mat3(glm::rotate(glm::mat4(1.0f), unit(rng) * 1.2f, axis)));
        bones[i].rotationOrder = orders[i % 6];
        bones[i].minDeg = glm::dvec3(-120.0);
        bones[i].maxDeg = glm::dvec3(120.0);
        bones[i].limited = glm::bvec3(true, true, true);
    }
    JointSolver solver;
    solver.setSkeleton(bones);

    JointSolver::Pose pose;
    pose.eulerDeg.assign(specs.size(), glm::dvec3(0.0));
    pose.translation.assign(specs.size(), glm::dvec3(0.0));
    for (std::size_t i = 0; i < specs.size(); ++i) {
        pose.eulerDeg[i] = glm::dvec3(unit(rng), unit(rng), unit(rng)) * 40.0;
    }
    pose.translation[0] = glm::dvec3(0.02, -0.03, 0.01);

    // 1. FK parity with the engine's float composition: eulerMatrix (ikmath.h) with the order
    // string as the solver is handed it. (The Armature's reversal of the FORMAT's rotation
    // order is upstream of this and is not what the check covers.)
    JointSolver::Frames frames;
    solver.forwardKinematics(pose, frames);
    double fkError = 0.0;
    {
        std::vector<glm::mat4> global(specs.size());
        for (std::size_t i = 0; i < specs.size(); ++i) {
            const glm::mat4 orient = glm::mat4(glm::mat3(bones[i].orient));
            glm::mat4 local = glm::translate(glm::mat4(1.0f), specs[i].offset) * orient *
                              eulerMatrix(glm::vec3(pose.eulerDeg[i]), bones[i].rotationOrder) *
                              glm::inverse(orient);
            local[3] += glm::vec4(glm::vec3(pose.translation[i]), 0.0f);
            global[i] = specs[i].parent >= 0 ? global[static_cast<std::size_t>(specs[i].parent)] * local : local;
            fkError = std::max(fkError, glm::length(glm::dvec3(glm::vec3(global[i][3])) - frames.pos[i]));
        }
    }

    // 2. The analytic Jacobian against central differences (plain rows: no Huber).
    JointSolver::Problem problem;
    for (int b = 0; b < static_cast<int>(specs.size()); ++b) {
        for (int a = 0; a < 3; ++a) {
            JointSolverDof dof;
            dof.bone = b;
            dof.axis = a;
            dof.stiffness = 0.3;
            dof.reference = pose.eulerDeg[static_cast<std::size_t>(b)][a];
            problem.dofs.push_back(dof);
        }
    }
    for (int a = 0; a < 3; ++a) {
        JointSolverDof dof;
        dof.bone = 0;
        dof.axis = 3 + a;
        dof.stiffness = 20.0;
        dof.reference = pose.translation[0][a];
        problem.dofs.push_back(dof);
    }
    const glm::dvec3 handStart = frames.pos[5];
    const glm::dvec3 footStart = frames.pos[8];
    JointPositionTask hand;
    hand.bone = 5;
    hand.offset = glm::dvec3(0.05, 0.01, 0.0);
    hand.target = handStart + glm::dvec3(0.03, 0.02, -0.01);
    hand.weight = 3.0;
    problem.positions.push_back(hand);
    JointOrientationTask sole;
    sole.bone = 8;
    sole.target = frames.rot[8] * glm::dmat3(glm::mat3(glm::rotate(glm::mat4(1.0f), 1.0e-4f, glm::vec3(0, 0, 1)))); // small: the rotation log's own curvature is not the Jacobian's business
    sole.perAxis = true; // a per-axis hold in a tilted frame
    sole.frame = glm::dmat3(glm::mat3(glm::rotate(glm::mat4(1.0f), 0.4f, glm::normalize(glm::vec3(1.0f, 2.0f, 0.5f)))));
    sole.axisWeights = glm::dvec3(0.5, 3.0, 2.0);
    problem.orientations.push_back(sole);
    JointPlaneTask floor;
    floor.bone = 8;
    floor.planePoint = footStart + glm::dvec3(0.0, 0.01, 0.0); // 1cm above the foot: violated
    floor.weight = 5.0;
    problem.planes.push_back(floor);
    // A plane RIDING the trunk (bone 2), violated by the forearm joint (bone 4): the body-volume
    // row, whose Jacobian must account for the plane's own motion.
    JointPlaneTask chest;
    chest.bone = 4;
    chest.refBone = 2;
    chest.normal = glm::normalize(glm::dvec3(0.3, 0.2, 1.0));
    chest.planePoint = glm::transpose(frames.rot[2]) * (frames.pos[4] - frames.pos[2]) + chest.normal * 0.02;
    chest.weight = 6.0;
    problem.planes.push_back(chest);
    // ... and a joint-space coupling of two channels (the spine's "bends as one" rows).
    if (problem.dofs.size() >= 2) {
        JointCouplingTask coupled;
        coupled.dofA = 0;
        coupled.dofB = 1;
        coupled.scaleA = 1.3;
        coupled.scaleB = 0.7;
        coupled.refA = 0.05;
        coupled.refB = -0.02;
        coupled.weight = 60.0;
        problem.couplings.push_back(coupled);
    }
    const std::vector<float> masses(specs.size(), 1.0f);
    const std::vector<glm::vec2> hull{{-2.0f, -2.0f}, {-1.9f, -2.0f}, {-1.9f, -1.9f}, {-2.0f, -1.9f}}; // far off: active
    problem.masses = &masses;
    problem.supportHull = &hull;
    problem.balanceWeight = 4.0;
    const double jacobianError = solver.jacobianError(pose, problem);
    // ... and the per-axis hold at a LARGE error: a foot in a kneel stands pitched 80 degrees from
    // the orientation it is held to (its pitch is nearly free, its heading hard). The hold's rows
    // were once the rotation vector split into components, exact only for a small error, and this
    // check was run at 0.0001 radians because "the rotation log's curvature is not the Jacobian's
    // business" — it was: that mismatch is what made every kneel crawl and jump.
    JointSolver::Problem pitched = problem;
    {
        const glm::dmat3 about0(glm::mat3(glm::rotate(glm::mat4(1.0f), 1.4f, glm::vec3(sole.frame[0]))));
        const glm::dmat3 about2(glm::mat3(glm::rotate(glm::mat4(1.0f), 0.15f, glm::vec3(sole.frame[2]))));
        pitched.orientations[0].target = about2 * about0 * frames.rot[8];
    }
    const double jacobianErrorPitched = solver.jacobianError(pose, pitched);
    // ... and the LINK rows (JointLinkTask: two points held a distance apart — the joined pins): a
    // pair off its distance on two limbs, a pair one of whose points hangs below the other's bone
    // (a channel above both turns the pair and must cost nothing), and a pair held ON each other
    // (distance 0, the points apart: the row's vector form).
    JointSolver::Problem linked = problem;
    {
        JointLinkTask limbs;
        limbs.boneA = 5;
        limbs.offsetA = glm::dvec3(0.02, 0.0, 0.01);
        limbs.boneB = 8;
        limbs.distance = glm::length(frames.pos[5] + frames.rot[5] * limbs.offsetA - frames.pos[8]) - 0.03;
        limbs.weight = 7.0;
        linked.links.push_back(limbs);
        JointLinkTask chain;
        chain.boneA = 4;
        chain.boneB = 2;
        chain.offsetB = glm::dvec3(0.0, 0.05, 0.03);
        chain.distance = glm::length(frames.pos[4] - (frames.pos[2] + frames.rot[2] * chain.offsetB)) + 0.02;
        chain.weight = 5.0;
        linked.links.push_back(chain);
        JointLinkTask onEachOther;
        onEachOther.boneA = 5;
        onEachOther.boneB = 7;
        onEachOther.distance = 0.0;
        onEachOther.weight = 2.0;
        linked.links.push_back(onEachOther);
    }
    const double jacobianErrorLinked = solver.jacobianError(pose, linked);

    // 3. A reach with the foot pinned, then the target brought BACK: the pose returns.
    JointSolver::Problem drag;
    drag.dofs = problem.dofs;
    JointPositionTask pin;
    pin.bone = 8;
    pin.target = footStart;
    pin.weight = 1.0e7;
    drag.positions.push_back(pin);
    JointPositionTask goal;
    goal.bone = 5;
    goal.target = handStart;
    goal.weight = 1.0e4;
    goal.huber = 0.05;
    drag.positions.push_back(goal);
    const JointSolver::Pose start = pose;
    JointSolver::Settings settings;
    settings.maxIterations = 30;
    const glm::dvec3 reach(0.10, 0.12, 0.08);
    double missAtReach = 0.0, pinAtReach = 0.0, worstStill = 0.0;
    for (int tick = 1; tick <= 40; ++tick) { // out over 20 ticks, back over 20
        const double f = tick <= 20 ? tick / 20.0 : (40 - tick) / 20.0;
        drag.positions[1].target = handStart + reach * f;
        solver.solve(pose, drag, settings);
        if (tick == 20) {
            solver.forwardKinematics(pose, frames);
            missAtReach = glm::length(frames.pos[5] - drag.positions[1].target);
            pinAtReach = glm::length(frames.pos[8] - footStart);
            // A still target: further ticks must not move the pose (nothing to tremble).
            const JointSolver::Pose held = pose;
            for (int k = 0; k < 5; ++k) {
                solver.solve(pose, drag, settings);
            }
            for (std::size_t i = 0; i < specs.size(); ++i) {
                for (int a = 0; a < 3; ++a) {
                    worstStill = std::max(worstStill, std::abs(pose.eulerDeg[i][a] - held.eulerDeg[i][a]));
                }
            }
        }
    }
    double returnError = 0.0;
    for (std::size_t i = 0; i < specs.size(); ++i) {
        for (int a = 0; a < 3; ++a) {
            returnError = std::max(returnError, std::abs(pose.eulerDeg[i][a] - start.eulerDeg[i][a]));
        }
    }
    // 4. Two joints LINKED and one of them dragged: the other follows, the distance kept — and
    // brought back, the pose returns (a link is a row like any other: the pose is still a function
    // of the targets).
    double linkDeviation = 0.0, linkPartnerTravel = 0.0, linkReturnError = 0.0;
    {
        JointSolver::Pose linkedPose = start;
        solver.forwardKinematics(linkedPose, frames);
        const glm::dvec3 footThen = frames.pos[8];
        JointSolver::Problem tie;
        tie.dofs = problem.dofs;
        JointLinkTask link;
        link.boneA = 5;
        link.boneB = 8;
        link.distance = glm::length(frames.pos[5] - frames.pos[8]);
        link.weight = 1.0e8;
        tie.links.push_back(link);
        JointPositionTask pull;
        pull.bone = 5;
        pull.target = frames.pos[5];
        pull.weight = 1.0e4;
        pull.huber = 0.05;
        tie.positions.push_back(pull);
        const glm::dvec3 handThen = frames.pos[5];
        for (int tick = 1; tick <= 40; ++tick) {
            const double f = tick <= 20 ? tick / 20.0 : (40 - tick) / 20.0;
            tie.positions[0].target = handThen + glm::dvec3(0.25, 0.20, 0.10) * f;
            solver.solve(linkedPose, tie, settings);
            solver.forwardKinematics(linkedPose, frames);
            linkDeviation = std::max(linkDeviation, std::abs(glm::length(frames.pos[5] - frames.pos[8]) - link.distance));
            if (tick == 20) {
                linkPartnerTravel = glm::length(frames.pos[8] - footThen);
            }
        }
        for (std::size_t i = 0; i < specs.size(); ++i) {
            for (int a = 0; a < 3; ++a) {
                linkReturnError = std::max(linkReturnError, std::abs(linkedPose.eulerDeg[i][a] - start.eulerDeg[i][a]));
            }
        }
    }
    report.phase("[unit] joint-space solver",
                 {gateMax("FK vs the engine's composition (m)", fkError, 1e-5),
                  gateMax("analytic Jacobian vs finite differences", jacobianError, 1e-4),
                  gateMax("... with the per-axis hold 80 degrees off its target", jacobianErrorPitched, 1e-4),
                  gateMax("... with three link rows (two limbs, a chain, two points on each other)", jacobianErrorLinked, 1e-4),
                  gateMax("two joints linked, one dragged 34cm: their distance changed (mm)", linkDeviation * 1000.0, 0.01),
                  gateMin("... the other joint came along (mm)", linkPartnerTravel * 1000.0, 50.0),
                  gateMax("... pose error after the target returned (deg)", linkReturnError, 0.02),
                  gateMax("hand miss at the reach (mm)", missAtReach * 1000.0, 0.05),
                  gateMax("pinned foot slip at the reach (mm)", pinAtReach * 1000.0, 0.01),
                  gateMax("pose change over 5 still ticks (deg)", worstStill, 1e-3),
                  gateMax("pose error after the target returned (deg)", returnError, 0.02)});
}

void testGateVerdict(Report& report) {
    // (The verdict is gatePasses: ONE predicate for a phase's tally and for a row's mark. Until
    // 2026-12-01 they were two - `value > limit` failed the phase, `value <= limit` left the row
    // unmarked - which agree on every number and on no NaN: a solve that blew up printed
    // `nan <= 5.0000   <-- FAIL` under a [PASS], with the exit code 0. A value that is no number
    // has no place on either side of a limit, so it fails - an infinity too, whichever way.)
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const bool number = gatePasses(gateMax("", 5.0, 5.0)) && gatePasses(gateMax("", 4.0, 5.0)) &&
                        !gatePasses(gateMax("", 6.0, 5.0)) && gatePasses(gateMin("", 5.0, 5.0)) &&
                        gatePasses(gateMin("", 6.0, 5.0)) && !gatePasses(gateMin("", 4.0, 5.0));
    const bool notANumber = !gatePasses(gateMax("", nan, 5.0)) && !gatePasses(gateMin("", nan, 5.0));
    const bool infinite = !gatePasses(gateMax("", inf, 5.0)) && !gatePasses(gateMax("", -inf, 5.0)) &&
                          !gatePasses(gateMin("", inf, 5.0)) && !gatePasses(gateMin("", -inf, 5.0));
    const bool information = gatePasses(info("", nan)) && gatePasses(info("", inf));
    report.phase("[unit] a gate's verdict",
                 {gateMin("a number at, inside and outside its limit, both ways", number ? 1.0 : 0.0, 1.0),
                  gateMin("a value that is not a number fails, both ways", notANumber ? 1.0 : 0.0, 1.0),
                  gateMin("an infinite value fails, both ways", infinite ? 1.0 : 0.0, 1.0),
                  gateMin("an information row never fails", information ? 1.0 : 0.0, 1.0)});
}

namespace {

/// A STICK FIGURE built in code, for the role checks: a 1.7 m figure facing +z, her left at +x,
/// every number made up and every name one no convention uses - what the inference reads is the
/// STRUCTURE. Every bind is a translation; every channel is limited to +-90 degrees.
struct StickFigure {
    bool headless = false; ///< The chest top carries the two collars ALONE: no neck, no head.
    bool palm = false;     ///< The four fingers fan from the second of two single-child palm bones.
    bool cheek = false;    ///< One more bone of the face rig (a bone of no role, to carry a name).
};

std::vector<ArmatureBone> stickFigure(const StickFigure& shape) {
    struct Joint {
        std::string name;
        int         parent;
        glm::vec3   at; // (the joint's place in model space)
    };
    std::vector<Joint> joints;
    const auto add = [&](const std::string& name, int parent, const glm::vec3& at) {
        joints.push_back({name, parent, at});
        return static_cast<int>(joints.size()) - 1;
    };
    const int figure = add("figure", -1, glm::vec3(0.0f));
    const int hips = add("root_hips", figure, glm::vec3(0.0f, 1.00f, 0.0f));
    for (const float sx : {1.0f, -1.0f}) {
        const std::string side = sx > 0.0f ? "L" : "R";
        const int thigh = add("upleg_" + side, hips, glm::vec3(0.09f * sx, 0.92f, 0.0f));
        const int shin = add("lowleg_" + side, thigh, glm::vec3(0.10f * sx, 0.50f, 0.01f));
        const int foot = add("ankle_" + side, shin, glm::vec3(0.10f * sx, 0.08f, -0.02f));
        const int ball = add("ballbone_" + side, foot, glm::vec3(0.10f * sx, 0.02f, 0.10f));
        for (int k = 0; k < 3; ++k) {
            add("toe" + std::to_string(k) + "_" + side, ball, glm::vec3(0.10f * sx + static_cast<float>(k - 1) * 0.02f * sx, 0.01f, 0.16f));
        }
    }
    const int s1 = add("back_a", hips, glm::vec3(0.0f, 1.12f, 0.0f));
    const int s2 = add("back_b", s1, glm::vec3(0.0f, 1.26f, 0.0f));
    const int s3 = add("back_c", s2, glm::vec3(0.0f, 1.40f, 0.0f));
    if (!shape.headless) {
        const int neck = add("throat", s3, glm::vec3(0.0f, 1.52f, 0.0f));
        const int head = add("skull", neck, glm::vec3(0.0f, 1.60f, 0.01f));
        add("eyeball_L", head, glm::vec3(0.03f, 1.66f, 0.08f));
        add("eyeball_R", head, glm::vec3(-0.03f, 1.66f, 0.08f));
        add("jawbone", head, glm::vec3(0.0f, 1.58f, 0.05f));
        if (shape.cheek) {
            add("cheekbone", head, glm::vec3(0.0f, 1.63f, 0.09f));
        }
    }
    for (const float sx : {1.0f, -1.0f}) {
        const std::string side = sx > 0.0f ? "L" : "R";
        const int collar = add("clav_" + side, s3, glm::vec3(0.03f * sx, 1.46f, 0.0f));
        const int upper = add("bicep_" + side, collar, glm::vec3(0.17f * sx, 1.45f, 0.0f));
        const int fore = add("ulna_" + side, upper, glm::vec3(0.34f * sx, 1.25f, 0.0f));
        const glm::vec3 w(0.50f * sx, 1.05f, 0.02f);
        const int hand = add("wrist_" + side, fore, w);
        // (the thumb: three joints from the wrist, forward)
        const int t1 = add("d0a_" + side, hand, w + glm::vec3(0.01f * sx, -0.02f, 0.03f));
        const int t2 = add("d0b_" + side, t1, w + glm::vec3(0.02f * sx, -0.05f, 0.05f));
        add("d0c_" + side, t2, w + glm::vec3(0.03f * sx, -0.07f, 0.06f));
        int base = hand;
        if (shape.palm) {
            const int palmA = add("palm_a_" + side, hand, w + glm::vec3(0.01f * sx, -0.03f, 0.0f));
            base = add("palm_b_" + side, palmA, w + glm::vec3(0.02f * sx, -0.06f, 0.0f));
        }
        for (int k = 0; k < 4; ++k) {
            const float       z = 0.03f - 0.02f * static_cast<float>(k);
            const std::string digit = "d" + std::to_string(k + 1);
            const int f1 = add(digit + "a_" + side, base, w + glm::vec3(0.03f * sx, -0.09f, z));
            const int f2 = add(digit + "b_" + side, f1, w + glm::vec3(0.04f * sx, -0.13f, z));
            add(digit + "c_" + side, f2, w + glm::vec3(0.045f * sx, -0.16f, z));
        }
    }
    std::vector<ArmatureBone> bones(joints.size());
    for (std::size_t i = 0; i < joints.size(); ++i) {
        bones[i].name = joints[i].name;
        bones[i].parent = joints[i].parent;
        bones[i].localBindTranslation = joints[i].parent >= 0 ? joints[i].at - joints[static_cast<std::size_t>(joints[i].parent)].at : joints[i].at;
        bones[i].rotationMin = glm::vec3(-90.0f);
        bones[i].rotationMax = glm::vec3(90.0f);
        bones[i].rotationLimited = glm::bvec3(true, true, true);
    }
    return bones;
}

int boneNamed(const std::vector<ArmatureBone>& bones, const std::string& name) {
    for (std::size_t i = 0; i < bones.size(); ++i) {
        if (bones[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

} // namespace

void testRigRoles(Report& report) {
    // Each shape below was read WRONG until 2026-12-01, on no rig the suite has: the reference
    // rigs and the imported ones all have a neck, plain hands and names of their own.
    const auto limbsFound = [](const RigRoles& roles) {
        bool all = true;
        for (const RigSide side : {RigSide::Left, RigSide::Right}) {
            for (const RigRole role : {RigRole::UpperArm, RigRole::Forearm, RigRole::Hand, RigRole::Thigh, RigRole::Shin, RigRole::Foot}) {
                all = all && roles.find(role, side) >= 0;
            }
        }
        return all;
    };
    // (0) THE CONTROL: the plain figure reads complete.
    double plainComplete = 0.0, plainNeck = 0.0, plainFingers = 0.0;
    {
        const std::vector<ArmatureBone> bones = stickFigure({});
        Armature                        arm;
        arm.build(bones);
        arm.prepareIkRig();
        if (const IkRig* rig = arm.ikRig()) {
            const RigRoles& roles = rig->roles();
            plainComplete = roles.complete() && roles.find(RigRole::Head) == boneNamed(bones, "skull") ? 1.0 : 0.0;
            plainNeck = roles.neckLinks();
            plainFingers = static_cast<double>(roles.all(RigRole::Finger).size());
        }
    }
    // (1) NO NECK, NO HEAD: a chest top that carries only the two collars. The neck was "the
    // top's centre child nearest the midline" - a collar, 3cm off it - and the chain walked on
    // down the arm: three "neck links", the head at a wrist, and that arm's roles missing.
    double headlessNeck = -1.0, headlessHead = 0.0, headlessLimbs = 0.0, headlessMissing = -1.0;
    {
        StickFigure shape;
        shape.headless = true;
        const std::vector<ArmatureBone> bones = stickFigure(shape);
        Armature                        arm;
        arm.build(bones);
        arm.prepareIkRig();
        if (const IkRig* rig = arm.ikRig()) {
            const RigRoles& roles = rig->roles();
            headlessNeck = roles.neckLinks();
            headlessHead = roles.find(RigRole::Head) < 0 ? 1.0 : 0.0;
            headlessLimbs = limbsFound(roles) && roles.find(RigRole::Collar, RigSide::Left) == boneNamed(bones, "clav_L") ? 1.0 : 0.0;
            headlessMissing = static_cast<double>(roles.missing().size()); // (the head alone)
        }
    }
    // (2) A PALM OF TWO BONES: hand -> palm_a -> palm_b -> four fingers. The chain's first bone
    // was read as a finger's base - a sixth digit, 32 finger joints - where the whole chain is
    // the palm: carpals, and thirty finger joints.
    double palmCarpals = 0.0, palmFingers = 0.0, palmDigitMost = 0.0, palmComplete = 0.0;
    {
        StickFigure shape;
        shape.palm = true;
        const std::vector<ArmatureBone> bones = stickFigure(shape);
        Armature                        arm;
        arm.build(bones);
        arm.prepareIkRig();
        if (const IkRig* rig = arm.ikRig()) {
            const RigRoles& roles = rig->roles();
            for (const char* name : {"palm_a_L", "palm_b_L", "palm_a_R", "palm_b_R"}) {
                palmCarpals += roles.role(boneNamed(bones, name)) == RigRole::Carpal ? 1.0 : 0.0;
            }
            const std::vector<int> fingers = roles.all(RigRole::Finger);
            palmFingers = static_cast<double>(fingers.size());
            for (const int f : fingers) {
                palmDigitMost = std::max(palmDigitMost, static_cast<double>(roles.tag(f).index));
            }
            palmComplete = roles.complete() ? 1.0 : 0.0;
        }
    }
    // (3) A NAME ANOTHER BONE CARRIES. A rig is STANDARD-NAMED - massed by role, not by the name
    // table's fragments - when every bone the standard names carries that name; the conformer
    // refuses a bone its standard name where a bone of no role carries it in the file, and that
    // bone keeps its own. Here: the plain figure wearing the standard's names, but a face bone is
    // called thigh_l, so the left thigh keeps a file name (foot_l, as in the file this was met
    // on) and the left foot its own. The rig must read as the clean one does: the same masses.
    // And the measure can tell: a thigh under a name NO bone's standard name is unmakes it.
    double sameAsClean = -1.0, strangerDiffers = 0.0, standardNames = 0.0;
    {
        StickFigure shape;
        shape.cheek = true;
        std::vector<ArmatureBone> clean = stickFigure(shape);
        {
            Armature made;
            made.build(clean);
            made.prepareIkRig();
            if (const IkRig* rig = made.ikRig()) {
                for (std::size_t i = 0; i < clean.size(); ++i) {
                    const std::string standard = RigRoles::standardName(rig->roles().tag(static_cast<int>(i)));
                    if (!standard.empty()) {
                        clean[i].name = standard;
                        standardNames += 1.0;
                    }
                }
            }
        }
        const auto massesOf = [](const std::vector<ArmatureBone>& bones) {
            Armature arm;
            arm.build(bones);
            arm.prepareIkRig();
            return arm.ikRig() != nullptr ? arm.ikRig()->masses() : std::vector<float>{};
        };
        const auto apart = [](const std::vector<float>& a, const std::vector<float>& b) {
            double worst = a.size() == b.size() && !a.empty() ? 0.0 : 1.0e9;
            for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
                worst = std::max(worst, static_cast<double>(std::abs(a[i] - b[i])));
            }
            return worst;
        };
        const int thigh = boneNamed(clean, "thigh_l"), foot = boneNamed(clean, "foot_l"), cheek = boneNamed(clean, "cheekbone");
        if (thigh >= 0 && foot >= 0 && cheek >= 0) {
            const std::vector<float> cleanMasses = massesOf(clean);
            std::vector<ArmatureBone> namesake = clean;
            namesake[static_cast<std::size_t>(cheek)].name = "thigh_l";
            namesake[static_cast<std::size_t>(thigh)].name = "foot_l";
            namesake[static_cast<std::size_t>(foot)].name = "ankle_L";
            sameAsClean = apart(massesOf(namesake), cleanMasses);
            std::vector<ArmatureBone> stranger = clean;
            stranger[static_cast<std::size_t>(thigh)].name = "foot_l";
            stranger[static_cast<std::size_t>(foot)].name = "ankle_L";
            strangerDiffers = apart(massesOf(stranger), cleanMasses);
        }
    }
    report.phase("[unit] the rig standard's roles on constructed skeletons",
                 {gateMin("the plain figure reads complete, its head the skull", plainComplete, 1.0),
                  gateMin("... with one neck link", plainNeck, 1.0),
                  gateMax("... and thirty finger joints", std::abs(plainFingers - 30.0), 0.0),
                  gateMax("no neck, no head: neck links (it read 3, down an arm)", headlessNeck, 0.0),
                  gateMin("... no head (it read a wrist)", headlessHead, 1.0),
                  gateMin("... both arms and both legs found, the collar a collar", headlessLimbs, 1.0),
                  gateMax("... and the head the one role missing", std::abs(headlessMissing - 1.0), 0.0),
                  gateMin("a palm of two bones: both are carpals, on both sides (of 4)", palmCarpals, 4.0),
                  gateMax("... thirty finger joints (it read 32)", std::abs(palmFingers - 30.0), 0.0),
                  gateMax("... no digit past the fifth (it read a sixth)", palmDigitMost, 5.0),
                  gateMin("... and the figure reads complete", palmComplete, 1.0),
                  info("bones the standard names on the plain figure", standardNames),
                  gateMax("a name another bone carries: the masses off the clean rig's (massed by role all the same)", sameAsClean, 1.0e-6),
                  gateMin("... and a thigh under a name that is nobody's unmakes it (the masses differ)", strangerDiffers, 1.0e-3)});
}

void testSegmentWords(Report& report) {
    // 0 none, 1 thigh, 2 shin, 3 upper arm, 4 forearm. The conformer asks this of every bone: a
    // bone that repeats its parent's word is the second piece of ONE segment, a twist helper.
    // Until 2026-12-01 the part-first names (the part, then its qualifier) read by their bare
    // word - Leg_Upper and Leg_Lower both a shin, Arm_Upper and Arm_Lower both an upper arm - so
    // each limb was one segment cut in two: no shin, no forearm, four "twist helpers".
    struct Case {
        const char* name;
        int         want;
    };
    const Case known[] = {{"lThigh", 1},       {"LeftUpLeg", 1},   {"upperleg_l", 1},  {"Up_Leg.L", 1},    {"upper_leg.R", 1},
                          {"lShin", 2},        {"calf_r", 2},      {"LowerLeg_L", 2},  {"lower_leg.L", 2}, {"LowLeg", 2},
                          {"LeftLeg", 2},      {"Bip001 L Calf", 2}, {"lForearmBend", 4}, {"fore_arm.L", 4}, {"lowerarm_l", 4},
                          {"Lower_Arm_R", 4},  {"LowArm", 4},      {"upperarm_l", 3},  {"Upper_Arm.R", 3}, {"UpArm", 3},
                          {"lShldrBend", 3},   {"LeftArm", 3},     {"hand_l", 0},      {"spine_02", 0},    {"head", 0},
                          // (a numbered pair cannot be told from a segment cut in two: as it was)
                          {"Leg1_L", 2},       {"Leg2_L", 2}};
    const Case partFirst[] = {{"Leg_Upper_L", 1}, {"Leg_Lower_L", 2}, {"leg.upper.L", 1}, {"leg.lower.L", 2}, {"LegUpper_R", 1},
                              {"LegLower_R", 2},  {"Arm_Upper_L", 3}, {"Arm_Lower_L", 4}, {"arm.upper.L", 3}, {"arm.lower.L", 4},
                              {"ArmLower_R", 4},  {"Arm_Fore_L", 4},  {"ArmFore.R", 4}};
    double knownWrong = 0.0, partFirstWrong = 0.0;
    for (const Case& c : known) {
        knownWrong += namerules::segmentWord(c.name) != c.want ? 1.0 : 0.0;
    }
    for (const Case& c : partFirst) {
        partFirstWrong += namerules::segmentWord(c.name) != c.want ? 1.0 : 0.0;
    }
    report.phase("[unit] a bone name's segment word",
                 {gateMax("the forms every convention uses, read wrong (of 27)", knownWrong, 0.0),
                  gateMax("the part first, its qualifier after, read wrong (of 13; it read 8)", partFirstWrong, 0.0)});
}

void testSoftBodyAccelReader(Report& report) {
    // The reader every mass of the soft body feels its joint's motion through: the velocity
    // smoothed, differenced, the acceleration smoothed, then the dead band and the cap. With the
    // THIGHS' numbers (armaturethighs.cpp: 0.4 / 0.3, a dead band of 0.15 g, a cap of 1.5 g).
    constexpr float kVelSmooth = 0.4f, kAccelSmooth = 0.3f, kDeadG = 0.15f, kMaxG = 1.5f;
    constexpr float kTick = 1.0f / 60.0f;
    using Reader = armaturestate::SoftBodyAccelReader;
    const auto feel = [&](Reader& reader, const glm::vec3& at) {
        float mag = 0.0f;
        const glm::vec3 felt = reader.sample(at, kTick, kVelSmooth, kAccelSmooth, kDeadG, kMaxG, mag);
        return std::make_pair(static_cast<double>(glm::length(felt)), static_cast<double>(mag));
    };
    // A still joint: nothing, from the first sample on.
    double still = 0.0;
    {
        Reader reader;
        for (int t = 0; t < 60; ++t) {
            still = std::max(still, feel(reader, glm::vec3(0.2f, 1.0f, -0.1f)).first);
        }
    }
    // A TREMBLE of a millimetre from tick to tick - a hand that is not quite still, the IK's own
    // last digits - is a g and a half raw (4 mm/tick^2), and must move nothing.
    double tremble = 0.0;
    {
        Reader reader;
        for (int t = 0; t < 120; ++t) {
            tremble = std::max(tremble, feel(reader, glm::vec3(0.0f, 1.0f + (t % 2 == 0 ? 0.0f : 0.001f), 0.0f)).first);
        }
    }
    // A JOLT: 10cm in six ticks, then still. Felt at the start and at the stop, over the dead
    // band, in the direction of the motion and then against it, and gone again after.
    double jolt = 0.0, joltAlong = 0.0, joltAgainst = 0.0, after = -1.0;
    {
        Reader reader;
        for (int t = 0; t < 10; ++t) {
            feel(reader, glm::vec3(0.0f));
        }
        for (int t = 1; t <= 60; ++t) {
            const float     x = 0.10f * std::min(1.0f, static_cast<float>(t) / 6.0f);
            float           mag = 0.0f;
            const glm::vec3 felt = reader.sample(glm::vec3(x, 0.0f, 0.0f), kTick, kVelSmooth, kAccelSmooth, kDeadG, kMaxG, mag);
            jolt = std::max(jolt, static_cast<double>(mag));
            joltAlong = std::max(joltAlong, static_cast<double>(felt.x));
            joltAgainst = std::max(joltAgainst, static_cast<double>(-felt.x));
            after = static_cast<double>(mag); // (the last tick's: long after the stop)
        }
    }
    // A throw far past anything a drag makes is read up to the cap and no further.
    double capped = 0.0;
    {
        Reader reader;
        for (int t = 0; t < 20; ++t) {
            capped = std::max(capped, feel(reader, glm::vec3(0.0f, t < 5 ? 0.0f : 0.5f * static_cast<float>(t - 4), 0.0f)).second);
        }
    }
    // reset() forgets the motion: the next sample is a first sample.
    double afterReset = -1.0;
    {
        Reader reader;
        for (int t = 0; t < 8; ++t) {
            feel(reader, glm::vec3(0.0f, 0.3f * static_cast<float>(t), 0.0f));
        }
        reader.reset();
        afterReset = feel(reader, glm::vec3(5.0f, 5.0f, 5.0f)).first + feel(reader, glm::vec3(5.0f, 5.0f, 5.0f)).first;
    }
    report.phase("[unit] the soft body's acceleration reader",
                 {gateMax("a still joint (g)", still, 0.0),
                  gateMax("a 1mm tick-to-tick tremble (g)", tremble, 0.0),
                  gateMin("a 10cm move in six ticks, its most (g; the dead band is 0.15)", jolt, static_cast<double>(kDeadG)),
                  gateMax("... under the cap (g)", jolt, static_cast<double>(kMaxG)),
                  gateMin("... felt along the motion as it starts (g)", joltAlong, static_cast<double>(kDeadG)),
                  gateMin("... and against it as it stops (g)", joltAgainst, static_cast<double>(kDeadG)),
                  gateMax("... and nothing a second after (g)", after, 0.0),
                  gateMax("a throw past any drag's reads the cap, no more (g)", std::abs(capped - static_cast<double>(kMaxG)), 1.0e-5),
                  gateMax("after reset() a jump to a far place is a first sample (g)", afterReset, 0.0)});
}

} // namespace ikharness
