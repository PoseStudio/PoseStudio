// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file simulator.cpp
 * @brief The drag-loop simulator's entry points (see simulator.h): the body mesh sample, the
 *        canonical bone names, the body-volume measure, runScenario (the measured run itself is
 *        ScenarioRun, scenariorun.{h,cpp}) and the idle-joint pass, runIdleMetrics.
 */

#include "simulator.h"

#include "scenariorun.h"
#include "simulator_detail.h"

#include "bonealiases.h"

#include "armature.h"
#include "balancecontroller.h"
#include "cursorfilter.h"
#include "bodyvolume.h"
#include "ikmath.h"
#include "ikrig.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace pose;

namespace ikharness {

std::vector<pose::BodyMeshPoint> g_bodyMesh;

void applyBodyMesh(Armature& arm, float scale) {
    if (g_bodyMesh.empty()) {
        return;
    }
    std::vector<BodyMeshPoint> mesh = g_bodyMesh;
    if (scale != 1.0f) {
        for (BodyMeshPoint& p : mesh) {
            p.pos *= scale;
        }
    }
    arm.setBodyMesh(std::move(mesh));
}

int resolveBone(const Armature& arm, const std::string& canonical) {
    return aliasedBoneIndex(arm, canonical); // (the one alias table: scene/ik/bonealiases.h)
}

double volumePenetration(const Armature& arm, int* worstNode, int* worstVolume, bool riders) {
    const IkRig* rig = arm.ikRig();
    const int n = static_cast<int>(arm.boneCount());
    if (worstNode != nullptr) {
        *worstNode = -1;
    }
    if (worstVolume != nullptr) {
        *worstVolume = -1;
    }
    if (rig == nullptr) {
        return 0.0;
    }
    const auto pos = [&](int i) { return arm.boneWorldPosition(static_cast<std::size_t>(i)); };
    double worst = 0.0;
    for (std::size_t vi = 0; vi < rig->bodyVolumes().size(); ++vi) {
        const BodyVolume& v = rig->bodyVolumes()[vi];
        const VolumeAxis ax = volumeAxis(v, n, pos);
        if (!ax.ok) {
            continue;
        }
        for (int i = 0; i < n; ++i) {
            const char applies = v.applies[static_cast<std::size_t>(i)];
            if (!applies || (applies == kVolumeAppliesRider) != riders) {
                continue;
            }
            if (volumeYieldsToSkin(v, i, rig->skinLegsInForce(), rig->skinArmsInForce()) &&
                !(v.skinCovers[static_cast<std::size_t>(i)] == kSkinCoversUpperArm && rig->skinUpperArmOffInDrag(i))) {
                continue; // (a hand, its fingers or a forearm's middle against the torso: the skin shell's promise now — RunResult::skinHeldMax)
            }
            const glm::vec3 P = pos(i);
            const float t = volumeAxisParam(ax, P);
            const float d = glm::length(P - (ax.A + ax.ab * t));
            double depth;
            if (applies == kVolumeAppliesRider) {
                depth = volumeRadiusAt(v, t) + rig->riderClearance() - d;
            } else {
                depth = volumeRadiusAt(v, t) + rig->volumeClearance(i) - d;
                // The segment into the joint (two limbs cross at their middles).
                const float segR = rig->volumeSegmentRadius(i);
                const int par = arm.boneParent(static_cast<std::size_t>(i));
                if (volumeAppliesSegment(v, applies) && segR > 0.0f && par >= 0) {
                    float sPar = 0.0f;
                    float tPar = 0.0f;
                    const float dSeg = closestSegmentPoints(pos(par), P, ax.A, ax.B, sPar, tPar);
                    depth = std::max(depth, static_cast<double>(volumeRadiusAt(v, tPar) + std::max(kVolumeSegmentFlesh * segR, rig->volumeClearance(i)) - dSeg));
                }
            }
            if (depth > worst) {
                worst = depth;
                if (worstNode != nullptr) {
                    *worstNode = i;
                }
                if (worstVolume != nullptr) {
                    *worstVolume = static_cast<int>(vi);
                }
            }
        }
    }
    return worst;
}

double skinPenetration(const Armature& arm, int* probeBone, int* fieldBone, bool fingers) {
    const IkRig* rig = arm.ikRig();
    if (probeBone != nullptr) {
        *probeBone = -1;
    }
    if (fieldBone != nullptr) {
        *fieldBone = -1;
    }
    if (rig == nullptr || rig->skin() == nullptr) {
        return 0.0;
    }
    const std::size_t      n = arm.boneCount();
    std::vector<glm::vec3> positions(n);
    std::vector<glm::mat3> rotations(n);
    for (std::size_t i = 0; i < n; ++i) {
        positions[i] = glm::vec3(arm.poseGlobal(i)[3]);
        rotations[i] = glm::mat3(arm.poseGlobal(i));
    }
    return static_cast<double>(rig->skinDepth(positions, rotations, nullptr, probeBone, fieldBone, true, fingers ? 0.0f : 1.0e9f));
}

double skinHeldPenetration(const Armature& arm, int* probeBone, int* fieldBone) {
    const IkRig* rig = arm.ikRig();
    if (probeBone != nullptr) {
        *probeBone = -1;
    }
    if (fieldBone != nullptr) {
        *fieldBone = -1;
    }
    if (rig == nullptr || rig->skin() == nullptr) {
        return 0.0;
    }
    const std::size_t      n = arm.boneCount();
    std::vector<glm::vec3> positions(n);
    std::vector<glm::mat3> rotations(n);
    for (std::size_t i = 0; i < n; ++i) {
        positions[i] = glm::vec3(arm.poseGlobal(i)[3]);
        rotations[i] = glm::mat3(arm.poseGlobal(i));
    }
    std::vector<char> hanging; // (an arm that hangs idle: no row is on it, and the measure leaves it out — Armature::hangingArmBones)
    arm.hangingArmBones(hanging);
    return static_cast<double>(rig->skinDepthHeld(positions, rotations, probeBone, fieldBone, &hanging));
}

double skinLegsPenetration(const Armature& arm) {
    const IkRig* rig = arm.ikRig();
    if (rig == nullptr || rig->skin() == nullptr) {
        return 0.0;
    }
    const std::size_t      n = arm.boneCount();
    std::vector<glm::vec3> positions(n);
    std::vector<glm::mat3> rotations(n);
    for (std::size_t i = 0; i < n; ++i) {
        positions[i] = glm::vec3(arm.poseGlobal(i)[3]);
        rotations[i] = glm::mat3(arm.poseGlobal(i));
    }
    return static_cast<double>(rig->skinDepthLegs(positions, rotations));
}

std::string resolveBoneName(const Armature& arm, const std::string& canonical) {
    return aliasedBoneName(arm, canonical);
}

double rotationAngleDeg(const glm::mat3& a, const glm::mat3& b) {
    const glm::mat3 rel = glm::transpose(a) * b;
    const float c = glm::clamp((rel[0][0] + rel[1][1] + rel[2][2] - 1.0f) * 0.5f, -1.0f, 1.0f);
    return glm::degrees(std::acos(c));
}

double mirrorAsymmetry(const Armature& of, std::size_t i, int hip) {
    const int twin = of.mirrorBone(i);
    const float plane = hip >= 0 ? of.boneWorldPosition(static_cast<std::size_t>(hip)).x : 0.0f;
    const glm::vec3 here = of.boneWorldPosition(i);
    if (twin < 0 || static_cast<std::size_t>(twin) == i) {
        return static_cast<double>(std::abs(here.x - plane));
    }
    const glm::vec3 there = of.boneWorldPosition(static_cast<std::size_t>(twin));
    return static_cast<double>(glm::length(glm::vec3(2.0f * plane - here.x, here.y, here.z) - there));
}

double restAsymmetry(const Armature& atBind) {
    const int hip = resolveBone(atBind, "hip");
    std::vector<char> below(atBind.boneCount(), hip < 0 ? 1 : 0);
    double worst = 0.0;
    for (std::size_t i = 0; i < atBind.boneCount(); ++i) {
        const int parent = atBind.boneParent(i);
        if (hip >= 0) {
            below[i] = static_cast<int>(i) == hip || (parent >= 0 && below[static_cast<std::size_t>(parent)]);
        }
        if (below[i]) {
            worst = std::max(worst, mirrorAsymmetry(atBind, i, hip));
        }
    }
    return worst;
}

RunResult runScenario(const std::vector<ArmatureBone>& baseBones, const Scenario& sc,
                      bool verbose) {
    ScenarioRun scenario(baseBones, sc, verbose);
    return scenario.run();
}

IdleMetrics runIdleMetrics(const std::vector<ArmatureBone>& baseBones, const Scenario& sc) {
    IdleMetrics m;
    // The idle pass replays the PLAIN drag: the pre-pose, the pins, the grab at its joint, the
    // path. A scenario that uses anything else would have another drag's tremble gated in its
    // name, so it is refused rather than measured wrongly.
    if (sc.hover != 0.0f || !sc.before.empty() || sc.resetAfterBefore || sc.pinsAfterBefore || sc.grabShare >= 0.0f ||
        glm::length(sc.grabOffset) > 0.0f || !sc.alsoGrab.empty() || sc.scoped || sc.toRest || !sc.joined.empty()) {
        std::fprintf(stderr, "[harness] runIdleMetrics: the scenario uses a prelude, a hover, a grab point, a group, a scope, "
                             "joined pins or toRest, which the idle pass does not replay: no idle metrics\n");
        return m;
    }
    Armature arm;
    arm.build(sc.scale == 1.0f ? baseBones : scaledBones(baseBones, sc.scale));
    applyBodyMesh(arm, sc.scale);
    // The rig from the start, as the app has it from the import on (Model::Model): a canonical
    // name a pin or a pre-pose speaks that is none of this rig's names resolves through the rig
    // standard's roles, which the rig holds (bonealiases.h) — and the alias layer would build the
    // rig itself for such a name, behind a lookup that looks const. Built here, so that no lookup
    // has that side effect, and after the mesh: it is the rig the first drag would have built.
    arm.prepareIkRig();
    for (const auto& [bone, euler] : sc.prePose) {
        arm.setBoneRotation(resolveBoneName(arm, bone), euler);
    }
    for (const std::string& pin : sc.userPins) {
        const int idx = resolveBone(arm, pin);
        if (idx >= 0) {
            arm.setSelectedBone(idx);
            arm.togglePinSelectedBone();
        }
    }
    const int grab = resolveBone(arm, sc.grab);
    if (grab >= 0) {
        arm.setSelectedBone(grab);
        if (arm.selectedBone() != grab) { // (a face-rig bone: the head, grabbed where the named bone is)
            arm.setIkGrabPoint(grab, arm.boneWorldPosition(static_cast<std::size_t>(grab)));
        }
    }
    if (grab < 0 || !arm.beginIkDrag()) {
        return m;
    }
    std::vector<int> idle;
    for (const std::string& name : sc.idleJoints) {
        const int idx = resolveBone(arm, name);
        if (idx >= 0) {
            idle.push_back(idx);
        }
    }
    const glm::vec3 start = arm.boneWorldPosition(static_cast<std::size_t>(grab));
    std::vector<glm::vec3> prevPos(idle.size()), prevStep(idle.size(), glm::vec3(0.0f));
    std::vector<double> osc(idle.size(), 0.0);
    for (std::size_t k = 0; k < idle.size(); ++k) {
        prevPos[k] = arm.boneWorldPosition(static_cast<std::size_t>(idle[k]));
    }
    IkCursorFilter filter;
    filter.seed(start);
    std::mt19937 rng(12345);
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
    glm::vec3 raw = start;
    int tick = 0;
    while (true) {
        ++tick;
        std::size_t seg = 0;
        if (!scriptedCursor(sc.path, sc.path, tick, start, raw, seg)) {
            break;
        }
        if (sc.cursorNoise > 0.0f) {
            addCursorNoise(raw, rng, noise, sc.cursorNoise); // (the measured run's own line: the same noise)
        }
        arm.dragIkTo(filter.update(raw));
        for (std::size_t k = 0; k < idle.size(); ++k) {
            const glm::vec3 p = arm.boneWorldPosition(static_cast<std::size_t>(idle[k]));
            const glm::vec3 step = p - prevPos[k];
            const float len = glm::length(step);
            m.stepMax = std::max(m.stepMax, static_cast<double>(len));
            osc[k] += reversalOverlap(step, prevStep[k], len > 1e-6f);
            prevStep[k] = step;
            prevPos[k] = p;
        }
    }
    for (std::size_t k = 0; k < idle.size(); ++k) {
        m.oscMax = std::max(m.oscMax, osc[k]);
    }
    arm.endIkDrag();
    return m;
}

std::vector<Waypoint> pullPath(const glm::vec3& offset, int moveTicks, int holdTicks) {
    return {{0, glm::vec3(0.0f), "start"}, {moveTicks, offset, "move"}, {moveTicks + holdTicks, offset, "hold"}};
}

} // namespace ikharness
