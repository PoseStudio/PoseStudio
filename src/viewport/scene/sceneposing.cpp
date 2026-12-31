// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file sceneposing.cpp
 * @brief Scene's posing API: thin forwarders to the ACTIVE figure (Scene::figureModel) for
 *        FK/IK posing, the transform dials, the Shift+click group, pins, the pose utilities,
 *        grounding, the soft body, and the pose snapshot + file — and the Properties tab's Transform rows
 *        for a STATIC model (its place, turn and scale off its model transform).
 *
 * A translation unit of Scene (no header of its own) so scene.cpp stays the rendering
 * orchestration and this file stays the one-liners. Nearly every function here has the same
 * shape — find the figure, forward, no-op without one — and none of them knows anything the
 * Model / Armature don't; new posing behaviour belongs in the armature, never here (see
 * armature.h).
 */

#include "scene.h"

#include <algorithm>
#include <cmath>

#include "ikmath.h"
#include "model.h"
#include "posefile.h"

namespace pose {

void Scene::nudgeSelectedBone(const glm::vec3& deltaEulerDegrees) {
    if (Model* fig = figureModel()) {
        fig->nudgeSelectedBone(deltaEulerDegrees);
    }
}

namespace {

// A STATIC model's transform as the Properties tab's Transform rows read it: translation, (turn, tip,
// tilt) by the figure's own convention (Armature::figureRotationDeg: "YXZ", the tilt shown as the
// negative roll), and the scale along the model's own X, Y and Z (M = T · R · S: each column's
// length) — the rotation read on the branch nearest the one the model last showed
// (Model::staticRotationShown), which it updates (eulerFromMatrixNear: a Tip past 90 reads on, it
// does not flip the other two by 180).
void decomposeStaticTransform(const Model& model, glm::vec3& translation, glm::vec3& turnTipTilt, glm::vec3& scale) {
    const glm::mat4& m = model.transform();
    const glm::vec3  shown = model.staticRotationShown();
    translation = glm::vec3(m[3]);
    glm::mat3 rot(m);
    for (int c = 0; c < 3; ++c) {
        const float len = glm::length(rot[c]);
        scale[c] = len > 1e-8f ? len : 1.0f;
        if (len > 1e-8f) {
            rot[c] /= len;
        }
    }
    const glm::vec3 e = eulerFromMatrixNear(rot, "YXZ", glm::vec3(shown.y, shown.x, -shown.z)); // (pitch, yaw, roll)
    turnTipTilt = glm::vec3(e.y, e.x, -e.z);
    model.setStaticRotationShown(turnTipTilt);
}

// The joints the Transform dials turn: the selected joint's (dialJoint: a twist bone presents its
// bend joint) first, then each OTHER joint of a Shift+click selection once — two members
// presenting the same joint (a thigh and its twist bone) count once.
std::vector<int> dialJointsOfSelection(const Armature& arm) {
    std::vector<int> joints;
    const int        primary = arm.dialJoint(arm.highlightBone());
    if (primary >= 0) {
        joints.push_back(primary);
    }
    for (const int bone : arm.groupBones()) {
        const int j = arm.dialJoint(bone);
        if (j >= 0 && std::find(joints.begin(), joints.end(), j) == joints.end()) {
            joints.push_back(j);
        }
    }
    return joints;
}

glm::mat4 composeStaticTransform(const glm::vec3& translation, const glm::vec3& turnTipTilt, const glm::vec3& scale) {
    glm::mat4 m(eulerMatrix(glm::vec3(turnTipTilt.y, turnTipTilt.x, -turnTipTilt.z), "YXZ"));
    for (int c = 0; c < 3; ++c) {
        m[c] *= scale[c];
    }
    m[3] = glm::vec4(translation, 1.0f);
    return m;
}

} // namespace

Model* Scene::selectedStaticModel() {
    if (figureModel() != nullptr) {
        return nullptr;
    }
    Model* model = modelOrNull(selectedModelIndex());
    // (Not a model attached to a figure, though it may have no bones of its own to pose: her hair
    // goes where she goes, and has no place, turn or scale of its own.)
    return (model != nullptr && !model->hasSkeleton() && !model->isAttached()) ? model : nullptr;
}

const Model* Scene::selectedStaticModel() const {
    return const_cast<Scene*>(this)->selectedStaticModel();
}

bool Scene::setFigureScalePct(int axis, float pct) {
    if (axis < -1 || axis > 2) {
        return false;
    }
    // A FIGURE's Scale is one value for all three axes (Model::setFigureScale: about the point
    // between her soles), whatever the axis asked.
    if (Model* fig = figureModel(); fig != nullptr && fig->armature().figureRoot() >= 0) {
        return fig->setFigureScale(pct / 100.0f);
    }
    Model* model = selectedStaticModel();
    if (model == nullptr) {
        return false;
    }
    glm::vec3 t, rot, scale;
    decomposeStaticTransform(*model, t, rot, scale);
    const float s = std::max(0.01f, pct / 100.0f);
    if (axis < 0) {
        scale = glm::vec3(s); // (all three: the scripts' `scale <percent>`)
    } else {
        scale[axis] = s;
    }
    model->setTransform(composeStaticTransform(t, rot, scale));
    return true;
}

bool Scene::setStaticSize(int axis, float metres) {
    Model* model = selectedStaticModel();
    glm::vec3 lo, hi;
    if (model == nullptr || model->isNull() || axis < 0 || axis > 2 || !model->localBounds(lo, hi)) {
        return false;
    }
    const float extent = hi[axis] - lo[axis];
    if (!(extent > 1e-6f) || !(metres > 0.0f)) {
        return false; // (a flat side — a plane's thickness — has no size to scale to)
    }
    glm::vec3 t, rot, scale;
    decomposeStaticTransform(*model, t, rot, scale);
    scale[axis] = std::max(1e-4f, metres / extent);
    model->setTransform(composeStaticTransform(t, rot, scale));
    return true;
}

ObjectDimensions Scene::selectedDimensions() const {
    ObjectDimensions out;
    const int        selected = selectedModelIndex();
    if (selected < 0) {
        return out;
    }
    if (const Model* model = selectedStaticModel()) {
        glm::vec3 lo, hi;
        if (model->isNull() || !model->localBounds(lo, hi)) {
            return out;
        }
        glm::vec3 t, rot, scale;
        decomposeStaticTransform(*model, t, rot, scale);
        out.valid = true;
        out.editable = true;
        for (int a = 0; a < 3; ++a) {
            out.size[a] = (hi[a] - lo[a]) * scale[a];
        }
        return out;
    }
    const Model* fig = figureModel();
    if (fig == nullptr || selected != activeFigureIndex()) {
        return out; // (a fitted hair is the selection: it is hers, and has no size of its own)
    }
    // Her own axes: the vertical, and her lateral and forward turned by her Turn alone.
    const float     turn = glm::radians(fig->armature().figureRotationDeg().x);
    const glm::vec3 axes[3] = {glm::vec3(std::cos(turn), 0.0f, -std::sin(turn)), glm::vec3(0.0f, 1.0f, 0.0f),
                               glm::vec3(std::sin(turn), 0.0f, std::cos(turn))};
    if (!fig->posedDimensions(axes, out.size)) {
        return out;
    }
    out.valid = true;
    out.hasStanding = true;
    out.standingHeight = fig->standingHeight();
    return out;
}

JointTransform Scene::selectedJointTransform() const {
    JointTransform out;
    const Model*   fig = figureModel();
    if (fig == nullptr) {
        // A STATIC model selected (an OBJ, a splat scene): its place, orientation and scale off
        // its model transform, the rows the Figure group shows for a figure.
        if (const Model* model = selectedStaticModel()) {
            glm::vec3 t, rot, scale;
            decomposeStaticTransform(*model, t, rot, scale);
            out.figure = {true, t.x * 100.0f, t.y * 100.0f, t.z * 100.0f, rot.x, rot.y, rot.z,
                          {scale.x * 100.0f, scale.y * 100.0f, scale.z * 100.0f}, true, model->isNull()};
        }
        return out;
    }
    const Armature& arm = fig->armature();
    if (arm.figureRoot() >= 0) {
        // The figure's place and heading: valid with any posable figure, a joint selected or not.
        const glm::vec3 at = arm.figurePosition() * 100.0f;
        const glm::vec3 rot = arm.figureRotationDeg();
        const float     scale = fig->figureScale() * 100.0f;
        out.figure = {true, at.x, at.y, at.z, rot.x, rot.y, rot.z, {scale, scale, scale}};
    }
    const int joint = arm.dialJoint(arm.highlightBone());
    if (joint < 0) {
        return out;
    }
    out.valid = true;
    out.name = arm.boneName(static_cast<std::size_t>(joint));
    out.groupCount = static_cast<int>(dialJointsOfSelection(arm).size()) - 1; // (the others the dials turn with it: setSelectedJointDial)
    for (int k = 0; k < kJointDialCount; ++k) {
        const JointDial dial = arm.jointDial(joint, static_cast<JointDialKind>(k));
        if (dial.valid()) {
            out.dials[k] = {true, arm.jointDialValue(dial), dial.minValue, dial.maxValue};
        }
    }
    return out;
}

bool Scene::setSelectedJointDial(int dial, float value, bool absolute, const float* previousAsk) {
    Model* fig = figureModel();
    if (fig == nullptr || dial < 0 || dial >= kJointDialCount) {
        return false;
    }
    const Armature&     arm = fig->armature();
    const JointDialKind kind = static_cast<JointDialKind>(dial);
    const JointDial     primary = arm.jointDial(arm.highlightBone(), kind);
    if (!primary.valid()) {
        return false;
    }
    // THE GROUP turns with it (2026-11-07; the user: "when selecting multiple joints, especially
    // consecutive ones, we want to be able to use the transform sliders to alter the pose of all
    // the selected joints simultaneously"): every other joint of the selection is moved by the same
    // CHANGE on the dial's 0-100 scale — the change in what is ASKED, against the value last asked
    // of this dial in the open edit (previousAsk) or, at its first set, the primary's value as it
    // stands; NOT the change the primary made: a limit or the collision stop leaves its read-back
    // short of the ask, the panel's box holds the read-back, and re-asked at every mouse event the
    // shortfall moved the others again and again (2026-11-07) — each against its own range: a
    // run of spine joints bends evenly in proportion, the differences already posed between them
    // are kept, and a left and a right joint go mirrored (the dials' own convention). A member
    // without the motion (an elbow's Side-Side) sits it out; two members presenting the same joint
    // (a thigh and its twist bone) move it once. ABSOLUTE (the restore buttons, Reset All): each
    // to the value itself — every selected joint back to its rest pose.
    const float            delta = value - (previousAsk != nullptr ? *previousAsk : arm.jointDialValue(primary));
    bool                   changed = fig->setJointDial(primary, value);
    const std::vector<int> joints = dialJointsOfSelection(arm);
    for (std::size_t i = 1; i < joints.size(); ++i) {
        const JointDial member = arm.jointDial(joints[i], kind);
        if (member.valid()) {
            changed = fig->setJointDial(member, absolute ? value : arm.jointDialValue(member) + delta) || changed;
        }
    }
    return changed;
}

bool Scene::setFigurePosition(int axis, float cm) {
    if (axis < 0 || axis > 2) {
        return false;
    }
    if (Model* model = selectedStaticModel()) {
        glm::vec3 t, rot, scale;
        decomposeStaticTransform(*model, t, rot, scale);
        t[axis] = cm / 100.0f;
        model->setTransform(composeStaticTransform(t, rot, scale));
        return true;
    }
    Model* fig = figureModel();
    if (fig == nullptr || fig->armature().figureRoot() < 0) {
        return false;
    }
    glm::vec3 at = fig->armature().figurePosition();
    at[axis] = cm / 100.0f;
    fig->setFigurePosition(at);
    return true;
}

bool Scene::setFigureRotationDeg(int axis, float degrees) {
    if (axis < 0 || axis > 2) {
        return false;
    }
    if (Model* model = selectedStaticModel()) {
        glm::vec3 t, rot, scale;
        decomposeStaticTransform(*model, t, rot, scale);
        rot[axis] = degrees;
        model->setStaticRotationShown(rot); // (the branch asked for, not the one read)
        model->setTransform(composeStaticTransform(t, rot, scale));
        return true;
    }
    Model* fig = figureModel();
    if (fig == nullptr || fig->armature().figureRoot() < 0) {
        return false;
    }
    glm::vec3 rot = fig->armature().figureRotationDeg();
    rot[axis] = degrees;
    fig->setFigureRotationDeg(rot);
    return true;
}

bool Scene::selectedJointDialSweep(int dial, JointDialSweep& sweep) const {
    const Model* fig = figureModel();
    if (fig == nullptr || dial < 0 || dial >= kJointDialCount) {
        return false;
    }
    const Armature& arm = fig->armature();
    return arm.jointDialSweep(arm.jointDial(arm.highlightBone(), static_cast<JointDialKind>(dial)), sweep);
}

void Scene::finalizePose() {
    if (Model* fig = figureModel()) {
        fig->refreshCorrectives();
    }
}

bool Scene::beginBoneIkDrag(IkScope scope) {
    Model* fig = figureModel();
    return fig != nullptr && fig->beginIkDrag(scope);
}

bool Scene::dragBoneIkTo(const glm::vec3& targetWorld) {
    Model* fig = figureModel();
    return fig && fig->dragIkTo(targetWorld);
}

bool Scene::settleBoneIkTick() {
    Model* fig = figureModel();
    return fig && fig->settleIkTick();
}

void Scene::endBoneIkDrag() {
    if (Model* fig = figureModel()) {
        fig->endIkDrag();
    }
}

const Armature* Scene::figureArmature() const {
    const Model* fig = figureModel();
    return fig != nullptr ? &fig->armature() : nullptr;
}

bool Scene::ikGrabPointWorld(glm::vec3& out) const {
    const Model* fig = figureModel();
    if (!fig || fig->selectedBone() < 0 ||
        fig->selectedBone() >= static_cast<int>(fig->boneCount())) {
        return false;
    }
    out = fig->ikGrabPointWorld();
    return true;
}

void Scene::setIkGrabOnSegment(float share) {
    if (Model* fig = figureModel()) {
        fig->setIkGrabOnSegment(fig->selectedBone(), share);
    }
}

bool Scene::figureGroundGap(float& lowestY) const {
    const Model* fig = figureModel();
    if (fig == nullptr || !fig->groundGap(lowestY)) {
        return false;
    }
    // (… and her attached hair's part that rides her: a cap, the held part of a lock — the hair
    // that hangs is no part of where she stands.)
    for (const Model* attached : fig->attachments()) {
        float y = 0.0f;
        if (attached->groundGap(y)) {
            lowestY = std::min(lowestY, y);
        }
    }
    return true;
}

bool Scene::figureHairLowest(float& lowestY) const {
    // (The ACTIVE figure's — the posing target's, also while a hair of hers is the selection.)
    const Model* fig = modelOrNull(activeFigureIndex());
    if (fig == nullptr) {
        return false;
    }
    // (Her own hair, and her attached hair's.)
    bool any = fig->hairLowestY(lowestY);
    for (const Model* attached : fig->attachments()) {
        float y = 0.0f;
        if (attached->hairLowestY(y)) {
            lowestY = any ? std::min(lowestY, y) : y;
            any = true;
        }
    }
    return any;
}

void Scene::translateModelY(int index, float dy) {
    if (Model* model = modelOrNull(index)) {
        model->translateY(dy);
    }
}

bool Scene::beginLandingBounce(int index, float impactSpeed) {
    Model* model = modelOrNull(index);
    return model != nullptr && model->isFigure() && model->beginLandingBounce(impactSpeed);
}

bool Scene::landingBounceTick(int index, float seconds) {
    Model* model = modelOrNull(index);
    return model != nullptr && model->landingBounceTick(seconds);
}

bool Scene::tickSoftBody(int index, float dt) {
    Model* model = modelOrNull(index);
    return model != nullptr && model->isFigure() && model->tickSoftBody(dt);
}

bool Scene::softBodyMoving(int index) const {
    const Model* model = modelOrNull(index);
    return model != nullptr && model->softBodyMoving();
}

void Scene::primeSoftBody(int index) {
    Model* model = modelOrNull(index);
    if (model != nullptr && model->isFigure()) {
        model->primeSoftBody();
    }
}

void Scene::settleSoftBody(int index) {
    if (Model* model = modelOrNull(index)) {
        model->settleSoftBody();
    }
}

std::vector<int> Scene::applySoftBodySettings() {
    std::vector<int> woken;
    for (std::size_t i = 0; i < m_models.size(); ++i) {
        // (A figure's attached hair is put under the new settings with her: Armature::applySoftBodySettings.)
        if (m_models[i]->isFigure() && m_models[i]->applySoftBodySettings()) {
            woken.push_back(static_cast<int>(i));
        }
    }
    return woken;
}

float Scene::breastSwingDeg(int side) const {
    const Model* fig = figureModel();
    return fig ? fig->breastSwingDeg(side) : 0.0f;
}

float Scene::breastHangMm(int side) const {
    const Model* fig = figureModel();
    return fig ? fig->breastHangMm(side) : 0.0f;
}

float Scene::breastSideMm(int side) const {
    const Model* fig = figureModel();
    return fig ? fig->breastSideMm(side) : 0.0f;
}

float Scene::breastUpMm(int side) const {
    const Model* fig = figureModel();
    return fig ? fig->breastUpMm(side) : 0.0f;
}

void Scene::refreshBreastDent() {
    if (Model* fig = figureModel()) {
        fig->updateBreastDent();
    }
}

float Scene::thighMoveMm(int side) const {
    const Model* fig = figureModel();
    return fig ? fig->thighMoveMm(side) : 0.0f;
}

float Scene::buttockMoveMm(int side) const {
    const Model* fig = figureModel();
    return fig ? fig->buttockMoveMm(side) : 0.0f;
}

foldcontact::Report Scene::foldOverlap(int fold, bool bare) {
    Model* fig = figureModel();
    return fig ? fig->foldOverlap(fold, bare) : foldcontact::Report();
}

void Scene::endLandingBounce(int index) {
    if (Model* model = modelOrNull(index)) {
        model->endLandingBounce();
    }
}

bool Scene::beginHangFeetLanding(int index) {
    Model* model = modelOrNull(index);
    return model != nullptr && model->isFigure() && model->beginHangFeetLanding();
}

void Scene::poseHangFeet(int index, float hang) {
    if (Model* model = modelOrNull(index)) {
        model->poseHangFeet(hang);
    }
}

void Scene::poseHangFeetForFall(int index, float remaining, float total) {
    if (Model* model = modelOrNull(index)) {
        model->poseHangFeetForFall(remaining, total);
    }
}

void Scene::endHangFeetLanding(int index) {
    if (Model* model = modelOrNull(index)) {
        model->endHangFeetLanding();
    }
}

bool Scene::togglePinSelectedBone() {
    Model* fig = figureModel();
    return fig && fig->togglePinSelectedBone();
}

bool Scene::selectedBonePinned() const {
    const Model* fig = figureModel();
    return fig && fig->selectedBonePinned();
}

bool Scene::hasPinnedBones() const {
    const Model* fig = figureModel();
    return fig && fig->hasPinnedBones();
}

int Scene::selectionJoinState() const {
    const Model* fig = figureModel();
    return fig != nullptr ? fig->selectionJoinState() : 0;
}

int Scene::togglePinSelectionTogether() {
    Model* fig = figureModel();
    return fig != nullptr ? fig->togglePinSelectionTogether() : 0;
}

void Scene::unpinAllBones() {
    if (Model* fig = figureModel()) {
        fig->unpinAllBones();
    }
}

bool Scene::resetSelectedJoint(bool subtree) {
    Model* fig = figureModel();
    return fig && fig->resetSelectedBone(subtree);
}

void Scene::resetPose() {
    if (Model* fig = figureModel()) {
        fig->resetPose();
    }
}

void Scene::mirrorPose() {
    if (Model* fig = figureModel()) {
        fig->mirrorPose();
    }
}

bool Scene::mirrorSelectedLimb() {
    Model* fig = figureModel();
    return fig && fig->mirrorSelectedLimb();
}

std::vector<std::pair<std::string, glm::vec3>> Scene::capturePose() const {
    const Model* fig = figureModel();
    return fig ? fig->capturePose() : std::vector<std::pair<std::string, glm::vec3>>{};
}

void Scene::applyPose(const std::vector<std::pair<std::string, glm::vec3>>& pose) {
    if (Model* fig = figureModel()) {
        fig->applyPose(pose);
    }
}

bool Scene::savePose(const std::string& path) const {
    // The whole snapshot goes to the file — rotations plus the @trans:/@pin: rows (posefile.h).
    const Model* fig = figureModel();
    return fig != nullptr && writePoseFile(path, fig->capturePose());
}

bool Scene::loadPose(const std::string& path) {
    Model* fig = figureModel();
    if (!fig) {
        return false;
    }
    PoseRows pose;
    if (!readPoseFile(path, pose)) {
        return false; // unreadable or malformed: the figure's pose is left untouched
    }
    fig->applyPose(pose);
    return true;
}

bool Scene::removeGroupBone(int bone) {
    Model* fig = figureModel();
    return fig != nullptr && fig->removeFromGroup(bone);
}

std::vector<int> Scene::groupBones() const {
    const Model* fig = figureModel();
    return fig != nullptr ? fig->groupBones() : std::vector<int>();
}

void Scene::restoreSelection(int primary, const std::vector<int>& secondaries) {
    if (Model* fig = figureModel()) {
        fig->restoreSelection(primary, secondaries);
    }
}

bool Scene::setHoverJoint(int model, int bone) {
    bool changed = false;
    for (std::size_t m = 0; m < m_models.size(); ++m) {
        if (m_models[m]) {
            changed |= m_models[m]->setHoverBone(static_cast<int>(m) == model ? bone : -1);
        }
    }
    return changed;
}

bool Scene::hoverJoint(int& model, int& bone) const {
    for (std::size_t m = 0; m < m_models.size(); ++m) {
        if (m_models[m] && m_models[m]->hoverBone() >= 0) {
            model = static_cast<int>(m);
            bone = m_models[m]->hoverBone();
            return true;
        }
    }
    model = -1;
    bone = -1;
    return false;
}

bool Scene::hoverJointAt(float px, float py, float vpW, float vpH, const Camera& camera) {
    int       model = -1;
    int       bone = -1;
    glm::vec3 grab(0.0f);
    if (pickBoneAt(px, py, vpW, vpH, camera, model, bone, grab)) {
        // (What the click would SELECT: the head for a bone of the face rig, the hand for a carpal.)
        bone = m_models[static_cast<std::size_t>(model)]->posingBoneOf(bone);
    } else {
        model = -1;
        bone = -1;
    }
    return setHoverJoint(bone >= 0 ? model : -1, bone);
}

} // namespace pose
