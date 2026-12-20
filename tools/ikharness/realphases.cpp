// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file realphases.cpp
 * @brief The real-skeleton phases (see realphases.h). Each reproduces a user-reported behaviour
 *        and gates the measurements that once failed — see CLAUDE.md's FBIK section for the
 *        history behind every number. Gates are regression guards, not specs.
 *
 * The phases are the RealPhases class (realphases_detail.h): the state they all share (the
 * report, the rig, the T-pose rest pre-pose, the rest probes, the floor scenarios' sizing), the
 * helpers they call, and eighteen phase FAMILIES — each a member function of
 * `if (report.wants("..."))` blocks — run in order by runAll(). Every block is the text that set
 * its gates (one 5,000-line function until 2026-10-29, one file until 2026-12-01); the family a
 * phase belongs to is only where to find it:
 *
 *   realphases.cpp        this file: the constructor, runAll, the helpers (run, runIdle,
 *                         phaseLegs, limitBoundEnd, fromDownDeg, under), the rest pre-pose,
 *                         the floor scenarios' sizing
 *   realphases_basic.cpp  rig roles, the hand gestures, the pose utilities and the dials, the
 *                         user pins and the tremble, what a grab lands on, the soft body's
 *                         fields (the fold rungs' weights, the thighs' field), and the tail
 *                         (the slouched head, the child, the landing bounce, holding still)
 *   realphases_arm.cpp    the arms, and lifting her off the floor
 *   realphases_floor.cpp  crouches, live contacts, everything from a kneel, sitting
 *   realphases_legs.cpp   self-collision, the feet, knee and elbow drags, pelvis drags
 *   realphases_skin.cpp   the skin shell: parts dragged, pinned or tied against each other
 *   realphases_trunk.cpp  the trunk
 */

#include "realphases_detail.h"

using namespace pose;

namespace ikharness {

RealPhases::RealPhases(Report& report_, const std::vector<ArmatureBone>& bones_)
    : report(report_), bones(bones_), v(report_.verbose) {}

bool RealPhases::wants(const char* key) {
    if (!report.wants(key)) {
        return false;
    }
    if (!prepared) {
        prepared = true;
        probe.build(bones);
        // (The probe carries the rig from the start: a canonical name that is none of this rig's names
        // nor an alias resolves through the rig standard's roles — bonealiases.h — which the rig holds.)
        if (std::getenv("IK_HARNESS_NO_PROBE_RIG") == nullptr) { // (A/B: the probe without a rig, as before 2026-11-03)
            applyBodyMesh(probe, 1.0f);
            probe.prepareIkRig();
        }
        findRestPose();
        // (A gate that cannot fire says nothing - so the harness says when the left/right gate is
        // off for the whole run: on a rig that is itself lopsided at rest a symmetric gesture's
        // asymmetry row is information, see ScenarioRun::noteSymmetry. A character's morphs, an
        // imported rig's bind; never a reference rig. Without the probe's rig - the A/B above -
        // the bones that pair by role are unpaired and the line reads their distance.)
        const double lopsided = restAsymmetry(probe);
        if (lopsided >= kSymmetricRig) {
            std::printf("[info] the left/right symmetry gate is off: the rig is %.3f mm lopsided at rest\n", lopsided * 1000.0);
        }
    }
    if (floorSizingDue && !floorSized) {
        floorSized = true;
        sizeFloorScenarios();
    }
    return true;
}

void RealPhases::runAll() {
    // (What the phases share is made by wants(), when the first phase that needs it is wanted: the
    // probe and the rest pre-pose before any phase, the floor sizing before the first phase of
    // the floor families or later - where runAll made them unconditionally, until 2026-12-01.
    // The names are --list's headings.)
    report.group("the rig standard's roles");
    rigPhases();
    report.group("hand gestures");
    handPhases();
    report.group("pose utilities, the dials");
    utilityPhases();
    report.group("the arms");
    armPhases();
    report.group("lifting her off the floor");
    liftPhases();
    report.group("crouches");
    crouchPhases();
    floorSizingDue = true;
    report.group("live contacts, the kneel");
    contactPhases();
    report.group("from a kneel");
    kneelPhases();
    report.group("self-collision");
    collisionPhases();
    report.group("the skin shell");
    skinPhases();
    report.group("wrists and ankles tied; a held drag at rest");
    tiedPhases();
    report.group("the arm on the body; a limb on a breast");
    touchPhases();
    report.group("the touch matrix: every part brought to every other");
    matrixPhases();
    report.group("sitting on the floor");
    sitPhases();
    report.group("the feet");
    stancePhases();
    report.group("knee and elbow drags");
    limbDragPhases();
    report.group("pelvis drags");
    pelvisPhases();
    report.group("the trunk");
    trunkPhases();
    report.group("user pins, tremble");
    pinPhases();
    report.group("what a grab lands on");
    grabPhases();
    report.group("the soft body's fields");
    softBodyPhases();
    report.group("the tail");
    tailPhases();
}

RunResult RealPhases::run(Scenario sc) const {
    sc.prePose.insert(sc.prePose.begin(), restPose.begin(), restPose.end());
    RunResult r = runScenario(bones, sc, v);
    if (!r.ok) {
        failures.push_back("run failed: " + r.error);
    }
    return r;
}

IdleMetrics RealPhases::runIdle(Scenario sc) const {
    sc.prePose.insert(sc.prePose.begin(), restPose.begin(), restPose.end());
    return runIdleMetrics(bones, sc);
}

bool RealPhases::limitBoundEnd(const RunResult& r, const char* canonical) const {
    const std::string name = resolveBoneName(probe, canonical);
    for (std::size_t i = 0; i < bones.size() && i < r.endEuler.size(); ++i) {
        if (bones[i].name != name) {
            continue;
        }
        for (int a = 0; a < 3; ++a) {
            if (bones[i].rotationLimited[a] &&
                bones[i].rotationMax[a] - bones[i].rotationMin[a] >= 10.0f &&
                (r.endEuler[i][a] <= bones[i].rotationMin[a] + 5.0f ||
                 r.endEuler[i][a] >= bones[i].rotationMax[a] - 5.0f)) {
                return true;
            }
        }
    }
    return false;
}

void RealPhases::phaseLegs(const std::string& name, std::vector<Gate> gates, const RunResult& r,
                           const LegGates& lg) {
    if (!r.ok && failures.empty()) { // (a failed result reported a second time: its record went with the first)
        failures.push_back("run failed: " + r.error);
    }
    if (reportFailure(name)) {
        return;
    }
    for (const Gate& g : legInfo(r, lg)) {
        gates.push_back(g);
    }
    report.phase(name, gates);
}

void RealPhases::reportPhase(const std::string& name, const std::vector<Gate>& gates) {
    if (!reportFailure(name)) {
        report.phase(name, gates);
    }
}

void RealPhases::skipPhase(const std::string& name, const char* why) {
    if (!reportFailure(name)) {
        report.skip(name, why);
    }
}

bool RealPhases::reportFailure(const std::string& name) {
    if (failures.empty()) {
        return false;
    }
    const std::string why = failures.front();
    failures.clear();
    report.phase(name, {gateMin(why.c_str(), 0.0, 1.0)});
    return true;
}

double RealPhases::fromDownDeg(const RunResult& r, const char* from, const char* to) const {
    const int a = need(from), b = need(to);
    if (a < 0 || b < 0 || static_cast<std::size_t>(std::max(a, b)) >= r.endPos.size()) {
        return -1.0;
    }
    const glm::vec3 d = r.endPos[static_cast<std::size_t>(b)] - r.endPos[static_cast<std::size_t>(a)];
    return glm::length(d) > 1.0e-4f ? static_cast<double>(glm::degrees(std::acos(glm::clamp(glm::dot(glm::normalize(d), glm::vec3(0.0f, -1.0f, 0.0f)), -1.0f, 1.0f)))) : -1.0;
}

int RealPhases::need(const char* canonical) const {
    const int bone = indexOf(canonical);
    if (bone < 0) {
        failures.push_back(std::string("bone not found: ") + canonical);
    }
    return bone;
}

bool RealPhases::wantsSized(const char* key, const float& size, const char* why) {
    if (!wants(key)) {
        return false;
    }
    const bool sized = size > 0.0f; // (read AFTER wants(), which is what sizes the floor scenarios)
    if (!sized) {
        skipPhase(std::string("[real] the ") + key + " phases", why);
    }
    return sized;
}

bool RealPhases::under(int node, int ancestor) const {
    for (int cur = node; cur >= 0; cur = bones[static_cast<std::size_t>(cur)].parent) {
        if (cur == ancestor) {
            return true;
        }
    }
    return false;
}

int RealPhases::findPelvisBone() const {
    const int hip = indexOf("hip");
    const int lFoot = indexOf("lFoot"), rFoot = indexOf("rFoot");
    int found = -1;
    for (std::size_t i = 0; i < bones.size() && hip >= 0; ++i) {
        if (bones[i].parent == hip && under(lFoot, static_cast<int>(i)) && under(rFoot, static_cast<int>(i))) {
            found = static_cast<int>(i);
        }
    }
    return found >= 0 ? found : indexOf("pelvis");
}

/// The T-pose rest pre-pose (restPose): the rigs whose hands rest above the shoulders.
void RealPhases::findRestPose() {
    const int hand = resolveBone(probe, "lHand");
    const int collar = resolveBone(probe, "lCollar");
    if (hand >= 0 && collar >= 0 &&
        probe.boneWorldPosition(static_cast<std::size_t>(hand)).y >
            probe.boneWorldPosition(static_cast<std::size_t>(collar)).y - 0.10f) {
        // The shoulder's third channel lowers the arm on these rigs (its authored range
        // reaches -75/-85 on the left); the right mirrors as (x, -y, -z).
        restPose = {{"lShldr", glm::vec3(0.0f, 0.0f, -65.0f)},
                    {"rShldr", glm::vec3(0.0f, 0.0f, 65.0f)}};
        std::printf("[info] T-pose rest: arms lowered by a shoulder pre-pose in every phase\n");
    }
    // (Every probe that applies restPose resolves the names first — resolveBoneName — as the
    // simulator does: posed by the RAW canonical name, a probe on a rig that calls its shoulder
    // otherwise stayed in its T-pose while the run lowered the arms, and every target read off
    // its hand was off by the arm's whole swing — the rigging-add-on-style FBX rig's hand lays landed
    // at the far knee, 2026-11-03. The reference T-pose generations carry the literal names,
    // so nothing changes there.)
    restPosed.build(bones);
    for (const auto& [bone, euler] : restPose) {
        restPosed.setBoneRotation(resolveBoneName(restPosed, bone), euler);
    }
}

/// The floor scenarios' SIZING, once per rig, before the first phase that reads it:
/// --- LIVE CONTACTS (IkRig::updateContacts): joints that reach the floor MID-DRAG become
/// supports. Before this, only the drag-start contacts were ever pinned: a hand or knee
/// coming down rode the trunk as an inactive subtree straight through the floor (8cm on a
/// deep crouch), and a hand left on the floor by one drag never let go in the next.
/// (1) An ALL-FOURS descent: the figure bent 90° at the hips (the hip bone pitched forward,
/// the thighs counter-rotated so the legs stay vertical, a little spine flexion) with the
/// arms hanging; the hip is dragged down until the fingertips touch and 3cm past. The
/// hands must plant where they touched and stay (the arms fold under the body as it comes
/// down), never sinking below
/// their planting height. The descent is sized per rig from the pre-posed hand height, and
/// skipped where the pose does not bring the hands within reach of the floor.
/// 45° at the hips (not 60°): the oldest generation's thigh range ends at -100°, and a
/// 60° pre-pose left it no room for the crouch's own flexion — its feet strained 5cm
/// before the hands even landed.
void RealPhases::sizeFloorScenarios() {
    Armature posedProbe;
    posedProbe.build(bones);
    const int hip = resolveBone(posedProbe, "hip");
    const int knee = resolveBone(posedProbe, "lShin");
    const int ankle = resolveBone(posedProbe, "lFoot");
    if (hip >= 0 && knee >= 0 && ankle >= 0) {
        // A kneel's pelvis sits where a vertical thigh puts it: the hip bone's rest height
        // above the knee, plus the knee's floor clearance (kneelNatural; the clearance was a
        // flat 1.5cm when this was written, see below). The drag
        // goes 14cm PAST that: a knee's fold plane follows its thigh's swing (a knee is a
        // hinge), and on the main figure family that plane
        // contains the standing foot only with the knee splayed outward, where it reaches
        // the floor ~8cm below the kneeling height; the older and newest generations'
        // knees plant near the kneeling height and their planted knees then STOP the hip
        // (a hard pin under a descending drag — IkRig::boundLivePins). The knees land a
        // shin's flat reach ahead of the ankles (the tucked-toe ankle ~13.5cm above the
        // knee), so the hip travels forward by that reach less its rest offset ahead of
        // the ankles.
        const glm::vec3 hipP = posedProbe.boneWorldPosition(static_cast<std::size_t>(hip));
        const glm::vec3 kneeP = posedProbe.boneWorldPosition(static_cast<std::size_t>(knee));
        const glm::vec3 ankleP = posedProbe.boneWorldPosition(static_cast<std::size_t>(ankle));
        // (The knee's FLOOR CLEARANCE is the rig's, fitted to the figure's skin since
        // 2026-09-21 — 4-5.5cm, where it was a flat 1.5: read it off a rig built as a run's is.)
        {
            Armature fitted;
            fitted.build(bones);
            applyBodyMesh(fitted, 1.0f);
            fitted.setSelectedBone(hip);
            if (fitted.beginIkDrag() && fitted.ikRig() != nullptr) {
                // (DIRECTIONAL: a kneeling shin lies with its FRONT down, a sitting pelvis
                // rests on what is below it, tipped a little back.)
                kneeClearance = fitted.ikRig()->floorClearanceAlong(knee, glm::vec3(0.0f, 0.0f, 1.0f));
                seatClearance = fitted.ikRig()->floorClearanceAlong(hip, glm::vec3(0.0f, -0.97f, -0.24f));
                if (resolveBone(posedProbe, "chest_2") >= 0) {
                    chestBackClearance = fitted.ikRig()->floorClearanceAlong(resolveBone(posedProbe, "chest_2"), glm::vec3(0.0f, 0.0f, -1.0f));
                }
                fitted.endIkDrag();
            }
        }
        kneelNatural = kneeP.y - kneeClearance;
        // (To a centimetre over where the seat's own flesh stops her: 15cm while the pelvis's
        // clearance was 1.5 and she sank 5cm of flesh into the floor at that height.)
        sitDrop = hipP.y - std::max(0.15f, seatClearance + 0.01f);
        kneelDrop = kneelNatural + 0.14f;
        const float shin = glm::length(ankleP - kneeP);
        const float reach = std::sqrt(std::max(shin * shin - 0.135f * 0.135f, 0.0f));
        kneelForward = reach - (hipP.z - ankleP.z);
    }
    bool posed = true;
    for (const auto& [bone, euler] : restPose) {
        posed = posed && posedProbe.setBoneRotation(resolveBoneName(posedProbe, bone), euler);
    }
    for (const auto& [bone, euler] : kAllFoursPose) {
        posed = posed && posedProbe.setBoneRotation(resolveBoneName(posedProbe, bone), euler);
    }
    const int hand = resolveBone(posedProbe, "lHand");
    if (posed && hand >= 0) {
        // The hand plants when its LOWEST part (a fingertip) reaches its 1.5cm clearance;
        // the hip then goes 3cm further, which the arms absorb by folding. (Sizing the
        // descent from the hand JOINT instead drove the oldest rigs' straight arms 10cm
        // past their plant — a fold no joint-space fit can start from a perfectly straight
        // arm, so their hands ended out of reach and rose 5cm on release.)
        float lowest = posedProbe.boneWorldPosition(static_cast<std::size_t>(hand)).y;
        for (std::size_t i = 0; i < posedProbe.boneCount(); ++i) {
            for (int cur = posedProbe.boneParent(i); cur >= 0;
                 cur = posedProbe.boneParent(static_cast<std::size_t>(cur))) {
                if (cur == hand) {
                    lowest = std::min(lowest, posedProbe.boneWorldPosition(i).y);
                    break;
                }
            }
        }
        const float drop = lowest - 0.015f + 0.03f;
        if (drop > 0.15f && drop < 0.75f) {
            allFoursDrop = drop;
        }
    }
}

/// The entry point (realphases.h): every real-figure phase the report wants, on @p bones.
void realPhases(Report& report, const std::vector<ArmatureBone>& bones) {
    RealPhases(report, bones).runAll();
}

} // namespace ikharness
