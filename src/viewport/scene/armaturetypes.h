// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturetypes.h
 * @brief The Armature's small types that stand on their own: the two enums its callers pass and
 *        read without needing the class (namespace pose: IkScope, BoneClass — the Scene's header
 *        includes this file for them, not armature.h), and its nested STATE TYPES (namespace
 *        pose::armaturestate): a runtime bone, an arm that hangs and its turn of one tick, the
 *        landing bounce in flight, a hanging foot being landed, a pin the figure move holds.
 *        Plain data; the class names the state types as its own (`using`, in armature.h), so the
 *        Armature's code reads Bone, HangArm ... as it always did. The soft body's state types
 *        are in armaturesoftbody.h. Qt-free (std + GLM).
 */

#ifndef ARMATURE_TYPES_H
#define ARMATURE_TYPES_H

#include <glm/glm.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace pose {

/// WHAT an IK drag may move (Armature::beginIkDrag). Body: the whole figure — the plain drag, with
/// the feet planted, balance, steps and every policy of the FBIK section. Chain: the grabbed CHAIN
/// alone — Ctrl+drag (2026-09-26): the bones from the grabbed joint up to, not including, where its
/// limb joins the body (IkRig::limbJunction, the mass-based one: an arm to the chest with its
/// collar, a leg to the pelvis, the head and neck to the chest, a spine joint's chain down to the
/// pelvis, a collar by itself) plus what hangs below the grab (a planted foot under a dragged knee),
/// and nothing else: no root translation or rotation, no balance, no step, no lift-off, no arm hang
/// or head righting. A pelvis grab moves the pelvis and only what keeps the planted contacts planted
/// (the legs; a planted hand's arm). The limits, the floor and the body volumes hold as ever.
///
/// Figure (2026-09-28): THE FIGURE, MOVED AS SHE IS POSED — the whole body follows the cursor as one
/// rigid piece (the solve root's pose translation), lifted off the floor or carried across it: no
/// floor contact is planted, nothing balances or steps, and no joint turns. USER PINS HOLD: a
/// pinned limb's chain gives to keep its joint where it is pinned (and when it runs out, the body
/// stops); a pin on the trunk holds the figure where she is. The floor itself still stops her on
/// the way down. See armatureikfigure.cpp.
///
/// Part: what the app's Ctrl+drag ASKS for — resolved at the press by what was grabbed: Figure for
/// a grab of the HIPS (the solve root, which a grab of the pelvis girdle is promoted to; from
/// 2026-09-28 to 2026-10-28 the abdomen and the chest too — Armature::isBodyGrab, which the figure
/// move's "a pin on the trunk holds her" still reads), Chain for anything else (a limb, the head
/// and neck, and a spine joint: the trunk alone, down to the pelvis), and a digit's own drag for a
/// finger or a toe.
enum class IkScope { Body, Chain, Figure, Part };

/// WHAT a bone is to the posing UI (2026-09-28; Armature::boneClass). Body: a joint of the body —
/// selectable, dragged by the whole-body or the scoped solve. Face: a bone of the FACE RIG — every
/// bone below the head (the jaw, the lips, the brows, the eyes, the ears, the tongue): they are for
/// expressions, none of the IK's business, and not selectable — a click on the face selects the
/// HEAD (Armature::posingBone). Digit: a joint of a finger or a toe — dragged, it moves its own
/// digit alone, up to where the digit joins the hand or the foot (the DIGIT DRAG, armatureikdigit.cpp).
/// Carpal (2026-10-28): a bone below a wrist or an ankle that is neither the limb end nor a digit —
/// the carpals, a hand's prop anchor, the mid-foot, the ball, the heel: the hand's or the foot's
/// own flesh, not a joint to pose — a click on one selects the HAND or the FOOT (posingBone), as a
/// click on the face selects the head, and it lights with the selected hand or foot.
enum class BoneClass { Body, Face, Digit, Carpal };

/// ONE PIN POINT OF THE SCENE (2026-12-03): end @p end (0 or 1) of joined pin @p pin of model
/// @p model — what the cursor is on when it is on a joined pin's marker, what a marker's drag
/// moves (Scene::pickPinPoint / movePinPointTo), and which marker the overlay draws lit.
struct PinPointRef {
    int model = -1;
    int pin = -1;
    int end = 0;
    bool valid() const { return model >= 0 && pin >= 0; }
    bool operator==(const PinPointRef& o) const { return model == o.model && pin == o.pin && end == o.end; }
    bool operator!=(const PinPointRef& o) const { return !(*this == o); }
};

} // namespace pose

namespace pose::armaturestate {
// One runtime skeleton joint. localBind is its rest transform relative to its parent;
// poseLocal folds in the current animated rotation (== localBind at bind pose).
// `orient`/`invOrient` frame that rotation in the joint's true orientation so bends are
// anatomically correct.
struct Bone {
    int         parent = -1;
    glm::mat4   inverseBind{1.0f};
    glm::mat4   localBind{1.0f};
    glm::mat4   poseLocal{1.0f};
    glm::mat4   orient{1.0f};
    glm::mat4   invOrient{1.0f};
    glm::vec3   orientationDeg{0.0f}; ///< The authored orientation (dump round-trip).
    std::string rotationOrder = "XYZ"; ///< REVERSED from the format's (see build): eulerMatrix composes leftmost outermost.
    // Per-axis pose-rotation limits (degrees) enforced by clampBoneEuler(); only axes flagged
    // in rotLimited are constrained (the figure's anatomical range of motion).
    glm::vec3   rotMin{0.0f};
    glm::vec3   rotMax{0.0f};
    glm::bvec3  rotLimited{false, false, false};
    int         drivenBy = -1;        ///< See ArmatureBone::drivenBy.
    glm::vec3   driveFactor{0.0f};
    std::string roleHint;             ///< See ArmatureBone::roleHint (carried to the rig, written to the dump).
};

/// WHERE one end of a joined pin is attached — its PIN POINT: a point rigid with @p bone, at
/// @p offset from the bone's joint in the bone's frame (inverse(poseGlobal) * the point, the grab
/// point's convention). A pin is made with each point AT its joint (the joint's own bone, no
/// offset) and the user moves it from there: up a forearm to where a cuff sits, onto a palm, a hip.
struct JoinedPinPoint {
    int       bone = -1;
    glm::vec3 offset{0.0f};
};

/// A JOINED PIN as the pose keeps it (armaturejoinedpins.cpp): the two JOINTS it was made on —
/// what "Pin Together" and the selection know it by, the lower bone index first — and each end's
/// PIN POINT, which is what the tie holds: the two points are kept the distance apart a drag finds
/// them at. Moving a point moves no joint; the tie between the two simply is as long as it is.
struct JoinedPin {
    int            a = -1;
    int            b = -1;
    JoinedPinPoint pointA; ///< end 0: starts at joint @p a
    JoinedPinPoint pointB; ///< end 1: starts at joint @p b
    int                   joint(int end) const { return end == 0 ? a : b; }
    const JoinedPinPoint& point(int end) const { return end == 0 ? pointA : pointB; }
    JoinedPinPoint&       point(int end) { return end == 0 ? pointA : pointB; }
    /// True while end @p end is where the pin was made: at its joint.
    bool atJoint(int end) const { return point(end).bone == joint(end) && point(end).offset == glm::vec3(0.0f); }
};

/// A JOINED PIN as a drag holds it: the two bones that CARRY its pin points (a joint's own bone
/// for a point that was never moved), each point's offset in its bone's frame, and the distance
/// (model space, metres) the two points stood apart when the drag began.
struct IkJoinedPin {
    int       a = -1;
    int       b = -1;
    glm::vec3 offsetA{0.0f};
    glm::vec3 offsetB{0.0f};
    float     distance = 0.0f;
};

/// An arm that hung at the press (hangIdleArms): its shoulder socket, its elbow, and the upper
/// arm's direction then (socket to elbow, model space, unit).
struct HangArm {
    int       socket = -1;
    int       elbow = -1;
    glm::vec3 direction{0.0f, -1.0f, 0.0f};
    /// Where it WANTS to point (world, at the heading the drag found): `direction` for an arm
    /// that hung at the press; straight down by her side for one that did not and is the
    /// hang's all the same (a seated figure's trunk drag: hangIdleArms).
    glm::vec3 wants{0.0f, -1.0f, 0.0f};
    /// How far inside a body volume the arm stood when the drag began (the hang's stop lets
    /// it settle a little deeper than that, never more: hangIdleArms).
    float depthAtPress = 0.0f;
    /// Its hand came down on the floor DURING this drag: the solve has the arm from then on,
    /// and balance stays blind to it (balancePositions).
    bool landed = false;
    /// Its hand's contact LIFTED during this drag (held, then not): the arm is the hang's, held off
    /// the floor by it. It keeps its floor rows in the solve; under THE PRONE its bones join the
    /// unknowns so those rows bend the ARM and not the body (ikTrunkPolicy's hangArmDof) — the
    /// heavy male's released arms rested along his body with the thumbs on the floor, and the
    /// thumbs' rows held his chest up (2026-10-29).
    bool released = false;
    /// Its hand was ON THE FLOOR when the drag began (a contact): once that contact is unloaded
    /// or lifted the wrist RELAXES toward neutral (hangIdleArms) — riding its posture reference,
    /// a hand lifted off all fours stayed bent back 80 degrees, flat, held out like a paw.
    bool handLandedAtPress = false;
    /// The elbow's fold channel and the way it flexes (+1 / -1), and the arm's hand (-1: none found).
    int   foldAxis = 0;
    float foldSign = 1.0f;
    int   hand = -1;
    /// THE STRIDE SWING (hangIdleArms): whether a two-footed stance could be read at the press.
    /// The swing itself is ABSOLUTE — the stance's split now, faded by the hips' drop — applied to
    /// the arm's BASE hang (`wants`), found at each press by undoing the swing the arm CARRIES
    /// (m_hangSwingDeg, remembered across drags): a turn the stop or a limit cut short does not
    /// corrupt the next drag's home.
    bool hasSwing = false;
    /// IDLE ELBOWS SOFTEN (hangIdleArms): the elbow is the hang's to bend -- at the bind at the
    /// press, or where the hang itself left it (m_hangElbowDeg). A posed elbow keeps its bend.
    bool elbowOurs = false;
};

/// One hanging arm's turn this tick (hangIdleArms' parts: found, stopped, applied in that order).
struct HangTurn {
    const HangArm* arm = nullptr;
    // (The next four are filled by hangTurnFor when it returns true; a turn it refused is never
    // read. Initialised all the same: a bare HangTurn must not carry garbage.)
    std::size_t    s = 0;
    glm::vec3      before{0.0f};
    glm::vec3      delta{0.0f};
    glm::vec3      wanted{0.0f};
    glm::vec3      out{0.0f}; // the arm's outward axis (levelled lateral, toward its side), or zero
    glm::vec3      unswung{0.0f}; // the wanted direction before THE STRIDE SWING's tilt (see m_hangSwingDeg)
    glm::vec3      fore{0.0f};    // the trunk's fore axis now, or zero
    float          swingAsked = 0.0f; // the swing the tilt asked (degrees, + forward)
    float          depthBefore = 0.0f;
    float          floorDepthBefore = 0.0f; // the arm's depth under the floor alone (negative = clear)
    float          fraction = 1.0f;
};

/// The bounce in flight: its depth and how long it lasts, where the hips stood when she landed
/// (world), the pose she landed in (what the bounce blends back to and ends in), and the
/// user's selection and grab point, which the bounce's pelvis drag borrows the selection from.
struct LandingBounce {
    bool                   active = false;
    float                  dip = 0.0f;
    float                  seconds = 0.0f;
    glm::vec3              hipStart{0.0f};
    std::vector<glm::vec3> euler;
    std::vector<glm::vec3> translation;
    int                    selected = -1;
    int                    grabBone = -1;
    glm::vec3              grabLocal{0.0f};
    /// THE ARMS' BOUNCE (2026-11-04): each hanging arm swings forward over the dip and back —
    /// its shoulder's forward channel (the Bend dial's) from the landing pose's value.
    struct ArmSwing {
        int   bone = -1;
        int   axis = 0;
        float sign = 1.0f;
        float base = 0.0f;
        int   elbowBone = -1; ///< The arm's elbow, bending with the forward swing (none where the arm has no fold dial).
        int   elbowAxis = 0;
        float elbowSign = 1.0f;
        float elbowBase = 0.0f;
    };
    std::vector<ArmSwing>  arms;
    float                  armSwingDeg = 0.0f; ///< The swing's amplitude, sized by the impact like the dip.
    float                  lastSeconds = 0.0f; ///< The previous tick's time (the soft body's dt).
    bool                   tail = false;       ///< The dip is over; the breasts still settle (the pose is home).
};

/// One foot of a landing in flight: its ankle; the bones the landing turns — the ankle first,
/// then the bones below it that the lift had turned, parents first — each one's rotation as
/// the landing found it and flat (the ankle's flat value is re-read under its shin whenever it
/// is posed); and every bone of the foot with its parent's slot (-1: the shin), for the floor.
struct HangFoot {
    int                    ankle = -1;
    std::vector<int>       bones;
    std::vector<glm::vec3> found;
    std::vector<glm::vec3> flat;
    std::vector<int>       subtree;
    std::vector<int>       parentSlot;
    std::vector<int>       boneSlot; ///< per subtree entry: its index in `bones`, or -1 (it keeps its pose)
};

/// A user pin the FIGURE MOVE holds (armatureikfigure.cpp): the joint, and its place and rotation
/// at the press (model space).
struct HeldPin {
    int       bone = -1;
    glm::vec3 place{0.0f};
    glm::mat3 rotation{1.0f};
};

} // namespace pose::armaturestate

#endif // ARMATURE_TYPES_H
