// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armature.h
 * @brief The runtime skeleton of a posable figure: its bones, the per-joint pose (Euler rotation
 *        + translation), forward kinematics into skinning dual quaternions, the user's joint
 *        pins, and the full-body-IK integration — ONE class over several translation units:
 *
 *          armature.cpp           construction, FK, pose snapshots, reset / mirror, the dump
 *          armaturestructure.cpp  what the skeleton IS: the structure queries (twist bones, fold and
 *                                 locked channels, ancestry, limb segments), the FK collision stop's
 *                                 measure, the spine chain and the hand maps found once per skeleton
 *          armatureselection.cpp  the posing UI's state: the grab point, the group, the user pins
 *          armaturedials.cpp      the Transform dials
 *          armaturefigureplace.cpp  the figure's place and heading (the Properties tab's Transform group)
 *          armatureboneclass.cpp  the bone classes: what a selection selects and lights
 *          armatureik.cpp         the rig's build and the drag's lifecycle (begin / drag / settle /
 *                                 end)
 *          armatureiksolve.cpp    the per-tick solve on scene/ik/jointsolver.h and the tick around
 *                                 it — its stages are armatureiksolvedrag / -posture / -pins (with
 *                                 -pinsflatfoot / -pinscontact / -pinsfoot / -pinsknee) / -cursor /
 *                                 -rows.cpp over armatureiksolvestate.h, tuned by
 *                                 armatureiksolvetuning.h; its probes are armatureiksolvetrace.cpp
 *          armatureikpost.cpp     the tick's post-steps: the map of them, and what they mean for
 *                                 balance — the steps themselves are armatureikhang.cpp (the idle
 *                                 arms' hang: the shoulder), armatureikhangrelax.cpp (its elbow,
 *                                 wrist and fingers), both tuned by armatureikhang_detail.h, and
 *                                 armatureikhead.cpp (the head's righting)
 *          armatureikdigit.cpp    the digit drag
 *          armatureikfigure.cpp   the figure move
 *          armaturelanding.cpp    the landing bounce
 *          armaturehangfeet.cpp   a lifted figure's hanging feet, back on the floor
 *          armaturesoftbody.cpp   the soft body's common entry points — its parts are
 *                                 armaturebreasts.cpp, armaturebreastfield.cpp, armaturebuttocks.cpp,
 *                                 armaturethighs.cpp (the thighs' jiggle) and armaturefoldcontact.cpp
 *                                 (a knee's and an elbow's skins pressing)
 *
 *        The class's nested state types are declared in armaturetypes.h and armaturesoftbody.h.
 *
 * An Armature is everything about a figure's pose that is NOT geometry: Model owns one next to
 * its meshes and GPU buffers, uploads the dual quaternions it computes, and forwards every posing
 * call to it. The split is load-bearing: the armature is pure std + GLM — no Vulkan, no Qt — so
 * the IK harness (tools/ikharness/) drives the REAL drag loop on a real figure's dumped
 * skeleton, tick for tick as the viewport does, instead of a mirror copy that drifts. Anything
 * that changes how a pose is composed, clamped, or solved
 * belongs here, never in Model. A static model (an OBJ) still carries an Armature: empty of
 * bones, it holds the model transform and one identity joint for the shared skinned pipeline.
 *
 * HOW THE CLASS IS LAID OUT: one public block in API order; then the private functions, grouped by
 * the file that defines them; then the DATA, grouped by LIFETIME — each group under a banner that
 * says when its members are valid and who resets them. What build(), setBodyMesh() and
 * beginIkDrag() each have to know about a member is exactly that.
 */

#ifndef ARMATURE_H
#define ARMATURE_H

#include "bodymesh.h"
#include "armaturesoftbody.h" // the soft body's state types
#include "armaturetypes.h"    // the other nested state types
#include "hair.h"              // THE HAIR: the guide chains and their simulation

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pose {

// Pose-snapshot row prefixes (Armature::capturePose/applyPose): a bone's pose TRANSLATION is a
// "@trans:<boneName>" row and the user's joint PINS are "@pin:<boneName>" rows (value unused,
// written 1 0 0). Shared with the .pss project codec, which splits a snapshot into pose / pins
// + root translation — and with the IK harness, which reads the same rows.
// A JOINED PIN — two joints pinned to each other (armaturejoinedpins.cpp) — is a
// "@join:<boneName>|<boneName>" row (value unused, written 1 0 0). An end whose PIN POINT was
// moved off its joint adds a "@join1:<a>|<b>|<bone>" row (the first joint's end) or a
// "@join2:<a>|<b>|<bone>" row (the second's): the bone that carries the point, with the point's
// offset from that bone's joint, in the bone's frame, as the row's three numbers (metres).
inline constexpr char kPoseTranslationPrefix[] = "@trans:";
inline constexpr char kPosePinPrefix[]         = "@pin:";
inline constexpr char kPoseJoinPrefix[]        = "@join:";
inline constexpr char kPoseJoinPoint1Prefix[]  = "@join1:";
inline constexpr char kPoseJoinPoint2Prefix[]  = "@join2:";
inline constexpr char kPoseJoinSeparator       = '|';

class IkRig;
struct SkinField;
class JointSolver;
struct JointSolverDof;

/// One bone of an armature, as the importer (or a skeleton dump) describes it. Rest transforms
/// are TRANSLATION-ONLY (the figure format's convention: a bone's rest frame is axis-aligned with
/// model space; its orientation lives separately in `orientation` and cancels at rest).
struct ArmatureBone {
    std::string name;
    int         parent = -1;                 ///< Index into the bone list; -1 = the skeleton root.
    glm::vec3   localBindTranslation{0.0f};  ///< Rest position relative to the parent joint (model units).
    glm::vec3   orientation{0.0f};           ///< Rest orientation, Euler degrees APPLIED x, then y, then z (eulerMatrix's "ZYX") — the frame pose rotations act in.
    std::string rotationOrder = "XYZ";       ///< The format's rotation_order: the order the channels are APPLIED in (first = innermost, the twist).
    // Per-axis pose-rotation limits (degrees): the joint's anatomical range of motion. Only axes
    // flagged in `rotationLimited` are enforced; the others rotate freely.
    glm::vec3   rotationMin{0.0f};
    glm::vec3   rotationMax{0.0f};
    glm::bvec3  rotationLimited{false, false, false};
    /// A DRIVEN bone (ModelBone::drivenBy): its Euler = driveFactor * the driver's, re-derived at
    /// every pose change (computeSkinMatrices). -1: not driven.
    int         drivenBy = -1;
    glm::vec3   driveFactor{0.0f};
    /// ModelBone::roleHint: the standard's name for what the file says this bone is ("" = nothing said).
    std::string roleHint;
};

struct IkSolveScratch;
struct IkPinRowState; // the per-tick solve's shared stage state (armatureiksolvestate.h)

// (pose::IkScope — what an IK drag may move — and pose::BoneClass — what a bone is to the posing
// UI — are armaturetypes.h's, included above: they are what scene.h needs of this file, and a
// header that only passes a scope along need not read the whole Armature.)

/// The three TRANSFORM DIALS of a joint (the Properties tab's joint page; Armature::jointDial): the bend in the
/// joint's natural direction, the bend in its secondary direction, and the twist about its length.
enum class JointDialKind { BendForward = 0, BendSideways = 1, Twist = 2 };
constexpr int kJointDialCount = 3;

/// One dial: the Euler channel it turns and the scale it reads on. 0 is the rest pose, 100 the
/// channel's limit in the dial's own direction (`fullDeg`, signed), and a negative value bends the
/// other way IN THE SAME PROPORTION — value / 100 * fullDeg degrees — until the channel's other
/// limit stops it: a knee authored -11..155 reads -7.1..100. `bone` is -1 for a motion the joint
/// does not have (a locked channel: a hinge elbow's side bend).
struct JointDial {
    int   bone = -1;       ///< The bone whose channel the dial turns (a limb's TWIST may be its twist bone's).
    int   axis = 0;        ///< ... and the channel (0/1/2 = x/y/z).
    float fullDeg = 0.0f;  ///< The channel's angle at dial 100.
    float minValue = 0.0f; ///< The dial's range: where the channel's limits stop it.
    float maxValue = 0.0f;
    bool  valid() const { return bone >= 0; }
};

/// How turning a dial moves the limb it swings — what the viewport's mouse mode (B / S / T) reads
/// to let the limb go the way the mouse goes (Armature::jointDialSweep).
struct JointDialSweep {
    glm::vec3 tip{0.0f};          ///< A world point on the limb the dial swings: its far end, as posed.
    glm::vec3 tipPerDegree{0.0f}; ///< That point's world velocity per degree toward the dial's POSITIVE side.
    float     degreesPerUnit = 0.0f; ///< Degrees of the channel per dial unit (|fullDeg| / 100).
};

/**
 * @class Armature
 * @brief Bones + pose + FK + pins + full-body IK for one figure. Vulkan-free, Qt-free.
 *
 * Pose model: each bone's `poseLocal` = localBind · orient · R(euler, rotationOrder) · orient⁻¹,
 * plus a pose translation in the parent frame — the solve root's is THE FIGURE'S PLACE (what a hip
 * walk, the figure move, the Ground button's drop and the Properties tab's Transform group write, and
 * a pose file carries as its `@trans:` row). poseGlobal chains parent-first; the skin transform is
 * poseGlobal · inverseBind, converted to a unit dual quaternion for the shaders. The world
 * transform of the whole model (the model matrix) also lives here — IK, picking, and grounding
 * all need it alongside the pose.
 */
class Armature {
public:
    Armature();
    ~Armature();
    Armature(Armature&&) noexcept;
    Armature& operator=(Armature&&) noexcept;
    Armature(const Armature&) = delete;
    Armature& operator=(const Armature&) = delete;

    // --- Construction, the skeleton dump, the body mesh ---
    /// Builds the runtime skeleton from @p bones (parents must precede children — figure
    /// skeletons are listed in hierarchy order) at bind pose. An empty list makes a static
    /// armature: no bones, one identity joint. CONSTRUCT-ONCE contract: build() resets EVERY
    /// member first (pose, selection, pins, transform, and the whole IK state block), so it is
    /// exactly equivalent to building a freshly constructed Armature — which is how it is used
    /// (once per Model, right after construction; the harness does the same).
    void build(const std::vector<ArmatureBone>& bones);

    /// Writes the skeleton (one bone per line — see loadDump for the format) so the IK harness
    /// can run its drag-loop tests against a REAL figure's rig. Returns false if @p path can't
    /// be written. Debug hook (POSESTUDIO_DUMP_SKELETON=<path> in Model's constructor). NOT
    /// carried: a driven bone's driver (ArmatureBone::drivenBy / driveFactor) — a rig loaded from
    /// a dump poses its driven helpers as rigid bones.
    bool dump(const std::string& path) const;

    /// Reads a skeleton written by dump(): `name parent order tx ty tz ox oy oz minx miny minz
    /// maxx maxy maxz lx ly lz [role=<standard name>]` per line (local bind translation,
    /// orientation Euler degrees, the per-axis limits and their enable flags, and the optional
    /// trailing role hint, ArmatureBone::roleHint). The name may contain spaces — it is everything
    /// before the last 17 fields — and an empty line or one that begins with `#` is skipped.
    /// Returns false (leaving @p out empty) on a read or parse failure.
    static bool loadDump(const std::string& path, std::vector<ArmatureBone>& out);

    /// The figure's BODY MESH SAMPLE (bodymesh.h): the skinned mesh's bind positions with the
    /// bone each follows. Set once after build() (the Model at import; the harness from the
    /// dump's sidecar); the IK rig fits its self-collision volumes to it when it is built
    /// (IkRig::buildBodyVolumes) — without one the volumes are sized from the skeleton. A rig
    /// already built is dropped so the next use rebuilds it with the mesh. dump() writes the
    /// sample next to the skeleton as `<path>.mesh`.
    void setBodyMesh(std::vector<BodyMeshPoint> mesh);

    // --- Skeleton ---
    bool               hasSkeleton() const { return !m_bones.empty(); }
    std::size_t        boneCount() const { return m_bones.size(); }
    const std::string& boneName(std::size_t i) const { return m_boneNames[i]; }
    int                boneParent(std::size_t i) const { return m_bones[i].parent; }
    /// Index of the bone named @p name, or -1.
    int boneIndex(const std::string& name) const {
        const auto it = m_boneIndex.find(name);
        return it == m_boneIndex.end() ? -1 : it->second;
    }
    /// The number of skinning joints the shaders see: the bone count — and after the bones THE
    /// HAIR's joints (setHair) — or 1 (identity) for a static armature.
    std::uint32_t jointCount() const {
        return static_cast<std::uint32_t>(m_bones.empty() ? 1 : m_bones.size() + static_cast<std::size_t>(m_hair.jointCount()));
    }

    // --- World transform (the model matrix) ---
    const glm::mat4& transform() const { return m_transform; }
    /// The model transform's SCALE, read along its up axis: a figure's Scale (setFigureScale,
    /// uniform), 1 for an unscaled model. (A static model's per-axis scale is its Model's.)
    float modelScale() const;
    /// The model transform's ROTATION, its columns made unit: what turns a DIRECTION between the
    /// model's frame and the world's, the scale taken off.
    glm::mat3 transformRotation() const;
    /// THE FLOOR's height (world y = 0) in model space. Every reader that put it at
    /// -m_transform[3][1] assumed an unscaled transform; with a figure's Scale it is that over the
    /// scale (the transform turns no figure, so the floor stays level in her frame). The same
    /// number, to the bit, for an unscaled transform.
    float floorInModel() const;
    /// Moves the figure by @p dy along world Y IN HER POSE: the solve root's pose translation —
    /// the figure's place, what a hip walk and the Ctrl+drag figure move write and a pose file
    /// carries as its `@trans:` row. The Ground button's drop goes here (2026-09-28), so it is a
    /// pose edit like any other: undoable, saved with the pose, and taken back by Reset Pose
    /// together with everything else. (It went into the model transform until then, which no pose
    /// operation touches: a figure lifted in her pose, grounded, and reset stood below the floor
    /// by the lift.) A boneless model has no pose: there it is translateY().
    void shiftPoseY(float dy);

    /// Replaces the model's world transform (the .pss load path restores a saved TRS here)
    /// and refreshes the transform-dependent bone world positions.
    void setTransform(const glm::mat4& transform);

    // --- Pose state ---
    /// Current world-space position of each joint (updated whenever the pose changes).
    const glm::vec3& boneWorldPosition(std::size_t i) const { return m_boneWorldPos[i]; }
    /// The accumulated pose rotation of bone @p i (Euler degrees, its rotation order).
    const glm::vec3& boneEuler(std::size_t i) const { return m_boneEuler[i]; }
    /// The pose translation of bone @p i (parent frame): the solve root's is the figure's place
    /// (see m_boneTranslation).
    const glm::vec3& boneTranslation(std::size_t i) const { return m_boneTranslation[i]; }
    /// Bone @p i's posed model-space transform (poseGlobal) as of the last pose update.
    const glm::mat4& poseGlobal(std::size_t i) const { return m_poseGlobal[i]; }
    /// A HAND's palm normal as posed (world, unit), or zero for a bone that is not a wrist (see
    /// ensureHandMaps): the bind's DOWN across the fingers' line — palms face down in a T-pose,
    /// down and in in an A-pose — carried by the hand's rotation. Where a laid hand faces: the
    /// harness's hand-lay gates and the in-app scripts' `palm.<bone>.<axis>` read it.
    glm::vec3 handPalmNormal(int wrist) const;
    /// Bone @p i's inverse bind transform (the skin transform is poseGlobal · inverseBind).
    const glm::mat4& inverseBind(std::size_t i) const { return m_bones[i].inverseBind; }
    /// The skinning DUAL QUATERNIONS — per joint two vec4s: real = rotation as (x,y,z,w), dual =
    /// 0.5·(0,t)·real carrying the translation — recomputed by every pose update. The shaders
    /// blend THESE, not matrices: the figure format authors its weights (and every pose
    /// corrective) against dual-quaternion skinning, and linear matrix blending collapses deep
    /// bends (a 155° knee folded into a shapeless blob that the pose correctives made worse).
    const std::vector<glm::vec4>& skinDualQuats() const { return m_skinDualQuats; }
    /// Bumped by every pose update; the GPU layer uploads per frame in flight when it changes.
    std::uint64_t skinVersion() const { return m_skinVersion; }

    /// Recomputes every bone's poseGlobal from its poseLocal, the world positions, and the skin
    /// dual quaternions. Every pose path ends here; callers that edit several bones' Euler
    /// through the primitives below call it once afterwards.
    void computeSkinMatrices();

    // --- Selection (the posing UI's current joint) ---
    int  selectedBone() const { return m_selectedBone; }
    /// The joint the selection HIGHLIGHT shows (the tinted flesh, the skeleton overlay's hot
    /// segments): the selected joint — the USER's through a landing bounce, which drags the hips
    /// by the solve's own machinery and must not light them up for its half second.
    int highlightBone() const { return m_landing.active ? m_landing.selected : m_selectedBone; }
    /// Selects bone @p index (-1: nothing) — or, for a bone of the face rig, the HEAD (posingBone).
    void setSelectedBone(int index) {
        m_selectedBone = posingBone(index);
        m_ikGrabBone = -1; // (a grab point is the pick's that made the selection: Scene::selectBoneAt sets it after)
        clearGroup();      // (a plain selection is of ONE joint: THE GROUP, below)
    }
    /// Selects the bone named @p name (diagnostics / the IK benchmark; a face-rig bone's name
    /// selects the head); the index of the bone NAMED, or -1.
    int selectBoneByName(const std::string& name) {
        const int index = boneIndex(name);
        if (index >= 0) {
            m_selectedBone = posingBone(index);
            m_ikGrabBone = -1;
            clearGroup();
        }
        return index;
    }
    /// Selects EXACTLY bone @p index (out of range: nothing) — a bone of the face rig or a carpal
    /// as ITSELF, where setSelectedBone selects what it stands for in posing (the head, the hand).
    /// The Scene panel's rows (2026-12-31): every bone listed there is selected by its own row,
    /// lit by its own skin and turned by its own dials. A DRAG of such a selection is still the
    /// drag of what it stands for (beginIkDrag), and a pin set on it is that joint's.
    void selectBoneExact(int index) {
        m_selectedBone = (index >= 0 && index < static_cast<int>(m_bones.size())) ? index : -1;
        m_ikGrabBone = -1;
        clearGroup();
    }
    /// What @p bone is to the posing UI (see BoneClass). Found by STRUCTURE with the IK rig, which
    /// this builds on first use: the face rig is what hangs below the rig's head; a digit's joint
    /// hangs below a wrist (ensureHandMaps) or below an ankle (the most proximal joint of a foot),
    /// BENDS (its widest limited channel spans kDigitMinRangeDeg or more: a carpal's does not),
    /// stands OUT in its hand or foot (kDigitMinReachShare of the limb end's reach: a heel bone or
    /// a mid-foot bone at the ankle does not) and carries ONE digit at most (the ball of the foot
    /// the toes fan from is the foot's, a carpal with two fingers the hand's). Body for a boneless
    /// model. POSESTUDIO_POSE_ALL_BONES makes every bone Body (the A/B probe: the face rig
    /// selectable and a digit grab the limb's, as before 2026-09-28); POSESTUDIO_BONE_CLASS_TRACE
    /// prints what was found.
    BoneClass boneClass(int bone);
    /// The bone a selection of @p bone selects: the HEAD for a bone of the face rig, the hand or
    /// the foot (the limb end, m_boneLimbEnd) for a Carpal, else itself.
    int posingBone(int bone);
    /// posingBone() as the classes stand, without building the rig (@p bone itself until it is
    /// built): for read-only callers — the scripted test asks what a name's selection IS.
    int knownPosingBone(int bone) const;
    /// True when @p bone's flesh is LIT with the selection though the bone is neither the selected
    /// joint nor its twin: a bone of the FACE RIG while the head is selected — the face is the
    /// head's, and lit by the head bone's own skin weights alone a click on a cheek lit the scalp —
    /// or a CARPAL while its hand or foot is (the palm is the carpals' flesh, 2026-10-28).
    /// (Reads the classes as they stand: false until the rig has been built.)
    bool highlightedWithSelection(int bone) const;
    /// The highlighted joint's twin (see m_highlightTwin), or -1 without a selection or twin.
    int selectedHighlightTwin() const {
        const int bone = highlightBone();
        return (bone >= 0 && bone < static_cast<int>(m_highlightTwin.size())) ? m_highlightTwin[static_cast<std::size_t>(bone)]
                                                                              : -1;
    }

    // --- THE HOVER HIGHLIGHT (2026-12-31): the joint a click at the pointer would select, lit
    // faintly BEFORE the click so that the user sees what the press will take hold of. It is the
    // window's to set (a plain mouse move over the viewport) and no part of the pose, the selection
    // or a pose snapshot: nothing reads it but the joint buffer's lit half (Model::uploadJointsIfDirty).
    /// The hovered joint, or -1.
    int hoverBone() const { return m_hoverBone; }
    /// Sets the hovered joint (-1, or an index out of range: none). True when it changed.
    bool setHoverBone(int bone) {
        const int wanted = (bone >= 0 && bone < static_cast<int>(m_bones.size())) ? bone : -1;
        if (wanted == m_hoverBone) {
            return false;
        }
        m_hoverBone = wanted;
        return true;
    }
    /// True when @p bone's flesh is lit by the hover: the hovered joint, its highlight twin, and
    /// what lights WITH it as with a selection (the face rig under a hovered head, a carpal under
    /// its hovered hand or foot: highlightedWithSelection's rules).
    bool hoveredWith(int bone) const;

    // --- THE GROUP (2026-10-27): several joints taken hold of at once. Shift+click adds a joint
    // to the selection or takes it out; Shift+drag of any member pulls them all. The PRIMARY is the
    // selected joint — the pressed one: its grab point, its drag plane and every policy of a plain
    // drag are its — and the others are SECONDARIES riding the cursor's displacement with it
    // (beginIkDrag, updateGroupTargets). A group drag is a whole-body drag: the body answers as it
    // answers one joint — balance, steps, the hips yielding to a push, a tiptoe or a lift-off under
    // a pull beyond reach — with every grabbed limb freed and priced as the dragged one.
    /// Adds @p bone to the group as a secondary, or removes it when it is one; a bone of the face
    /// rig stands for the head, and a finger's or a toe's joint — posed alone (the digit drag) —
    /// or the primary itself is refused. Returns true when the bone is a member afterwards.
    bool toggleGroupBone(int bone);
    /// True when @p bone is a secondary of the group.
    bool inGroup(int bone) const;
    /// The secondaries, in the order they were added (never the primary).
    const std::vector<int>& groupBones() const { return m_groupBones; }
    void clearGroup();
    /// Makes @p bone the PRIMARY — a Shift+press on a member drags the group through that joint,
    /// its grab point the drag plane's: the previous primary joins the secondaries, @p bone leaves
    /// them; a bone that was no member is added this way. A face-rig bone stands for the head; a
    /// digit's joint is refused (false).
    bool makeGroupPrimary(int bone);
    /// Removes @p bone from the group — a Shift+CLICK on a member: a secondary simply leaves; the
    /// primary hands the selection to the first secondary or, alone, is deselected. False for a
    /// non-member.
    bool removeFromGroup(int bone);
    /// Bumped by every change of the group (the GPU's lit-joint upload keys on it).
    std::uint32_t groupVersion() const { return m_groupVersion; }
    /// Diagnostics (the scripted test, whose pixel lookup selects a bone BY NAME): puts the
    /// selection back — @p primary selected (-1: nothing) with @p secondaries as the group.
    void restoreSelection(int primary, const std::vector<int>& secondaries) {
        m_selectedBone = primary;
        m_ikGrabBone = -1;
        m_groupBones = secondaries;
        ++m_groupVersion;
    }

    // --- Forward-kinematic posing ---
    /// Poses the joint @p boneName by an Euler rotation (degrees) applied in its oriented frame
    /// (clamped to its anatomical limits), then recomputes the skin data. Returns false (no-op)
    /// if there is no such bone. @p eulerDegrees of 0 restores the bone's rest pose.
    bool setBoneRotation(const std::string& boneName, const glm::vec3& eulerDegrees);
    /// Adds @p deltaEulerDegrees to the selected bone's accumulated rotation and re-poses it.
    void nudgeSelectedBone(const glm::vec3& deltaEulerDegrees);

    // --- THE TRANSFORM DIALS (armaturedials.cpp): a joint's rotation as three 0-100 dials ---
    /// The joint a selection of @p bone presents: the bone itself, or — for a TWIST bone, which is
    /// a piece of its limb's rigid segment and no joint of its own — the bend bone it belongs to
    /// (a click on the lower thigh finds the thigh's twist bone: the joint is the thigh). -1 for
    /// a bad index.
    int dialJoint(int bone) const;
    /// Dial @p kind of the joint @p bone presents (dialJoint), found by STRUCTURE:
    ///   - the TWIST channel is the bone's length axis — the rotation order's first axis, the
    ///     format's own statement of it. Where the bend bone's is locked (a limb whose twist is
    ///     cut out into a twist bone), the dial turns that twist bone's;
    ///   - of the two others, BEND FORWARD is the joint's natural direction — the channel with
    ///     the wider range (a knee's or an elbow's fold, a wrist's flexion), or, where the two
    ///     are near equal (a shoulder, a spine joint), the one that carries the limb fore and aft
    ///     — and BEND SIDEWAYS the other;
    ///   - each dial's POSITIVE direction: a one-sided channel's long side (a knee flexes, an
    ///     elbow folds, a collar shrugs); else, for the forward bend, the way that takes what the
    ///     joint carries FORWARD, or where it moves up and down, DOWN (a wrist flexes, a finger
    ///     and a toe curl, a foot points); for the side bend and the twist the channel's longer
    ///     side, and on an even channel outward / toward her left — mirrored left and right, so
    ///     the same value on a left and a right joint gives mirrored poses.
    /// Reads the bone classes as they stand (the head is the bone the face rig hangs from): the
    /// same answer before and after the rig is built for every bone but the head, whose selection
    /// builds it anyway. An invalid dial for a bad index or a locked channel.
    JointDial jointDial(int bone, JointDialKind kind) const;
    /// The dial's reading of the pose as it stands.
    float jointDialValue(const JointDial& dial) const;
    /// Turns the dial's channel to @p value (clamped to the dial's range) — an FK rotation
    /// through the limits and the FK collision stop, so the pose may rest short of the value
    /// asked (read it back). False when nothing changed or the dial is invalid.
    bool setJointDial(const JointDial& dial, float value);
    /// How turning @p dial moves the limb it swings, in the pose as it stands: the limb's far end
    /// (the joint plus the way the bone lies, limbDirection, over the length of its rigid segment)
    /// and that point's velocity per degree of the dial's positive direction — the channel's
    /// axis as it stands (the rotation-order prefix applied, as the solver's Jacobian reads it)
    /// crossed with the lever. A TWIST turns the limb about its own length: its far end moves
    /// little or not at all (nil on a twist bone and on a straight limb) — the caller has no
    /// direction to follow there. False for an invalid dial.
    bool jointDialSweep(const JointDial& dial, JointDialSweep& sweep) const;

    // --- THE FIGURE'S PLACE AND HEADING (armaturefigureplace.cpp; the Properties tab's Transform group) ---
    /// The rig root (the hips): the rig's root node — the rig is built if it is not yet; -1 with
    /// no skeleton.
    int       figureRoot() const;
    /// Where the figure stands: the root's pose translation, in world metres (the figure move's
    /// and the Ground button's quantity, a pose file's `@trans:` row).
    glm::vec3 figurePosition() const;
    void      setFigurePosition(const glm::vec3& world);
    /// Which way the figure faces and leans: the root's world rotation as (turn, tip, tilt) in
    /// degrees — a TURN about the vertical (0 = facing +z as imported, positive = toward her
    /// left), then a TIP about her own lateral axis (positive = forward, face down), then a TILT
    /// about her own forward axis (positive = toward her left). Setting them turns the whole pose
    /// about the root joint, in the root's own unlimited channels; the feet keep their heights
    /// under a turn alone.
    /// The three are read back on the branch nearest the values last set or read
    /// (eulerFromMatrixNear), so a Tip carried past 90 reads 100, not 80 with the turn and the
    /// tilt flipped by 180.
    glm::vec3 figureRotationDeg() const;
    void      setFigureRotationDeg(const glm::vec3& turnTipTilt);
    /// A FIGURE'S SCALE (2026-12-30): the whole figure larger or smaller, one value for all three
    /// axes. It is the model transform's uniform scale — dual-quaternion skinning carries no
    /// scale, and the GPU applies the model transform after skinning — so everything the figure
    /// does in model space (the IK, the rig's floor clearances, the skin shell, the soft body,
    /// the hair) is the unscaled figure's, and the world sees it scaled. @p scale is clamped to
    /// [kMinFigureScale, kMaxFigureScale]; @p pivotWorld stays where it is (the caller hands the
    /// point between her soles: she grows from the floor she stands on), by a shift of the root's
    /// pose translation. False when nothing changed.
    bool setFigureScale(float scale, const glm::vec3& pivotWorld);
    /// Where the figure has been MOVED to, in the world: the point her bind origin (between her
    /// soles as imported) has been carried to by her root's pose translation — the model origin
    /// for a figure never moved. The Scale's pivot across the floor: scaled about it, her place
    /// (the Transform group's Left-Right / Back-Forward rows, which read that translation in the
    /// world) does not change.
    glm::vec3 figurePlaceWorld() const;
    static constexpr float kMinFigureScale = 0.01f;
    static constexpr float kMaxFigureScale = 100.0f;

    // --- Pose snapshots: what the undo stack, a .pose file and a .pss project carry ---
    /// Captures the current pose as (bone name, Euler degrees) for each non-rest joint, plus
    /// "@trans:<bone>" rows for pose translations and "@pin:<bone>" rows for user pins (see
    /// the pin notes below) — the snapshot the undo stack and the .pose file carry.
    std::vector<std::pair<std::string, glm::vec3>> capturePose() const;
    /// Resets to bind pose, then applies @p pose (bone name -> Euler degrees, @trans:/@pin:
    /// rows honoured, unknown names ignored) and recomputes the skin data.
    void applyPose(const std::vector<std::pair<std::string, glm::vec3>>& pose);

    // --- Pose utilities: reset and mirror (the Edit menu / joint context menu). Pins are left
    // untouched by all of them — they are constraints, not shape (Unpin All exists for that).
    /// The bone on the OTHER side of the body: paired by NAME (namerules::mirroredName: a side
    /// token anywhere in it — `lShin`/`rShin`, `thigh_l`/`thigh_r`, `Left`/`Right`) where the
    /// name's twin stands at the mirrored bind place, else by PLACE (build), else — once the rig
    /// is built — by ROLE (pairMirrorsByRole). A centre bone, or one with no twin, maps to itself.
    int mirrorBone(std::size_t index) const { return m_mirrorBone[index]; }
    /// Returns bone @p index to rest (rotation and pose translation zero); with @p subtree,
    /// every descendant too. The figure's ROOT reset alone (no subtree) returns its rotation and
    /// KEEPS its pose translation — the figure's place (figureRoot); from the root with its
    /// subtree, the whole figure returns, as resetPose. False without such a bone.
    bool resetBone(int index, bool subtree);
    /// Returns every bone to the bind pose (rotations + translations).
    void resetPose();
    /// Mirrors the WHOLE pose across the sagittal plane: left and right swap, centre bones flip.
    /// Per Euler channel the mirror is (x, -y, -z) and the pose translation negates x — exact
    /// for a reflection because the figure's left/right orientation frames are themselves
    /// mirrored ((a, b, c) <-> (a, -b, -c)), so the reflected world rotation lands in the other
    /// side's frame with exactly those channel values (verified geometrically in the harness).
    void mirrorPose();
    /// Copies bone @p index's pose AND its subtree's to the opposite side, mirrored (the
    /// matching bones there take the mirrored values; centre bones inside the subtree flip in
    /// place, so mirroring from the chest mirrors both arms and the head). False without such a
    /// bone.
    bool mirrorSubtreeToOpposite(int index);

    // --- User joint pins (see IkRig::beginDrag's userPins): a pinned joint is held exactly where
    // it is through every later IK drag of OTHER joints, until unpinned. Dragging a pinned joint
    // itself moves the pin. Pins are part of the POSE SNAPSHOT (capturePose/applyPose carry them
    // as "@pin:<bone>" rows), so a pin toggle is undoable, undoing a drag restores the pins of
    // that moment, and a .pose file reproduces its pins on load (a file without pin rows — an
    // older one — loads with none).
    /// Toggles the pin on the selected joint; returns the new pinned state (false with no selection).
    bool togglePinSelectedBone();
    bool isBonePinned(std::size_t index) const {
        return index < m_bonePinned.size() && m_bonePinned[index] != 0;
    }
    bool selectedBonePinned() const {
        return m_selectedBone >= 0 && isBonePinned(static_cast<std::size_t>(m_selectedBone));
    }
    bool hasPinnedBones() const; ///< Any user pin or joined pin set (the context menu's "Unpin All").
    void unpinAllBones();        ///< Clears every user pin and every joined pin (an undoable pose edit at the window).

    // --- JOINED PINS (2026-12-03; armaturejoinedpins.cpp): joints pinned TO EACH OTHER and to
    // nothing in the world — wrists tied together, a hand kept on a knee. Every later IK drag keeps
    // each pair the distance apart it finds them at; pull one joint's limb and the other joint,
    // with its limb, comes along. Part of the pose snapshot like the user pins ("@join:<a>|<b>"
    // rows): undoable, saved with a pose and a project. A pair is two BODY joints of this figure
    // (never a finger's or a toe's joint, which is posed alone).
    using JoinedPin = armaturestate::JoinedPin;           ///< (armaturetypes.h)
    using JoinedPinPoint = armaturestate::JoinedPinPoint;
    /// Pins @p a and @p b together; false when they are the same joint, one cannot be joined, or
    /// they are joined already.
    bool pinBonesTogether(int a, int b);
    bool unpinBonesFromEachOther(int a, int b); ///< False when they were not pinned together.
    bool bonesPinnedTogether(int a, int b) const;
    bool boneJoined(std::size_t index) const;   ///< @p index is one end of a joined pin.
    bool hasJoinedPins() const { return !m_joinedPins.empty(); }
    void clearJoinedPins();
    /// The pins, each with its joints' lower bone index first, sorted by their joints (the
    /// overlay draws them; the project file writes them).
    const std::vector<JoinedPin>& joinedPins() const { return m_joinedPins; }
    /// The index of the pin made on joints @p a and @p b (either order), or -1.
    int findJoinedPin(int a, int b) const;
    /// Releases pin @p pin (the marker's own "Unpin from Each Other"); false for no such pin.
    bool removeJoinedPin(std::size_t pin);

    // --- THE PIN POINTS (2026-12-03): where on the body each end of a joined pin is attached.
    // A pin is made with both points at its joints. A point can be MOVED anywhere on the figure —
    // up the forearm to the wrist, onto a palm, a hip — and is then rigid with the bone
    // that carries that flesh. Moving one poses nothing and is held back by nothing: the tie is
    // simply as long as the two points are apart, and the next drag keeps THAT distance (it reads
    // the distance at its start, as ever). Part of the pose snapshot ("@join1:" / "@join2:" rows).
    /// The pin point of end @p end (0 or 1) of pin @p pin as the pose has it now (world space).
    glm::vec3 joinedPinPointWorld(std::size_t pin, int end) const;
    /// Moves it: the point @p worldPoint becomes rigid with the bone that carries @p bone's flesh
    /// (pinPointCarrier). False for no such pin or bone, or when nothing changed.
    bool setJoinedPinPoint(std::size_t pin, int end, int bone, const glm::vec3& worldPoint);
    /// The same for a point found by a ray THROUGH the body (the marker's drag): @p entryBone
    /// weighs most on the skin the ray went in by and @p exitBone on the skin it left by. They
    /// are one bone for a limb seen from the side; where they differ — a ray along a forearm goes
    /// in at the hand and out by the elbow — the point is rigid with the one whose limb segment
    /// it lies nearer, and within a segment cut into several bones with the one that carries that
    /// stretch of it.
    bool setJoinedPinPointIn(std::size_t pin, int end, int entryBone, int exitBone, const glm::vec3& worldPoint);
    /// Moves it onto @p bone's rigid limb segment, @p share of the way from the segment's near
    /// joint to its far one, on the line between them (the harness's and the scripts' way to say
    /// "four fifths of the way down the forearm"); the bone of the segment that carries that
    /// stretch holds the point. False as setJoinedPinPoint, and for a bone that is no segment.
    bool setJoinedPinPointOnSegment(std::size_t pin, int end, int bone, float share);
    /// Puts it back at its joint. False when it was there.
    bool resetJoinedPinPoint(std::size_t pin, int end);
    /// The bone a point on @p bone's flesh is rigid with: the head for a bone of the face rig, the
    /// hand or the foot for a carpal's or a digit's, the first bone above a DRIVEN helper that the
    /// pose itself turns, else @p bone. (Builds the bone classes on first use.)
    int pinPointCarrier(int bone);
    /// What togglePinSelectionTogether() would do to the selection (the selected joint and THE
    /// GROUP's others): +1 pin them together, -1 release them, 0 nothing to do. Several joints
    /// are pinned together pair by pair, all of them; they are released when every pair is there
    /// already. ONE selected joint has nothing to be pinned to: its pairs can be released (-1).
    int selectionJoinState() const;
    /// Does it: returns how many pairs were made (> 0) or released (< 0).
    int togglePinSelectionTogether();
    /// The most any pair is off the distance the last drag began with (model space, metres) — the
    /// harness's and the scripts' measure; 0 when that drag held none.
    float joinedPinMaxError() const;
    /// THE SKIN SHELL's measure of the pose as it stands (metres; 0 with no rig or no body mesh):
    /// how far the skin of one body part stands inside another's, the deepest over every pair of
    /// parts — also the pairs no row is made for — beyond what the bind pose and the last drag's
    /// start had. Fingers are left out unless @p fingers (they are held softly: fingers give).
    /// What the tests read (the scripts' `skindepth`, the harness's skin penetration rows).
    /// @p probeBone / @p fieldBone, when given: the bone whose skin stands deepest, and the bone
    /// whose skin it is in (-1 with nothing inside).
    /// @p everyPair false: only the pairs of parts the shell keeps apart (the last drag's: its
    /// rules, and every part of two limbs pinned to each other).
    float skinPenetration(bool fingers = false, int* probeBone = nullptr, int* fieldBone = nullptr, bool everyPair = true) const;
    /// Per bone (@p out, sized to the bones): of an arm that HANGS idle in the drag in hand — no pin
    /// of the rig's and no joined pin in it — which no row of the volumes' or the skin's is on (the
    /// hang keeps it out of the body: ikPlaneRows). The harness's held-skin measure leaves it out.
    void hangingArmBones(std::vector<char>& out) const;
    /// How far the skin of @p bone's own part (a forearm, a hand's palm, a shin) stands from the
    /// TRUNK's skin in the pose as it is (m; negative: inside it; 1e9 where nothing is within
    /// reach or the figure has no skin shell) — IkRig::skinGapToTrunk. @p fieldBone (optional):
    /// the trunk bone whose skin is nearest.
    float skinGapToTrunk(int bone, int* fieldBone = nullptr) const;
    /// How far the skin of @p boneA's LIMB stands from @p boneB's limb's skin in the pose as it is
    /// (m; negative: inside; 1e9 where nothing of one is within reach of the other, the two bones
    /// are of one limb or the figure has no skin shell) — IkRig::skinGapBetween. @p probeBone /
    /// @p fieldBone (optional): whose skin is nearest whose.
    float skinGapBetween(int boneA, int boneB, int* probeBone = nullptr, int* fieldBone = nullptr, bool partsOnly = false) const;
    /// THE TRUNK'S SKIN AT A POINT, in the pose as it is: how far the model-space @p point stands
    /// from it (@p distance, m; negative inside) and which way is out there (@p outward, a unit
    /// vector) — IkRig::skinDistanceToTrunk. False without a skin shell, or where no trunk bone's
    /// skin answers for the point. What a test gesture sizes itself by: "a hand's breadth inside
    /// the skin of THIS body's back", where a distance from the spine fits one body alone.
    bool trunkSkinAt(const glm::vec3& point, float& distance, glm::vec3& outward, bool withHead = false) const;
    /// How far ANY two body parts' skins stand from each other in the pose as it is, whatever rule
    /// holds the pair (m; negative: inside; 1e9: out of reach, one limb, or no shell) —
    /// IkRig::skinGapOfParts: the trunk and the head count as limbs. The touch matrix's measure.
    float skinGapOfParts(int boneA, int boneB, int* probeBone = nullptr, int* fieldBone = nullptr, bool partsOnly = false, float clearOfA = 0.0f,
                         bool withFingers = false) const;
    /// The skin of @p bone's limb (the trunk and the head count) at a point, in the pose as it is —
    /// IkRig::skinDistanceToLimbOf. What a test gesture aims itself by.
    bool limbSkinAt(int bone, const glm::vec3& point, float& distance, glm::vec3& outward) const;

    // --- The IK GRAB POINT: where on the selected bone the user took hold ---
    /// A click picks a bone by its BODY as readily as by its joint, and what the user has hold of
    /// is the point under the cursor — not the bone's joint, which may be a forearm's length
    /// away. The drag plane passes through this point and the targets are where IT should go;
    /// what the solve drags is the nearest REAL joint of the rigid limb segment the point lies
    /// on (twist bones are part of their segment: a thigh is one piece from socket to knee), the
    /// point kept under the cursor as that segment turns. Before this the JOINT was asked to the
    /// cursor: a mid-thigh click hauled the hip socket — the pelvis — 20cm down to the pointer.
    /// @p worldPoint is taken as rigid with @p bone; cleared by any other selection.
    void setIkGrabPoint(int bone, const glm::vec3& worldPoint);
    /// The same by segment share (the harness): @p share of the way from the rigid segment's
    /// near joint to its far one, the segment being the one @p bone belongs to.
    void setIkGrabOnSegment(int bone, float share);
    /// The grab point as the pose has it now (world): the selected joint without one.
    glm::vec3 ikGrabPointWorld() const;
    /// What the last dragIkTo cost the solver: the passes and trials of every descent it ran (a
    /// tick at rest: none). The same number on every machine, where a time is not — what the
    /// harness gates a drag's cost on (JointSolver::Result::work).
    int ikTickWork() const { return m_jsTickWork; }
    /// Whether the drag is AT REST: the cursor still, the pose quiet, and no tick solved until
    /// the cursor moves again (dragIkTo, kRestTicks).
    bool ikDragAtRest() const { return m_resting; }

    // --- Full-body IK (scene/ik/): drag a joint, the whole body follows anatomically ---
    /// Begins an FBIK drag of the SELECTED joint: detects which joints are planted on the ground,
    /// pins them (feet for a standing figure — never the hip), and builds the balance support
    /// polygon. Builds the IK rig from the skeleton on first use. Returns false without a
    /// skeleton or selection. @p scope: the whole body (the plain drag), or the grabbed chain
    /// alone (Ctrl+drag) — see IkScope.
    bool beginIkDrag(IkScope scope = IkScope::Body);
    /// True while the drag in flight is a DIGIT drag (beginIkDrag on a finger's or a toe's joint):
    /// the digit alone moves, whatever the scope asked for, and the rig has no drag of its own.
    bool ikDigitDrag() const { return m_digitDrag; }
    /// One FBIK drag tick: the whole body is SOLVED, to convergence, so the selected joint sits
    /// on @p targetWorld with every pin, the floor, the body volumes and balance honoured, directly
    /// in the pose's own unknowns (the Euler channels inside their authored limits + the root's
    /// translation — scene/ik/jointsolver.h), and the result is applied in full. Returns true if
    /// the pose changed (or is still easing). Correctives are the Model's business.
    bool dragIkTo(const glm::vec3& targetWorld);
    /// One release tick after the button comes up: the drag continued under a still cursor. The
    /// pose already satisfies its pins, so there is nothing to land — except a pin target still
    /// being approached (a hovering figure healing onto the floor, a step that was in flight), a
    /// post-step still turning (an idle arm on its way to hanging, the head's righting) and the soft
    /// body's bounce, which ticks on alone once the pose is at rest: each finishes here, with a
    /// placed hand or foot held where it was let go. Call at the drag tick rate until it returns
    /// false (at most 120 ticks).
    bool settleIkTick();
    /// Ends the FBIK drag (the solved pose stays).
    void endIkDrag();
    /// The rig (null until built: by prepareIkRig, the first IK drag or the first pick) —
    /// diagnostics and the harness.
    const IkRig* ikRig() const { return m_ikRig.get(); }
    /// Builds the rig now (the roles of the rig standard with it): a figure's import does, so that
    /// the test tools' bone-name fallback (bonealiases.h) can resolve a name through the roles from
    /// the first command, and the first click pays nothing. A static model (no bones) builds none.
    void prepareIkRig() { ensureIkRig(); }
    /// True when the two bones are pieces of ONE rigid limb segment (a bend bone and its twist
    /// bones: a thigh from socket to knee), or the same bone. The scripted in-app test asks it:
    /// a pick that lands on a thigh's twist bone HAS found the thigh.
    bool sameRigidSegment(int a, int b) const;
    /// The rigid segment @p bone is a piece of — its NEAR joint (a twist bone's non-twist parent)
    /// and its FAR joint (the next real joint down the main chain): the joints a click on that
    /// body may snap to (Scene::selectBoneAt). False for a leaf with no segment.
    bool segmentJoints(int bone, int& nearJoint, int& farJoint) const { return rigidSegment(bone, nearJoint, farJoint); }
    /// The solve's DAMPING level (0 = none ... 3 = strong; process-wide, read once from
    /// IK_JS_DAMPING, else kIkDampingDefault = slight): a converged solve is instantaneous, which
    /// reads as a touch too snappy, so (1) the POSTURE eases toward its solution over a few ticks
    /// INSIDE the solve — each channel's posture term also pulls toward the previous tick's
    /// value, which leaves every constraint row (the cursor, the pins, the floor, the body
    /// volumes) exact on every tick and the resting pose unchanged; what eases is only the
    /// body's redundant follow-through — and (2) the cursor target runs through a critically
    /// damped follower about a tick long, which rounds the starts and stops of the grabbed joint
    /// itself. (Blending whole poses in joint space, the obvious damping, slides planted feet.)
    static int ikDamping();
    static constexpr int kIkDampingDefault = 1;
    static constexpr int kIkDampingLevels = 4;
    /// A channel whose limits span less than this is LOCKED (a twist bone's swing axes, a hinge's
    /// other channels): it has no dial and is never an unknown of a solve (isTwistBone's measure).
    static constexpr float kLockedRangeDeg = 2.0f;
    /// A FOLD channel (a knee's, an elbow's bend): at least kFoldRangeDeg of range, all but
    /// kFoldNarrowFraction of it to one side of straight; and a fold joint is a HINGE — its other
    /// channel, the twist excepted, spans no more than kFoldHingeOtherDeg (a knee's side channel
    /// spans 10 degrees, an elbow's is locked; a thigh's abduction, -85..15 on two generations,
    /// is no fold). isFoldChannel / foldAxisOf read the first two; the solve's posture model
    /// and the digit drag add the hinge test.
    static constexpr float kFoldRangeDeg = 100.0f;
    static constexpr float kFoldNarrowFraction = 0.2f;
    static constexpr float kFoldHingeOtherDeg = 60.0f;

    /// The rig's CONTACT pins (ground-detected, not user pins) while an IK drag is active — for
    /// the overlay's "which feet are planted" markers. Empty outside a drag.
    std::vector<int> activeContactPins() const;
    /// True for a joint whose floor clearance stands down because its foot LIES on its top behind a
    /// planted knee (the ankle and the mid-foot: their clearances are the standing foot's bind
    /// heights, and a lying ankle sits at the shin's radius) — the harness's penetration measure
    /// reads it, as the solve's floor rows do. See A KNEELING FOOT LIES FLAT.
    bool footLyingExempt(int node) const;

    // --- THE LANDING BOUNCE (armaturelanding.cpp): the Ground button's fall, landed on her feet ---
    /// Begins the landing's absorption for a figure that has just come down at @p impactSpeed (m/s,
    /// the fall's speed at the floor): the hips will dip over the planted feet, the legs folding
    /// under them, and come back up — a pelvis drag made by the solve's own machinery (the scoped
    /// one: the pelvis and the legs alone, no balance, no step, nothing re-posed), its depth the
    /// speed's (kLandingDip* in the tuning header). True when a bounce began. False — and nothing
    /// changed — when she did NOT land on her feet (a knee, a hand, the seat or the head on the
    /// floor; no foot on it; a pinned pelvis), when the dip would be imperceptible, without a
    /// skeleton, or while a drag owns the pose. PURELY AESTHETIC: the pose the bounce ends in is
    /// the pose it began in, exactly (endLandingBounce), so it is no pose edit and no undo entry.
    bool beginLandingBounce(float impactSpeed);
    /// The bounce @p seconds after the landing: the pose for that moment. False once it is over
    /// (or none is in flight): the caller then calls endLandingBounce().
    bool landingBounceTick(float seconds);
    /// Ends the bounce, wherever it is: the pose she landed in, exactly, and the user's selection.
    void endLandingBounce();
    bool landingBounceActive() const { return m_landing.active; }
    /// The dip the bounce in flight was given (m; 0 without one): the harness and the scripts.
    float landingBounceDip() const { return m_landing.active ? m_landing.dip : 0.0f; }

    // --- THE HANGING FEET COME DOWN FLAT (armaturehangfeet.cpp) ---
    // A figure lifted off the floor hangs her feet (the lift-off's roll onto the balls, the dangle's
    // point), and let go of in the air she keeps them — rightly, while she hangs. Coming back DOWN
    // they go flat again: under the Ground button's fall, a hips drag that lowers her, a Ctrl carry.
    // Only feet still AS THE LIFT LEFT THEM (remembered when a drag ends suspended: recordHangFeet);
    // a foot the user posed since — or pointed themselves — is theirs and lands as it is.
    /// Begins a landing of the hanging feet: finds the feet that still hang as a lift left them,
    /// under a leg that still points down. False — and nothing kept — when there is none (she
    /// stands, the feet are flat already, or they are the user's). The pose is not changed.
    bool beginHangFeetLanding();
    /// Poses the landing's feet @p hang of the way from FLAT (0: the soles level under the shins
    /// as they stand, the toes straight) to as the landing FOUND them (1) — and no more hanging
    /// than keeps each foot's lowest part @p floorMargin over the floor (metres; pass a large
    /// negative margin for no floor). True when a joint turned.
    bool poseHangFeet(float hang, float floorMargin);
    /// ... for the Ground button's FALL, with @p remaining metres of @p total still to drop: flat
    /// over the fall's last kHangFeetFallSpan (figure-scaled; the whole of a shorter fall), eased,
    /// and never through the floor.
    bool poseHangFeetForFall(float remaining, float total);
    /// Ends the landing; the feet stay as last posed.
    void endHangFeetLanding() { m_hangFeet.clear(); }

    // --- THE HAIR (hair.h, armaturehair.cpp) ---
    /// The figure's hair GUIDES (hair::buildGuides, at import): their joints come after the bones
    /// (jointCount); the hair's vertices are the Model's to bind to them. Needs the rig (the head,
    /// the skin's fields the hair keeps out of); measures each node's margin from the skin at bind.
    void setHair(const std::vector<hair::Guide>& guides, int jointCount);
    bool hasHair() const { return m_hair.jointCount() > 0; }
    /// What the hair's build reported beside its guides (hair::Build; the scripts' `hairriders`,
    /// `hairsolidriders`, `hairstray`): the cards and the solid pieces that ride hair that hangs,
    /// and the hair's vertices far from the head that hang from nothing.
    void setHairReport(int riders, int solidRiders, int strayVertices) {
        m_hairRiders = riders;
        m_hairSolidRiders = solidRiders;
        m_hairStrayVertices = strayVertices;
    }
    int hairRiders() const { return m_hairRiders; }
    int hairSolidRiders() const { return m_hairSolidRiders; }
    int hairStrayVertices() const { return m_hairStrayVertices; }
    /// The hair's simulation, as it stands (the scripts' metrics read it).
    const hair::Sim& hairSim() const { return m_hair; }
    /// The skin transform of joint @p j (model space): a bone's (poseGlobal · inverseBind) or,
    /// past the bones, a hair joint's — what the shaders skin with (no breast swing).
    glm::mat4 jointSkinTransform(std::size_t j) const;
    /// A frame was drawn with the hair as it stands (the Model, as it uploads the joints): the
    /// next step of the hair goes on from what was drawn — riding the head since its last step.
    void noteHairDrawn();
    /// How far the hair's free nodes stand, on average and at most, from where they would ride
    /// the head rigidly (mm): the scripts' `hairswing` / `hairswingmax`.
    void hairSwingMm(float& mean, float& most, int* count = nullptr) const;
    /// THE FLOAT (hair::Sim::floating): how far the free hair that nothing holds stands from
    /// hanging, in degrees, on average and at most: the scripts' `hairfloat` / `hairfloatmax`.
    void hairFloatDeg(float& mean, float& most, int* count = nullptr) const;
    /// How far the free hair stands from its styled place RE-HUNG for the head as it stands
    /// (hair::Sim::fromHang), mm, on average and at most: the scripts' `hairoff` / `hairoffmax`.
    void hairOffHangMm(float& mean, float& most, int* count = nullptr) const;
    /// THE LEAN (hair::Sim::leaning): how far each free lock's hanging part, where nothing pushes
    /// it, stands from PLUMB, in degrees, on average and at most over the locks: the scripts'
    /// `hairlean` / `hairleanmax`.
    void hairLeanDeg(float& mean, float& most, int* count = nullptr) const;
    /// How deep the hair's nodes stand inside the body's skin beyond what they did as modelled,
    /// at most (mm), and how far the lowest stands over the floor (mm): `hairdepth`, `hairfloor`.
    /// @p where (when given and the depth is over nothing) names the deepest node: its guide, its
    /// node and the bone whose skin it is in.
    float hairDepthMm(std::string* where = nullptr) const;
    float hairFloorMm() const;
    /// Whether skinning joint @p j moves with the body: a bone, or a hair joint whose segment lies
    /// wholly on the part of its guide held to the head (the Ground button reads the hair that
    /// rides the head as the head's: GroundSampler).
    bool jointRidesBody(std::size_t j) const {
        return j < m_bones.size() || (j - m_bones.size() < static_cast<std::size_t>(m_hair.jointCount()) && m_hair.jointRigid(static_cast<int>(j - m_bones.size())));
    }
    /// The hair that rides the head (bind space): what the head lying on the floor rests on — the
    /// rig's floor reads it as the head's flesh (IkRig::addFloorFlesh), every time the rig is built.
    void setHairFloorFlesh(std::vector<glm::vec3> points);
    /// THE HAIR at rest in the pose as it stands — this armature's own, and the hair of every
    /// armature that follows it (follow): rigid with the head with the hair switched off, else
    /// settled under it; its joints written. Every pose that ARRIVES rather than being dragged to
    /// (a pose file, undo, a reset) calls it — and a hair attached to a figure, once, as it comes.
    /// HAIR THAT LIES AT REST AND THAT THE POSE DID NOT TOUCH IS LEFT WHERE IT LIES (hairRestsHere):
    /// an undo of a finger's curl moves neither the head nor anything the hair lies on.
    void reposeHair();
    /// Whether the last pose that arrived (reposeHair) left every hair where it lay — the scripts'
    /// `hairkept` (false too where there is no hair).
    bool hairKeptAtLastJump() const { return m_hairKeptAtJump; }

    // --- AN ATTACHED OBJECT'S SKELETON (2026-12-18): a hair fitted onto a figure is a model of its
    //     own, whose armature FOLLOWS hers ---
    /// Makes this armature FOLLOW @p parent: its first @p shared bones are hers — the same bones in
    /// the same order with the same binds (the importer's FigureFitBasis makes them so) — and at
    /// every pose change of hers (computeSkinMatrices) they take her posed transforms, her skinning
    /// and her joints' places, and the model transform with them; the bones after them hang from
    /// those as bound. Its HAIR (setHair) hangs from her head and keeps out of HER skin (hairRig),
    /// and is ticked, settled and re-posed with her soft body. Nothing poses a follower by itself.
    /// The link ends when either armature is destroyed (unfollow).
    void follow(Armature& parent, std::size_t shared);
    /// Ends the link, both ways: this armature follows no one any more, and its hair's floor flesh
    /// leaves her rig.
    void unfollow();
    /// The armature this one follows, or null.
    const Armature* following() const { return m_follow.parent; }
    /// The rig THE HAIR hangs from and keeps out of: this armature's own — or, for one that
    /// follows a figure, hers. Null before either exists.
    const IkRig* hairRig() const;

    // --- THE SOFT BODY (armaturesoftbody.cpp; armaturebreasts.cpp, armaturebreastfield.cpp, armaturebuttocks.cpp, armaturethighs.cpp) ---
    /// One tick of the soft body (the breasts', the buttocks' and the thighs' springs): called
    /// from the drag and settle ticks, the figure move, the landing bounce and the fall. Returns
    /// true while something still moves (the settle waits for it). A no-op unless a part is on
    /// (softbody::anyMotion).
    bool  tickSoftBody(float dt);
    /// Ends a tick sequence: the resting swing applies from here (no spring state).
    void  settleSoftBody();
    /// True while the spring's state is away from rest (the fall's tail keeps ticking for it).
    bool  softBodyMoving() const;
    /// THE SOFT BODY RUNS ON (2026-12-08): set by the application's Model, never by the harness.
    /// On, the soft body's springs are not the DRAG's to finish — a drag's settle ends with the
    /// POSE (no ticks of the soft body alone), endIkDrag and the landing's end leave the springs as
    /// they are, and the viewport window ticks them on by themselves until they rest (its soft
    /// tail: vulkanwindow_ik.cpp) — so a press, a dial or the Ground button that follows goes on
    /// from them instead of snapping the breasts to rest. Off (the harness and every tool), the
    /// drag ticks them to rest and endIkDrag settles them, as it always did.
    void  setSoftBodyTailOutside(bool on) { m_softBodyTailOutside = on; }
    bool  softBodyTailOutside() const { return m_softBodyTailOutside; }
    /// The soft body is about to be moved by something that is no drag (a Transform dial, B / S /
    /// T, the Figure group): one tick of the body as it stands, so its springs and acceleration
    /// readers start HERE and the change that follows is felt — a lag and a swing — where the
    /// resting swing would have jumped with the pose. Nothing if a sequence is already running.
    void  primeSoftBody();
    /// The settings changed (the Soft Body Physics tab): set up if needed and re-pose. True when
    /// a dial of the hair's (its Style Hold or Weight) has woken the hair to move into the rest it
    /// now has, from where it lies: the caller's soft tail is to tick it there (a change of the
    /// hair's switch, and every change where the drag ticks the soft body, re-poses it at once).
    bool  applySoftBodySettings();
    /// The swing of the left (0) or right (1) breast, degrees — the scripts' `breastl` / `breastr`.
    float breastSwingDeg(int side) const;
    /// How far that breast is drawn out along its tether (mm): the hang, dynamic or resting.
    float breastHangMm(int side) const;
    /// How far that breast's FREE mass stands from the rest the pose gives it (mm): a bounce's lag
    /// and swing; 0 between ticks and at rest.
    float breastFromRestMm(int side) const;
    /// ... and how far the breast as SHOWN stands up the chest from where the pose rests it, mm (+ toward the head):
    /// the bounce read from the rest the Weight settles it to (breastUpMm reads from the sculpt).
    float breastUpFromRestMm(int side) const;
    /// How far that breast has moved sideways as rendered (mm, + outward toward the armpit): on her back the spread, on her side the fall.
    float breastSideMm(int side) const;
    /// How far that breast has moved along the chest (mm, + up toward the head): a bow's lift, a jolt's or a landing's bounce; below 0 only by the floor's give.
    float breastUpMm(int side) const;
    /// A LIMB IN A BREAST'S WAY (armaturebreastcontact.cpp): how far the contact has moved that
    /// breast (mm; 0 with nothing pressing on it), how deep a limb still stands in it as shown
    /// (mm: what the breast's limits did not let it give), and how many points of the limbs' skin
    /// press on it — the scripts' `breastpushl` / `breastpushr`, `breastinl` / `breastinr`,
    /// `breasttouchl` / `breasttouchr`.
    float breastContactPushMm(int side) const;
    float breastLiftMm(int side) const; ///< How far a limb's push has raised the breast's skin at its apex, up the chest (mm): the move and the change of shape together, what the eye sees.
    float breastContactResidualMm(int side) const;
    int   breastContactTouches(int side) const;
    /// That breast's fullness (0 flat .. 1 the base female .. 3; 0 too where the side has none)
    /// and where its apex stands as posed (model space; false without a breast there): what a
    /// test gesture aims a hand at.
    float breastFullnessOf(int side) const;
    bool  breastApexPosed(int side, glm::vec3& apex) const;
    int   breastChestBone(int side) const; ///< The bone a breast hangs from (its chest frame; -1 without a breast there).
    /// How far a limb can push that breast UP the chest (m; 0 without one there or with the
    /// breasts off): breastGiveRadii's upward radius — what a test's lifting gesture is sized by.
    float breastGiveUpOf(int side) const;
    // --- THE DENT (armaturebreastdent.cpp; the reading and the vertices are breastdent.h's) ---
    // A limb pressing a breast INDENTS it where it touches (2026-12-05): the Model reads the
    // breast's DRAWN skin against the limbs' own skin each time the pose moves, pushes the skin
    // under the limb in to lie on it with a smooth rim about it, and draws that through the
    // corrective blend (CorrectiveKind::Dent). The Armature says where the limbs' skin is, how much
    // of a press a breast takes up by denting rather than moving (by its fullness), how deep it
    // may dent, and keeps what the Model last read.
    /// One part of a limb's skin as posed, for the dent: an arm's, a leg's, a hand's or a foot's
    /// skin field, or a finger as a capsule fitted to its skin.
    struct DentSkin {
        const SkinField* field = nullptr; ///< The part's skin as a signed-distance field in its bone's frame; null for a finger (the capsule).
        glm::mat3        toBone{1.0f};    ///< Model space to the bone's frame (the posed rotation, transposed).
        glm::vec3        joint{0.0f};     ///< The bone's joint as posed (model space).
        glm::vec3        a{0.0f}, b{0.0f}; ///< A finger's capsule as posed (model space) ...
        float            radius = 0.0f;   ///< ... and its radius (m).
        glm::vec3        centre{0.0f};    ///< Where the part's skin is, as posed (model space) ...
        float            reach = 0.0f;    ///< ... within this of it (m).
        int              bone = -1;
        int              limb = -1;       ///< 0 / 1 the arms, 2 / 3 the legs.
        /// The signed distance from @p p (model space) to the part's skin (m; negative inside it).
        /// Outside a field's grid: the field at the nearest place inside the grid plus the way there.
        float distance(const glm::vec3& p) const;
    };
    /// Every part of the limbs' skin as posed (empty without a skin shell, or with the breasts off).
    /// (@p atBind: as they stand at bind — the joints at their bind places, unturned — and
    /// whether or not the breasts are on: the Model's build, which allows what the sculpt itself
    /// has.)
    void  breastDentSkins(std::vector<DentSkin>& out, bool atBind = false) const;
    /// How much of a limb's press the left (0) / right (1) breast takes up by DENTING where it is
    /// touched rather than moving out of the way (0..1; 0 with the breasts off or Squish at 0):
    /// more the fuller it is. The contact moves the mass by the rest (armaturebreastcontact.cpp).
    /// 0 unless something DRAWS the dent (setBreastDentDrawn): without it the share would only be
    /// a limb left standing in the breast (the IK harness has no Model, and no dent).
    float breastDentShare(int side) const;
    /// The Model draws this figure's dent (breastdent.h: it found the breasts' vertices).
    void  setBreastDentDrawn(bool drawn) { m_breastDentDrawn = drawn; }
    /// How deep that breast may dent (m) — where its skin takes all of the breast's change of shape.
    float breastDentMost(int side) const;
    /// What the Model last read of that breast's drawn skin (breastdent.cpp): how near the limbs'
    /// skin came to it before it was dented (m; negative: how deep a limb stood in it — the TRUE
    /// contact; +large: no limb near), how deep it is dented, and how deep a limb still stands
    /// through it after the dent (m). For the scripts' `breastgapl` … `breastthroughr`, and the
    /// trace: what a press touches of the DRAWN breast.
    void  setBreastDentReading(int side, float gap, float dent, float through);
    float breastDentGap(int side) const;
    float breastDentDepth(int side) const;
    float breastDentThrough(int side) const;
    /// THE SQUASH (armaturebreastsquash.cpp): how far that breast is compressed where a limb
    /// presses on it (percent of its own extent along the push; 0 with nothing on it) and how far
    /// its skin bulges out across the push at its widest (mm) — the scripts' `breastsquashl` /
    /// `breastsquashr`, `breastbulgel` / `breastbulger`.
    float breastSquashPct(int side) const;
    /// How much of the left (0) / right (1) breast's motion the skin at a point of the bind takes
    /// by the contact's reckoning (0..1; a bone-carried breast's edge grid) — for a check against
    /// the skin weights themselves.
    float breastSkinShareOf(int side, const glm::vec3& bindPoint) const;
    float breastBulgeMm(int side) const;
    /// The squash fields at a render vertex (softBodyFieldsOf): the share of the left (0) / right
    /// (1) breast's change of shape the vertex's skin takes (its skin weight on the breast's bone,
    /// or a boneless breast's field weight; 0 off the breast), with @p lever — where the vertex
    /// stands from the breast's anchor on the chest wall, brought in to the breast's own body —
    /// and @p normalShare, how much of the strain turns its normal.
    /// (@p carryShare: what a limb's push moves the skin by beyond its weight on the breast's bone;
    /// @p across: how much of the returned share and of the carry a move along each axis of the
    /// chest's frame has there — the breast shears from its base: breastAcross.)
    float breastSquashFieldAt(int side, const glm::vec3& bindPos, const glm::uvec4& joints, const glm::vec4& weights, int dominantBone,
                              glm::vec3& lever, float& normalShare, float* carryShare = nullptr, float* skinWeight = nullptr, glm::vec3* across = nullptr) const;
    /// What a strain (xx yy zz xy xz yz) makes of a lever: the skin's move there.
    static glm::vec3 breastSquashMove(const float strain[6], const glm::vec3& lever);
    // --- THE SOFT-BODY DELTA FIELDS (set up and weighed in armaturesoftbody.cpp; each field's own
    //     reading in armaturebuttocks.cpp, armaturebreastfield.cpp, armaturethighs.cpp and
    //     armaturefoldcontact.cpp) ---
    /// Sets up the soft-body delta fields the Model bakes into its vertex data at import (the
    /// buttocks: the cheeks' apexes and the skin that may carry the field; a boneless breast: its
    /// apex, its reach and its size; the thighs: their bones and soft sides; the limb folds: which
    /// joints fold a limb onto itself); needs the rig and the body mesh. The fields exist whether or
    /// not the preference is on; the weights read 0 off.
    void  setupSoftBodyFields();
    /// The buttocks' delta field's weight at a render vertex (its bind position and its skin
    /// weights) for the left (@p out[0]) and the right (@p out[1]) cheek: 0 outside the glutes, 1
    /// at a cheek's fullest point; at the cleft the two share it (armaturebuttocks.cpp).
    void  buttockFieldWeights(const glm::vec3& bindPos, const glm::uvec4& joints, const glm::vec4& weights, float out[2]) const;
    /// The boneless breasts' delta field at a render vertex: its weight for the left (@p out[0])
    /// and the right (@p out[1]) breast — 1 over the breast's core, falling to 0 at the sternum, the
    /// fold and the field's edge; both 0 on a figure whose breasts ride pectoral bones, or has none.
    void  breastFieldWeights(const glm::vec3& bindPos, int dominantBone, float out[2]) const;
    /// How many of the figure's breasts are boneless — delta fields — whether or not the soft body is on: 0, 1 or 2 (the scripts' `breastfields`).
    int   breastFieldCount() const { return (m_breastFields[0].valid ? 1 : 0) + (m_breastFields[1].valid ? 1 : 0); }
    /// How far the left (0) / right (1) boneless breast's field moves the skin at its apex (mm): what the GPU is given to blend. 0 with no field there, or off (the scripts' `breastfieldl` / `breastfieldr`).
    float breastFieldMoveMm(int side) const;
    /// THE SOFT-BODY CORRECTIVES' INDICES (SoftBodyField::softIndex → softBodyWeight): the buttocks'
    /// four first — cheek × 2 + axis (0 sideways, 1 along the trunk) — then the boneless breasts' six,
    /// kSoftBodyBreastBase + side × 3 + axis (0 sideways, 1 along the chest, 2 out along the tether).
    static constexpr int kSoftBodyButtockFields = 4;
    static constexpr int kSoftBodyBreastBase = kSoftBodyButtockFields;
    static constexpr int kSoftBodyBreastFields = 6;
    /// A soft-body corrective's weight the GPU blends (metres): the mass's displacement along the
    /// field's axis. 0 unless that part of the soft body is on (the buttocks': and moving).
    float softBodyWeight(int index) const;
    /// How far the left (0) or right (1) cheek has moved (mm): the scripts' `buttl` / `buttr`.
    float buttockMoveMm(int side) const;
    // --- SOFT THIGHS (armaturethighs.cpp): the thighs' flesh as a soft-body delta field ---
    /// The thighs' delta field's weight at a render vertex (its bind position and its skin
    /// joints and weights): 0 off the thigh, at its top and at the knee, up to 1 through its
    /// middle on its soft side; @p side is the thigh (0 left, 1 right) or -1.
    float thighFieldWeight(const glm::vec3& bindPos, const glm::uvec4& joints, const glm::vec4& weights, int& side) const;
    void  thighFieldWeights(const glm::vec3& bindPos, const glm::uvec4& joints, const glm::vec4& weights, float out[2]) const; ///< Each thigh's weight at a vertex: by share, both where both weigh on it (armaturethighs.cpp).
    /// How far the left (0) or right (1) thigh's flesh has moved (mm): the scripts' `thighl` / `thighr`.
    float thighMoveMm(int side) const;

    // --- FOLD CONTACT (armaturefoldcontact.cpp; the geometry is foldcontact.h's) ---
    // Where a limb folds onto itself — the calf against the back of the thigh, the forearm against
    // the upper arm — the two skins press flat against each other and spread at the sides. Solved
    // by the Model at import, one bind-space delta field per rung of a ladder of fold angles
    // (foldcontactfields.cpp), and blended by the GPU as the other soft-body fields are; what the
    // armature keeps is which joints fold, and each rung's weight in the pose as it stands.
    /// The folds' soft-body corrective indices follow the breasts': kSoftBodyFoldBase + fold *
    /// kFoldFields + rung for a rung's PRESS (with the crease's occlusion), and kFoldSamples further
    /// on for its SWELL (the spread at the sides and the lips, with the normals the swell turns) —
    /// two fields, because the tab's Amount scales them apart past 100 %.
    static constexpr int kSoftBodyFoldBase = kSoftBodyBreastBase + kSoftBodyBreastFields;
    static constexpr int kFoldSamples = armaturestate::FoldJoint::kMaxSamples;
    static constexpr int kFoldFields = 2 * kFoldSamples;
    static constexpr int kMaxFolds = 4; ///< Two knees and two elbows.
    /// The thighs' soft-body corrective indices follow the folds': kSoftBodyThighBase + thigh × 3
    /// + the axis (bind x, y, z: the thigh bone's own frame).
    static constexpr int kSoftBodyThighBase = kSoftBodyFoldBase + kMaxFolds * kFoldFields;
    static constexpr int kSoftBodyThighFields = 6;
    /// The breasts' SQUASH fields (armaturebreastsquash.cpp) follow the thighs':
    /// kSoftBodySquashBase + side × 6 + the strain's component (xx yy zz xy xz yz); a field's
    /// weight is that component of the strain the breast is in (a number, not metres).
    static constexpr int kSoftBodySquashBase = kSoftBodyThighBase + kSoftBodyThighFields;
    static constexpr int kSoftBodySquashFields = 12;
    /// The limb folds the rig has (set up with the soft-body fields): 0 for a rig without the roles.
    int foldCount() const { return static_cast<int>(m_folds.size()); }
    const armaturestate::FoldJoint& fold(int i) const { return m_folds[static_cast<std::size_t>(i)]; }
    /// The fold whose own bone is @p bone (the shin, the forearm), or -1.
    int foldOfBone(int bone) const;
    /// Per bone: +1 where its skin is the fold's UPPER segment's (the thigh with its helpers), -1
    /// the LOWER one's (the shin with its), 0 neither — the limb's end and what hangs from it too.
    void foldSegments(int fold, std::vector<signed char>& side) const;
    /// Poses the skeleton at the bind with ONLY fold @p fold folded by @p deg: the Model's sampling
    /// at import. The caller restores the pose (resetPose: a figure is at the bind then).
    void poseFoldSample(int fold, float deg);
    /// The ladder the Model baked for fold @p fold: @p count rungs at @p deg (ascending), the first
    /// fading in from @p onsetDeg.
    void setFoldSamples(int fold, const float* deg, int count, float onsetDeg);
    /// How far fold @p fold is folded in the pose as it stands (degrees; negative past straight).
    float foldDeg(int fold) const;
    /// Rung @p sample's weight in the pose as it stands — a hat about the rung's angle, the
    /// deepest rung held from its angle on — times the tab's Amount (softbody::foldStrength):
    /// the rung's SWELL (@p swell: the spread at the sides and the lips, with the normals they
    /// turn) takes the amount up to 1 and half of what is over it (1.5 at an Amount of 200 %), its
    /// PRESS no more than 1 (past the amount at which the skins touch, more press only opens a
    /// gap). 0 while the part is off.
    float foldContactWeight(int fold, int sample, bool swell = false) const;
    /// The sum of the rungs' press weights (@p swell: their swell weights): 0 while the two skins
    /// do not touch; from the first rung on the amount for the press (1 at most) and the swell's
    /// own scale for the swell (the scripts' `foldpress.<bone>` and `foldspread.<bone>`).
    float foldContactShare(int fold, bool swell = false) const;

private:
    // The nested STATE TYPES — declared in armaturetypes.h and armaturesoftbody.h (namespace
    // armaturestate), named here as the class's own.
    using Bone = armaturestate::Bone;
    using HangArm = armaturestate::HangArm;
    using IkJoinedPin = armaturestate::IkJoinedPin;
    using HangTurn = armaturestate::HangTurn;
    using LandingBounce = armaturestate::LandingBounce;
    using HangFoot = armaturestate::HangFoot;
    using HeldPin = armaturestate::HeldPin;
    using Breast = armaturestate::Breast;
    using HeldUpPart = armaturestate::HeldUpPart;
    using BreastEdgeTouch = armaturestate::BreastEdgeTouch;
    using BreastEdgeCache = armaturestate::BreastEdgeCache;
    using BreastField = armaturestate::BreastField;
    using Buttock = armaturestate::Buttock;
    using Thigh = armaturestate::Thigh;
    using FoldJoint = armaturestate::FoldJoint;
    using SoftBodyAccelReader = armaturestate::SoftBodyAccelReader;

    // =============================================================================================
    // FUNCTIONS, grouped by the file that defines them.
    // =============================================================================================

    // --- armature.cpp: composing and clamping the pose ---
    /// Translates the MODEL by @p dy along world Y (its transform) and refreshes the bone world
    /// positions: how a boneless model is moved. A figure's drop goes into her pose — shiftPoseY,
    /// this function's one caller.
    void translateY(float dy);
    /// Re-poses bone @p index from its accumulated Euler (m_boneEuler) in its oriented frame, then
    /// recomputes the skin data. Shared by setBoneRotation() and nudgeBone().
    void applyBoneEuler(int index);
    /// Adds @p deltaEulerDegrees to bone @p bone's rotation through the FK COLLISION STOP (see
    /// fkVolumeDepth) — the body of nudgeSelectedBone, and of a transform dial, which may turn a
    /// bone other than the selected one (a limb's twist bone).
    void nudgeBone(int bone, const glm::vec3& deltaEulerDegrees);
    /// Recomposes bone @p index's poseLocal from its current Euler + pose translation:
    /// localBind · orient · R(euler, order) · orient⁻¹, translation added in the parent frame.
    /// The single composition point every pose path (FK, pose load, the IK solve) shares.
    void recomposePoseLocal(std::size_t index);
    /// Every joint's place as the pose stands (model space), into @p out, resized to the bone count:
    /// what the rig's per-tick queries, the volume clamp and the balance reading are handed.
    void jointPositions(std::vector<glm::vec3>& out) const;
    /// Appends bone @p index and every descendant to @p out (anatomical hierarchy).
    void collectSubtree(int index, std::vector<int>& out) const;
    /// Re-poses every bone from its (limit-clamped) Euler + translation, then the skin data once.
    void reposeAll();
    /// Clamps m_boneEuler[index] in place to the bone's per-axis rotation limits (a no-op on axes
    /// the figure leaves unconstrained). The single enforcement point every posing path funnels
    /// through.
    void clampBoneEuler(int index);
    /// POSESTUDIO_ORDER_AS_WRITTEN: compose the pose channels in the rotation order AS WRITTEN
    /// (leftmost outermost), the composition before 2026-10-27 — the A/B probe (see build).
    static const bool kOrderAsWritten;
    /// The format's own rotation_order string for @p b (the stored one is reversed; see build).
    static std::string formatRotationOrder(const Bone& b);
    /// The letter of the bone's LENGTH axis — the format's first channel, the twist.
    static char lengthAxisLetter(const Bone& b);
    /// Forgets the hang's memory across drags (m_hangBaseValid, m_hangElbowValid): a pose no drag
    /// made — applyPose, resetPose, and a mirror, whose arms have changed sides under a memory
    /// kept per socket — is read afresh at the next press.
    void clearHangBases() {
        m_hangBaseValid.assign(m_hangBaseValid.size(), 0);
        m_hangElbowValid.assign(m_hangElbowValid.size(), 0);
    }

    // --- armaturedials.cpp ---
    /// The way bone @p bone lies, distally, at bind (model space, unit): its own length axis — the
    /// rotation order's first axis in its orientation frame — pointing at what the joint carries.
    glm::vec3 limbDirection(int bone) const;

    // --- armaturefigureplace.cpp ---
    /// The LOCAL rotation of @p bone — in its own orientation frame: what its Euler channels
    /// compose — that gives it the WORLD rotation @p world as its parent stands and the model is
    /// placed (the figure's heading, a foot stood level under its shin).
    glm::mat3 localRotationFor(int bone, const glm::mat3& world) const;

    // --- armaturestructure.cpp: what the skeleton IS — the structure queries everyone asks ---
    /// The FK COLLISION STOP's measure: the deepest penetration (m) of any tested joint into
    /// any body volume (IkRig::bodyVolumes) among the pairs that MOVE relative to each other
    /// when @p rotatedBone turns — a joint in its subtree against a volume outside it, or the
    /// reverse. nudgeBone bisects a rotation back to where this stops growing.
    float fkVolumeDepth(int rotatedBone, bool withSkin = true) const;
    /// A TWIST bone: two locked swing channels and the free one ALONG the bone (a thigh's or a
    /// forearm's twist helper) — part of its limb's rigid segment, never a joint of its own.
    bool isTwistBone(int bone) const;
    /// True when channel @p axis of bone @p b is a FOLD channel (kFoldRangeDeg, kFoldNarrowFraction).
    bool isFoldChannel(int b, int axis) const;
    /// The first fold channel of bone @p b, or -1: a knee's or an elbow's bend.
    int  foldAxisOf(int b) const;
    /// The rotations composed OUTSIDE channel @p axis of bone @p b as the pose stands (the letters before
    /// its own in the stored rotation order, as eulerMatrix composes them): what carries the channel's axis.
    /// The PREFIX only — its callers put it in different frames (orient * prefix * e, parent * orient *
    /// prefix * e), and a finished axis would re-associate their products.
    glm::mat3 channelPrefix(std::size_t b, int axis) const;
    /// True when channel @p axis of bone @p b is LOCKED: limited to under kLockedRangeDeg of range.
    bool isLockedChannel(int b, int axis) const;
    /// How many of bone @p b's channels are unlocked (kLockedRangeDeg).
    int  freeChannelCount(int b) const;
    /// The HINGE test of a fold joint (kFoldHingeOtherDeg): true when bone @p b's channels other than
    /// @p axis, the twist excepted, each span no more than that. The solve's posture model asks it of
    /// a fold channel before it bounds the channel at straight (the digit drag has the same loop).
    bool isHingeAbout(int b, int axis) const;
    /// The limb's END below fold joint @p fold — down the child with the longest bind offset, four
    /// bones at most, to the first with two free channels (past the forearm's twist bones: the wrist
    /// below an elbow), or -1. The elbow drag's hand and the hand maps' wrist.
    int  limbEndBelowFold(int fold) const;
    /// True when @p node is @p ancestor or hangs below it (the solver's O(1) ancestry once the rig
    /// is built; a parent walk before). False for -1 either way.
    bool boneUnder(int node, int ancestor) const;
    /// The bind length of the chain from @p from up to, not including, @p upTo (or the root): each
    /// bone's local bind offset, summed child-first.
    float chainLength(int from, int upTo) const;
    /// The TOP of the limb @p joint hangs in — the bone on its path up whose parent is the limb's junction
    /// (IkRig::limbJunction), the solve root, or none: a leg's thigh socket — and, into @p length, the bind
    /// length of the chain from @p joint up to it (each local bind offset below the top, summed child-first).
    /// @p joint itself where it hangs straight off the junction.
    int limbTop(int joint, float& length) const;
    /// The upper arm's joint of @p hand's arm — the bone below the collar on the hand's path to its limb
    /// junction (the shoulder socket), or the hand's parent on a rig with no such chain.
    int   armSocketOf(int hand) const;
    /// The child a limb continues through: the one with the biggest subtree (-1 for a leaf).
    int  mainChild(int bone) const;
    /// The rigid limb segment @p bone belongs to: its near joint (up past any twist bones) and
    /// its far joint (down the main child past them); false for a leaf.
    bool rigidSegment(int bone, int& nearJoint, int& farJoint) const;
    /// The SPINE CHAIN, searched once per skeleton (m_jsSpineChain, m_jsSpineChainChest): called by
    /// ikTrunkUnknowns and ikPosturePolicy; read by ikPostureDofs, ikSpineCoupling and the trunk's
    /// re-base (ikRebaseContactArm) too.
    void ensureSpineChain();
    /// The HAND MAPS, found on first need (m_jsWristOf, m_jsHandTip): which bones are a hand's, and
    /// each hand's fingertip. handPalmNormal (public) is their reading.
    void ensureHandMaps() const;

    // --- armaturejoinedpins.cpp: JOINED PINS (the file's comment is the feature's map) ---
    bool             joinableBone(int bone) const;  ///< a body joint the posing UI selects (not a digit's, the face's or a carpal)
    std::vector<int> joinSelection() const;         ///< the selected joint, then THE GROUP's others
    void captureJoinedPinRows(std::vector<std::pair<std::string, glm::vec3>>& pose) const; ///< capturePose's "@join:" rows, and a moved point's "@join1:" / "@join2:" row
    bool applyJoinedPinRow(const std::string& name, const glm::vec3& value); ///< applyPose: true when @p name was such a row (read or not)
    void sortJoinedPins();                          ///< one order whatever order they were made in: snapshots compare equal
    bool usablePinPoint(const JoinedPinPoint& point) const; ///< a bone of the skeleton, a finite offset
    /// The bone of the rigid segment @p nearJoint .. @p farJoint that carries the stretch @p share
    /// of the way along it: the last of the twist bones ON the chain whose joint lies at or before
    /// that share, else the bend bone (@p nearJoint).
    int segmentCarrierAt(int nearJoint, int farJoint, float share) const;
    /// A pin point as the pose has it (model space): its bone's joint, or the offset carried by
    /// the bone's posed frame. (A point AT its joint reads the joint's own place, bit for bit.)
    glm::vec3 pinPointModel(const JoinedPinPoint& point) const;
    /// The wrist of the arm a pin point on @p bone ties: @p bone's own hand, or — for a point on
    /// the FOREARM's segment in its far half (@p modelPoint) — the wrist that segment ends at;
    /// -1 for a point anywhere else. (The hand lay's reading: a point by the wrist.)
    int pinPointWrist(int bone, const glm::vec3& modelPoint) const;
    /// beginIkDrag: the pins this drag holds, each at the distance its two points stand apart in
    /// the pose (@p positions: the joints, model space) — and the rig told which bones carry them
    /// (IkRig::setJoinedNodes), before its drag begins.
    void captureJoinedPins(const std::vector<glm::vec3>& positions);
    bool joinedBelow(int bone) const;               ///< a bone that carries a held pin point is @p bone or below it
    void ikJoinedOwnChannels(IkSolveScratch& s) const; ///< ikChooseUnknowns: the channels of a bone that carries a pin point OFF its joint
    void ikJoinedUnknowns(const IkSolveScratch& s, std::vector<char>& allowed) const; ///< ikChooseUnknowns: a scoped chain's partners
    void ikJoinedClasses(IkSolveScratch& s) const;  ///< ikStiffnessClasses: a joined limb's price
    void ikJoinedRows(IkSolveScratch& s) const;     ///< solveIk, after the pins' rows: one JointLinkTask a pair

    // --- armatureik.cpp: the rig's build and the drag's lifecycle ---
    /// endIkDrag() less the soft body's settle: the hanging feet recorded, the rig's drag ended,
    /// the special drags' flags cleared. For a drag that was only a PROBE — the landing's look at
    /// what she landed on (beginLandingBounce) — which must leave the soft body's springs as the
    /// fall and the landing's kick have them.
    void closeIkDrag();
    /// Builds the IK rig (body tree, masses, floor clearances, roles, body volumes) from the bind
    /// skeleton on first use — an IK drag, an FK rotation (which checks the body volumes), a
    /// pick, a dial read — and with it the joint solver's skeleton, the role-made mirror pairs and
    /// the bone classes. False for a boneless model.
    bool ensureIkRig();
    /// The mirror twins the names and the places left unpaired, by the rig standard's roles
    /// (after the rig is built).
    void pairMirrorsByRole();
    /// beginIkDrag's parts (armatureik.cpp), in the order it calls them: the drag's state reset in
    /// two halves around the grab offset's capture, then the two drag-start readings.
    void resetContactState();                                                             ///< the seat and kneel readings, the contacts' and the flat-foot model's state
    void captureDragStart(const std::vector<glm::vec3>& positions, float groundOffsetY);  ///< the posture reference, every stage's state, the root's upright
    void findWeightShift();                                                                ///< THE WEIGHT SHIFT: a two-footed stance's lift takes the hips over the standing foot
    void resetFootAndHandState();                                                          ///< the balls, the eased targets, the hand slide and lay
    void findTiptoeDrag();                                                                 ///< THE TIPTOE: whether this drag is one that can lift the heels
    /// ... and four more, each a paragraph of beginIkDrag (its comment is at its definition):
    void setDownHoveringHangFeet(IkScope scope, std::vector<char>& hangingFeet);           ///< THE HANGING FEET found; a low hover set down at the press
    void contactCandidates(std::vector<glm::vec3>& positions, std::vector<int>& contacts) const; ///< the pose's joints, and the candidates for ground contacts
    int  resolveGrabNode(const std::vector<glm::vec3>& positions, bool& grabbedBody);      ///< what the drag takes hold of: the joint, or a segment's nearer joint
    void captureGrabOffset(bool grabbedBody);                                              ///< the promoted grab's offset, fixed or measured
    /// Captures the flat-sole hold (m_ikFlatNodes/Rot/Owner) from the rig's pins: each pin and,
    /// for a contact pin, its whole subtree, at their CURRENT world orientation (a drag start)
    /// or at the REST orientation (a landing out of suspension: the feet that dangled pitched
    /// roll flat onto the floor at the hold's capped pace). A user pin's own node always keeps
    /// its current orientation (the pin is held 6-DoF).
    void captureFlatHold(bool restOrientation);
    /// Hands the rig the bones' world rotations (IkRig::setBoneRotations: the floor clearances).
    void syncRigRotations();

    // --- armatureboneclass.cpp ---
    /// Fills m_boneClass and m_boneLimbEnd (with the rig: ensureIkRig).
    void classifyBones();

    // --- armatureikdigit.cpp: THE DIGIT DRAG ---
    bool beginDigitDrag();
    bool dragDigitTo(const glm::vec3& targetWorld);
    /// The unknowns a LOCAL solve (the digit drag, the figure move's pinned limbs) has in @p bone:
    /// its unlocked channels, each pulled toward its drag-start value at 1 / range^2 (the limb's
    /// price), a fold channel bounded at straight — the body solve's own posture model
    /// (ikPostureModel), for the few bones there are. Appended to @p out.
    void localChannelDofs(int bone, std::vector<JointSolverDof>& out) const;

    // --- armatureikfigure.cpp: THE FIGURE MOVE (IkScope::Figure) ---
    /// True when a drag that has hold of @p effector (the rig's, after its promotions) has hold of
    /// the BODY itself: the solve root (a pelvis-girdle grab is promoted to it) or a bone of the
    /// spine — not a leg's, an arm's, the neck's or the head's.
    bool isBodyGrab(int effector) const;
    bool beginFigureMove();
    bool dragFigureTo(const glm::vec3& targetWorld);

    // --- armatureiksolve.cpp: the per-tick solve ---
    /// The damped FOLLOWER (see ikDamping): advances the followed target one tick toward @p raw
    /// and returns it (m_jsFollowPos); a drag's first tick seeds it ON the target, and records
    /// the drag's first target (m_jsStartTarget).
    glm::vec3 followIkTarget(const glm::vec3& raw);
    /// THE GROUP's targets for this tick (dragIkTick): each secondary effector's position at the
    /// press carried by the cursor's displacement since — through the group's own follower —
    /// bounded by the floor and the body volumes as the primary's target is (dragIkTo).
    void updateGroupTargets();
    void buildJointSolver();
    /// One solve of the current drag's tasks, applied in full: toward @p dragTarget (a drag
    /// tick), or with the released joint held at @p holdTarget / free (the release). Returns
    /// whether the pose changed.
    bool solveIk(const glm::vec3* dragTarget, const glm::vec3* holdTarget);
    /// The figure's LATERAL axis at the press (her left), level, and her FORE axis, the heading: (cos h, 0, -sin h)
    /// and (sin h, 0, cos h) of m_jsRootHeading. solveIk puts them on the scratch (IkSolveScratch::lateral / fore)
    /// for the stages; the post-steps, which have no scratch, read them here.
    glm::vec3 ikHeadingLateral() const;
    glm::vec3 ikHeadingFore() const;
    // The solve's STAGES, in the order solveIk runs them: each is a member function over the
    // tick's shared IkSolveScratch (armatureiksolvestate.h), and begins by naming the members it
    // reads and writes. armatureiksolve.cpp's file comment is the map.
    // --- armatureiksolvedrag.cpp — what the drag IS and which channels answer it ---
    /// The UNKNOWNS: which bones' channels the solve owns (the active paths, the pins, the toes), the
    /// foot contact model's balls, and whether the root rotates.
    void ikChooseUnknowns(IkSolveScratch& s);
    /// The TRUNK's policy for this tick: the trunk follow and the unfold, the hip sway, the hip hinge's
    /// balance, and whether the spine chain is among the unknowns.
    void ikTrunkPolicy(IkSolveScratch& s);
    void ikLiftOffRebase(IkSolveScratch& s); ///< ... its parts, in order: the lift-off re-bases the posture references (and pays the trunk's share back)
    void ikTrunkFollow(IkSolveScratch& s);   ///< ... the bow's hinge share, the lean's room, the follow, the counter, the unfold
    void ikUnfoldShift(IkSolveScratch& s);   ///< ...   (ikTrunkFollow's last step: the hips' home under a trunk that comes more upright)
    void ikReachHinge(IkSolveScratch& s);    ///< ... reaching down, the seat's rock under a hand, the root's pitch marked
    void ikHipSway(IkSolveScratch& s);       ///< ... the hip sway's roll reference
    void ikPelvisBalance(IkSolveScratch& s); ///< ... the hip hinge's balance share and slack
    void ikTrunkUnknowns(IkSolveScratch& s); ///< ... hands planted, the prone's share and neck, a released arm, the spine chain
    /// The STIFFNESS CLASSES: which bones are the dragged limb, which serve a pin (and carry the limb
    /// twist price), a landed hand's arm, the pinned joints, the pelvis bone, and what goes home as the
    /// body rises.
    void ikStiffnessClasses(IkSolveScratch& s);
    /// A FOOT drag: the SLIDE (how much a dragged foot is on the floor), which is what reshapes the
    /// stance.
    void ikFootDrag(IkSolveScratch& s);
    /// A KNEE drag: the knee's goal over its planted foot, or the foot letting go as the knee lifts
    /// (`plant`), the lateral reach clamp and the goal's raise.
    void ikKneeDrag(IkSolveScratch& s);
    /// An ELBOW drag: the elbow's goal on the upper arm's reach, the hand that tends to stay, a pin
    /// below the elbow that holds, the girdle above the arm's socket.
    void ikElbowDrag(IkSolveScratch& s);
    /// The DRAGGED LIMBS' classes, under any drag: the dragged joint's limb is class 1 up to its
    /// junction (twist-priced under a foot drag), and THE GROUP's secondaries' limbs likewise.
    void ikDraggedLimbClasses(IkSolveScratch& s);
    // --- armatureiksolveposture.cpp — the posture model that prices them ---
    /// The POSTURE MODEL: every unknown's stiffness and reference (the trunk drag, the seat roll, the
    /// sagittal lock, the kneel tilt, the rise home, the root's home).
    void ikPostureModel(IkSolveScratch& s);
    void ikPosturePolicy(IkSolveScratch& s); ///< ... its policy: the thigh boxes, the spine chain, the weight lift, contrapposto, the trunk home, the seat roll, the sagittal lock, the kneel tilt
    void ikDangleReferences(IkSolveScratch& s); ///< ... THE DANGLE's references for the tick (ikPostureDofs' first step)
    void ikPostureDofs(IkSolveScratch& s);   ///< ... every channel priced and referred
    void ikPostureRoot(IkSolveScratch& s);   ///< ... the root's home and translation unknowns
    /// The spine's COUPLING rows (the neck as its top, the pelvis's hinge as its base) and the posture
    /// EASING.
    void ikSpineCoupling(IkSolveScratch& s);
    // --- armatureiksolvepins.cpp — the rows the solver satisfies: the pins (the family's map is there) ---
    /// The PIN ROWS, part one: the per-tick state the pins' rows share, reset (the eased pin targets, the
    /// fingertip holds, the rise positions, the per-tick contact flags).
    void ikPinRowsBegin(IkSolveScratch& s);
    /// The PIN ROWS of ONE pin: a user pin's hold, a standing foot's contact model (ball, heel, sole,
    /// toes), a live contact's fading unilateral hold, a landed hand's palm and fingertip, the knee-
    /// drag foot's release — in parts over the pin's IkPinRowState (armatureiksolvestate.h), called in
    /// the order they are declared below.
    void ikPinRows(IkSolveScratch& s, std::size_t p);
    void ikPinRowFootFree(IkSolveScratch& s, IkPinRowState& st);    ///< (third) the prone release, and the place row pushed
    void ikPinRowHold(IkSolveScratch& s, IkPinRowState& st);        ///< (last, a pin with no ball) a user pin's hold; the seat's rock
    // --- armatureiksolvepinsflatfoot.cpp ---
    void ensureFootFlatAxis(std::size_t node, int ball);            ///< the ankle's pitch channel, its plantar limit and its tuck: found once per foot
    void ikPinRowFlatFoot(IkSolveScratch& s, IkPinRowState& st);    ///< (first) A KNEELING FOOT LIES FLAT: the lying model's share, references, roll and unroll
    // --- armatureiksolvepinscontact.cpp ---
    void ikPinRowLiveContact(IkSolveScratch& s, IkPinRowState& st); ///< (second) a live contact's unilateral hold, the ceilings, the landed hand's palm, the fade
    /// The arm of hand contact @p hand, and under a rising pelvis drag the trunk it has hold of, referred
    /// to where the unload finds them — each tick the hold is fading (m_jsContactRebased, m_jsPostStepEuler).
    void ikRebaseContactArm(IkSolveScratch& s, std::size_t hand);
    // --- armatureiksolvepinsfoot.cpp ---
    void ikPinRowFootModel(IkSolveScratch& s, IkPinRowState& st);   ///< (last, a pin with a ball) a standing foot's rows: ball, heel, sole, toes
    /// The heading a foot was found at (its lateral axis's turn about the vertical) and the standing
    /// ball offset turned to it: the flat-foot model's and the standing foot's readings.
    bool      footYawFound(std::size_t node, int ballBone, float& yaw) const;
    glm::vec3 standingBallOffset(std::size_t node, int ballBone) const;
    // --- armatureiksolvepinsknee.cpp ---
    /// The PIN ROWS, part three: the rows that need every pin known — the unrolling knee's ceiling, the
    /// letting-go foot's spring and hang (one row), the elbow drag's hand hold, the knee's hanging foot —
    /// and the tick's bookkeeping that follows the loop: the eased targets of pins that went away are
    /// forgotten, m_jsPinsEasing is published, stale fingertip holds are dropped.
    void ikPinRowsEnd(IkSolveScratch& s);
    /// A dragged knee's hanging foot: where it hangs from the knee's goal, and its eased target.
    glm::vec3 ikKneeHangOffset(const IkSolveScratch& s) const;
    glm::vec3 ikKneeHangUnder(IkSolveScratch& s);
    // --- armatureiksolvecursor.cpp — ... the dragged joint's rows ---
    /// The CURSOR's row and its company: THE GROUP's secondary cursors, the hips drawn under a rising
    /// trunk, the sway's level chest, a slid foot's sole, a hand slid along the floor, a hand laid on
    /// the body, a suspended body's hang.
    void ikCursorRows(IkSolveScratch& s);
    void ikHandSlideRows(IkSolveScratch& s); ///< ... its part: a dragged hand at the floor's height lies on its palm
    void ikHandLayRows(IkSolveScratch& s);   ///< ... its part: a dragged hand resting against a body volume lies on its palm, or its back
    // --- armatureiksolverows.cpp — ... and the rows that belong to no joint's hold ---
    /// The BALANCE row: the support polygon (grown into, a stepping foot kept in it), the slack ramp,
    /// the hinge's and the follow's release, the seat that keeps no balance.
    void ikBalanceRow(IkSolveScratch& s);
    /// The FLOOR's and the BODY VOLUMES' one-sided rows: the exemptions, a letting-go foot's scale and
    /// allowance, the ceilings, and the plane source the solver regenerates at every linearization.
    void ikPlaneRows(IkSolveScratch& s);
    // --- armatureiksolve.cpp — the solve and the pose applied ---
    /// The SOLVE: the pose as it stands, the settings, and the continuation over a cursor jump.
    void ikSolve(IkSolveScratch& s);
    /// APPLY the solved pose in full: every channel and the root's translation, then the skin matrices.
    void ikApply(IkSolveScratch& s);
    // --- armatureiksolvetrace.cpp — the solve's probes: no effect on the pose ---
    void ikTraceStartCosts(const IkSolveScratch& s) const; ///< IK_JS_START_COST_TRACE: the rows that BEGIN a solve dear (ikSolve)
    void ikTraceTasks(const IkSolveScratch& s) const;      ///< IK_JS_TASK_TRACE: the problem's rows by task, before the solve (ikSolve)
    /// The solve's TRACES after the apply (POSESTUDIO_IK_TRACE, IK_JS_JACOBIAN_CHECK, IK_JS_FAR_ROWS,
    /// IK_JS_COST_TRACE, IK_JS_POSE_TRACE).
    void ikSolveTraces(IkSolveScratch& s);
    // --- armatureiksolve.cpp — the tick around the solve ---
    /// A drag tick toward the clamped model-space target: the damped follower, the tick's policy,
    /// the rig's intent, the solve, the post-steps and the soft body, then live contacts / landings
    /// and the step policy on the solved pose.
    bool dragIkTick(const glm::vec3& rawTarget);
    /// ... its steps, in the order it calls them (the solve, the post-steps, the soft body's tick and
    /// the step policy stay in dragIkTick itself):
    void      ikTickPolicy(const glm::vec3& target, bool& limb, float& limbBeyondUp); ///< the yield, the rise, the kneel-up, the reach down (G1's members); out: a limb's drag, and what it cannot give upward
    void      ikTiptoe(bool limb, float limbBeyondUp);                                 ///< THE TIPTOE: this tick's heel lift
    glm::vec3 ikLiftEase(const glm::vec3& target, const std::vector<glm::vec3>& positions); ///< A LIFT TAKES TIME: the target the solve is given
    void      ikContactsAfterSolve(std::vector<glm::vec3>& positions);                 ///< a landing knee re-seated, the rig's contacts updated, the hang arms' landed / released
    /// One tick of the release SETTLE: the drag continued under a still cursor (see m_jsSettleTarget).
    bool settleIkSolveTick();

    // --- armatureikhang.cpp: IDLE ARMS HANG, the shoulder — the tick's first post-step ---
    // (The tick's post-steps, in order: hangIdleArms, rightIdleHead, landHangFeetByFloor;
    // armatureikpost.cpp's file comment is the map.)
    /// IDLE ARMS HANG (armatureikhang.cpp): after a tick's solve, turns the shoulder of every arm
    /// that hung at the press — and that nothing has hold of — so it keeps hanging under the trunk
    /// as it now is. True when it moved one.
    bool hangIdleArms();
    /// ... IDLE ARMS HANG in parts, in the order hangIdleArms calls them — findHangArms,
    /// hangArmSwings, the three relax steps (armatureikhangrelax.cpp, below), findHangTurns,
    /// stopHangTurns, applyHangTurns:
    void               findHangArms();                                          ///< the once-per-drag search for the arms that hang
    bool               hangArmCandidate(std::size_t e, bool firstFind, int& socket, bool& landedNow) const; ///< ... its test of one fold joint: an elbow the hang may take
    bool               hangHandOnFloorAtPress(std::size_t e, bool landedNow, int& handAtPress) const;       ///< ... was that arm's hand on the floor at the press
    void               hangSwingBase(HangArm& arm, bool hung);                  ///< ... THE STRIDE SWING's base for an arm it lists
    std::vector<float> hangArmSwings() const;                                   ///< THE STRIDE SWING per arm this tick
    void               findHangTurns(const std::vector<float>& swings, std::vector<HangTurn>& turns);       ///< each arm's wanted direction and turn
    glm::vec3          hangKeepOutward(const HangArm& arm, const glm::vec3& out, glm::vec3 wanted) const;   ///< ... its step: never asked further in where it rests against the body
    glm::vec3          hangAvoidFloor(const HangArm& arm, const glm::mat3& parentNow, const glm::vec3& out, glm::vec3 wanted); ///< ... its step: kept off the floor (the seat's roll, the hips taken down)
    void               stopHangTurns(std::vector<HangTurn>& turns);             ///< THE STOP: at the volumes and the floor, order-independent, outward where blocked
    bool               applyHangTurns(const std::vector<HangTurn>& turns);      ///< the turns applied; the carried swing remembered
    bool               hangStanceSplit(float armSide, const glm::vec3& fore, float& split) const; ///< the stance's fore-aft split for an arm's side
    float              hangSwingDegOf(float split) const;                       ///< the swing a split gives (degrees, + forward)
    bool               hangHandLifted(const HangArm& arm) const;                ///< no pin but a shadow stands in the arm
    bool hangTurnFor(const HangArm& arm, const glm::vec3& wanted, HangTurn& turn, float stepDeg = -1.0f) const; // (stepDeg <= 0: the hang's pace, kArmHangStepDeg; a large value = the whole turn) ///< the least swing that points the arm at `wanted`
    float              hangTurnDepth(const HangTurn& t) const;                  ///< how deep the arm stands in the volumes / under the floor
    float              hangTurnFloorDepth(const HangTurn& t) const;             ///< ... under the floor alone (negative = clear by that much)
    float              hangTurnDepths(const HangTurn& t, float& floorDepth) const; ///< ... both from one walk: the combined depth returned, the floor's into `floorDepth`
    void               hangTurnTo(const HangTurn& t, float fraction);           ///< the shoulder turned that far along the turn
    static float       hangTurnAllow(const HangTurn& t);                        ///< how deep a turn may leave its arm
    void               hangStopFraction(HangTurn& t);                           ///< one turn stopped at the volumes and the floor
    /// True when a pin or a floor contact of the drag sits in the arm: the solve has it, not the hang.
    bool hangArmHeld(const HangArm& arm) const;
    /// Whether a pin of the rig's (any: a shadow too) or a joined pin is in that hanging arm — its
    /// rows then stand like any posed limb's (ikPlaneRows' volume exemption, hangingArmBones).
    bool hangArmPinned(const HangArm& arm) const;

    // --- armatureikhangrelax.cpp: IDLE ARMS HANG below the shoulder (called by hangIdleArms) ---
    float              handLowestOverFloor(int wrist) const;                    ///< the hand's lowest part over the floor (m): the wrist and what hangs below it, each against its clearance
    bool               softenHangElbows(const std::vector<float>& swings);      ///< the elbow softens near the floor, bends with the swing
    bool               relaxLiftedWrists();                                     ///< a lifted hand's wrist eases to neutral
    bool               relaxIdleFingers();                                      ///< IDLE HANDS RELAX; a hand coming down opens

    // --- armatureikhead.cpp: THE HEAD STAYS UP — the tick's second post-step ---
    /// THE HEAD STAYS UP (armatureikhead.cpp): after a tick's solve, turns the neck and the head —
    /// when nothing has hold of them — so the head keeps most of its uprightness as the trunk
    /// tilts. True when it moved them.
    bool rightIdleHead();
    void findHeadChain(); ///< ... its once-per-drag search: the neck's chain, its base, the press's righting undone

    // --- armatureikpost.cpp: what the post-steps mean for balance ---
    /// The rotation bone @p b had at the PRESS (m_hangHomeEuler: taken by beginIkDrag, never
    /// re-based) — what the post-steps read their own history against: where an arm pointed, how
    /// an elbow and the fingers were found, how the head stood on the neck. NOT m_ikStartEuler:
    /// that is the SOLVE's posture reference, which a hips or trunk lift-off re-bases to the pose
    /// of that tick (ikLiftOffRebase), while the press's positions and rotations the post-steps
    /// pair it with (m_jsStartPos, m_jsStartRot) stay the press's. The two are equal until such
    /// a re-base.
    const glm::vec3& pressEuler(std::size_t b) const { return b < m_hangHomeEuler.size() ? m_hangHomeEuler[b] : m_ikStartEuler[b]; }
    /// True while a post-step (the arms' hang, the head's righting) has the pose away from where
    /// the limbs would ride: balancePositions() then differs from the pose's joints.
    bool balanceIsBlind() const;
    /// The joint positions BALANCE reads: the pose's, with every hung arm and the righted head put
    /// back where they would RIDE (their joints at the rotations the drag found). Balance is blind
    /// to both — see hangIdleArms.
    void balancePositions(std::vector<glm::vec3>& positions) const;

    // --- armaturelanding.cpp: THE LANDING BOUNCE ---
    float landingArmAngle(float seconds) const; ///< The arms' swing at that moment of the bounce (deg, forward).

    // --- armaturehangfeet.cpp: THE HANGING FEET COME DOWN FLAT ---
    /// Remembers how the feet hang when a drag ends SUSPENDED (m_hangFootKind / Euler / Flat).
    void recordHangFeet();
    /// MIRROR POSE / MIRROR LIMB carry that memory across with the pose: for each bone of
    /// @p bones, what is remembered of it — whether it is a lift's, how it hangs, what flat is —
    /// becomes its mirror twin's, the rotations by the pose's own mirror rule (x, -y, -z). The
    /// feet are recognised by their POSE (findHangFeet: each channel on the line from flat to
    /// hanging), so a memory left on the side the pose came from no longer matched the feet it
    /// was mirrored onto wherever the two sides hung differently, and those landed on their toes.
    void mirrorHangFeetMemory(const std::vector<int>& bones);
    /// The feet that still hang as the last lift left them, under a leg that points down (see
    /// beginHangFeetLanding); @p flags, when given, marks every bone of each (the rig's planting).
    void findHangFeet(std::vector<HangFoot>& out, std::vector<char>* flags) const;
    /// The ankle's rotation that stands the foot LEVEL under its shin as it is now, the heading
    /// kept, within its limits; false where the foot has no heading (its lateral axis vertical).
    bool levelFootEuler(int ankle, glm::vec3& euler) const;
    /// What FLAT is for @p foot's ankle as its shin stands now (levelFootEuler; the flat value the
    /// landing found where the foot has no heading): read once a foot by poseHangFeet.
    glm::vec3 hangFootLevel(const HangFoot& foot) const;
    /// The bones' rotations for @p foot posed @p hang of the way from flat (the ankle's: @p level)
    /// to as found.
    void hangFootEulers(const HangFoot& foot, float hang, const glm::vec3& level, std::vector<glm::vec3>& out) const;
    /// ... and how far its lowest part would then stand over the floor (model space, the rig's
    /// clearances: a flat foot reads its sole's height on every joint). @p eulers and @p world are
    /// the caller's scratch.
    float hangFootFloorGap(const HangFoot& foot, float hang, const glm::vec3& level, std::vector<glm::vec3>& eulers,
                           std::vector<glm::mat4>& world) const;
    /// The drag tick's post-step: a floating figure's hanging feet come flat as the floor nears.
    bool landHangFeetByFloor();

    // --- armaturesoftbody.cpp: what the soft body's parts share ---
    /// The WORLD direction @p world in @p bone's frame as posed (the model transform taken off, the
    /// bone's rotation normalized): gravity in the chest's frame, the landing's down in the hips'.
    glm::vec3 worldInBoneFrame(int bone, const glm::vec3& world) const;
    /// A landing (beginLandingBounce): the breasts, the buttocks and the thighs' flesh keep falling at
    /// a share of the impact speed as the chest, the hips and the legs stop.
    void kickSoftBody(float impactSpeed);
    // --- armaturebreasts.cpp: SOFT BREASTS — the pectoral bones hung by gravity, by their size ---
    void      setupBreasts();
    struct BreastReading; ///< What setupBreasts reads off one pectoral candidate's patch of skin (defined in armaturebreasts.cpp).
    BreastReading readBreastPatch(int bone, bool left, float scale) const; ///< ... the reading of one candidate
    glm::vec3 breastGravityInChest(const Breast& b, bool effective) const; ///< Gravity (g) in the chest's frame: effective (less the acceleration of the breast's own place) or the pose's own.
    glm::vec3 breastMassPoint(const Breast& b) const; ///< WHERE A BREAST'S JOLT IS READ (world): the middle of its body, carried by the chest as it stands (the chest joint under POSESTUDIO_SOFTBODY_JOLT_AT_JOINT).
    glm::vec3 breastRestDisplacement(const Breast& b, bool effective = true) const; ///< Where the mass rests under that gravity (m, chest frame): the effective one, or the pose's own — and no further toward the other breast than the two can press together (THE TWO BREASTS MEET).
    glm::vec3 breastRestAlone(const Breast& b, bool effective) const; ///< ... as gravity alone would rest it, the other breast not there.
    const Breast* otherBreast(const Breast& b) const;      ///< The breast of the other side, or null.
    /// THE FLOOR UNDER A BREAST: displacement @p d (chest frame) with its part along the tether
    /// cut back so that the nipple stays on the floor — and pressed in by no more than a breast
    /// presses in on her back. Unchanged where the chest does not face the floor or stands clear of it.
    glm::vec3 breastOverFloor(const Breast& b, glm::vec3 d) const;
    /// THE TWO BREASTS MEET: how far (m, >= 0) breast @p b gives back of its travel toward the
    /// sternum, given its own displacement and the other breast's (chest frame) — softly from
    /// where the two bodies touch (@p soft), or by the most they press together and no more.
    float breastMeetGiveBack(const Breast& b, const glm::vec3& mine, const Breast& other, const glm::vec3& others, bool soft) const;
    glm::mat4 breastSwingMatrix(const Breast& b) const;
    const Breast* breastOfSide(int side) const;            ///< The left (0) / right (1) breast while the breasts are on and set up, else null: the scripts' metrics.
    glm::vec3 breastFreeDisplacement(const Breast& b) const; ///< Where a breast's mass stands with NO limb on it: the spring's own state while a tick sequence runs, else its rest in the pose.
    glm::vec3 breastDisplacement(const Breast& b) const;   ///< A breast's displacement as it is SHOWN: the free mass's, and what a limb in its way has pushed it by (Breast::contact).
    void      tickBreasts(float dt, float readDt, bool& movingOut); ///< (dt: the springs' step, clamped; readDt: the tick's real length, for the acceleration reader)
    void      kickBreasts(float impactSpeed);
    void      settleBreasts();
    void      startBreastSequence();                    ///< The first tick of a sequence: each free mass at its rest and still, its push's follower still where the push stands.
    void      forgetBreastContacts(); ///< A pose from elsewhere: the breasts' contacts are read from the pose's rest again (armaturebreastcontact.cpp).
    static float breastBodyShare(float skinWeight); ///< How much of a limb's push the skin takes, by its weight on the breast's bone: the breast's body goes as one (armaturebreastsquash.cpp).
    glm::vec3 breastAcross(const Breast& b, const glm::vec3& bindPoint) const; ///< ... and how much of that again per axis of the chest's frame: sideways by how far the skin stands out of the chest wall (the breast shears from its base).
    static float breastOutOfWall(const Breast& b, const glm::vec3& bindPoint); ///< How far a point of the bind stands out of the chest wall about the breast, as a share of how far its apex does.
    glm::vec3 breastFirmness(const Breast& b, const glm::vec3& bindPoint) const; ///< ... and, per axis, how much a limb there is let in and has to say: the breast's base is firm every way, but for its underside.
    bool      breastsMoving() const;
    float     breastCapOf(const Breast& b) const;       ///< The jiggle's ceiling for that breast (m): how far its mass may stand from the pose's rest across the tether.
    float     breastPressMostOf(const Breast& b) const; ///< How far it may be pressed into the chest (m).
    float     breastStretchOf(const Breast& b) const;   ///< How far below the sculpt its floor gives before it is the floor (m: the stretch).
    float     breastSettleOf(const Breast& b) const;    ///< THE WEIGHT: the extra share of the pose's gravity it answers beyond the sculpt, times the compliance's weight (the Soft Body tab's Weight, by its size).
    float     breastFloorOf(const Breast& b) const;     ///< Where its floor is along the chest: the sculpt, less the Weight's standing settle (m; <= 0).
    // --- armaturebreastcontact.cpp: A LIMB PRESSES A BREAST — the breast gives, and the posing lets the limb that far in ---
    void      updateBreastGive();                        ///< Tells the rig how far each breast's skin gives (IkRig::setSkinGive), or that none does.
    void      setupBreastSkinShare(Breast& b, float scale) const; ///< A bone-carried breast's grid of the skin's share of its motion, across the edge of its patch (setupBreasts).
    float     breastSkinShareAt(const Breast& b, const glm::vec3& bindPoint) const; ///< That share at a point of the bind (0 off the grid, or for a boneless breast).
    float     breastMoveShareAt(const Breast& b, const glm::vec3& bindPoint, float squashed) const; ///< How much of a LIMB'S PUSH on the breast the skin at a point of the bind takes: its weight as one piece (`squashed` 0), the breast's body whole when squashed (1).
    float     breastSkinNearAt(const Breast& b, const glm::vec3& bindPoint) const; ///< How far the nearest real skin sample is from a bind point near the breast (m; 1e9 off its grid): breastSkinShareAt's grid.
    float     breastSkinWeightAt(const Breast& b, int fieldBone, const glm::vec3& bindPoint, glm::vec3* across = nullptr) const; ///< How much of the breast's give and motion the skin of `fieldBone` takes at a point of the bind: the share within the breast's reach, or a boneless breast's field weight.
    void      breastGiveRadii(const Breast& b, float& side, float& up, float& down, float& in) const; ///< How far the mass may be pushed each way (m).
    glm::vec3 breastContactProject(const Breast& b, const glm::vec3& free, const glm::vec3& disp, float* residual = nullptr, int* touches = nullptr, glm::vec3* way = nullptr, std::vector<HeldUpPart>* parts = nullptr) const; ///< The displacement `disp`, moved out of the way of whatever limb stands in the breast (m, chest frame); `free`: where the mass stands with no limb on it — what a push is measured from.
    glm::vec3 breastPushTarget(const Breast& b, const glm::vec3& free, const glm::vec3& pushed, int backSteps, glm::vec3& way, float& residual, int& touches, std::vector<HeldUpPart>* parts = nullptr) const; ///< Where a limb's push should be for the pose as it stands, given where it is (`pushed`, on top of `free`): out of what presses on the breast, and back toward its free place wherever nothing holds it (up to `backSteps` steps).
    static void rememberHeldUp(Breast& b, const std::vector<HeldUpPart>& parts); ///< Keeps what the reading said of the limb parts that hold the breast up (Breast::heldUp): a sunk part keeps being under it.
    static void holdBreastPush(Breast& b, const glm::vec3& target, bool home, bool stillPose = false); ///< Leads the breast's held target (Breast::contactTarget) toward `target` with slack, a hunt's included; `home`: nothing is on it — all the way back; `stillPose`: no joint has moved since the last tick (kBreastStillPose: a hunt settles).
    void      refreshBreastContacts();                   ///< Between ticks: each breast's `contact` for the pose as it stands. True work only where a limb is near.
    // --- armaturebreastsquash.cpp: THE SQUASH — a breast a limb presses on changes shape, by its size ---
    /// The shape a breast is in: the strain, the part of its displacement shown as that change of
    /// shape and not as a move, and — for the metrics — how far it is compressed and bulges.
    struct BreastSquash {
        glm::vec3 shift{0.0f};
        glm::vec3 pushed{0.0f}; ///< The push that compresses: the displacement beyond where the breast goes freely.
        float     strain[6] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        float     compress = 0.0f; ///< Along the push (0..1 of the breast's extent there).
        float     bulge = 0.0f;    ///< Across it (the stretch: 0.2 = a fifth wider).
        bool      any = false;
    };
    void         setupBreastSquash(Breast& b, float scale, float bottom) const; ///< Where the breast's body stands and how soft it is (setupBreasts); `bottom`: how far below the apex its underside is (m).
    BreastSquash breastSquashOf(const Breast& b, const glm::vec3& shown, const glm::vec3& restShown) const; ///< The shape for a displacement `shown` where the mass with no limb on it stands at `restShown` (m, chest frame, as the skin shows them): the push's alone.
    glm::vec3    breastSquashLever(const Breast& b, const glm::vec3& bindPoint, float* beyond = nullptr) const; ///< A bind point's place from the breast's anchor on the chest wall, brought in to the breast's body; `beyond`: how far outside that body it stands (1 = on it).
    void         updateBreastSquash(Breast& b); ///< Sets the breast's `squashShift` / `squash` for its displacement as it stands.
    glm::vec3    breastShownOf(const Breast& b, glm::vec3 d) const; ///< What the skin shows of a displacement of the mass (a boneless breast's field caps it across the chest).
    float        breastSquashField(int side, int component) const; ///< The weight of one of the twelve squash fields (softBodyWeight).
    float        breastCarryField(int side, int axis) const;       ///< A bone-carried breast's carry along a chest axis (m): what a limb's push moves its body by as one, beyond its skin weights (softBodyWeight).
    // --- armaturebreastfield.cpp: THE BONELESS BREAST — on a rig with no breast bone the breast is
    //     the chest's own skin, and its mass moves it as a soft-body delta field the GPU blends ---
    void  setupBreastFields();
    float breastFieldMost(const Breast& b, int axis, float towards) const;  ///< A boneless breast's field: the most it SHOWS of a displacement along that chest axis (0 sideways, 1 along the chest) toward that sign (m).
    float breastFieldShown(const Breast& b, int axis, float d) const;       ///< What the skin shows of the mass's displacement `d` along that axis: through the field's soft cap for a boneless breast, `d` itself for a bone's (and along the tether).
    float breastFieldUnshown(const Breast& b, int axis, float shown) const; ///< Its inverse: the mass's displacement that shows as `shown`.
    float breastFieldDisplacement(int side, int axis) const; ///< That side's field breast's displacement along a chest axis (m): the mass's, or its rest between ticks; 0 off or with no field.
    // --- armaturebuttocks.cpp: SOFT BUTTOCKS — the glutes' skin as a soft-body delta field the GPU blends ---
    void setupButtocks();
    void tickButtocks(float dt, float readDt, bool& movingOut); ///< (dt and readDt as tickBreasts')
    void kickButtocks(float impactSpeed);
    void settleButtocks();
    bool buttocksMoving() const;
    // --- armaturethighs.cpp: SOFT THIGHS — the thighs' flesh as a soft-body delta field the GPU blends ---
    void  setupThighs();
    void  tickThighs(float dt, float readDt, bool& movingOut); ///< (dt and readDt as tickBreasts')
    void  kickThighs(float impactSpeed);
    void  settleThighs();
    bool  thighsMoving() const;
    float thighDisplacement(int side, int axis) const; ///< That thigh's mass along a bind axis (m); 0 off or at rest.
    // --- armaturefoldcontact.cpp: FOLD CONTACT — which joints fold a limb onto itself ---
    void setupFoldContacts();

    // =============================================================================================
    // DATA, grouped by LIFETIME: each banner says when the members under it are valid and who
    // resets them. (build() resets every member: it starts from a fresh Armature.)
    // =============================================================================================

    // --- A. THE SKELETON: constant after build() --------------------------------------------------
    // (m_mirrorBone gains the pairs the roles make when the rig is first built — pairMirrorsByRole;
    // m_bodyMesh is handed over once, by setBodyMesh.)
    std::vector<Bone>                    m_bones;
    std::unordered_map<std::string, int> m_boneIndex; // bone name -> index into m_bones
    std::vector<std::string>             m_boneNames;  // parallel to m_bones (for the posing UI)
    std::vector<std::vector<int>>        m_children;   // anatomical children per bone (subtree walks, the foot contact model's ball search)
    std::vector<int>                     m_mirrorBone; // the other side's bone per bone (self for centre)
    std::vector<glm::vec3>               m_ikBindPos;   // every bone's bind joint position (model space; binds are translation-only): the rig's, the foot contact model's (the ball of a foot is found by bind height), the dials', the soft body's
    float                                m_bindHeight = 0.0f; // the skeleton's bind height: its highest joint over its lowest, a millimetre at least (0 without bones)
    std::vector<int>                     m_subtreeSize; // per bone: how many bones hang at and below it
    std::vector<int>                     m_mainChild;   // per bone: the child a limb continues through — the first with the largest subtree (-1: a leaf); see mainChild
    // Per bone: its highlight TWIN (-1 if none). Figures split each limb segment into a bend
    // bone and a TWIST child (isTwistBone: two locked axes, the free one along the bone) — the
    // mid-limb bone that spreads axial twist across the skin. The selection highlight covers the
    // pair (bend -> its twist child, twist -> its bend parent), so grabbing the upper-arm joint
    // lights the whole upper arm rather than the half the bend bone's own weights cover. A HINGE
    // (a finger's or a toe's middle joint, an elbow with its other channels locked) is no twist
    // bone and has no twin: every joint of a digit lights its own phalanx.
    std::vector<int>                     m_highlightTwin;
    std::vector<BodyMeshPoint>           m_bodyMesh;   // see setBodyMesh()

    // --- B. THE POSE AND THE WORLD: written by every pose path --------------------------------------
    // (m_boneEuler, m_boneTranslation and m_bonePinned ARE the pose — what capturePose snapshots;
    // m_poseGlobal, m_boneWorldPos and the skin data are derived from them by computeSkinMatrices.)
    glm::mat4                            m_transform{1.0f};
    std::vector<glm::vec3>               m_boneEuler;  // accumulated pose rotation per bone (degrees)
    // Pose translation per bone (parent-frame offset added to poseLocal). Rotations alone cannot
    // move the skeleton root: the solve root's translation is THE FIGURE'S PLACE — written by FBIK
    // with pinned feet (a crouch drops the pelvis, a hip walk carries it), the figure move, the
    // Ground button's drop (shiftPoseY) and the Properties tab's Transform group (setFigurePosition).
    // Round-trips through capture/applyPose as "@trans:<bone>" rows.
    std::vector<glm::vec3>               m_boneTranslation;
    // User joint pins (per bone, see togglePinSelectedBone): persistent until unpinned.
    std::vector<char>             m_bonePinned;
    // JOINED PINS (see pinBonesTogether): each the two joints it was made on (lower bone index
    // first; the list sorted by them) and its two pin points. Persistent until released; part of
    // the pose snapshot.
    std::vector<JoinedPin>               m_joinedPins;
    std::vector<glm::mat4>               m_poseGlobal;  // every bone's posed model-space transform: the posed skeleton every reader uses (a member, so computeSkinMatrices allocates nothing per call)
    std::vector<glm::vec3>               m_boneWorldPos; // current world position per bone (overlay/pick)
    // Skinning data (see skinDualQuats()), recomputed whenever the pose changes; the GPU layer
    // uploads it lazily per frame in flight when m_skinVersion moves.
    std::vector<glm::vec4>               m_skinDualQuats;
    std::uint64_t                        m_skinVersion = 0;
    /// The (turn, tip, tilt) last set or read: the branch figureRotationDeg reads back on.
    mutable glm::vec3 m_figureRotationShown{0.0f};

    // --- C. THE SELECTION: the posing UI's, kept between drags (a landing bounce borrows it) --------
    int                                  m_selectedBone = -1;
    /// THE GROUP's secondaries (see toggleGroupBone): the other joints a Shift+drag pulls with the
    /// selected one. Never the primary, a face-rig bone (the head stands for it) or a digit.
    std::vector<int>                     m_groupBones;
    std::uint32_t                        m_groupVersion = 0;
    int                                  m_hoverBone = -1; ///< THE HOVER HIGHLIGHT's joint (the window's: see setHoverBone)
    // The GRAB POINT (setIkGrabPoint): the bone it is rigid with (-1: none, the selected joint
    // itself) and its place in that bone's frame. Cleared by any other selection.
    int                           m_ikGrabBone = -1;
    glm::vec3                     m_ikGrabLocal{0.0f};

    // --- D. BUILT WITH THE RIG: made by ensureIkRig on first use; setBodyMesh drops the rig and the
    //        bone classes, and the next use rebuilds them --------------------------------------------
    // The rig (the drag's policy: body tree, masses, volumes, contacts), the joint solver's
    // skeleton, and the bone classes.
    std::unique_ptr<IkRig>        m_ikRig;
    std::unique_ptr<JointSolver>  m_jointSolver;          ///< Built with the rig.
    std::vector<int>              m_jsTwistAxis;          ///< Per bone: its twist channel, or -1.
    std::vector<glm::vec3>        m_jsSegmentDir;         ///< Per bone: the unit segment toward its longest child (over 2cm), local, or zero: what the twist channel is read against (buildJointSolver).
    /// Per bone: its BoneClass (classifyBones, with the rig: empty until then).
    std::vector<char>             m_boneClass;
    /// Per bone: the limb end a Carpal hangs below — its wrist or its ankle (classifyBones), else -1.
    std::vector<int>              m_boneLimbEnd;
    // ... and the structure found lazily, once per skeleton, on first need:
    std::vector<int>              m_jsSpineChain;         ///< -1, then the spine's bones from the root's spine child to the chest junction (lazily; empty = not searched)
    int                           m_jsSpineChainChest = -1; ///< ... the chest junction the chain ENDED at, or -1 when it ran out first (ensureSpineChain)
    /// Per bone: the WRIST of the hand it is a part of (the wrist itself included), -1 elsewhere.
    /// Found by structure (ensureHandMaps): below an elbow, down the main children past the
    /// forearm's twist bones, the first bone with two free channels. The generations cut a hand
    /// differently - on some the CARPALS are real joints and the fingers ride them, and a hand
    /// lands on those: whichever joint of it touches, it is ONE hand, held once.
    mutable std::vector<int>      m_jsWristOf;
    /// Per WRIST (see m_jsWristOf): the hand's TIP — its longest rider by bind distance; -1: not a
    /// hand. A hand on the floor holds its place at that fingertip (m_jsHandTipTarget).
    mutable std::vector<int>      m_jsHandTip;    ///< per WRIST (see m_jsWristOf; mutable: found lazily, read by the const handPalmNormal)

    // --- E. MEMORY KEPT ACROSS DRAGS: sized on first use, and NOT reset by beginIkDrag --------------
    /// THE STRIDE SWING the arm CARRIES, per socket (degrees, + forward): measured at the end of
    /// every hang tick as the arm's fore-aft angle against the hang's own un-swung target — what the
    /// stance's swing actually turned it by, a turn the stop or a limit cut short included — and
    /// undone at the next press to find the arm's un-swung base. Without it the next drag read a
    /// cut-short swing as the arm's home and a stance closed again left the arm 8 degrees forward;
    /// a remembered base DIRECTION was tried instead and broke the un-bow (the hang moves an arm
    /// between drags for other reasons too: plumb under a fold). Forgotten for an arm found POSED
    /// at a press, and by a pose reset, load or mirror (clearHangBases); unknown, the found pose is taken
    /// to carry its stance's swing (a loaded stride pose keeps its arms until the stance changes).
    std::vector<float>            m_hangSwingDeg;
    std::vector<char>             m_hangBaseValid;
    /// Per socket: the elbow's fold channel where the hang LEFT it (IDLE ELBOWS SOFTEN), and whether
    /// it did -- an elbow found there at the next press is still the hang's to bend; forgotten with
    /// the swing bases (clearHangBases) and for an arm found posed.
    std::vector<float>            m_hangElbowDeg;
    std::vector<char>             m_hangElbowValid;
    /// Per bone, ACROSS drags: a floor contact that formed by itself on an arm that hung (the
    /// hang's arm came down with the body) — not one the user placed. Cleared for an arm when a
    /// joint of it is grabbed. IkRig::setIncidentalContacts has what it is for.
    std::vector<char>             m_incidentalContact;
    /// WHAT THE LAST LIFT LEFT (recordHangFeet, when a drag ends suspended), per bone: 1 an ankle,
    /// 2 a bone below one that the lift turned, 0 nothing; its rotation as it hung, and flat (the
    /// ankle's as it would have stood level under its shin then; a lower bone's as it was before
    /// the lift, where the foot stood flat). A foot is still the lift's while its channels lie on
    /// the line between the two — whatever came between: an undo, a pose of another limb.
    std::vector<unsigned char>    m_hangFootKind;
    std::vector<glm::vec3>        m_hangFootEuler;
    std::vector<glm::vec3>        m_hangFootFlat;
    /// A KNEELING FOOT LIES FLAT (kKneelFlat* in the tuning header), the part that PERSISTS across
    /// drags — sized once, in resetContactState: a kneel let go of is still a kneel. Per foot pin
    /// node: the eased share of "this foot lies on its top behind a planted knee", the ankle's pitch
    /// channel that turns it and the eased plantar reference for it, the lying foot's ball and heel
    /// offsets (the standing model's twins), and the knee it kneels on. (Its drag-local flags are
    /// under THE FEET, below.)
    std::vector<float>            m_jsFootFlat;
    std::vector<int>              m_jsFootFlatAxis;   ///< -2 = not looked for yet; -1 = none
    std::vector<float>            m_jsFootFlatLimit;  ///< the plantar limit of that channel (deg)
    std::vector<float>            m_jsFootFlatTuck;   ///< ... and its other limit: the tucked foot's (the unroll's goal)
    std::vector<glm::vec3>        m_jsFootFlatRef;    ///< the eased lying references of all three channels: the pitch's toward its plantar limit, the others' toward 0 (in line with the shin)
    std::vector<glm::vec3>        m_jsFlatBallOffset;
    std::vector<glm::vec3>        m_jsFlatHeelOffset;
    std::vector<int>              m_jsFootKnee;
    std::vector<float>            m_jsFlatLyingY;     ///< the lying ankle's height: the knee's planted height (the shin's radius)
    std::vector<float>            m_jsFlatRollStartY; ///< the ankle's height when the roll began (kept through its first half: the foot rolls in the air)
    std::vector<float>            m_jsFlatRollStartRef; ///< ... and the pitch channel's value then (the roll's progress is measured from it)
    /// ... and the TOES' and mid-foot's lying references (per bone of the ankle-to-ball chain below
    /// the foot bone): straight, eased from where they stand at the same pace, at the flat
    /// stiffness over the foot's share — so the foot rolls as one lever and lies straight.
    std::vector<glm::vec3>        m_jsToeFlatRef;

    // --- F. THE DRAG IN FLIGHT, its lifecycle and grab (armatureik.cpp): set by beginIkDrag — or by
    //        the tick named — and valid until endIkDrag -----------------------------------------------
    IkScope                       m_ikScope = IkScope::Body; ///< The drag in flight's scope (beginIkDrag); Body between drags.
    std::vector<IkJoinedPin>      m_ikJoined;  ///< The JOINED PINS the drag in flight holds, each at its drag-start distance (captureJoinedPins); empty for a digit's drag and the figure move.
    // The drag-start Euler pose: the solve's POSTURE REFERENCE (every channel is pulled back
    // toward it — what makes the solved pose a function of the targets).
    std::vector<glm::vec3>        m_ikStartEuler;
    std::vector<glm::vec3>        m_jsStartTranslation;   ///< Drag-start pose translations.
    std::vector<glm::vec3>        m_hangHomeEuler;  ///< every bone's rotation when the drag in flight began (never re-based: what the lift turned is read against it)
    // The model matrix's inverse, cached at drag start: the transform is fixed for a drag's
    // duration (nothing moves a figure's model transform while she is posed — the Ground button's
    // drop is a pose edit, shiftPoseY, since 2026-09-28 — and a figure's is the identity unless a
    // project file restored one), and dragIkTo maps every tick's world-space target through it.
    glm::mat4                     m_ikInvTransform{1.0f};
    int                           m_ikSettleTicks = 0; ///< Animated release-settle tick budget.
    // Grab offset (model space) for a PROMOTED drag: the rig solves the real joint a small bone
    // rides (a pectoral grab drives the CHEST — see IkRig::dragEffector), so the window's targets,
    // which track the grabbed joint, are shifted by (grabbed - solved) captured at drag start.
    glm::vec3                     m_ikGrabOffset{0.0f};
    // The solved effector's world rotation at drag start: the grab offset is carried through
    // the effector's rotation since (offset_now = R_now * R_start^-1 * offset), so a promoted
    // grab keeps tracking the GRABBED bone when the joint it rides turns.
    glm::mat3                     m_ikGrabRotStart{1.0f};
    // The rigid limb segment the grab point lies on, for the drag it began — near joint, far joint,
    // the point's share of the way — and whether the FAR joint is what the solve drags (see
    // beginIkDrag / dragIkTo).
    int                           m_ikSegmentNear = -1;
    int                           m_ikSegmentFar = -1;
    float                         m_ikSegmentShare = 0.0f;
    bool                          m_ikGrabFarJoint = false;
    bool                          m_ikGrabMeasured = false; ///< the grab's offset from the effector is read off the pose each tick
    glm::vec3                     m_ikSegmentPrevNear{0.0f}; ///< the segment's joints at the last tick, and from them
    glm::vec3                     m_ikSegmentPrevFar{0.0f};
    bool                          m_ikSegmentPrevValid = false;
    float                         m_ikSegmentTranslating = 0.0f; ///< ... how much of the far joint's travel is the limb translating (see dragIkTo)
    // HELD ORIENTATIONS: each pin's drag-start world rotation — a planted foot keeps its sole
    // flat on the floor as the body moves above it, a user pin is held in all six degrees.
    std::vector<int>              m_ikFlatNodes;
    std::vector<glm::mat3>        m_ikFlatRot;
    // Parallel to m_ikFlatNodes: the pin each entry belongs to. A CONTACT pin's whole subtree
    // (a foot's metatarsals and toes) is listed after the pin itself with the pin as owner: the
    // solve holds the BALL of the foot's orientation from it, so when a deep crouch pitches
    // the sole past the ankle's range the toes bend back and stay flat on the floor.
    std::vector<int>              m_ikFlatOwner;
    // Every joint as the drag began (captureDragStart):
    std::vector<glm::vec3>        m_jsStartPos;  ///< every joint's model-space position as the drag began
    std::vector<glm::mat3>        m_jsStartRot;  ///< ... and its rotation, in MODEL space too (mat3 of poseGlobal: multiply by the model transform for the world's)
    /// The drag's first target (the grab point: followIkTarget records it): what the pelvis's
    /// yield, the rise and the reach are measured from.
    glm::vec3                     m_jsStartTarget{0.0f};
    /// The drag target BEFORE the drag clamp pushed it out of the body volumes (model space; dragIkTo):
    /// a cursor inside the body is the lay's surest sign that the hand is on it, however far the
    /// clamp holds the wrist off (the riders' clearance keeps a fingers-first hand a hand's length out).
    glm::vec3                     m_jsRawTarget{0.0f};
    bool                          m_jsRawTargetValid = false;
    /// A DRAG AT REST (dragIkTo, kRestTicks): the cursor as it was last handed in, how many ticks
    /// running it has stood still with the pose quiet, and whether the drag rests for it — nothing
    /// is solved again until the cursor moves. m_jsTickBusy is dragIkTick's word that something it
    /// paces was still under way this tick (an ease, the follower, a step, a lift, a post-step, the
    /// soft body). Reset with each drag.
    glm::vec3                     m_restCursor{0.0f};
    bool                          m_restCursorValid = false;
    int                           m_restQuietTicks = 0;
    bool                          m_resting = false;
    double                        m_restCost = 0.0;          ///< The cost the last solved tick ended at (kRestCostShare) ...
    double                        m_restCostBefore = 0.0;    ///< ... and the tick's before it.
    int                           m_restCostTicks = 0;       ///< How many ticks running have had their cost recorded (0, 1, 2: the comparison needs two).
    bool                          m_restCostFresh = false;   ///< This tick was solved (its cost is the one recorded).
    int                           m_jsTickWork = 0; ///< ikTickWork(): this tick's solver passes and trials, every descent's.
    bool                          m_jsTickBusy = false;
    int                           m_jsTickBusyWhy = 0; ///< ... and what (bits: dragIkTick; IK_REST_TRACE prints it).
    std::vector<glm::vec3>        m_jsRestPositionsBuf; ///< dragIkTo: the joints as the tick found them (what moved is read against it).
    /// The cursor's own speed (kCursorSpeedDecay), and the cursor it was last measured from.
    float                         m_jsCursorSpeed = 0.0f;
    glm::vec3                     m_jsCursorPrev{0.0f};
    bool                          m_jsCursorPrevValid = false;
    /// The damped follower's state (see ikDamping): the target the solve is given and
    /// its velocity per second; seeded at the first tick of a drag from the raw target.
    glm::vec3                     m_jsFollowPos{0.0f};
    glm::vec3                     m_jsFollowVel{0.0f};
    bool                          m_jsFollowValid = false;
    /// The release SETTLE is the drag continued under a still cursor (settleIkSolveTick): the
    /// followed target the last drag tick solved to, and the flag that keeps the rig from
    /// reading new intents or beginning new steps meanwhile.
    glm::vec3                     m_jsSettleTarget{0.0f};
    bool                          m_jsSettling = false;
    glm::vec3                     m_jsHold{0.0f};         ///< The released joint's hold (settle).
    bool                          m_jsHoldValid = false; ///< ... captured (settleIkSolveTick's first tick).
    // THE GROUP's drag (beginIkDrag / updateGroupTargets): each secondary effector's position at
    // the press and its target this tick (model space; index-aligned with the rig's
    // secondaryEffectors()), the primary's grab point at the press, the raw cursor of the last
    // drag tick, and the group's own damped follower on it — the primary's twin, so the
    // secondaries trail the cursor exactly as the primary does.
    std::vector<glm::vec3>        m_jsGroupStartPos;
    std::vector<glm::vec3>        m_jsGroupTargets;
    std::vector<char>             m_jsGroupTargetValid;
    glm::vec3                     m_jsGroupCursorStart{0.0f};
    glm::vec3                     m_jsGroupCursorRaw{0.0f};
    bool                          m_jsGroupCursorValid = false;
    glm::vec3                     m_jsGroupFollowPos{0.0f};
    glm::vec3                     m_jsGroupFollowVel{0.0f};
    bool                          m_jsGroupFollowValid = false;

    // --- G. THE DRAG IN FLIGHT, the solve's state: reset at beginIkDrag (resetContactState,
    //        captureDragStart, findWeightShift, resetFootAndHandState, findTiptoeDrag) — directly, or
    //        through the valid flag or lazy marker beside it — or written afresh every tick; carried
    //        from tick to tick by the stage named ----------------------------------------------------

    // G1. The tick's policy (dragIkTick, armatureiksolve.cpp)
    /// The pelvis's VERTICAL YIELD, derived from how far, and how vertically, the target has gone
    /// below the drag's first target (m_jsStartTarget) — or above it, when the drag began with
    /// height left in the legs (0-1; see kRootYieldStiffness).
    float                         m_jsRootYield = 0.0f;
    /// The RISING part of it alone (0-1): it also yields the pelvis's HORIZONTAL price — a body
    /// getting up out of a kneel or a sit must carry its hips back over its feet.
    float                         m_jsRootRise = 0.0f;
    /// ... and the body's rise over the LOWEST its target has been in THIS drag (m_jsLowestTargetY;
    /// the same reductions as m_jsRootRise, no room factor): what UNLOADS the live contacts a
    /// drag made on its way down when it comes back up. Held by their own rise alone, a figure
    /// taken down onto all fours and back up in one drag kept both hands on the floor - the trunk
    /// folding at the hips to leave them there - on the five rigs whose arms could reach.
    float                         m_jsContactRise = 0.0f;
    /// The lowest the target has been in this drag (model y): m_jsContactRise is measured from it.
    float                         m_jsLowestTargetY = 0.0f;
    /// How far along the rise is (0-1): the height regained over the height the legs had left.
    float                         m_jsRiseProgress = 0.0f;
    /// The height the legs had left to give when the drag began (model metres): the solve
    /// root's standing height over the floor less its height then. ~0 standing, the crouch's
    /// depth crouched, negative hovering.
    float                         m_jsRootRiseRoom = 0.0f;
    /// The target's DOWNWARD travel since the drag began, as a share (kHandCeilingDownFrom..Full):
    /// a body coming down stands the slack hands' ceilings down (ikPinRowLiveContact).
    float                         m_jsTargetDown = 0.0f;
    /// REACHING DOWN (ikTrunkPolicy): how far, and how vertically, a dragged HAND's target has gone
    /// below where the drag began (the push-down's yieldFor, 0-1) — the hinge share of a hand
    /// pushed down, and what scales the hips' vertical yield under it (kReachSquatShare).
    float                         m_jsReachDown = 0.0f;
    float                         m_jsReachHinge = 0.0f; ///< ... applied: a hand drag from a standing start, not suspended, no seat.
    float                         m_jsReachTravel = 0.0f; ///< ... and the hand's downward travel itself (m), which sizes the fold.
    float                         m_jsKneelYield = 0.0f;   ///< a kneel-start drag's push DOWN, by its downward travel alone (no share gate): both pelvis prices yield to it under a trunk drag
    float                         m_jsKneelUpRise = 0.0f;  ///< a kneel-start TRUNK drag's upward travel (smoothstep 5-20cm): it unloads the HAND contacts, whose arms cannot always make the rise that would (dragIkTick)
    float                         m_jsKneelHold = 0.0f;    ///< a kneel-start TRUNK drag's hold of the knees DOWN (a ceiling): 1 while the trunk can give what is asked, or for the whole drag when it began folded (dragIkTick)
    glm::vec3                     m_jsKneelSeatShift = glm::vec3(0.0f); ///< a kneel-up's hips' home over where the drag found them: to the kneeling seat over the planted knees, by the target's uprightness (dragIkTick)
    float                         m_jsKneelUpright = 0.0f; ///< ... and the uprightness that shift is by (0-1): the horizontal price yields to it
    float                         m_jsProneLie = 0.0f;     ///< THE PRONE: a kneel-start pelvis drag's target ahead of a planted knee and down toward the belly's lying height (ikTrunkPolicy; a function of the target, kept through the settle)
    float                         m_jsProneShare = 0.0f;   ///< a pelvis drag's hips AHEAD of a planted knee (ikPosturePolicy): the pelvis's tilt price and the feet's rows fade with it
    /// THE TIPTOE (dragIkTick, ikPostureModel, ikPinRows): a hand pulled UP beyond the arm's reach
    /// lifts the heels — the body rises onto the balls of the feet, up to what kTiptoeDeg of
    /// plantar flexion about the ball gives, before the lift-off takes her off the floor.
    bool                          m_jsTiptoeDrag = false;  ///< The drag can (beginIkDrag): a limb's joint dragged from a stance of exactly two planted feet — no live contact, no user pin, not on her knees or her seat, not suspended.
    float                         m_jsTiptoeRoom = -1.0f;  ///< The heel lift the ankles give (model m): -1 until the balls are known (the first solve finds them), 0 = none.
    float                         m_jsTiptoeD = 0.0f;      ///< The feet at bind: the ankle's horizontal distance behind the ball and its height over it (means over the standing feet).
    float                         m_jsTiptoeH0 = 0.0f;
    float                         m_jsTiptoe = 0.0f;       ///< This tick's heel lift (model m): the root's home rises by it, each heel's target with it. A function of the target.
    float                         m_jsTiptoeTheta = 0.0f;  ///< ... and the pitch about the ball that gives it (rad).
    bool                          m_jsLiftEasing = false;  ///< a lift is being eased in (dragIkTick)
    glm::vec3                     m_jsLiftDeficit{0.0f};   ///< ... what of the lift's first miss is still owed
    glm::vec3                     m_jsHangDeficit{0.0f};   ///< ... and how far the root still is from hanging under the hand
    float                         m_jsDangle = 0.0f;       ///< THE DANGLE: how far the suspended body has gone over to hanging (kDangleStep a tick while suspended, back on landing)
    std::vector<glm::vec3>        m_jsDangleRef;           ///< per bone, the hanging references (the thighs plumb, the knees soft, the feet pointed) — ikPostureDofs
    std::vector<unsigned char>    m_jsDangleValid;         ///< per bone, a bit per channel that has one
    int                           m_jsLimbSocket = -1;     ///< a dragged LIMB's socket joint and its reach from it (the rise: dragIkTick); -1 = not yet found
    float                         m_jsLimbReach = 0.0f;
    glm::vec3                     m_jsPrevGoal{0.0f}; ///< the last tick's solve target (the continuation walks its MOVE)
    glm::vec3                     m_jsSolveGoal{0.0f}; ///< the target this tick's solve worked to (a knee's, an elbow's: on their reach)
    bool                          m_jsPrevGoalValid = false;
    bool                          m_jsPinsEasing = false; ///< A pin target is still en route.
    bool                          m_jsPostStepMoving = false; ///< The last tick's post-steps (the arms' hang, the head's righting) turned something: the settle goes on (settleIkSolveTick).
    bool                          m_jsSoftBodyMoving = false; ///< The soft body (the breasts, the buttocks, the thighs) still bounces: the settle ticks it alone once the pose is at rest (no solve).

    // G2. The drag's start readings and the trunk (captureDragStart; ikTrunkPolicy, armatureiksolvedrag.cpp)
    /// True for a drag that BEGAN with the pelvis resting on the floor (IkRig::floorSeat as the
    /// rig found the pose): the seat rocks and ROLLS under a chest or head drag (the seat roll: ikPosturePolicy).
    bool                          m_jsFloorSeatStart = false;
    int                           m_jsSeatNode = -1; ///< ... and the joint she sat on (IkRig::floorSeatNode)
    /// True while the seat ROLLS (ikPosturePolicy: a floor sit's chest or head drag): the idle arms keep
    /// off the floor instead of landing on it (hangIdleArms).
    bool                          m_jsSeatRolls = false;
    /// True for a drag that BEGAN ON HER KNEES (IkRig::onKnees as the rig found the pose): the
    /// trunk folds at the hips over them under a chest or head drag, as it does standing (the bow's hinge: ikTrunkFollow).
    bool                          m_jsKneelStart = false;
    /// The kneeling seat's height (IkRig::kneelSeatHeight) as the drag found it, for a drag that
    /// began on her knees: the trunk's rise is measured about it (dragIkTick). Negative otherwise.
    float                         m_jsKneelSeatY = -1.0f;
    /// The solve root's Euler pose with its drag-start HEADING and no pitch or roll: what its
    /// rotation's posture reference turns to as the body rises (ikPostureDofs, where ikChooseUnknowns let the root turn).
    glm::vec3                     m_jsRootUprightEuler{0.0f};
    /// The root's heading (its yaw about the vertical, radians) and the solved effector's
    /// position from the root, both as the drag began: the hips are drawn under a trunk joint
    /// that is pulled up out of a low pose (see trunkRise in ikCursorRows).
    float                         m_jsRootHeading = 0.0f;
    glm::vec3                     m_jsStartGrabFromRoot{0.0f};
    /// The solved effector's rotation (MODEL space) and position as the drag began: a dragged FOOT's
    /// sole is held to it while the foot is on the floor (the slide: ikFootDrag, ikCursorRows).
    glm::mat3                     m_jsEffectorStartRot{1.0f};
    glm::vec3                     m_jsEffectorStartPos{0.0f};
    /// How far the pelvis's pitch is an unknown of this trunk drag, 0-1 (the bow: ikTrunkFollow; a reach down and the seat's rock: ikReachHinge).
    float                         m_jsTrunkHinge = 0.0f;
    bool                          m_jsTrunkInSolve = false; ///< a pelvis drag's spine chain, once among the unknowns
    /// How far a dragged trunk joint is taking the HIPS across the floor (model xz; ikTrunkFollow's
    /// trunk follow), and whether this drag has ever been suspended (a lifted body's travel is
    /// not a walk's: no follow after it).
    glm::vec2                     m_jsTrunkFollow{0.0f};
    bool                          m_jsWasSuspended = false;
    /// THE TRUNK'S SHARE OF THE LIFT-OFF'S RE-BASE, PAID BACK (ikLiftOffRebase; a pelvis drag that
    /// began standing): the trunk bones the lift-off re-based (the root, the pelvis bone, the spine
    /// chain), the reference each returns to (the drag's own), what the re-base gave it over that
    /// (degrees a channel), and how much of that is still owed (1 at the lift-off -> 0, at
    /// kLiftOffTrunkPayStep a tick; 0 before a lift-off and for a drag that owes nothing). Valid
    /// from the lift-off tick to the end of the drag.
    std::vector<int>              m_jsLiftOffTrunk;
    std::vector<glm::vec3>        m_jsLiftOffHome;
    std::vector<glm::vec3>        m_jsLiftOffOwed;
    float                         m_jsLiftOffOwedShare = 0.0f;
    glm::vec2                     m_jsUnfoldShift = glm::vec2(0.0f); ///< ... and the hips' home under a trunk that comes MORE UPRIGHT than the drag found it (x/z; the unfold, ikTrunkFollow)
    float                         m_jsTrunkCounter = 0.0f; ///< how far the pelvis's horizontal price yields to a lean that has run out of balance room (a stance that cannot walk)
    float                         m_jsTrunkWalk = 0.0f; ///< how far the stance can WALK after a followed trunk drag (0: it keeps its balance)
    float                         m_jsLeanMoment = -1.0f; ///< the upper body's mass moment over the hips / the body's mass (per drag, lazily)
    glm::vec2                     m_jsStartCom{0.0f};     ///< the centre of mass at the press (model xz), with it
    std::vector<int>              m_jsStartStanceNodes;   ///< ... and the LIVE contacts the lean found when first measured: the lean's room is the stance's and theirs, never a contact the drag itself makes (ikTrunkFollow)
    /// The hip hinge's release slack once a pelvis drag has stepped (ikPelvisBalance).
    float                         m_jsHingeRelease = 0.0f;
    bool                          m_jsWasSwinging = false; ///< a step was in flight at the last solve (the balance ramp's key)

    // G3. The posture model (armatureiksolveposture.cpp)
    /// THE WEIGHT SHIFT (ikPostureModel): a foot lifted off a two-footed stance takes the hips over
    /// the STANDING foot. From the centre of mass as the drag found it to the standing foot's
    /// footprint centre (model xz); zero when the drag did not begin on exactly two planted feet
    /// with one of them liftable by the drag (beginIkDrag).
    glm::vec2                     m_jsWeightShift{0.0f};
    float                         m_jsWeightLiftStart = -1.0f; ///< The lift share the drag BEGAN with (-1: not read yet): a foot already in the air shifts nothing.
    float                         m_jsWeightLift = 0.0f;       ///< The shift's share applied this tick (0-1): the traces, the harness.
    glm::vec2                     m_jsWeightEased{0.0f};       ///< The shift the root's home carries this tick, approached at the pins' pace (kPinEaseStep).
    bool                          m_jsWeightEasing = false;    ///< ... and still on its way (the settle waits for it, as for a pin).
    /// THE STRIDE TURNS THE HIPS (ikPosturePolicy): the stance's fore-aft split as the drag FOUND it
    /// (the left foot ahead of the right, metres; read at the first tick), the yaw's baseline — a pose
    /// found striding is taken to carry its stance's turn, as the arm swing's base is. Unread below -1e8.
    float                         m_jsStrideSplitStart = -1.0e9f;
    /// The pelvis's tilt price scale on planted knees, as the last tick had it (eased: ikPosturePolicy).
    double                        m_jsKneelTilt = 1.0;
    float                         m_jsTrunkHomeShare = 0.0f;    ///< THE TRUNK COMES UP WITH THE RISE: how far the spine's references have turned home (ikPostureModel; kTrunkHomeStep).
    int                           m_jsAkimboBone = -1;    ///< AKIMBO (the hand lay): the shoulder whose abduction channel is referred OUT while a hand lies on the hip
    int                           m_jsAkimboAxis = 0;
    float                         m_jsAkimboRefDeg = 0.0f; ///< the channel value that stands the upper arm kHandLayElbowOutDeg out
    float                         m_jsAkimboShare = 0.0f;  ///< the lay x the surface's lateral share x the hips' band x the ease (0 = off)
    float                         m_jsAkimboEase = 0.0f;   ///< the time ease (kHandLayElbowEaseStep a tick, decaying when the lay lets go)
    float                         m_jsTargetRide = 0.0f;   ///< THE TARGET RIDES THE HEAD (dragIkTo, ikCursorRows): the share by which the dragged joint's target is a place on the head's own skin (eased kTargetRideStep a tick)

    // G4. THE FEET (the pin rows, armatureiksolvepins.cpp; the slid sole, armatureiksolvecursor.cpp)
    /// Per bone: the pin target the solve is USING — the rig's, approached at a capped pace
    /// whenever the rig moves one (ground healing, a heel lift, a landing).
    std::vector<glm::vec3>        m_jsPinTarget;
    std::vector<char>             m_jsPinTargetValid;
    /// Per bone: the BALL of the foot under a standing contact pin at that bone (-1 = none,
    /// -2 = not looked for yet this drag), and the ball's offset from the ankle when the pin
    /// was first seen — the foot contact model (found by ikChooseUnknowns; its rows are ikPinRowFootModel's).
    std::vector<int>              m_jsBall;
    std::vector<std::vector<int>> m_jsToeMates;  ///< Per pin node: the ball's sibling toe bases on a rig whose toes fan from the mid-foot (unknowns, held flat like the ball).
    std::vector<glm::vec3>        m_jsBallOffset;
    /// The ball's own eased target (ikPinRowFootModel): it starts where the ball is and approaches the
    /// pin target + m_jsBallOffset at the pins' pace. The offset is relative to the pin's PLANTED
    /// target with the ball at ITS OWN floor height — a drag that begins with the heels lifted
    /// (a deep crouch, a kneel) heals the ankle's pin down to standing height, and a ball
    /// carried rigidly below the ankle was driven that far under the floor.
    std::vector<glm::vec3>        m_jsBallTarget;
    std::vector<char>             m_jsBallTargetValid;
    /// The ankle's offset from the ball as the drag found the foot (ikChooseUnknowns; the heel row is ikPinRowFootModel's).
    std::vector<glm::vec3>        m_jsHeelOffset;
    glm::vec3                     m_jsKneeUnderEased = glm::vec3(0.0f); ///< a dragged knee's foot target (ikKneeHangUnder), approached at the pins' pace
    char                          m_jsKneeUnderValid = 0;
    float                         m_jsLyingHangY = 0.0f;   ///< THE LYING FOOT'S HANG HEIGHT, eased at the pins' pace (ikPinRowsEnd; a drawn-up knee's lying foot)
    char                          m_jsLyingHangYValid = 0;
    std::vector<float>            m_jsFootAllow;          ///< a letting-go foot's joints' depth through the floor at the release's first tick (m): forgiven by its floor rows
    char                          m_jsFootAllowValid = 0;
    std::vector<float>            m_jsSegmentAllow;       ///< per drag volume x bone: what a limb segment's row against that volume read (depth x ramp, m) where the drag's first linearization found it inside: forgiven for the drag (ikPlaneRows)
    char                          m_jsSegmentAllowValid = 0;
    /// A KNEELING FOOT LIES FLAT, its DRAG-LOCAL part (reset by resetContactState; the share and the
    /// geometry that persist are under E): whether the eased reference has been captured, the toes'
    /// flags and share, and the flags of the drag — seen this drag, was flat this drag, flat at the press.
    std::vector<char>             m_jsFootFlatRefValid;
    std::vector<char>             m_jsToeFlatValid;
    std::vector<float>            m_jsToeFlatShare;
    std::vector<char>             m_jsFootFlatSeen;
    std::vector<char>             m_jsFootWasFlat;
    std::vector<char>             m_jsFootFlatAtStart;
    std::vector<float>            m_jsFootUnrollProgress; ///< how far a lying foot has rolled back onto its toes (0 lying, 1 handed over or not a lying foot): the knee's ceiling above it
    std::vector<char>             m_jsKneeHeldDown;       ///< per bone, this tick: a knee held down by its ceiling (kneeBelowHips) — its lying foot stays lying
    std::vector<char>             m_jsKneeHeldDownPrev;   ///< ... and last tick's (the feet's rows come before the knees' in the pin loop)
    std::vector<float>            m_jsKneeHold;           ///< Per knee the hips were LOW over at the press: its hold's share, a function of the target's rise (ikPinRows; kept through the settle).
    std::vector<float>            m_jsKneeUnrollBaseY;    ///< Per lying foot: the height its knee was planted at, for the unroll's ceiling (ikPinRowsEnd) ...
    std::vector<char>             m_jsKneeUnrollBaseValid; ///< ... and whether it has one.
    std::vector<float>            m_jsKneeUnrollExtra;    ///< ... and the extra lift the ceiling has gained since the handover (kKneeUnrollExtra).
    std::vector<char>             m_jsFootUnrolled;   ///< the foot rolled back to standing this drag: its posture references are the standing ones from then
    std::vector<char>             m_jsBallLanded;     ///< ... and its ball's target has met its spot since the handover: the gentle landing pace is over (ikPinRows)
    std::vector<float>            m_jsFlatRiseBase;   ///< the rise's progress at that handover: the heel's and the soles' turn to standing is measured from it
    /// A sliding foot's SOLE hold, eased from the rotation the slide FOUND the foot at (the tick
    /// the target came within the slide's band) toward its flat target at kSoleTurnStepDeg a tick
    /// (ikCursorRows); a foot carried on a taut leg rides its shin 50 degrees from flat, and the
    /// hold, coming in over the foot's weak posture, flipped it in two ticks (85mm at a toe).
    glm::mat3                     m_jsSoleEaseFrom{1.0f};
    float                         m_jsSoleEase = 1.0f;
    bool                          m_jsSoleEaseValid = false;

    // G5. THE HANDS AND THE LIVE CONTACTS (armatureiksolvepins.cpp, armatureiksolvecursor.cpp)
    /// A HAND ON THE FLOOR holds its place at its FINGERTIP (ikPinRowLiveContact): per wrist, where
    /// that tip (m_jsHandTip) is held, and whether it is being held,
    std::vector<glm::vec3>        m_jsHandTipTarget;
    std::vector<char>             m_jsHandTipValid;
    std::vector<glm::vec3>        m_jsHandHeading; ///< ... and the way its fingers point along the floor, as it landed
    std::vector<glm::mat3>        m_jsPalmFrom;    ///< ... the hand's rotation as it landed, and how far the palm's
    std::vector<float>            m_jsPalmEase;    ///<     target has turned from it toward flat (0-1)
    float                         m_jsHandSlideEase = 0.0f;   ///< A dragged hand's palm-flat hold, eased in from the rotation the drag found it at (ikHandSlideRows).
    /// A dragged hand LAID ON THE BODY (ikCursorRows): its palm's hold against the body volume its
    /// target rests on, eased from the rotation the hand had when the target came within the
    /// lay's band (re-captured whenever it leaves and returns).
    glm::mat3                     m_jsHandLayFrom{1.0f};
    float                         m_jsHandLayEase = 0.0f;
    bool                          m_jsHandLayValid = false;
    /// ... and which SIDE of the hand lies on it: +1 the palm, -1 its BACK — by the forearm's TWIST
    /// ROOM where the target entered the band (ikHandLayRows: the palm in front of the body, the back
    /// of the hand behind it, the other side only where the preferred one is short of twist; a hand
    /// behind the back rests on its back — the forearm cannot supinate that far, and palm-in it
    /// flexed the wrist to its limit to comply).
    float                         m_jsHandLaySide = 1.0f;
    /// ... and THE LIE AS THE LAST TICK USED IT (ikHandLayRows: THE LIE COMES TO REST) — how far
    /// the hand lies on the surface (the lay's share) and the way the surface faces (its normal),
    /// each with the step it moves by under a cursor that stands still, halved each time it
    /// turns back on itself, and the way it last went.
    float                         m_jsHandLayShare = 0.0f;
    float                         m_jsHandLayShareStep = 1.0f;
    int                           m_jsHandLayShareWent = 0;
    bool                          m_jsHandLayShareValid = false;
    glm::vec3                     m_jsHandLayNormal{0.0f};
    glm::vec3                     m_jsHandLayNormalWent{0.0f};
    float                         m_jsHandLayNormalStep = 1.0f;
    bool                          m_jsHandLayNormalValid = false;
    bool                          m_jsHandsPlanted = false;     ///< This tick: a live, non-shadow wrist contact stands (ikTrunkPolicy) — the trunk waits for it to go before it comes up.
    /// Per bone: how far GONE a live contact's hold was last tick (0..1; ikPinRowLiveContact's fade, eased).
    std::vector<float>            m_jsContactGone;
    /// Per bone: the share of the way that fade goes in a tick (kContactFadeStep; HALVED each time the
    /// fade reverses under a still target, back to the whole when the target moves), and the way it
    /// last went (+1 going, -1 returning, 0 not yet). See ikPinRowLiveContact.
    std::vector<float>            m_jsContactFadeStep;
    std::vector<signed char>      m_jsContactFadeWent;
    /// This tick: the target the solve is given has not moved since the last tick's (dragIkTick) — a
    /// still cursor, the follower arrived, no lift being eased. m_jsLastGoal is that last target.
    bool                          m_jsGoalStill = false;
    int                           m_jsGoalStillTicks = 0; ///< ... and for how many ticks running (the crawl share's decay: ikSolve).
    /// Per bone, for a wrist or an ankle: its hand's or foot's skin has come within the plane margin
    /// of another part's in this drag (set by the plane source; never cleared within a drag) — its
    /// own channels are unknowns from then on (ikChooseUnknowns).
    std::vector<char>             m_jsSkinEndTouched;
    bool                          m_jsLastGoalValid = false;
    glm::vec3                     m_jsLastGoal{0.0f};
    /// Per bone: the body's rise term (m_jsRootRise / m_jsContactRise) when the live contact FORMED,
    /// -1 while the bone is no live contact. The rise unloads a contact by the rise SINCE it formed:
    /// a hand that touches down under a body that has already risen (2026-10-27: a prone-up's right
    /// hand, left a centimetre off the floor by the hand drag before it, landed at tick 84 of the
    /// hips' rise) was planted and unloaded in the same tick — a pin that held nothing, bringing
    /// the arm into the solve with the palm's rows, and the arm flipped basins, 219mm at a thumb.
    /// (IK_JS_RISE_UNLOAD_ABSOLUTE: the drag's whole rise, as before.)
    std::vector<float>            m_jsContactRiseBase;
    /// Per node, this tick: a live contact whose hold the solve has faded out entirely (the rise, a
    /// kneel-up). Its pin stands until the rig's lift-off, but it holds nothing — and its arm is the
    /// hang's (hangArmHeld), not a rider's: unloaded under a kneel-up the hands rode the rising
    /// trunk forward-down and lay on the floor ahead of her, arms straight, until the pins went.
    std::vector<char>             m_jsContactUnloaded;
    /// Per node, this tick: a HAND contact the body's RISE has unloaded because its arm has no length
    /// to give (ikPinRows: !armSlack under m_jsRootRise / m_jsContactRise at 1). Handed to the rig
    /// (IkRig::setRiseUnloadedContacts), which lets such a hand lift off like a taut one — the solve
    /// reads the arm's own stretch as well as the junction's reach, the rig's lift-off only the reach,
    /// and a straight arm on a shrugged collar fell between the two: weightless on the floor, then
    /// 17cm in the air with its pin standing, and swung 144mm in a tick by the torso's volume rows.
    std::vector<char>             m_jsContactRiseUnloaded;
    /// Per node: a hand contact whose ARM is being re-based where the rise's unload finds it (the
    /// fade block of ikPinRowLiveContact, ikRebaseContactArm: every tick of the unload); cleared when the node
    /// is no live contact. Without it the fading hold let the arm snap back to its drag-start fold.
    std::vector<char>             m_jsContactRebased;
    /// Per node: a hand contact's unload by the rise, EASED in time (kHandUnloadStep a tick; the fade
    /// block of ikPinRows). The ceiling rises with it and the rig's lift-off flags read it.
    std::vector<float>            m_jsHandUnload;
    /// Per bone: a hard live contact (a knee over its planted foot) that is still COMING DOWN — it
    /// is re-seated where it lands (dragIkTick).
    std::vector<char>             m_jsContactLanding;

    // G6. BALANCE (ikBalanceRow, armatureiksolverows.cpp)
    /// The balance requirement's RAMP (JointSolver::Problem::balanceSlack): how far outside
    /// the support polygon the centre of mass may still sit. Set to the current distance
    /// whenever the support changes (the drag's start, a foot lifted, a contact planted) and
    /// taken back a centimetre a tick, so the body shifts over its support instead of jumping.
    float                         m_jsBalanceSlack = 0.0f;
    float                         m_jsHullKey = -1.0f;    ///< The support polygon it was set for.
    std::vector<glm::vec2>        m_jsLastSupport;        ///< The solve's support polygon, last tick (whole).
    std::vector<glm::vec2>        m_jsGrowFrom;           ///< The polygon a grown support is growing out of,
    float                         m_jsGrown = 0.0f;       ///< ... and how far it has grown, metres.
    float                         m_jsBalanceBase = -1.0f; ///< The drag-start imbalance: never asked back.

    // G7. THE POST-STEPS (armatureikhang.cpp, armatureikhangrelax.cpp, armatureikhead.cpp; the
    //     map of them is armatureikpost.cpp)
    /// The arms that hang this drag (findHangArms: found at the drag's first tick — by a landing
    /// bounce as it begins, its scoped drag running no post-step — and again for an arm whose hand
    /// lands mid-drag), and whether that first search has run.
    std::vector<HangArm>          m_jsHangArms;
    bool                          m_jsHangArmsFound = false;
    /// Per bone: where a POST-STEP (the arms' hang, the head's righting) last left it, and whether
    /// one has turned it this drag. When such a bone becomes one of the SOLVE's unknowns — a hanging
    /// hand comes down on the floor and is a contact, the body is lifted and every segment is the
    /// solve's — its posture reference is THIS, not the drag-start value the post-step turned it
    /// away from (ikPostureDofs).
    std::vector<glm::vec3>        m_jsPostStepEuler;
    std::vector<char>             m_jsPostStepTurned;
    /// THE HEAD STAYS UP (rightIdleHead): the neck's bones, parent first, ending in the head; the
    /// bone they hang from (the chest); and the righting the drag FOUND there, in the chest's frame
    /// — what is left of the head's pose without it is the user's, over and above the righting.
    std::vector<int>              m_jsHeadChain;
    /// ... and the bones of it the righting HAS, this tick: those the solve does not (under a head
    /// drag the solve bends the neck and the righting has the head bone alone). Balance is blind
    /// to these, and to these only.
    std::vector<int>              m_jsHeadFree;
    std::vector<char>             m_jsNeckLift;           ///< Per bone: the neck chain the solve has for THE FACE LIFT this tick (the righting leaves those)
    int                           m_jsHeadBase = -1;
    glm::mat3                     m_jsHeadIntrinsic{1.0f}; ///< The drag-start righting, in the chest's frame (see rightIdleHead).
    float                         m_jsHeadIntrinsicHang = 0.0f; ///< How far the righting was faded at the press (0-1): that share of the intrinsic relaxes with the rise.
    bool                          m_jsHeadFound = false;

    // --- H. PER-TICK BUFFERS: kept across ticks for their capacity (each assigned before it is read) -
    std::vector<glm::mat3>        m_jsRotationsBuf;   ///< syncRigRotations: every bone's world rotation
    std::vector<glm::vec3>        m_jsPositionsBuf;   ///< dragIkTick: every joint's position
    std::vector<glm::vec3>        m_jsClampPositionsBuf;   ///< dragIkTo, updateGroupTargets: every joint's position, for the target's clamp out of the volumes
    std::vector<glm::vec3>        m_jsBalancePositionsBuf; ///< dragIkTick: balancePositions' output, for the step policy
    mutable std::vector<char>      m_jsBalancePutBackBuf;  ///< balancePositions: per bone, put back at the rotation the drag found it with
    mutable std::vector<glm::mat4> m_jsBalanceRideBuf;     ///< balancePositions: the global a bone RIDES at, below one put back ...
    mutable std::vector<char>      m_jsBalanceRidesBuf;    ///< ... and whether it does
    std::vector<char>             m_jsHeldBeforeBuf;  ///< dragIkTick: per hang arm, held before the contacts updated
    std::vector<char>             m_jsDeferredBuf;    ///< dragIkTick: per node, its lift-off deferred (IkRig::setLiftOffDeferred)
    std::vector<char>             m_jsHangHeld;       ///< hangIdleArms: per hang arm, hangArmHeld() cached through the parts ...
    bool                          m_jsHangHeldCached = false; ///< ... while this is set (the inputs do not change meanwhile)
    std::vector<glm::vec3>        m_jsHeadNudgeBuf;   ///< rightIdleHead: the head chain's Euler with one channel nudged (its Jacobian by differences)
    mutable std::vector<char>     m_fkInSubBuf;       ///< fkVolumeDepth: the rotated bone's subtree mask
    mutable std::vector<glm::vec3> m_fkPosBuf;        ///< ... and, for the skin shell's reading, every joint's position
    mutable std::vector<glm::mat3> m_fkRotBuf;        ///< ... and every bone's world rotation

    // --- I. THE SPECIAL DRAGS AND THE LANDINGS: each set by its own begin, and ended by endIkDrag
    //        (the digit drag, the figure move) or by its own end (the landing bounce, the hang feet) ---
    /// The digit drag in flight: the grabbed bone and the grabbed point in its frame (the joint
    /// itself without a grab point), and the bones whose channels answer the cursor — the digit's,
    /// parents first: the grabbed bone (when the point is off its joint: its own channels turn it)
    /// and the digit's bones above it, up to where the digit joins the hand or the foot.
    bool                          m_digitDrag = false;
    int                           m_digitBone = -1;
    glm::vec3                     m_digitLocal{0.0f};
    std::vector<int>              m_digitChain;
    /// The move in flight: the grabbed bone and the grabbed point in its frame; the user pins it
    /// holds (the joint, its place and rotation at the press, model space) and the bones whose
    /// channels give for them; whether a pin on the trunk holds the whole figure where she is;
    /// and, per joint that rides the body, the height it may come down to (its floor clearance —
    /// or where it stood at the press, when that was lower: a pose's own penetration is not pushed
    /// out by a move) — 1e9 for a joint of a pinned limb, which goes where its pin holds it.
    bool                          m_figureMove = false;
    int                           m_moveBone = -1;
    glm::vec3                     m_moveLocal{0.0f};
    std::vector<HeldPin>          m_movePins;
    std::vector<int>              m_moveLimbs;
    bool                          m_moveHeld = false;
    std::vector<float>            m_moveFloor;
    LandingBounce                 m_landing;        ///< THE LANDING BOUNCE in flight (armaturelanding.cpp; inactive: none)
    std::vector<HangFoot>         m_hangFeet;       ///< THE HANGING FEET's landing in flight (armaturehangfeet.cpp; empty: none)

    // --- J. THE SOFT BODY: set up with the rig and the body mesh (setupBreasts, setupBreastFields,
    //        setupButtocks, setupThighs, setupFoldContacts) — setBodyMesh drops the set-up with the
    //        rig; the springs' state lives from the first tickSoftBody / kickSoftBody of a sequence
    //        to settleSoftBody (the folds have none: a rung's weight is a function of the pose) -------
    std::vector<Breast> m_breasts;                   ///< One per side (the pectoral that carries the breast, or a boneless breast's field), or none.
    // THE DENT (armaturebreastdent.cpp): each finger's capsule in its bone's frame (fitted to its
    // skin probes on first use), and what the Model last read of each breast's drawn skin.
    struct DentFinger {
        int       bone = -1;
        int       limb = -1;
        glm::vec3 a{0.0f}, b{0.0f};
        float     radius = 0.0f;
    };
    mutable std::vector<DentFinger> m_dentFingers;
    mutable bool                    m_dentFingersFitted = false;
    float                           m_dentGap[2] = {1.0e9f, 1.0e9f};
    float                           m_dentDepth[2] = {0.0f, 0.0f};
    float                           m_dentThrough[2] = {0.0f, 0.0f};
    bool                            m_breastDentDrawn = false; ///< setBreastDentDrawn.
    bool                m_breastsReady = false;      ///< setupBreasts ran (with the rig and the body mesh).
    /// What updateBreastGive last handed the rig: it returns at once while none of it has changed
    /// (every Soft Body dial step calls it, the thighs' and the folds' too, and a give is a copy of
    /// each breast field bone's skin field, every node read up to nineteen times). Cleared wherever
    /// the breasts or the rig are set up again.
    struct BreastGiveKey {
        bool        set = false, on = false;
        float       strength = 0.0f, squish = 0.0f;
        const void* rig = nullptr;
        const void* skin = nullptr;
        std::size_t breasts = 0;
        bool        operator==(const BreastGiveKey& o) const {
            return set == o.set && on == o.on && strength == o.strength && squish == o.squish && rig == o.rig && skin == o.skin && breasts == o.breasts;
        }
    };
    BreastGiveKey       m_breastGiveKey;
    bool                m_breastDynamic = false;     ///< The spring's state is in use (between ticks); else the resting swing applies.
    std::vector<glm::vec3> m_breastPoseSeen;         ///< Every joint's place at the last breast tick: whether the pose stands still (tickBreasts, kBreastStillPose).
    bool                m_softBodyTailOutside = false; ///< setSoftBodyTailOutside: the window ticks the soft body's tail, not the drag.
    BreastField                m_breastFields[2];           ///< Left, right.
    bool                       m_breastFieldsReady = false; ///< setupBreastFields ran (with the rig and the body mesh).
    std::vector<unsigned char> m_breastFieldSkin;           ///< Per bone: 1 where its skin may carry a breast's field (the spine links and their riders, the collars, the neck).
    std::vector<Buttock>       m_buttocks;              ///< The two cheeks, or none.
    std::vector<unsigned char> m_buttockAllowed;        ///< Per bone: 0 no field on its skin, 1 either cheek (the hips, the pelvis bone), 2 the left (its thigh), 3 the right.
    bool                       m_buttocksReady = false; ///< setupButtocks found both cheeks (with the rig and the body mesh); false, it is tried again at the next setupSoftBodyFields.
    bool                       m_buttockDynamic = false;
    int                        m_buttockRoot = -1;      ///< The hips joint: the field's frame and the acceleration read.
    float                      m_buttockRadius = 0.13f; ///< The field's reach about an apex (m, figure-scaled).
    float                      m_buttockFront = 0.0f;   ///< The field reaches no further forward than this depth (bind z) ...
    float                      m_buttockFrontFade = 0.02f; ///< ... fading out over this much behind it (m, figure-scaled).
    std::vector<Thigh>         m_thighs;                ///< The two thighs (left, right), or none.
    std::vector<unsigned char> m_thighSkin;             ///< Per bone: 0 no thigh's skin, 1 the left thigh's (the bone and its twist helpers), 2 the right's.
    bool                       m_thighsReady = false;   ///< setupThighs ran (with the rig) — whether or not it found two thighs: m_thighs says.
    bool                       m_thighDynamic = false;  ///< The springs' state is in use (between ticks).
    std::vector<FoldJoint>     m_folds;              ///< The limb folds (FOLD CONTACT): the knees and the elbows the roles name.
    bool                       m_foldsReady = false; ///< setupFoldContacts ran (with the rig).

    // --- K. THE HAIR (armaturehair.cpp): the guides from setHair (at import); the chains' state
    //        from the first tick of a sequence on (a teleport settles them again) -------------
    hair::Sim m_hair;                       ///< The guide chains and their joints' transforms (relative to the head).
    int       m_hairHead = -1;              ///< The bone the hair hangs from (the rig's head).
    glm::mat4 m_hairDrawnHead{1.0f};        ///< The head as the last frame drew the hair (noteHairDrawn) ...
    bool      m_hairDrawnSinceStep = false; ///< ... and whether one was drawn since the hair's last step.
    bool      m_hairDynamic = false;        ///< A tick sequence of the hair runs (between ticks).
    int       m_hairRiders = 0;             ///< hair::Build::riders (the report: setHairReport).
    int       m_hairSolidRiders = 0;        ///< hair::Build::solidRiders.
    int       m_hairStrayVertices = 0;      ///< hair::Build::strayVertices.
    bool      m_hairAtRest = false;         ///< The hair lies where it CAME TO REST: settled, or its last sequence ended still (not stopped in mid-swing, nor as modelled).
    bool      m_hairKeptAtJump = false;     ///< hairKeptAtLastJump.
    bool      m_hairSettingOn = false;      ///< The hair's switch, Style Hold and Weight as the hair was last put at rest under
    float     m_hairSettingHold = -1.0f;    ///< them (reposeHair) or woken to move to the rest they give it (applySoftBodySettings: a
    float     m_hairSettingWeight = -1.0f;  ///< dial of another part moves nothing of the hair's, nor does the Sway: where it rests).
    /// One field the hair keeps out of: its bone as the last step left it and as the pose has it
    /// now (refreshed a step), and as it stands at the substep in hand (between the two).
    struct HairField {
        int       bone = -1;
        bool      head = false;
        glm::quat turnWas{1.0f, 0.0f, 0.0f, 0.0f}, turnNow{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 atWas{0.0f}, atNow{0.0f};
        glm::vec3 centreLocal{0.0f};
        float     radius = 0.0f;
        glm::mat3 turn{1.0f};   ///< At the substep in hand.
        glm::vec3 at{0.0f};
        glm::vec3 centre{0.0f};
        glm::mat3 turnPrev{1.0f}; ///< ... and at the substep before it (what a node's friction follows).
        glm::vec3 atPrev{0.0f};
    };
    std::vector<int>       m_hairFieldBones; ///< The bones whose skin has a field (setHair) ...
    std::vector<char>      m_hairFieldHead;  ///< ... and which of them are the head's.
    std::vector<HairField> m_hairFields;     ///< Posed, for the step in hand.
    float                  m_hairFieldPhase = -1.0f; ///< The substep m_hairFields stand at (placeHairFields; -1: not yet put there) ...
    float                  m_hairFieldPhasePrev = -1.0f; ///< ... and the one before it.
    std::vector<std::vector<float>> m_hairRestHead, m_hairRestBody; ///< Per guide, per node: its rest distance to the head's skin, the body's (m).
    std::vector<glm::vec3> m_hairFloorFlesh; ///< The hair that rides the head (bind space): the head's flesh for the floor (setHairFloorFlesh).
    /// The hair's step / settle and their helpers (armaturehair.cpp).
    /// The head's skin transform as the pose has it — what the hair hangs from, and rides between
    /// steps (the identity where the hair has no head).
    glm::mat4 hairHeadSkin() const;
    /// The world's down in the model's frame, unit.
    glm::vec3 hairGravity() const;
    /// Each skin field the hair keeps out of (m_hairFields), as the pose has it now and — with
    /// @p fromLastStep — as the last step left it (the substeps put it between: placeHairFields);
    /// else as it stands now at both ends.
    void      refreshHairFields(bool fromLastStep);
    /// m_hairFields put where they stand @p phase of the way through the tick, and @p phasePrev (the
    /// substep before: what a node's friction follows) — only when either changed since the last call.
    void      placeHairFields(float phasePrev, float phase);
    /// THE HAIR'S COLLISION (what hair::Collide says): node @p p kept off the floor by its margin and
    /// its cards' reach @p floorReach, then out of the skin fields by @p marginHead / @p marginBody,
    /// never pushed back under the floor's line; in @p carried how far the surfaces that pushed it
    /// moved at its place since @p phasePrev. Returns what pushed it (hair::kPushedBySkin / Floor).
    int       collideHair(glm::vec3& p, float marginHead, float marginBody, float floorReach, float phasePrev, float phase, glm::vec3& carried);
    hair::Collide hairCollide(); ///< collideHair, as the hair's step and settle are handed it.
    /// How far @p p (the model's frame) stands from her NEAREST skin as the pose has it (m, capped
    /// at @p most; negative inside it): over the hair's fields at the tick's end. What a lock's
    /// lean is kept by (HAIR FALLS STRAIGHT DOWN: hair::Sim::support).
    float         hairSkinNear(const glm::vec3& p, float most) const;
    hair::Skin    hairSkin() const; ///< hairSkinNear and its twin at bind, as the hair's step and settle are handed them.
    /// The hair's part of the soft body's tick (armaturesoftbody.cpp): the hair carried to where the
    /// last frame drew it, the fields refreshed, one Sim step of @p dt; @p moving set while it moves.
    void      tickHair(float dt, bool& moving);
    /// This armature's OWN hair at rest in the pose that came (reposeHair, for it and its
    /// followers): rigid with the head with the hair switched off, else settled under it; then its
    /// joints written.
    void      reposeOwnHair();
    /// Whether this armature's own hair LIES AT REST IN THE POSE AS IT STANDS: it came to rest
    /// where it lies (a settle, or a tick sequence that ended still — not one a pose's arrival cut
    /// short in mid-swing), under the settings it was last put at rest with, and neither the head
    /// nor the bone of any skin it keeps out of moved since its last step or settle. Such hair a
    /// pose that arrives leaves where it lies (reposeHair). False for hair still as modelled
    /// (setHair), and with POSESTUDIO_HAIR_REPOSE_ALWAYS set (the A/B: every arriving pose re-poses it).
    bool      hairRestsHere() const;
    // HER HAIR AND WHAT SHE WEARS, AS ONE (armaturehair.cpp): what the soft body's entry points
    // (armaturesoftbody.cpp) ask — each of this armature's own hair and of the hair of every
    // armature that follows it (a hair attached to her, a model of its own).
    bool      anyHairToTick() const;                ///< The hair's switch on, and a guide to move.
    void      tickAllHair(float dt, bool& moving);  ///< tickHair: hers, then theirs (their bones are hers as of her last pose change).
    void      stopAllHair();                        ///< A sequence ends: each stops where it lies (Sim::stop), and notes whether it had come to rest.
    bool      anyHairRunning() const;               ///< A tick sequence of one of them runs.
    bool      anyHairMoving() const;                ///< ... and one of them still moves.
    bool      applyAllHairSettings();               ///< applyHairSettings: hers, then theirs. True when one was woken.
    /// The hair's switch, Style Hold and Weight as they now stand, applied to this armature's own
    /// hair (applySoftBodySettings, for a figure and every armature following her): re-posed at a
    /// switch, woken where it lies at a dial. True when it was woken (the soft tail ticks it on).
    bool      applyHairSettings();
    /// A dial of the hair's turned (applySoftBodySettings): the hair woken where it lies, to move
    /// into the rest the dial gives it at the soft tail's ticks. False with no hair to wake.
    bool      wakeHair();
    /// The hair's joints, after the bones', into the skinning dual quaternions: the head's skin
    /// transform times each joint's transform relative to the head as the last step left it.
    void      writeHairJoints();

    // --- L. THE FOLLOW LINK (follow, armature.cpp): set when an attached object's armature is linked
    //        to its figure's; cleared when either is destroyed — never carried by a move or a copy -
    /// Whom this armature follows (and how many of its bones are hers), and who follows it. A
    /// moved or copied armature carries no link (the pointers name the objects that were linked);
    /// one assigned afresh — build()'s `*this = Armature()` — keeps its own.
    struct FollowLinks {
        Armature*              parent = nullptr;
        std::size_t            shared = 0;
        std::vector<Armature*> followers;
        FollowLinks() = default;
        FollowLinks(const FollowLinks&) noexcept {}
        FollowLinks& operator=(const FollowLinks&) noexcept { return *this; }
    };
    FollowLinks m_follow;
    /// computeSkinMatrices for a follower: her shared bones' transforms, skinning and places copied,
    /// the bones after them posed from those, its hair's joints written.
    void followParentPose();
};

} // namespace pose

#endif // ARMATURE_H
