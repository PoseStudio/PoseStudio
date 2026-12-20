// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturejoinedpins.cpp
 * @brief JOINED PINS — joints pinned TO EACH OTHER (2026-12-03; the app's "Pin Together").
 *
 * A user pin holds a joint at a place in the world. A joined pin holds two points of one figure
 * at the DISTANCE they have from each other, and to nothing else: wrists tied together, a hand
 * kept on a knee or on the other wrist, both hands on a staff. Pull an elbow and its wrist takes
 * the other wrist — and that arm — along; move the body and the pair goes with it.
 *
 * What it is made of, all of it in this file:
 *
 *  - THE PINS (m_joinedPins): part of the pose snapshot, as the user pins are — "@join:<a>|<b>"
 *    rows — so joining and releasing are undoable, undo restores the pins of that moment, and a
 *    .pose file and a project carry them. A pin is made on two JOINTS, which is what the selection
 *    and "Pin Together" go on knowing it by.
 *
 *  - THE PIN POINTS: what the link actually holds is one POINT at each end — at its joint when the
 *    pin is made, and movable from there to anywhere on the figure (the app: drag the pin's
 *    marker over the body). Two hands held together often meet at the wrists, a hand's breadth up
 *    the forearm from the hand's joint; a palm rests on a hip, not the hand's joint in it. A moved point is rigid
 *    with the bone that carries that flesh (pinPointCarrier) and is kept as an offset in that
 *    bone's frame, so it rides every later pose. MOVING A POINT POSES NOTHING AND NOTHING HOLDS
 *    IT BACK: the tie is as long as its two points are apart, and —
 *
 *  - THE DISTANCE IS READ AT EVERY DRAG'S START (captureJoinedPins), exactly as a user pin holds
 *    its joint where a drag finds it. So whatever changes it between drags without a solve — a
 *    pin point moved, a Transform dial, B / S / T, Reset Pose, a loaded pose — re-defines what
 *    "together" is, and no drag ever begins with a pair to haul back into place.
 *
 *  - THE ROW (ikJoinedRows): one JointLinkTask a pin, at a user pin's weight, between the two
 *    points. The solver's row is the distance's own (jointsolver.h): a channel that carries both
 *    points turns the pair and costs nothing.
 *
 *  - WHO ANSWERS IT. A row moves nothing unless the solve has the bones: the rig counts a bone
 *    that carries a pin point as it counts a pin when it marks what a drag moves
 *    (IkRig::setJoinedNodes), so BOTH limbs of a pair are unknowns whichever is pulled; a bone
 *    that carries a point OFF its joint turns the point with its own channels, which join the
 *    unknowns (ikJoinedOwnChannels); under a scoped drag (Ctrl) the partner's limb is let into
 *    the chain (ikJoinedUnknowns); a joined limb is priced as a limb serving a pin — it follows
 *    readily — and the trunk between two joined points keeps the trunk's price (ikJoinedClasses);
 *    and an arm with a pin point in it is not the idle arms' hang's (joinedBelow, read by
 *    hangArmHeld): hung plumb by a post-step it would leave its partner.
 *
 * NOT covered, by design or for now: the figure move (Ctrl + the hips) carries the figure rigidly
 * and a digit's drag is the digit's alone — neither reads the pins; forward kinematics (the
 * dials, the pose utilities) never did hold a pin; and a pin is two points of ONE figure.
 *
 * Vulkan-free and Qt-free (std + GLM).
 */

#include "armature.h"

#include "armatureiksolvestate.h"
#include "armatureiksolvetuning.h"
#include "ik/ikrig.h"
#include "ik/jointsolver.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace pose {

namespace {

const bool kJoinedTrace = std::getenv("POSESTUDIO_JOINED_PIN_TRACE") != nullptr; // the pins a drag holds, and each one's miss per tick

/// A pin point this far or less from its bone's joint is AT the joint as far as the bone's own
/// channels go (metres): they turn about the joint and move such a point by nothing worth an
/// unknown. Further out — a point up a forearm on the hand's bone, a palm — they do turn it.
constexpr float kPinPointOwnChannels = 0.005f;

bool finite(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

} // namespace

// --- The pins (the pose's) --------------------------------------------------------------------

bool Armature::joinableBone(int bone) const {
    // (A joint the posing UI can select as a body joint: a finger's or a toe's joint is posed
    // alone — the digit drag reads no pin — and a bone of the face rig or a carpal is never
    // selected at all. Read off the classes as they stand: every bone is a body bone until the
    // rig has classed them, which pinBonesTogether sees to.)
    if (bone < 0 || bone >= static_cast<int>(m_bones.size())) {
        return false;
    }
    return m_boneClass.size() != m_bones.size() ||
           m_boneClass[static_cast<std::size_t>(bone)] == static_cast<char>(BoneClass::Body);
}

int Armature::findJoinedPin(int a, int b) const {
    const int lo = std::min(a, b);
    const int hi = std::max(a, b);
    for (std::size_t p = 0; p < m_joinedPins.size(); ++p) {
        if (m_joinedPins[p].a == lo && m_joinedPins[p].b == hi) {
            return static_cast<int>(p);
        }
    }
    return -1;
}

void Armature::sortJoinedPins() {
    std::sort(m_joinedPins.begin(), m_joinedPins.end(), [](const JoinedPin& l, const JoinedPin& r) {
        return l.a != r.a ? l.a < r.a : l.b < r.b;
    });
}

bool Armature::bonesPinnedTogether(int a, int b) const {
    return a != b && findJoinedPin(a, b) >= 0;
}

bool Armature::boneJoined(std::size_t index) const {
    const int bone = static_cast<int>(index);
    for (const JoinedPin& pin : m_joinedPins) {
        if (pin.a == bone || pin.b == bone) {
            return true;
        }
    }
    return false;
}

bool Armature::pinBonesTogether(int a, int b) {
    ensureIkRig(); // (the bone classes: which joints can be joined)
    a = posingBone(a);
    b = posingBone(b);
    if (a == b || !joinableBone(a) || !joinableBone(b) || bonesPinnedTogether(a, b)) {
        return false;
    }
    JoinedPin pin;
    pin.a = std::min(a, b);
    pin.b = std::max(a, b);
    pin.pointA.bone = pin.a; // each pin point starts AT its joint
    pin.pointB.bone = pin.b;
    m_joinedPins.push_back(pin);
    sortJoinedPins();
    return true;
}

bool Armature::unpinBonesFromEachOther(int a, int b) {
    const int found = findJoinedPin(a, b);
    return found >= 0 && removeJoinedPin(static_cast<std::size_t>(found));
}

bool Armature::removeJoinedPin(std::size_t pin) {
    if (pin >= m_joinedPins.size()) {
        return false;
    }
    m_joinedPins.erase(m_joinedPins.begin() + static_cast<std::ptrdiff_t>(pin));
    return true;
}

void Armature::clearJoinedPins() {
    m_joinedPins.clear();
}

std::vector<int> Armature::joinSelection() const {
    std::vector<int> joints;
    if (m_selectedBone < 0 || m_selectedBone >= static_cast<int>(m_bones.size())) {
        return joints;
    }
    joints.push_back(m_selectedBone);
    for (const int member : m_groupBones) {
        if (member != m_selectedBone && std::find(joints.begin(), joints.end(), member) == joints.end()) {
            joints.push_back(member);
        }
    }
    return joints;
}

int Armature::selectionJoinState() const {
    const std::vector<int> joints = joinSelection();
    if (joints.empty()) {
        return 0;
    }
    if (joints.size() == 1) {
        return boneJoined(static_cast<std::size_t>(joints.front())) ? -1 : 0; // (one joint: its pins can be released)
    }
    bool any = false;
    bool all = true;
    for (std::size_t i = 0; i < joints.size(); ++i) {
        for (std::size_t j = i + 1; j < joints.size(); ++j) {
            if (!joinableBone(joints[i]) || !joinableBone(joints[j])) {
                continue;
            }
            any = true;
            all = all && bonesPinnedTogether(joints[i], joints[j]);
        }
    }
    return !any ? 0 : all ? -1 : 1;
}

int Armature::togglePinSelectionTogether() {
    const std::vector<int> joints = joinSelection();
    const int              state = selectionJoinState();
    int                    changed = 0;
    if (state == 0) {
        return 0;
    }
    if (joints.size() == 1) {
        // One joint selected: every pin it is part of is released.
        const int bone = joints.front();
        for (std::size_t p = m_joinedPins.size(); p-- > 0;) {
            if (m_joinedPins[p].a == bone || m_joinedPins[p].b == bone) {
                removeJoinedPin(p);
                --changed;
            }
        }
        return changed;
    }
    // Several: EVERY pair among them (three joints pinned together are a triangle, not a hinge
    // about the first one) — joined where any is missing, released where all are there.
    for (std::size_t i = 0; i < joints.size(); ++i) {
        for (std::size_t j = i + 1; j < joints.size(); ++j) {
            if (state > 0) {
                changed += pinBonesTogether(joints[i], joints[j]) ? 1 : 0;
            } else {
                changed -= unpinBonesFromEachOther(joints[i], joints[j]) ? 1 : 0;
            }
        }
    }
    return changed;
}

// --- The pin points ---------------------------------------------------------------------------

bool Armature::usablePinPoint(const JoinedPinPoint& point) const {
    return point.bone >= 0 && static_cast<std::size_t>(point.bone) < m_bones.size() &&
           static_cast<std::size_t>(point.bone) < m_poseGlobal.size() && finite(point.offset);
}

glm::vec3 Armature::pinPointModel(const JoinedPinPoint& point) const {
    const glm::mat4& frame = m_poseGlobal[static_cast<std::size_t>(point.bone)];
    // (At its joint: the joint's own place, bit for bit — what a pin held before its points
    // could be moved, and what every pin that was never touched still holds.)
    return point.offset == glm::vec3(0.0f) ? glm::vec3(frame[3]) : glm::vec3(frame * glm::vec4(point.offset, 1.0f));
}

glm::vec3 Armature::joinedPinPointWorld(std::size_t pin, int end) const {
    if (pin >= m_joinedPins.size()) {
        return glm::vec3(0.0f);
    }
    const JoinedPin& held = m_joinedPins[pin];
    JoinedPinPoint   point = held.point(end);
    if (!usablePinPoint(point)) {
        point = JoinedPinPoint{held.joint(end), glm::vec3(0.0f)}; // (a row that named no bone of this figure: at its joint)
        if (!usablePinPoint(point)) {
            return glm::vec3(0.0f);
        }
    }
    return glm::vec3(m_transform * glm::vec4(pinPointModel(point), 1.0f));
}

int Armature::pinPointCarrier(int bone) {
    if (bone < 0 || bone >= static_cast<int>(m_bones.size())) {
        return -1;
    }
    // The face is the HEAD's flesh and a carpal the hand's or the foot's (posingBone); a finger
    // or a toe is posed alone, by a solve that reads no pin, so a point on one is the hand's or
    // the foot's too — it stays where it was put while the digit curls.
    int carrier = posingBone(bone);
    if (carrier >= 0 && m_boneClass.size() == m_bones.size() &&
        m_boneClass[static_cast<std::size_t>(carrier)] == static_cast<char>(BoneClass::Digit) &&
        static_cast<std::size_t>(carrier) < m_boneLimbEnd.size() && m_boneLimbEnd[static_cast<std::size_t>(carrier)] >= 0) {
        carrier = m_boneLimbEnd[static_cast<std::size_t>(carrier)];
    }
    // A DRIVEN helper (an imported rig's twist or "share" bone: computeSkinMatrices turns it from
    // its driver, after every solve) is no bone a solve can count on: the first bone above it
    // that the pose itself turns carries the point.
    while (carrier >= 0 && m_bones[static_cast<std::size_t>(carrier)].drivenBy >= 0 &&
           m_bones[static_cast<std::size_t>(carrier)].parent >= 0) {
        carrier = m_bones[static_cast<std::size_t>(carrier)].parent;
    }
    return carrier;
}

bool Armature::setJoinedPinPoint(std::size_t pin, int end, int bone, const glm::vec3& worldPoint) {
    const int carrier = pinPointCarrier(bone);
    if (pin >= m_joinedPins.size() || carrier < 0 || static_cast<std::size_t>(carrier) >= m_poseGlobal.size()) {
        return false;
    }
    JoinedPinPoint moved;
    moved.bone = carrier;
    moved.offset = glm::vec3(glm::inverse(m_transform * m_poseGlobal[static_cast<std::size_t>(carrier)]) * glm::vec4(worldPoint, 1.0f));
    JoinedPinPoint& point = m_joinedPins[pin].point(end);
    if (!finite(moved.offset) || (point.bone == moved.bone && point.offset == moved.offset)) {
        return false;
    }
    point = moved;
    return true;
}

bool Armature::setJoinedPinPointOnSegment(std::size_t pin, int end, int bone, float share) {
    int nearJoint = -1;
    int farJoint = -1;
    if (pin >= m_joinedPins.size() || bone < 0 || bone >= static_cast<int>(m_bones.size()) ||
        !rigidSegment(bone, nearJoint, farJoint)) {
        return false;
    }
    share = glm::clamp(share, 0.0f, 1.0f);
    const glm::vec3 from(m_poseGlobal[static_cast<std::size_t>(nearJoint)][3]);
    const glm::vec3 to(m_poseGlobal[static_cast<std::size_t>(farJoint)][3]);
    const glm::vec3 world(m_transform * glm::vec4(glm::mix(from, to, share), 1.0f));
    return setJoinedPinPoint(pin, end, segmentCarrierAt(nearJoint, farJoint, share), world);
}

int Armature::segmentCarrierAt(int nearJoint, int farJoint, float share) const {
    const glm::vec3 from(m_poseGlobal[static_cast<std::size_t>(nearJoint)][3]);
    const glm::vec3 axis = glm::vec3(m_poseGlobal[static_cast<std::size_t>(farJoint)][3]) - from;
    const float     length2 = glm::dot(axis, axis);
    // Where the limb's twist is cut out into bones ON the chain, the lower stretch's skin is its
    // twist bone's: the last of them whose joint lies at or before the point. (Walked up from the
    // far joint; a chain that does not lead to the near joint — never, by rigidSegment — ends it.)
    for (int cur = m_bones[static_cast<std::size_t>(farJoint)].parent; cur >= 0 && cur != nearJoint;
         cur = m_bones[static_cast<std::size_t>(cur)].parent) {
        const float at = length2 > 1.0e-12f ? glm::dot(glm::vec3(m_poseGlobal[static_cast<std::size_t>(cur)][3]) - from, axis) / length2 : 0.0f;
        if (at <= share + 1.0e-4f) {
            return cur;
        }
    }
    return nearJoint;
}

bool Armature::setJoinedPinPointIn(std::size_t pin, int end, int entryBone, int exitBone, const glm::vec3& worldPoint) {
    int bone = entryBone;
    if (exitBone >= 0 && exitBone != entryBone && entryBone >= 0 && static_cast<std::size_t>(exitBone) < m_bones.size() &&
        static_cast<std::size_t>(entryBone) < m_bones.size()) {
        const glm::vec3 point(glm::inverse(m_transform) * glm::vec4(worldPoint, 1.0f));
        // How far the point lies from a bone's BODY: the line of the rigid limb segment its flesh
        // belongs to (the bone that carries it: pinPointCarrier), or its joint where it has none;
        // with the segment's two joints and where along it the point falls.
        struct Body {
            float distance = 0.0f;
            int   nearJoint = -1;
            int   farJoint = -1;
            float share = 0.0f;
        };
        const auto bodyOf = [&](int skinBone) {
            Body      body;
            const int carrier = pinPointCarrier(skinBone);
            if (carrier < 0) {
                body.distance = 1.0e9f;
                return body;
            }
            const glm::vec3 joint(m_poseGlobal[static_cast<std::size_t>(carrier)][3]);
            body.distance = glm::length(point - joint);
            if (rigidSegment(carrier, body.nearJoint, body.farJoint)) {
                const glm::vec3 from(m_poseGlobal[static_cast<std::size_t>(body.nearJoint)][3]);
                const glm::vec3 axis = glm::vec3(m_poseGlobal[static_cast<std::size_t>(body.farJoint)][3]) - from;
                const float     length2 = glm::dot(axis, axis);
                body.share = length2 > 1.0e-12f ? glm::clamp(glm::dot(point - from, axis) / length2, 0.0f, 1.0f) : 0.0f;
                body.distance = glm::length(point - (from + axis * body.share));
            } else {
                body.nearJoint = -1;
            }
            return body;
        };
        const Body in = bodyOf(entryBone);
        const Body out = bodyOf(exitBone);
        const Body& nearer = out.distance < in.distance ? out : in;
        bone = out.distance < in.distance ? exitBone : entryBone;
        if (nearer.nearJoint >= 0) {
            bone = segmentCarrierAt(nearer.nearJoint, nearer.farJoint, nearer.share);
        }
    }
    return setJoinedPinPoint(pin, end, bone, worldPoint);
}

bool Armature::resetJoinedPinPoint(std::size_t pin, int end) {
    if (pin >= m_joinedPins.size() || m_joinedPins[pin].atJoint(end)) {
        return false;
    }
    m_joinedPins[pin].point(end) = JoinedPinPoint{m_joinedPins[pin].joint(end), glm::vec3(0.0f)};
    return true;
}

int Armature::pinPointWrist(int bone, const glm::vec3& modelPoint) const {
    const std::size_t n = m_bones.size();
    if (bone < 0 || static_cast<std::size_t>(bone) >= n || m_jsWristOf.size() != n) {
        return -1;
    }
    if (m_jsWristOf[static_cast<std::size_t>(bone)] >= 0) {
        return m_jsWristOf[static_cast<std::size_t>(bone)]; // the hand itself
    }
    int nearJoint = -1;
    int farJoint = -1;
    if (!rigidSegment(bone, nearJoint, farJoint) || m_jsWristOf[static_cast<std::size_t>(farJoint)] != farJoint) {
        return -1; // (not the forearm: the segment a wrist ends)
    }
    const glm::vec3 from(m_poseGlobal[static_cast<std::size_t>(nearJoint)][3]);
    const glm::vec3 axis = glm::vec3(m_poseGlobal[static_cast<std::size_t>(farJoint)][3]) - from;
    const float     length2 = glm::dot(axis, axis);
    // (The far half: a point at the wrist. A point by the ELBOW is the elbow's — a hand
    // pinned to the other elbow is a hand kept on it.)
    return length2 > 1.0e-12f && glm::dot(modelPoint - from, axis) / length2 >= 0.5f ? farJoint : -1;
}

// --- The pose snapshot's rows (capturePose / applyPose) -----------------------------------------

void Armature::captureJoinedPinRows(std::vector<std::pair<std::string, glm::vec3>>& pose) const {
    for (const JoinedPin& pin : m_joinedPins) {
        if (pin.a < 0 || pin.b < 0 || static_cast<std::size_t>(pin.b) >= m_boneNames.size()) {
            continue;
        }
        const std::string joints = m_boneNames[static_cast<std::size_t>(pin.a)] + kPoseJoinSeparator +
                                   m_boneNames[static_cast<std::size_t>(pin.b)];
        pose.emplace_back(kPoseJoinPrefix + joints, glm::vec3(1.0f, 0.0f, 0.0f));
        // A MOVED pin point: the bone that carries it, and its offset there. (An end still at its
        // joint writes nothing: a pin nobody adjusted is the one row it always was.)
        for (int end = 0; end < 2; ++end) {
            const JoinedPinPoint& point = pin.point(end);
            if (pin.atJoint(end) || !usablePinPoint(point) || static_cast<std::size_t>(point.bone) >= m_boneNames.size()) {
                continue;
            }
            pose.emplace_back((end == 0 ? kPoseJoinPoint1Prefix : kPoseJoinPoint2Prefix) + joints + kPoseJoinSeparator +
                                  m_boneNames[static_cast<std::size_t>(point.bone)],
                              point.offset);
        }
    }
}

bool Armature::applyJoinedPinRow(const std::string& name, const glm::vec3& value) {
    constexpr std::size_t pinLen = sizeof(kPoseJoinPrefix) - 1;
    constexpr std::size_t pointLen = sizeof(kPoseJoinPoint1Prefix) - 1;
    const bool isPin = name.compare(0, pinLen, kPoseJoinPrefix) == 0;
    const bool isPoint1 = name.compare(0, pointLen, kPoseJoinPoint1Prefix) == 0;
    const bool isPoint2 = name.compare(0, pointLen, kPoseJoinPoint2Prefix) == 0;
    if (!isPin && !isPoint1 && !isPoint2) {
        return false;
    }
    // The pin made on @p a and @p b, made here if the snapshot's rows come in another order.
    // (Stored as it reads: a pin a drag cannot use — a digit's joint — is passed over there, not
    // here, so a snapshot round-trips whatever it holds.)
    const auto pinOf = [&](int a, int b) {
        int found = findJoinedPin(a, b);
        if (found < 0) {
            JoinedPin pin;
            pin.a = std::min(a, b);
            pin.b = std::max(a, b);
            pin.pointA.bone = pin.a;
            pin.pointB.bone = pin.b;
            m_joinedPins.push_back(pin);
            sortJoinedPins();
            found = findJoinedPin(a, b);
        }
        return found;
    };
    // "<a>|<b>" — and "<a>|<b>|<bone>" for a pin point: the separator is tried wherever it
    // stands, since nothing forbids it in a bone's own name — the first split that names bones of
    // this figure is the row.
    const std::string body = name.substr(isPin ? pinLen : pointLen);
    for (std::size_t at = body.find(kPoseJoinSeparator); at != std::string::npos; at = body.find(kPoseJoinSeparator, at + 1)) {
        const int a = boneIndex(body.substr(0, at));
        if (a < 0) {
            continue;
        }
        if (isPin) {
            const int b = boneIndex(body.substr(at + 1));
            if (b >= 0 && a != b) {
                pinOf(a, b);
                break;
            }
            continue;
        }
        bool read = false;
        for (std::size_t next = body.find(kPoseJoinSeparator, at + 1); next != std::string::npos;
             next = body.find(kPoseJoinSeparator, next + 1)) {
            const int b = boneIndex(body.substr(at + 1, next - at - 1));
            const int carrier = boneIndex(body.substr(next + 1));
            if (b < 0 || a == b || carrier < 0 || !finite(value)) {
                continue;
            }
            // "@join1:" is the end of the joint the row names FIRST, "@join2:" of the second —
            // by name, so the row means the same on a figure that orders its bones differently.
            JoinedPin& pin = m_joinedPins[static_cast<std::size_t>(pinOf(a, b))];
            const int  joint = isPoint1 ? a : b;
            pin.point(joint == pin.a ? 0 : 1) = JoinedPinPoint{carrier, value};
            read = true;
            break;
        }
        if (read) {
            break;
        }
    }
    return true; // (a joined pin's row either way: never read as a bone's rotation)
}

// --- The drag's (beginIkDrag) -------------------------------------------------------------------

void Armature::captureJoinedPins(const std::vector<glm::vec3>& positions) {
    m_ikJoined.clear();
    std::vector<int> nodes;
    if (m_ikRig && m_jointSolver) {
        const int root = m_ikRig->rootNode();
        for (const JoinedPin& pin : m_joinedPins) {
            // The two bones that carry its points: body bones of the solved skeleton — the root
            // may be one: a hand pinned to the hips. (A pin made on anything else, or whose two
            // points ride ONE bone, stays in the pose and holds nothing.)
            if (!joinableBone(pin.a) || !joinableBone(pin.b) || !usablePinPoint(pin.pointA) || !usablePinPoint(pin.pointB)) {
                continue;
            }
            const int a = pin.pointA.bone;
            const int b = pin.pointB.bone;
            if (a == b || !joinableBone(a) || !joinableBone(b) || static_cast<std::size_t>(std::max(a, b)) >= positions.size() ||
                !m_jointSolver->isAncestorOrSelf(root, a) || !m_jointSolver->isAncestorOrSelf(root, b)) {
                continue;
            }
            IkJoinedPin held;
            held.a = a;
            held.b = b;
            held.offsetA = pin.pointA.offset;
            held.offsetB = pin.pointB.offset;
            // (@p positions are the posed joints, model space: a point at its joint reads its
            // joint's entry — the distance a pin held before its points could be moved.)
            const glm::vec3 pa = held.offsetA == glm::vec3(0.0f) ? positions[static_cast<std::size_t>(a)] : pinPointModel(pin.pointA);
            const glm::vec3 pb = held.offsetB == glm::vec3(0.0f) ? positions[static_cast<std::size_t>(b)] : pinPointModel(pin.pointB);
            held.distance = glm::length(pa - pb);
            m_ikJoined.push_back(held);
            nodes.push_back(a);
            nodes.push_back(b);
            if (kJoinedTrace) {
                std::fprintf(stderr, "[joined] %s + %s (the points on %s, %.1f mm from its joint, and %s, %.1f mm): held %.1f mm apart\n",
                             m_boneNames[static_cast<std::size_t>(pin.a)].c_str(), m_boneNames[static_cast<std::size_t>(pin.b)].c_str(),
                             m_boneNames[static_cast<std::size_t>(a)].c_str(), glm::length(held.offsetA) * 1000.0f,
                             m_boneNames[static_cast<std::size_t>(b)].c_str(), glm::length(held.offsetB) * 1000.0f,
                             held.distance * 1000.0f);
            }
        }
    }
    if (m_ikRig) {
        m_ikRig->setJoinedNodes(nodes); // (what a drag moves: IkRig::rebuildActiveSet)
    }
}

bool Armature::joinedBelow(int bone) const {
    for (const IkJoinedPin& held : m_ikJoined) {
        for (const int end : {held.a, held.b}) {
            for (int cur = end; cur >= 0; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
                if (cur == bone) {
                    return true;
                }
            }
        }
    }
    return false;
}

float Armature::joinedPinMaxError() const {
    float worst = 0.0f;
    for (const IkJoinedPin& held : m_ikJoined) {
        const glm::vec3 a = pinPointModel(JoinedPinPoint{held.a, held.offsetA});
        const glm::vec3 b = pinPointModel(JoinedPinPoint{held.b, held.offsetB});
        worst = std::max(worst, std::abs(glm::length(a - b) - held.distance));
    }
    return worst;
}

// --- The solve's readings (solveIk's stages call them where each belongs) -----------------------

/// A bone that carries a pin point OFF its joint turns that point with its own channels (a joint
/// is not moved by its own bone's: they turn about it): they join the unknowns, as a pin's do for
/// its held orientation — a hand tied by a point on its palm turns at the wrist to keep the tie.
void Armature::ikJoinedOwnChannels(IkSolveScratch& s) const {
    for (const IkJoinedPin& held : m_ikJoined) {
        const int       carriers[2] = {held.a, held.b};
        const glm::vec3 offsets[2] = {held.offsetA, held.offsetB};
        for (int end = 0; end < 2; ++end) {
            if (glm::length(offsets[end]) > kPinPointOwnChannels && carriers[end] != s.root &&
                s.solver.isAncestorOrSelf(s.root, carriers[end])) {
                s.dofBone[static_cast<std::size_t>(carriers[end])] = 1;
            }
        }
    }
}

/// A SCOPED drag's chain (ikChooseUnknowns): the partner of a pin point the chain moves joins
/// the unknowns with its own limb — from the partner up to, not including, its limb junction —
/// or the pair could only hold the dragged limb where it is. (Both points carried by the chain:
/// nothing to add, the chain turns the pair.)
void Armature::ikJoinedUnknowns(const IkSolveScratch& s, std::vector<char>& allowed) const {
    // (A point moves when a bone ABOVE its carrier turns — and, off its joint, when the carrier
    // itself does: a joint's own channels turn about it.)
    const auto first = [&](int carrier, const glm::vec3& offset) {
        return glm::length(offset) > kPinPointOwnChannels ? carrier : m_bones[static_cast<std::size_t>(carrier)].parent;
    };
    const auto carried = [&](int carrier, const glm::vec3& offset) {
        for (int cur = first(carrier, offset); cur >= 0; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
            if (allowed[static_cast<std::size_t>(cur)]) {
                return true;
            }
        }
        return false;
    };
    // (To a fixed point: a pair's partner may itself be joined to a third.)
    for (std::size_t round = 0; round <= m_ikJoined.size(); ++round) {
        bool grew = false;
        for (const IkJoinedPin& held : m_ikJoined) {
            const bool movesA = carried(held.a, held.offsetA);
            const bool movesB = carried(held.b, held.offsetB);
            if (movesA == movesB) {
                continue;
            }
            const int       partner = movesA ? held.b : held.a;
            const glm::vec3 partnerOffset = movesA ? held.offsetB : held.offsetA;
            const int       junction = s.rig.limbJunction(partner);
            for (int cur = first(partner, partnerOffset); cur >= 0 && cur != junction && cur != s.root;
                 cur = m_bones[static_cast<std::size_t>(cur)].parent) {
                if (!allowed[static_cast<std::size_t>(cur)]) {
                    allowed[static_cast<std::size_t>(cur)] = 1;
                    grew = true;
                }
            }
        }
        if (!grew) {
            break;
        }
    }
}

/// The PRICE of a joined limb (ikStiffnessClasses, after the pins'): from a bone that carries a
/// pin point up to its limb junction the bones are class 2 — a limb serving a pin, which gives
/// readily — with no twist price (an arm that follows its partner turns as it must). A point on
/// the TRUNK (the hips, a spine link, the neck, the head) leaves the trunk at the trunk's price:
/// a hand pinned to the chest brings the hand to the chest, not the chest to the hand.
void Armature::ikJoinedClasses(IkSolveScratch& s) const {
    for (const IkJoinedPin& held : m_ikJoined) {
        for (const int joint : {held.a, held.b}) {
            if (joint == s.root || s.rig.trunkJoint(joint)) {
                continue;
            }
            const int junction = s.rig.limbJunction(joint);
            for (int cur = joint; cur >= 0 && cur != junction && cur != s.root; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
                if (s.cls[static_cast<std::size_t>(cur)] == 0) {
                    s.cls[static_cast<std::size_t>(cur)] = 2;
                }
            }
        }
    }
}

/// THE ROWS: each pin's two points held the distance apart the press found them at, at a user
/// pin's weight (it is one: held as hard as a pin holds, so a joint pinned to the world AND to
/// another joint keeps both).
void Armature::ikJoinedRows(IkSolveScratch& s) const {
    static const bool kOff = std::getenv("IK_JS_NO_JOINED_PINS") != nullptr; // A/B probe: the pins hold nothing
    if (kOff) {
        return;
    }
    for (const IkJoinedPin& held : m_ikJoined) {
        JointLinkTask link;
        link.boneA = held.a;
        link.offsetA = glm::dvec3(held.offsetA);
        link.boneB = held.b;
        link.offsetB = glm::dvec3(held.offsetB);
        link.distance = static_cast<double>(held.distance);
        link.weight = kPinWeight * kUserPinScale;
        s.problem.links.push_back(link);
        if (kJoinedTrace) {
            const glm::vec3 a = pinPointModel(JoinedPinPoint{held.a, held.offsetA});
            const glm::vec3 b = pinPointModel(JoinedPinPoint{held.b, held.offsetB});
            std::fprintf(stderr, "[joined]   %s + %s: %.3f mm off\n", m_boneNames[static_cast<std::size_t>(held.a)].c_str(),
                         m_boneNames[static_cast<std::size_t>(held.b)].c_str(), (glm::length(a - b) - held.distance) * 1000.0f);
        }
    }
}

} // namespace pose
