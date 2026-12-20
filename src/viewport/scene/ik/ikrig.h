// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file ikrig.h
 * @brief The full-body-IK RIG: everything about an IK drag that is POLICY rather than solving —
 *        what is planted and where its pin sits, which joint a grab really drives, when a foot
 *        steps, when the figure lifts off and lands, which joints come down onto the floor, the
 *        body's mass model and support polygon, and the self-collision volumes.
 *
 * Built once per figure from its bind skeleton (the body tree rooted at the PELVIS — rootNode(),
 * the first multi-child descendant of the anatomical root; real figures root at an origin-level
 * figure node whose chain of virtual ancestors is excluded from the rig wholesale: no graph
 * edge, no contact eligibility, no balance mass — the segment masses, the floor clearances, the
 * mesh-fitted body volumes).
 *
 * Per drag: beginDrag() detects which joints are planted on the ground (minus contacts within a
 * limb's length of the effector, by tree path — dragging a foot must lift the foot AND its whole
 * toe subtree), pins each limb's most proximal planted contact at its ground-healed height with
 * a reach LEASH, promotes a token-mass grab (a carpal, a mid-foot bone, a pectoral) to the limb's
 * real end joint, and builds the support polygon over all contacts. Each tick the Armature's
 * solve (scene/armatureiksolve.cpp, on scene/ik/jointsolver.h) reads pins(), activeNodes(), the
 * masses, the hull and the volumes, and the rig's per-tick policy runs around it:
 * updateIntent() (down / up intent, the live pins' bounds, the lift-off test) before the solve,
 * updateContacts() (live contacts, landings) and updateStepPolicy() (balance- and
 * anchor-driven foot re-planting) after it, all on the solved pose. Positions in/out are model
 * space. Qt-free (std + GLM).
 *
 * The implementation is split across seven translation units: ikrig.cpp (build),
 * ikrigstructure.cpp (the per-node structure queries and the tree metrics), ikrigvolumes.cpp (the
 * self-collision body volumes), ikrigdrag.cpp (beginDrag / plantContacts), ikrigpolicy.cpp (the
 * per-tick intents, the lift-off test, the step policy's entry), ikrigstepping.cpp (the stepper)
 * and ikrigcontacts.cpp (live contacts, landings, pin-set maintenance); their shared tuning
 * constants live in the private ikrig_constants.h.
 *
 * THE CLASS IS LAID OUT AS IT IS USED: one public block in life-cycle order — build and what the
 * built rig says of the skeleton; a drag's calls in the order they are made; what the current
 * drag holds; the skeleton's structure; the floor; the body volumes — and one private block: the
 * functions under a banner per translation unit that defines them, then the data, whose order
 * is the order the members were added in (the object's layout: a new member goes at the END of
 * the data, a new function under its file's banner).
 */

#ifndef IKRIG_H
#define IKRIG_H

#include "bodymesh.h"
#include "bodyvolume.h"
#include "rigroles.h"
#include "ikeffector.h"
#include "skeletongraph.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pose {

class SkinShell;
struct SkinField;

/// Bind-skeleton description of one bone, as the Armature hands it to IkRig::build().
struct IkRigBone {
    std::string name;
    std::string roleHint; ///< ArmatureBone::roleHint: the file's own word on the bone's role, taken as given.
    int         parent = -1;         ///< Anatomical parent index (-1 = skeleton root).
    glm::vec3   bindPos{0.0f};       ///< Bind joint position (model space).
    bool        helper = false;      ///< A twist helper that splits a rigid segment (Armature::isTwistBone): no joint a body rests on — never a contact of its own (see IkRig::helperNode).
};

/**
 * @class IkRig
 * @brief Per-figure FBIK policy state: build once, then per interactive gesture beginDrag ->
 *        (per tick: updateIntent, the Armature's solve, updateContacts, updateStepPolicy) ->
 *        (mouse-up) landPendingStep -> endDrag.
 */
class IkRig {
public:
    /// Joints under this WORLD height are ground contacts when a drag begins (figure-scaled;
    /// the Armature's contact rule at the press) and re-plant when a lifted figure lands.
    static constexpr float kContactHeight = 0.15f;
    /// A FOOT-CLASS joint sits under this height AT BIND (figure-scaled): the ankle's 8cm, the
    /// toes — on the floor because the figure stands on it. Any other joint under the contact
    /// height is there because of the POSE (a kneeling knee, a hand on the floor): plantContacts.
    static constexpr float kFootBindHeight = 0.20f;
    /// The FLESH RADIUS (figure-scaled): the joint-centred clearance every body joint had before the
    /// floor's were fitted to the mesh (fitFloorClearances: never less than this), the body volumes'
    /// default joint clearance, and the floor of a bone's reach along a direction.
    static constexpr float kFleshRadius = 0.015f;
    /// A LIMB's junction this far above the pelvis joint (figure-scaled) is an arm's or the head's:
    /// a leg hangs from the pelvis itself (limbHangsAboveHips).
    static constexpr float kArmJunctionHeight = 0.10f;
    /// TRUNK MASS: a subtree over this share of the body (5%) is part of the trunk — where a limb's
    /// junction is found (limbJunction: this much hanging off the path), what makes a drag a trunk
    /// gesture (effectorIsTrunk) and a joint near the root one of the pelvis girdle (isGirdleJoint).
    static constexpr float kTrunkMass = 0.05f;

    // =============================================================================================
    // 1. BUILD — once per figure (ikrig.cpp), and what the built rig says of the skeleton.
    // =============================================================================================
    /// Builds the body tree, the segment masses and the clearances from the bind skeleton. With
    /// a body mesh sample (bodymesh.h) the self-collision volumes are fitted to the mesh
    /// (buildBodyVolumes); without one they are sized from the skeleton.
    void build(const std::vector<IkRigBone>& bones, const std::vector<BodyMeshPoint>* mesh = nullptr);
    bool built() const { return !m_parents.empty(); }

    /// The figure's size relative to the adult reference the rig's world-space tuning constants
    /// were calibrated on (pelvis bind height / ~1m, clamped). Every GEOMETRIC threshold —
    /// contact release reach, ground-heal bands, step geometry, suspension strain — scales by
    /// it, so a 0.54-scale child crouches and walks instead of losing its pins to adult-sized
    /// thresholds.
    float sizeScale() const { return m_sizeScale; }

    /// The FBIK solve root (the "pelvis": first multi-child descendant of the anatomical root —
    /// real figures root at an origin-level FIGURE NODE with the hip as its lone child). The
    /// Armature absorbs the solved root displacement into THIS bone's pose translation.
    int rootNode() const { return m_pelvis; }
    /// Per bone: its anatomical parent (-1 at the root) — the Armature's own, as the rig was built.
    const std::vector<int>& parents() const { return m_parents; }
    /// Per bone segment masses (BalanceController::assignMasses; 0 outside the body).
    const std::vector<float>& masses() const { return m_masses; }
    /// THE RIG STANDARD'S ROLES of this skeleton (rigroles.h): what each bone is — the hips, the
    /// spine links, the collars, the limbs' joints and twist helpers, the hands' and feet's parts,
    /// the face — inferred from the bind skeleton's structure at build. Every rule of the rig that
    /// used to read a bone's NAME for its part (the body volumes' limb roots, the head and the neck,
    /// the helpers) reads this; a rig whose names match nothing conforms the same way.
    const RigRoles& roles() const { return m_roles; }
    /// The head joint and the first neck bone (the rig standard's roles, roles(); -1 on a rig
    /// without them). The Armature's head righting turns the chain between them.
    int headNode() const { return m_headNode; }
    int neckBase() const { return m_neckBase; }

    // =============================================================================================
    // 2. A DRAG'S LIFE CYCLE, in call order. Before beginDrag the Armature says what kind of drag it
    //    is (setScoped) and what the pose's low joints are (setIncidentalContacts, setHangingFeet);
    //    then per tick: setBoneRotations -> updateIntent -> [the Armature's solve] ->
    //    setRiseUnloadedContacts / setLiftOffDeferred -> updateContacts -> updateStepPolicy; at
    //    mouse-up landPendingStep, then endDrag.
    // =============================================================================================
    /// A SCOPED drag (Armature's IkScope::Chain — the app's Ctrl+drag): the rig reads no intent,
    /// tests no suspension and begins no step; the chain alone answers the cursor. Set by the
    /// Armature BEFORE beginDrag() — whose user-pin rule reads it: a pin below a scoped TRUNK
    /// drag holds, where a plain trunk drag leaves it out — and cleared by endDrag().
    void setScoped(bool scoped) { m_scoped = scoped; }
    /// Joints NOT to seed as contacts from the pose when the next drag is a seated figure's trunk
    /// drag (seedPoseContacts): the hands of arms that HUNG and came down on the floor by
    /// themselves in an earlier drag — no supports of hers, and props if they are held. Set by
    /// the Armature before beginDrag.
    void setIncidentalContacts(const std::vector<char>& nodes) { m_incidentalContact = nodes; }
    /// THE HANGING FEET (2026-11-12; Armature::findHangFeet): the bones of feet a lift left hanging
    /// — rolled onto their balls, pointed — on a figure let go of in the air. They are no contacts
    /// at a drag's start (plantContacts): their toes hang a hand lower than their soles would
    /// stand, and read by the toes a figure whose soles float 10cm up counted as STANDING on them — planted
    /// and healed onto the floor on the tips of her toes by her next drag of anything. She floats;
    /// the Armature brings the feet flat as the floor nears, and what lands is a flat foot. Set by
    /// the Armature before beginDrag (empty: none).
    void setHangingFeet(const std::vector<char>& nodes) { m_hangingFoot = nodes; }
    /// JOINED PINS (2026-12-03; Armature::captureJoinedPins): the joints the user has pinned TO EACH
    /// OTHER. They hold nothing in the world and are no pins of the rig's — but the solve must have
    /// both joints' limbs, whichever is pulled, so each counts as a pin does when the rig marks what
    /// a drag moves (rebuildActiveSet; a suspended body's active set). Set by the Armature before
    /// beginDrag (empty: none).
    void setJoinedNodes(const std::vector<int>& nodes) { m_joinedNodes = nodes; }

    /// Starts an interactive drag of @p effectorNode. @p positions = current model-space joint
    /// positions; @p contactNodes = joints currently planted on the ground (the Armature detects
    /// them by world height). @p groundOffsetY is the MODEL-space height of the world floor
    /// (the Armature's transform may translate the figure vertically — the Ground button does —
    /// and every bind-height ground reference here must shift with it, or pins heal to a floor
    /// that no longer matches the visible one). Picks the anchor root, pins, active subgraph,
    /// and support polygon. @p userPins (optional) are joints the USER pinned: each is held at
    /// its current position as a hard pin — never ground-healed, never released by the drag's
    /// lift reach, never moved by the balance stepper, and kept through suspension (an explicit
    /// pin is intent). A user pin ON the effector itself is ignored for that drag (dragging a pinned
    /// hand moves the pin); every other holds, whatever is dragged (addUserPins: since 2026-12-03
    /// also below a dragged trunk joint, and close below the dragged joint in its own limb).
    /// Returns false if the rig isn't built or the effector is invalid.
    /// @p secondaries (optional; THE GROUP, 2026-10-27): other joints dragged WITH the effector —
    /// promoted as it is, their limbs active, their own contacts lifted by the drag (liftedByDrag),
    /// a user pin on one of them sitting out as one on the effector does; the Armature holds each on
    /// its own target. The policy — intents, suspension, steps, the limb-specific drags — stays
    /// the effector's.
    bool beginDrag(int effectorNode, const std::vector<glm::vec3>& positions,
                   const std::vector<int>& contactNodes, float groundOffsetY = 0.0f,
                   const std::vector<int>* userPins = nullptr, const std::vector<int>* secondaries = nullptr);

    /// The bones' world rotations as the pose stands (every bind is translation-only, so these are
    /// the rotations away from the bind): re-reads each fitted joint's floor clearance along the
    /// world's DOWN in the bone's own frame. Called by the Armature before a drag begins and at
    /// the top of every tick; the clearances are constants of the tick.
    void setBoneRotations(const std::vector<glm::mat3>& worldRotations);
    /// The drag INTENT for this tick, read BEFORE the solve on the current pose (down: a pelvis
    /// drag below its start height, a taut limb pushed well below itself; up: a limb pulled
    /// above itself): the live pins' bounds (boundLivePins) and the step policy depend on it,
    /// and for a non-pelvis drag it also runs the LIFT-OFF test (updateSuspension).
    void updateIntent(const glm::vec3& target, const std::vector<glm::vec3>& positions);
    /// Per bone, this tick: a HAND contact whose hold the solve's RISE has faded out entirely because
    /// its arm has no length to give (Armature::m_jsContactRiseUnloaded). Such a contact is TAUT for
    /// the lift-off's purposes (updateContacts; IK_LIFT_TAUT_ONLY): the solve reads an arm's stretch
    /// as well as the junction's reach, the lift-off only the reach, and between the two a straight
    /// arm on a shrugged collar left its hand weightless on the floor and then in the air with its
    /// pin standing. Set by the Armature before each updateContacts().
    void setRiseUnloadedContacts(const std::vector<char>& nodes) { m_riseUnloaded = nodes; } // (assigned, not moved: the buffer keeps its capacity across ticks)
    /// Per node, this tick: a live contact whose LIFT-OFF the solve defers — a knee whose lying foot is
    /// still rolling back onto its toes (the flat kneel's unroll, Armature::dragIkTick). With the pin
    /// went the foot's soft hold in place: the foot slid 10cm and the thigh splayed to its box in one
    /// tick, 122mm at the knee, standing up from a kneel sat back on the heels (2026-10-28).
    void setLiftOffDeferred(const std::vector<char>& nodes) { m_liftOffDeferred = nodes; }
    bool liftOffDeferred(int node) const {
        return node >= 0 && static_cast<std::size_t>(node) < m_liftOffDeferred.size() && m_liftOffDeferred[static_cast<std::size_t>(node)] != 0;
    }
    /// LIVE CONTACT RE-DETECTION and LANDINGS — call once
    /// per drag tick with the solved model-space @p pose. A real-mass joint whose lowest riding
    /// part — itself or a token-mass descendant that rides it rigidly: the fingers under a hand,
    /// the face under the head, the toes under a foot — has come down to the floor becomes a
    /// contact PIN at that height: the hands in a deep crouch, a knee coming down. Its limb
    /// chain goes active, the support polygon grows around it, and the body can lean on it.
    /// Unlike the drag-start contacts a live one is a UNILATERAL support: no reach leash
    /// (standing back up must be able to lift a hand off the floor), never stepped, sliding
    /// along the floor when the body drags it, and RELEASED again once the body lifts it off
    /// its spot — after which the joint must clear the floor by a margin before it can
    /// re-plant. A suspended figure whose foot comes back down to the floor LANDS (every
    /// contact re-planted; takeLanded()). Returns true when the pin set changed.
    bool updateContacts(const std::vector<glm::vec3>& pose);
    /// The STEPPING policy for this tick on the solved pose @p positions: an in-flight step
    /// advances (its pin target swings), a new one triggers from the balance effort (the centre
    /// of mass the solve could not keep over the support) or, for a pelvis drag and a trunk
    /// drag whose target the lean cannot serve, from a foot far from its stance spot under
    /// where the user is taking the body. (There is no pin-strain trigger: the solve holds its
    /// pins exactly, so a foot is never dragged off its plant.)
    /// @p bodyAnchor (model xz), when given, is where a TRUNK drag's solve is taking the hips
    /// (Armature's trunk follow): the steps' anchor, as the target is a pelvis drag's.
    void updateStepPolicy(const glm::vec3& target, const std::vector<glm::vec3>& positions,
                          const glm::vec2* bodyAnchor = nullptr);
    /// True once, after a suspended (lifted) figure has been LOWERED back onto its feet and
    /// re-planted (see updateContacts): the Armature re-arms its flat-sole hold at the REST
    /// orientation, so the feet that dangled pitched roll flat onto the floor. Cleared by the
    /// call.
    bool takeLanded() {
        const bool landed = m_justLanded;
        m_justLanded = false;
        return landed;
    }

    /// A step still in flight when the button comes up lands in TARGET terms (the pin goes to
    /// its spot; the Armature then brings the foot down onto it at the pin-easing pace).
    void landPendingStep(const std::vector<glm::vec3>& positions);

    void endDrag() {
        m_effector = -1;
        m_secondaries.clear();
        m_secAncestor.clear();
        m_secAncestorLen.clear();
        m_imbalanceTicks = 0; // a mid-confirm step trigger dies with the drag
        m_stepPin = -1;       // steppingPin() stays callable after the drag: no stale index
        m_suspended = false;
        m_scoped = false;
    }
    bool dragActive() const { return m_effector >= 0; }

    // =============================================================================================
    // 3. THE CURRENT DRAG: what is dragged, what is held, and what the solve may move.
    // =============================================================================================
    /// The node the current drag actually solves for. Usually the grabbed joint passed to
    /// beginDrag(), but a token-mass grab (a carpal, a mid-foot bone, a pectoral: a finger, a toe
    /// or a face bone never reaches the rig — Armature::boneClass) is PROMOTED to the limb's first
    /// real-mass joint (the hand, the foot, the chest), a collar or the neck's base under a scoped
    /// drag to the spine joint it hangs from, and a joint of the pelvis girdle to the solve root
    /// (girdleGrab()). The Armature offsets its drag targets by the grab offset when these differ.
    int dragEffector() const { return m_effector; }
    /// THE GROUP's other dragged joints (beginDrag's secondaries, promoted as the effector is):
    /// empty for a single joint's drag.
    const std::vector<int>& secondaryEffectors() const { return m_secondaries; }
    /// True for the effector or any secondary.
    bool isEffector(int node) const;
    /// True when the grab was a joint of the pelvis girdle (the pelvis bone, the first two spine
    /// bones, a thigh socket) PROMOTED to the solve root: a pelvis drag that keeps the grabbed
    /// joint — not the root — on the cursor (Armature::dragIkTo measures the offset per tick).
    bool girdleGrab() const { return m_girdleGrab; }
    /// True when the current drag's effector carries real body mass below it (its subtree over
    /// kTrunkMass, ~5% of the body: the hip, the spine, the chest, the head; a thigh — and a shin,
    /// whose subtree with the foot is over it too) — a TRUNK gesture that moves the body, as
    /// opposed to a LIMB gesture placing a hand or a foot. The rig's intents, its user-pin rule
    /// under a scoped drag, the seated trunk drag and the step anchor branch on it, and so do the
    /// Armature's drag and solve (the trunk follow, the bow, the rise, the settle's hold).
    bool effectorIsTrunk() const {
        return m_effector >= 0 && static_cast<std::size_t>(m_effector) < m_subtreeMass.size() &&
               m_subtreeMass[static_cast<std::size_t>(m_effector)] > kTrunkMass;
    }
    /// The drag's effector is the hips or a trunk-role joint (the pelvis bone, a spine link, the
    /// neck, the head): its lift-off needs kSuspendStrainTrunk and taut legs (updateSuspension).
    bool trunkEffector() const { return trunkJoint(m_effector); }
    /// @p node is the hips or a trunk-role joint, as above.
    bool trunkJoint(int node) const;

    /// Which nodes the current drag's solve moves (paths between effector, pins, pelvis, and the
    /// anchor root); everything else keeps its local pose and rides along.
    const std::vector<char>& activeNodes() const { return m_active; }

    /// The current drag's pins (planted contacts, user pins, live contacts, the airborne root
    /// fallback): the Armature's solve holds each as rows, approaching a target the rig MOVES
    /// (ground healing, a step's swing, a slide, a landing) at a capped pace.
    const std::vector<IkEffector>& pins() const { return m_pins; }
    /// True if pin @p index (into pins()) is a USER pin rather than a ground contact.
    bool pinIsUser(std::size_t index) const {
        return index < m_pinUser.size() && m_pinUser[index] != 0;
    }
    /// True if pin @p index (into pins()) is a LIVE contact (see updateContacts).
    bool pinIsLive(std::size_t index) const {
        return index < m_pinLive.size() && m_pinLive[index] != 0;
    }
    /// A live contact that has LIFTED and is kept only as a SHADOW of a support (updateContacts:
    /// its footprint follows the joint while the body still leans on it). It holds NOTHING — the
    /// solve fades its rows out whatever the rise says, and the idle-arm hang has its arm.
    bool pinIsShadow(std::size_t pin) const;
    /// True if pin @p index hangs BELOW the dragged joint on its own limb (a knee dragged over its
    /// planted foot, an elbow over its hand; never under a trunk drag, which has the limbs below
    /// it). Such a foot is the user's: it is never stepped, and Armature::solveIk lets it go when
    /// the knee is pulled UP; such a hand on the floor is held in full.
    bool pinUnderEffector(std::size_t index) const;
    /// pinUnderEffector for the effector OR any secondary — the stepper's test: such a foot is
    /// the user's (the limb-specific drags keep reading the effector's own).
    bool pinUnderAnyEffector(std::size_t index) const;
    /// pinUnderEffector with @p joint in the effector's place: pin @p index hangs below @p joint on
    /// its own limb (a secondary knee's planted foot: Armature::updateGroupTargets).
    bool pinUnderJoint(std::size_t index, int joint) const {
        return index < m_pins.size() && belowInItsLimb(m_pins[index].node, joint);
    }
    /// THE SEAT: the index of a USER pin on the pelvis girdle in this drag, or -1. A pinned pelvis
    /// is a body that something else holds up — a chair, a stool, a ledge the app knows nothing
    /// of: it keeps no balance over its feet and takes no step (see Armature::solveIk).
    int seatPin() const { return m_seatPin; }
    /// Moves live contact @p pin's place on the floor to (x, z) — a knee still COMING DOWN is
    /// planted where it lands, not where it hovered when the rig first saw it (Armature::dragIkTick).
    void reseatLivePin(std::size_t pin, float x, float z);
    /// Moves ANY contact pin's target in the floor's plane (a user pin never) and rebuilds the
    /// support polygon: a foot rolled back to standing off a flat kneel stands a foot's length
    /// behind where its ankle lay, and the rig's pin — the balance polygon, the steps — must stand
    /// with it (see A KNEELING FOOT LIES FLAT).
    void reseatPin(std::size_t pin, float x, float z);

    // --- Live contacts: what rests on the floor, and how loaded it is.
    /// True while the pelvis RESTS ON THE FLOOR: a live contact on a joint of the pelvis girdle (a
    /// sit on the floor, made by a drag or found in the pose). She cannot fall from there — what
    /// balance guards against — so the solve's balance row stands down, as under a pinned seat.
    bool floorSeat() const { return floorSeatNode() >= 0; }
    /// ... and the joint she sits on: the node of that contact, or -1.
    int floorSeatNode() const {
        for (std::size_t p = 0; p < m_pins.size(); ++p) {
            if (pinIsLive(p) && isGirdleJoint(m_pins[p].node)) {
                return m_pins[p].node;
            }
        }
        return -1;
    }
    /// True while she is ON HER KNEES: a live floor contact on a joint of a leg ABOVE its foot (a
    /// knee, a shin: not foot-class itself, a foot-class joint below it). Read at a drag's start it
    /// says the drag BEGAN kneeling, which is as good a base to fold the trunk over as standing is.
    bool onKnees() const;
    /// The height the HIPS sit at over planted knees with the thighs upright — the solve root's
    /// bind height over the highest such knee's, from that knee's contact height: the kneeling
    /// figure's seat (the rise of a kneel-start trunk drag is measured about it). Negative when
    /// onKnees() is false. (A height only: the seat as a POINT over the knees' mean was the
    /// rejected "hips over the knees" home — Armature::dragIkTick records the trial — and its
    /// accessor went in the refactoring round of 2026-12-01.)
    float kneelSeatHeight() const;
    /// @p node rests ON THE FLOOR in @p positions: its lowest riding part within the seed band of its
    /// clearance — what seedPoseContacts plants at a press, read off the pose whether or not it has.
    bool restsOnFloor(int node, const std::vector<glm::vec3>& positions) const;
    /// A live contact's limb: its chain's rest span from the joint up to its junction (0 if unknown).
    float liveSpan(std::size_t pin) const { return pin < m_liveSpan.size() ? m_liveSpan[pin] : 0.0f; }
    /// How far live contact @p pin's joint has RISEN off the floor, in @p positions: over the
    /// height it was planted at — or, for a joint whose clearance is fitted to its skin, over
    /// where its flesh rests AS THE BONE IS TURNED NOW (a pelvis rolled back from a sit goes over
    /// the buttocks, its joint 3.5cm higher on the way, resting all the while).
    float liveContactRise(std::size_t pin, const std::vector<glm::vec3>& positions) const;
    /// The STRETCH of the limb from @p node up to its junction toward @p target, over the limb's
    /// rest span @p span: the best, over the path's joints with at least kStretchChainShare of the
    /// span below them, of (the joint's distance from the target) / (the chain between) — 1 for a
    /// dead-straight limb, less as its fold joint bends; 0 for a span of nothing. liveContactStretch
    /// reads it for a live contact, updateSuspension for each standing leg.
    float limbStretch(int node, const glm::vec3& target, float span, const std::vector<glm::vec3>& positions) const;
    /// How STRETCHED a live contact's limb is toward its target: over the joints of the path from
    /// the contact up to its junction — those with at least kStretchChainShare of the limb's span
    /// of chain below them — the best of (the joint's distance from the target) / (the rest length
    /// of the chain between them): 1 for a dead-straight limb, less as it folds. The solve's
    /// slack-arm rule reads it (a hand contact held down, a ceiling on it, while its arm has length
    /// to give): on the junction's distance over the whole chain's sum, which is 1 only for a
    /// COLLINEAR chain, the two oldest generations' straight arms read 0.85 — their collars run
    /// sideways from the chest — and a hand under a chest lifted off all fours never let go: the
    /// trunk stayed down, 23cm short. (The LIFT-OFF keeps the junction's measure: it asks whether
    /// the body has left the limb's reach, not whether the limb is straight — a hand landing from a
    /// hanging arm is straight too.)
    float liveContactStretch(std::size_t pin, const std::vector<glm::vec3>& positions) const;
    /// True for a node setRiseUnloadedContacts() marked this tick.
    bool riseUnloaded(int node) const;
    /// ... and OUTRIGHT: the solve's rise term at 1, the hold's weight zero. Such a contact lifts
    /// off at once, whatever its height (IK_LIFT_UNLOADED_WAITS keeps the 2cm / three ticks).
    bool riseUnloadedOutright(int node) const;
    /// A hand contact whose unload by the rise is still EASING IN (the solve's kHandUnloadStep): not yet
    /// taut for the lift-off, whatever the junction's reach reads.
    bool riseUnloading(int node) const;
    /// ... and a hand the solve has released UNDER A DESCENT — the trailing hand of a prone, a leash the
    /// body slid forward over (the live-contact block, 2026-10-29): the no-lift-off-under-a-descent rule
    /// stands down for it.
    bool trailReleased(int node) const;

    // --- Balance, stepping, suspension.
    /// The current support polygon (XZ, counter-clockwise; empty when nothing is planted).
    const std::vector<glm::vec2>& supportHull() const { return m_supportHull; }
    /// The balance inset of the support polygon (figure-scaled).
    float balanceMargin() const;
    /// The support's raw points — every pin's footprint at its current target — without pin
    /// @p excludePin's (-1 = all of them).
    std::vector<glm::vec2> supportPoints(int excludePin) const;
    /// Pin @p index's own footprint points, at its current target.
    std::vector<glm::vec2> pinFootprintPoints(std::size_t index) const;
    /// How far the stance has WALKED since the drag began (the landed steps' displacement
    /// shared over the standing feet, plus a landing's horizontal re-base; XZ in x/z): the
    /// Armature's solve moves its root-translation posture reference by it, so the pelvis comes
    /// over the new stance instead of being held where the drag began.
    const glm::vec3& stanceShift() const { return m_stanceShift; }
    /// The solve root's place in the drag-start REFERENCE pose (m_startPose: the pose the drag
    /// began in, walked horizontally with every landed step and re-based under the body at a
    /// landing). THE INVARIANT a test can hold the rig to: it stands stanceShift() from where the
    /// root was when the drag began, in x and z — the two are moved together, always (the landing
    /// that zeroed one and kept the other is IK-1 of the 2026-12-01 round). Zero before any drag.
    glm::vec3 referenceRoot() const {
        const std::size_t root = static_cast<std::size_t>(m_pelvis);
        return m_pelvis >= 0 && root < m_startPose.size() ? m_startPose[root] : glm::vec3(0.0f);
    }
    /// The node of the foot currently mid-STEP (its pin target swinging to its new spot), or -1.
    int steppingPin() const {
        return m_stepPin >= 0 ? m_pins[static_cast<std::size_t>(m_stepPin)].node : -1;
    }
    /// Balance steps completed during the current drag — through a lift-off and a landing too:
    /// per drag, not per stance.
    int stepsTaken() const { return m_stepsTaken; }
    /// How many of the pins may STEP (standing feet that are neither user pins nor under the
    /// effector): a stance walks only with two of them (the last one never steps).
    int steppablePins() const {
        int count = 0;
        for (const char flag : m_pinSteppable) {
            count += flag ? 1 : 0;
        }
        return count;
    }
    /// True while the figure is SUSPENDED (lifted off its feet by a sustained beyond-reach
    /// pull: the contact pins released, the body hanging from the grabbed joint), and how far
    /// below the grab point the root hangs (the grab-to-root chain length).
    bool suspended() const { return m_suspended; }
    float suspendHang() const { return m_suspendHang; }
    /// The height (metres, figure-scaled) a figure's feet stand over the floor from which she is IN
    /// THE AIR at a drag's start and nothing is planted (kAirborneHeight); under it she hovers by
    /// residue and is healed onto the floor.
    float airborneHeight() const;

    // =============================================================================================
    // 4. THE SKELETON'S STRUCTURE: what a joint is to the rig (constants of the bind skeleton).
    // =============================================================================================
    /// True for a FOOT-CLASS joint (kFootBindHeight): the ONE reading of the rule, for the rig's
    /// own policy and the Armature's solve alike (both read the same bind positions).
    bool isFootClass(int node) const {
        return node >= 0 && static_cast<std::size_t>(node) < m_bindPos.size() &&
               m_bindPos[static_cast<std::size_t>(node)].y < kFootBindHeight * m_sizeScale;
    }
    /// True for the solve root and for a joint of the pelvis girdle (see girdleGrab()): a joint
    /// that goes where the pelvis goes and nowhere else.
    bool isGirdleJoint(int node) const;
    /// True for a joint of the SPINE: above the solve root, its limb junction the root itself, and
    /// no foot-class joint anywhere below it (the pelvis bone and the thigh sockets have the feet).
    bool isSpineJoint(int node) const;
    /// A leg joint with a foot-class joint below it — a knee, or a thigh's twist bone (never a girdle
    /// joint, never a foot): the joint a kneel plants, what the solve prices as a knee.
    bool isLegJointAboveFoot(int node) const {
        return node >= 0 && static_cast<std::size_t>(node) < m_legAboveFoot.size() && m_legAboveFoot[static_cast<std::size_t>(node)] != 0;
    }
    /// The thigh socket a joint hangs from, or -1 for no leg.
    int legOf(int node) const {
        return node >= 0 && static_cast<std::size_t>(node) < m_legOfNode.size() ? m_legOfNode[static_cast<std::size_t>(node)] : -1;
    }
    /// The PELVIS BONE: the joint of the girdle, other than the solve root, that BOTH LEGS hang
    /// from (two children or more with a foot-class joint below them); none on a rig whose legs
    /// hang off the root itself. NOT "a girdle joint with two children": one generation's thighs
    /// carry their twist helpers as children beside the shin, and read as pelvis bones they were
    /// priced like one - on planted knees hip flexion cost what tipping the pelvis costs, and a
    /// kneeling figure sat back onto her heels reclined 41 degrees instead of folding at the hips.
    bool isPelvisBone(int node) const;
    /// A TWIST HELPER IS NO CONTACT (2026-10-28; IK_HELPER_CONTACTS is the A/B): a bone that splits
    /// a rigid segment — the main family's mid-thigh and mid-forearm twist bones — has no joint a
    /// body rests on; the segment's far joint (the knee, the hand) is the contact. The contact rules
    /// took the FIRST real-mass joint whose flesh reached the floor, in node order, and on a
    /// character whose prone lies flatter than the base figure's the thigh twist's flesh reached it
    /// before the knee's: planted 12cm up and held DOWN by the belly's knee ceiling, with the knee
    /// itself free, the hips dragged up off the belly lifted the thigh about its middle — 106mm of
    /// 250, the trunk hinged into a cobra — and the lying foot's model asked the ankle 7cm UP to
    /// the "knee's" height. No reference rig ever planted one (their thighs slope from a higher hip).
    bool helperNode(int node) const;
    /// The node where @p node's limb joins the AXIAL skeleton — the first ancestor whose
    /// off-path descendants carry real body mass (the upper chest for anything on an arm, the
    /// pelvis for a leg or a spine bone). The solve's stiffness classes are cut here (the
    /// dragged limb, a pin's limb, the trunk), and a limb's down intent measures its reach from
    /// it. Mass (m_subtreeMass), not branching, identifies the junction: a finger's first
    /// branching ancestor is the HAND, and the token-mass pectoral bones branch the chest.
    int limbJunction(int node) const;

    // =============================================================================================
    // 5. THE FLOOR: each joint's clearance over it, from the figure's own skin.
    // =============================================================================================
    /// A joint's floor clearance: its rest height above the floor for a joint bound under the
    /// CONTACT height (kContactHeight: the feet's joints — every foot-class joint of the rigs seen;
    /// build() notes where the two heights could part), else how far the figure's own FLESH reaches
    /// from the joint straight DOWN, as the bone is turned now (setBoneRotations;
    /// fitFloorClearances). The Armature clamps the drag target with it so the cursor cannot ask
    /// for a joint below the floor either.
    float floorClearance(int node) const {
        return (node >= 0 && node < static_cast<int>(m_floorClearance.size()))
                   ? m_floorClearance[static_cast<std::size_t>(node)]
                   : 0.0f;
    }
    /// A joint's floor clearance were the world's DOWN this direction in the bone's own (bind)
    /// frame — "a kneeling shin lies with its front down: (0, 0, 1)". The harness sizes its floor
    /// scenarios with it. The joint's current clearance when it has no fit.
    float floorClearanceAlong(int node, const glm::vec3& downInBoneFrame) const;
    /// The extreme points of the skin @p node's bone answers for, about its joint in the bone's
    /// (bind) frame — empty for a joint without a fit. The SOLVE's floor rows are on these points
    /// themselves (Armature::solveIk): a clearance is a constant of the tick, and a bone that
    /// turns within the tick — a hand on the floor under a forearm coming down — has another.
    /// (REAL-MASS bones only — the pelvis, the trunk, the head, the limbs' segments, the hands: a
    /// finger's or a toe's phalanx keeps its joint's clearance row. A dozen little bones each with
    /// rows of its own under one planted hand jittered it, 4cm at a fingertip under a held sit.)
    const std::vector<glm::vec3>& fleshPoints(int node) const {
        static const std::vector<glm::vec3> kNone;
        const std::size_t at = static_cast<std::size_t>(node);
        return node >= 0 && at < m_fleshPoints.size() && at < m_fleshRows.size() && m_fleshRows[at] ? m_fleshPoints[at] : kNone;
    }
    /// True for a joint whose floor clearance is read off a NEIGHBOUR's flesh (fleshPoints()).
    bool fleshBorrowed(int node) const {
        return node >= 0 && static_cast<std::size_t>(node) < m_fleshBorrowed.size() && m_fleshBorrowed[static_cast<std::size_t>(node)];
    }
    /// More of @p node's flesh for the FLOOR alone (bind space): its extreme points are found again
    /// over what it had and @p points. THE HAIR that rides the head (armaturehair.cpp) is no skin
    /// the body's collisions read, but the head lying on the floor rests on it. @p owner names
    /// whose points they are — null: the figure's own, for good; else an object attached to her (a
    /// hair fitted onto her: Armature::follow), whose points removeFloorFlesh takes away again.
    void addFloorFlesh(int node, const std::vector<glm::vec3>& points, const void* owner = nullptr);
    /// Takes away the floor flesh @p owner added (addFloorFlesh): each node it reached has its
    /// extreme points found again over the flesh it was fitted with and every other owner's.
    void removeFloorFlesh(const void* owner);

    // =============================================================================================
    // 6. THE BODY VOLUMES: self-collision capsules (bodyvolume.h; ikrigvolumes.cpp).
    // =============================================================================================
    /// BODY VOLUMES for self-collision (bodyvolume.h), fitted to the figure's mesh sample where
    /// there is one (buildBodyVolumes): the torso as a banded profile along the spine (a centre
    /// and two side capsules per spine bone), the head, and each thigh, shin, upper arm and
    /// forearm as tapered capsules. Each applies to the OTHER limbs' joints, segments and finger
    /// riders — never to its own joints or the trunk's, never to a limb's root joint (the socket
    /// sits at the torso's edge), and never to a joint or segment that already overlaps it at
    /// BIND (the volume is the approximation, not the rig). Hands are not tested against legs
    /// (they rest on knees and thighs). This is the set as BUILT (every pair; the FK collision
    /// stop reads it with its own hysteresis); dragVolumes() is the set a drag tests.
    const std::vector<BodyVolume>& bodyVolumes() const { return m_bodyVolumes; }
    /// The body volumes for the CURRENT drag: the built set with every pair that already
    /// overlapped when the drag began masked out (beginDrag). A pose the user made with the
    /// limbs touching or crossed must not explode on the next drag: with no notion of which
    /// way is "uncrossed", two crossed hands pushed each other out of each other's forearm
    /// capsule until both arms folded up and the all-fours' hands never came down. Such a
    /// pair is left alone for the drag (and the settle); the limb can be uncrossed by
    /// dragging it. The rig's full set until a drag has begun.
    const std::vector<BodyVolume>& dragVolumes() const {
        return m_dragVolumes.empty() ? m_bodyVolumes : m_dragVolumes;
    }
    /// The flesh radius (m) of the limb segment ending at @p node — the capsule whose axis
    /// runs through it (0 = none): the volume rules keep the whole segment out with it.
    float volumeSegmentRadius(int node) const {
        return (node >= 0 && node < static_cast<int>(m_volumeSegmentRadius.size()))
                   ? m_volumeSegmentRadius[static_cast<std::size_t>(node)]
                   : 0.0f;
    }
    /// The hand a rider joint (a finger, a thumb, a carpal — kVolumeAppliesRider) belongs to,
    /// or -1: a rider inside a volume is the hand's business (the volume rules, the FK stop).
    int riderHand(int node) const {
        return (node >= 0 && node < static_cast<int>(m_riderHand.size()))
                   ? m_riderHand[static_cast<std::size_t>(node)]
                   : -1;
    }
    /// A rider's flesh clearance outside a body volume (kRiderClearance, figure-scaled).
    float riderClearance() const { return m_riderClearance; }
    /// A joint's flesh clearance outside a body volume (see bodyVolumes()): 1.5cm, 2cm for a
    /// hand or a foot (their fingers and toes ride outside the joint).
    float volumeClearance(int node) const {
        return (node >= 0 && node < static_cast<int>(m_volumeClearance.size()))
                   ? m_volumeClearance[static_cast<std::size_t>(node)]
                   : 0.0f;
    }
    /// @p target pushed out of every body volume that applies to @p node, the volumes taken at
    /// @p positions, by the NEAREST way out: the joint with the segment into it
    /// (clampJointOutOfVolumes), then the hand's riders carried there (clampRidersOutOfVolumes).
    glm::vec3 clampOutOfVolumes(int node, glm::vec3 target,
                                const std::vector<glm::vec3>& positions) const;
    glm::vec3 clampJointOutOfVolumes(int node, glm::vec3 target, const std::vector<glm::vec3>& positions) const;
    glm::vec3 clampRidersOutOfVolumes(int node, glm::vec3 target, const std::vector<glm::vec3>& positions) const;
    /// THE DRAG TARGET, KEPT OUT OF THE BODY VOLUMES — what the Armature bounds the drag goal with,
    /// as it does against the floor. A target outside every volume is itself. One a volume has
    /// in it is not pushed out by the nearest way but WALKED there from where the last tick's
    /// stood, collide-and-slide (ikrigvolumes.cpp says why: the nearest way out of a torso flips
    /// from its front to its back as a cursor crosses its middle). Per dragged joint and drag;
    /// @p advance false asks without remembering.
    glm::vec3 walkOutOfVolumes(int node, const glm::vec3& target, const std::vector<glm::vec3>& positions, bool advance = true) const;

    // =============================================================================================
    // 6b. THE SKIN SHELL: self-collision against the figure's own skin (skinshell.h; ikrigskin.cpp).
    // =============================================================================================
    /// THE SKIN SHELL (skinshell.h), or null: a rig without a body mesh sample, one whose roles
    /// could not be placed, or IK_NO_SKIN_SHELL. Per bone a signed-distance field of the skin it
    /// carries and a set of probes on that skin; the rig decides which parts are asked about
    /// which (ikrigskin.cpp's file comment: an arm against a leg, a foot or a hand against the
    /// other limb, a shin or a foot against the trunk and the head — what the body volumes leave
    /// open — and every part of two limbs pinned to each other).
    const SkinShell* skin() const { return m_skin.get(); }
    /// A SOFT PART GIVES (2026-12-04): the skin of @p fieldBone yields under whatever presses on it,
    /// by @p give metres at a point of the bone's frame (0 where it is firm) — a breast under a
    /// forearm. The shell's promise for that bone then stands at a FIRM CORE, the skin as built
    /// moved in by the give (the field's node values raised by it): the solve's rows, the drag
    /// target's walk and the dials' stop let another part that far into the skin as built and no
    /// further, and what makes room for it is the soft body's business (the Armature moves the
    /// breast's mass out of the way: armaturebreastcontact.cpp). One call per bone replaces the
    /// last; clearSkinGive() makes every skin firm again. Not during a drag.
    void setSkinGive(int fieldBone, const std::function<float(const glm::vec3& local)>& give);
    void clearSkinGive();
    /// One probe of a limb found at or inside a field's skin (skinTouches).
    struct SkinTouch {
        int       probeBone = -1;
        glm::vec3 world{0.0f};    ///< The probe's place in the pose.
        glm::vec3 local{0.0f};    ///< ... and in the field bone's frame, the field carried by the shift asked for.
        glm::vec3 outward{0.0f};  ///< The way out of the skin there (a unit vector of the pose's space).
        float     distance = 0.0f; ///< From the skin (m; negative: inside it).
    };
    /// WHAT TOUCHES A PART'S SKIN: every probe of the LIMBS (the arms and the legs, their fingers
    /// and toes too) that stands within @p margin of @p fieldBone's own skin AS BUILT — never a
    /// firm core — with that skin carried @p shift further than its bone (a breast displaced by
    /// its mass), in the given pose. For the soft body's contact, which asks where a breast must
    /// go to be out of an arm's way.
    void skinTouches(int fieldBone, const glm::vec3& shift, const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations,
                     float margin, std::vector<SkinTouch>& out) const;
    /// One bone of a LIMB's skin (limbSkinBones): an arm's or a leg's — or of a hand's or a foot's.
    struct LimbSkinBone {
        int  bone = -1;
        int  limb = -1;       ///< 0 / 1 the arms (left, right), 2 / 3 the legs.
        bool field = false;   ///< Its skin is a field of its own (SkinShell::field).
        bool finger = false;  ///< A finger: probed, no field (SkinShell::probes).
    };
    /// THE LIMBS' SKIN, bone by bone (the arms' and the legs', the hands and feet with their
    /// fingers): for a soft part's own reading of what presses on its DRAWN skin (a breast's dent,
    /// breastdent.h), which asks the limbs' fields about the soft part's vertices — the other way
    /// round from skinTouches. Empty without a shell.
    void limbSkinBones(std::vector<LimbSkinBone>& out) const;
    /// One place where a probe of one part stands near, on or in the skin of another.
    struct SkinContact {
        int       probeBone = -1;
        int       fieldBone = -1;
        int       probeIndex = -1;
        glm::vec3 probe{0.0f};   ///< The probe, in its own bone's frame.
        glm::vec3 world{0.0f};   ///< ... and in model space, in the pose asked about.
        glm::vec3 surface{0.0f}; ///< The plane's point in the FIELD bone's frame: the skin there, moved in by what the pair is allowed.
        glm::vec3 normal{0.0f};  ///< The way out of that skin, unit, in the field bone's frame.
        float     clear = 0.0f;  ///< How far the probe is clear of that plane (m; negative = through it).
        float     depth = 0.0f;  ///< How far inside the skin itself it is (m, + inside; the allowances not counted).
        float     validity = 0.0f; ///< 0..1: how far the place is the field bone's own skin (a row's share).
        float     weight = 0.0f;   ///< The row's share of a plane row's weight: validity squared, and a FINGER's small share (fingers give).
    };
    /// The shell's contacts in a pose — every probe within @p margin of another part's skin, of
    /// the pairs this drag asks about (the rig's, before a drag has begun), each pair of parts'
    /// thinned to the deepest that stand apart — for the solve's one-sided rows. @p exempt
    /// (optional, per bone): bones left out on either side (an arm that hangs: the hang's own
    /// stop keeps it out). The bones' model-space joint positions and world rotations are the
    /// caller's (a solve's trial pose, not the rig's own).
    void skinContacts(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, float margin,
                      const std::vector<char>* exempt, std::vector<SkinContact>& out) const;
    /// The margin at which skinContacts gives every contact a pose's COST is made of and none
    /// it does not need: a quarter of the band within which every cluster keeps its row (so the
    /// contacts given are the full reading's own, in its order), and a thousand times what the
    /// solve's frames and the walk's can differ by.
    float skinCostMargin() const;
    /// The deepest any probe stands inside another part's skin in a pose (m; 0 = none), beyond
    /// what the pair is allowed at bind, over the rig's own pairs. With @p moved (per bone: it
    /// turns with the bone an FK rotation turns), only pairs whose two bones move relative to
    /// each other count — the FK collision stop's measure. @p probeBone / @p fieldBone
    /// (optional): the worst pair. @p everyPair: over EVERY pair of parts of two different limbs
    /// (what a drag of limbs pinned to each other asks about) and not the rig's own alone — the
    /// harness's measure of a pose. @p fingerGive (m): how deep a FINGER's skin may stand before it
    /// counts (fingers give: the solve holds them softly — see skinFingerShare; a huge value
    /// leaves the fingers out of the measure).
    float skinDepth(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations,
                    const std::vector<char>* moved = nullptr, int* probeBone = nullptr, int* fieldBone = nullptr,
                    bool everyPair = false, float fingerGive = 0.0f) const;
    /// The deepest any probe stands inside another part's skin over what THE DRAG IN HAND HOLDS
    /// (m; 0 = none): its own pairs — the rig's, and every pair of parts of two limbs pinned to
    /// each other — beyond what each pair is allowed at bind AND as this drag found it; the
    /// fingers left out (they give). What the shell's rows promise of a pose: the harness's gate.
    /// After a drag has ended it still reads that drag's pairs and allowances. @p exempt (per
    /// bone) leaves out what no row is on — an arm that hangs idle (Armature::hangingArmBones):
    /// its skin against the chest as the body bends is the hang's, not the drag's.
    float skinDepthHeld(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations,
                        int* probeBone = nullptr, int* fieldBone = nullptr, const std::vector<char>* exempt = nullptr) const;
    /// The deepest one LEG's skin stands inside the OTHER leg's (m; 0 = none) beyond what the pair
    /// has at bind — knee in knee, shin in shin, a thigh in a thigh — whatever the pairs in force
    /// hold: a measure of the pose itself, for the harness's leg-against-leg gate (which must read
    /// the same with the legs' pairs switched off, or it could not be seen to fail).
    float skinDepthLegs(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations) const;
    /// HOW FAR A LIMB'S PART STANDS FROM THE TRUNK (m; negative: that deep inside it; a large value
    /// where nothing of it is within reach): the least distance from the skin of @p node's own
    /// part — a forearm, a hand without its fingers, a shin — to the TRUNK's skin as the figure
    /// has it at bind, whatever pairs are in force and with no allowance: a measure of the pose
    /// itself ("can the arm be laid on the body, or does it stop short"). @p fieldBone
    /// (optional): whose skin that is.
    float skinGapToTrunk(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, int node,
                         int* fieldBone = nullptr) const;
    /// HOW FAR TWO LIMBS STAND FROM EACH OTHER (m; negative: that deep inside; a large value where
    /// nothing of one is within reach of the other): the least distance from the skin of
    /// @p nodeA's LIMB — every part of it, its fingers or toes left out — to @p nodeB's limb's
    /// skin, and back, as the figure has it at bind, whatever pairs are in force and with no
    /// allowance: a measure of the pose itself ("do the thighs touch, or do they stop short").
    /// Read off the probes, a centimetre or two apart along a limb, so a gap reads up to a
    /// millimetre or two more than the skins really have. @p probeBone / @p fieldBone (optional):
    /// whose skin is nearest whose.
    /// @p partsOnly: the two bones' own PARTS alone (the knee's shin against the other shin, the
    /// hand against the other hand) rather than their whole limbs.
    float skinGapBetween(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, int nodeA, int nodeB,
                         int* probeBone = nullptr, int* fieldBone = nullptr, bool partsOnly = false) const;
    /// THE TRUNK'S SKIN AT A POINT: how far the world point @p point stands from the trunk's skin
    /// in the given pose (@p distance, m; negative inside) and which way is out there (@p outward,
    /// a unit world vector) — the nearest of the trunk bones' fields that answer for the point as
    /// their own skin. False where none does (the figure has no shell, or the point is out of
    /// every field's reach). What a hand laid on the body reads its surface off (ikHandLayRows) —
    /// with @p withHead the head's and the neck's skin too, where an arm is asked about them by the
    /// skin (a hand laid on a cheek lies on the cheek).
    bool skinDistanceToTrunk(const glm::vec3& point, const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, float& distance,
                             glm::vec3& outward, int* fieldBone = nullptr, bool withHead = false) const;
    /// HOW FAR ANY TWO BODY PARTS' SKINS STAND FROM EACH OTHER, WHATEVER RULE HOLDS THE PAIR (m;
    /// negative: that deep inside; 1e9 where nothing of one is within the measure's 30 cm reach of
    /// the other, the two are of one limb, or the figure has no shell): the least distance from
    /// the probes of @p nodeA's limb to the fields of @p nodeB's and back — the trunk and the head
    /// count as limbs here, so "a hand against the face", "an upper arm against the ribs" and "a
    /// thigh against the belly" are read too, which skinGapBetween (the pairs a drag may hold)
    /// leaves out. Fingers and toes are left out. THE TOUCH MATRIX's measure (the harness's
    /// `touch-matrix` phases): does a part brought to another stop SHORT of its skin (a gap, with
    /// the body holding the drag's target back), or sink INTO it. @p partsOnly: the two bones'
    /// own parts alone. @p clearOfA (m): skin within this of @p nodeA's own joint is left out —
    /// an upper arm's skin meets the trunk's at the armpit in every pose, and "the elbow against
    /// the ribs" is read off the arm's lower half. @p withFingers: the fingers' and the toes'
    /// skin is read too ("does the hand rest on its thumb").
    float skinGapOfParts(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, int nodeA, int nodeB,
                         int* probeBone = nullptr, int* fieldBone = nullptr, bool partsOnly = false, float clearOfA = 0.0f,
                         bool withFingers = false) const;
    /// Whether @p bone's skin field is the HEAD's (the head, the neck, the face): a surface of
    /// small features, which a hand lies on by a palm-wide reading (ikHandLayRows).
    bool skinIsHeads(int bone) const;
    /// THE HEAD'S SKIN OVER A POINT: the place on the head's (the neck's, the face's) skin that
    /// @p point stands over or under, in the given pose (@p onSkin), which way the skin faces
    /// there (@p outward, a unit world vector) and how far the point itself stands from the skin
    /// (@p distance, m; negative under it). For a point OFF the skin that place is the skin's
    /// nearest — the field's own way out, which is sound outside it; for a point UNDER the skin
    /// it is where the line from the middle of the part through the point comes out: never the
    /// field's way out read inside the head, which turns over at every ridge of the distance
    /// within (the nearest skin of a point three centimetres under the brow is the forehead on
    /// one tick and the temple on the next). False where the point is in reach of no field of the
    /// head's, or no skin is crossed. What a hand laid on the head reads its surface off, and
    /// where the drag target's walk heads for round the head (ikHandLayRows, clampOutOfSkin).
    /// With @p forPalm — a caller that lays a palm on the place — the skin is the skin AS A PALM
    /// MEETS IT: the line is followed out until it stands kOverHover clear of the skin, across a
    /// gap in the part's own flesh (the slit between the lips, the bubble the field has behind
    /// them; a point standing in one is under the skin, and @p distance then says how far the
    /// skin is), @p outward is the field's slope that far off the skin, and a point under the
    /// skin is read by the skin's NEAREST where the line only grazes the skin it comes out by
    /// (kOverGrazing .. kOverSquare): the line from the middle of the head runs ALONG the skin
    /// of a chin or a jaw, and "the skin over" a point a centimetre under it was under the jaw
    /// on one tick and beside it on the next.
    bool skinOverHeadPoint(const glm::vec3& point, const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, glm::vec3& onSkin,
                           glm::vec3& outward, float& distance, int* fieldBone = nullptr, bool forPalm = false) const;
    /// THE SKIN OF @p node's LIMB AT A POINT (the trunk and the head count as limbs): as
    /// skinDistanceToTrunk, read off the fields of every part of that limb. What a test gesture
    /// aims itself by: "three centimetres under the skin of THIS body's cheek".
    bool skinDistanceToLimbOf(int node, const glm::vec3& point, const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations,
                              float& distance, glm::vec3& outward, int* fieldBone = nullptr) const;
    /// How deep a finger may sink into another part before an FK turn is stopped by it (m, figure-scaled).
    float skinFingerGive() const;
    /// Whether the last drag (this one, while it runs) holds a leg, so that the two legs are the
    /// skin's — every part of one against every part of the other — and the leg capsules stand
    /// down between them (BodyVolume::skinCovers, kSkinCoversMovedLegs).
    bool skinLegsInForce() const { return m_dragSkinLegs; }
    /// ... and whether it holds an ARM, so that the two forearms are the skin's (a forearm against
    /// the other forearm) and the forearm capsules stand down between them (kSkinCoversMovedArms).
    bool skinArmsInForce() const { return m_dragSkinArms; }
    /// Whether @p node is of an ARM whose upper arm keeps the torso's capsules in this drag — the
    /// drag has no hold of its elbow or upper arm, or a joined pin is in it (kSkinCoversUpperArm
    /// stands down: beginSkinDrag).
    bool skinUpperArmOffInDrag(int node) const;
    /// Whether @p pair (probe group, field group) is an upper arm against the trunk that the last
    /// drag left to the capsules (skinUpperArmOffInDrag): beginSkinDrag drops it from the drag's
    /// pairs, and skinDepth's measure of what the drag held leaves it out.
    bool upperArmTrunkPairOff(const std::pair<int, int>& pair) const;
    /// The joint a hand's or a foot's skin turns about — the wrist for a bone of the hand (the
    /// hand itself, a carpal, a finger), the ankle for one of the foot — or -1 for any other bone.
    int skinEndJoint(int bone) const { return bone >= 0 && static_cast<std::size_t>(bone) < m_skinEndJoint.size() ? m_skinEndJoint[static_cast<std::size_t>(bone)] : -1; }
    /// Per tick, on the solved pose (the rotations are setBoneRotations'): what a pair found
    /// overlapping at the drag's start has given back since, it does not get back.
    void updateSkinAllowances(const std::vector<glm::vec3>& positions);
    /// How many pairs of bones this drag still allows some depth (0 = every pair is held to the skin).
    std::size_t skinAllowancesHeld() const { return m_skinDragAllow.size(); }
    /// ... and the deepest of them (m; 0 with none): how far the pose this drag began with had one
    /// part's skin inside another's, beyond what the bind itself has.
    float skinDeepestAllowance() const {
        float deepest = 0.0f;
        for (const auto& [pair, allowed] : m_skinDragAllow) {
            deepest = std::max(deepest, allowed);
        }
        return deepest;
    }
    /// @p target pushed out of the other parts' SKIN: where the limb joint @p node would stand at
    /// the target — its own part's skin (the hand with its palm, the foot with its toes; never a
    /// finger), moved there as it stands now — no probe may be inside the skin of a part it is
    /// asked about (beyond what the pair is allowed; never a limb pinned to its own, nor one
    /// dragged with it). The Armature clamps the drag goal with it, as it does out of the
    /// volumes: a cursor inside a thigh asks for the hand ON the thigh, and nothing then presses
    /// the hand into the leg (pressed, the leg gave way to it). COLLIDE AND SLIDE: the answer is
    /// reached from the last one by a walk toward @p target that is put back outside the skin
    /// at every step, so a target taken THROUGH another part stays on the side it came from and
    /// slides round it (ikrigskin.cpp has the walk and its paces); @p advance false asks without
    /// taking that tick's step (the harness's "the cursor the app can serve"). The joints at
    /// @p positions; the rotations are setBoneRotations'.
    glm::vec3 clampOutOfSkin(int node, const glm::vec3& target, const std::vector<glm::vec3>& positions, bool advance = true) const;
    /// Whether the last clampOutOfSkin() of @p node's target was held back by THE HEAD's own skin
    /// (the head's, the face's, the neck's): the target it answered is then a place on the head,
    /// which goes where the head goes (the cursor row's target rides it: ikCursorRows).
    bool skinTargetOnHead(int node) const;
    /// ... and what the target needs in this pose alone, with no memory.
    glm::vec3 skinClampNeed(int node, glm::vec3 target, const std::vector<glm::vec3>& positions, bool* trunkMet = nullptr) const;

private:
    // =============================================================================================
    // THE PRIVATE FUNCTIONS, under a banner per translation unit that DEFINES them (the inline
    // ones with the file whose functions they serve). ikrig.cpp's file comment maps the seven.
    // =============================================================================================

    // ---- ikrig.cpp: build's own steps, and a pin's leash.
    /// The balance masses of the bones the name table left at the token mass, by their roles (see ikrig.cpp).
    void fillMassesByRole();
    /// The balance masses of a STANDARD-NAMED rig, every real bone by its role (see ikrig.cpp).
    void assignMassesByRole();
    /// The masses' tail, after any pass that assigns them: the leaf twist helpers' clamp, then
    /// the per-node subtree masses (m_subtreeMass).
    void finishMasses();
    /// The floor clearances of the joints above the feet, from the figure's own skin: each bone's
    /// flesh, as its extreme points (see the definition).
    void fitFloorClearances(const std::vector<BodyMeshPoint>& mesh);

    /// Socket-centered reach leash for a pin at @p node held at @p target, in the pose
    /// @p positions: the limb hangs from its SOCKET (the root's child on the pin's chain), so
    /// the ball is the socket's — radius = the socket-to-pin distance in this pose (a stance the
    /// figure provably holds) with fractional headroom for a bent start, never more than the
    /// limb can span. No solve reads a leash (history: the position-space solver projected the
    /// root into these balls, through a root->socket offset this function also returned until
    /// 2026-12-01 — nothing read it); the lift-off test does: a root at the edge of a leash is a
    /// body stretched as far as its planted feet allow (updateSuspension).
    float socketLeash(int node, const glm::vec3& target, const std::vector<glm::vec3>& positions) const;

    // ---- ikrigstructure.cpp: what each joint IS (the per-node caches build() fills, read through
    //      the inline accessors here and in the public block) and the tree metrics.
    /// THE ANCESTOR TEST, the one definition of it for the rig's rules: @p node hangs strictly BELOW
    /// @p ancestor in the anatomical tree (any depth; false for the node itself, for an invalid
    /// index either side, and across the trees of the forest). Two comparisons on the DFS numbers
    /// build() takes — where a dozen rules each walked up the parents (the walks that also MEASURE
    /// or stop on a second condition — pathLenToChain, kneeOver, the socket's — still walk).
    bool isUnder(int node, int ancestor) const {
        const std::size_t n = m_treeIn.size();
        if (node < 0 || ancestor < 0 || static_cast<std::size_t>(node) >= n || static_cast<std::size_t>(ancestor) >= n || node == ancestor) {
            return false;
        }
        const int in = m_treeIn[static_cast<std::size_t>(node)];
        return m_treeIn[static_cast<std::size_t>(ancestor)] < in && in < m_treeOut[static_cast<std::size_t>(ancestor)];
    }
    /// ... or IS it.
    bool isAtOrUnder(int node, int ancestor) const {
        return node == ancestor ? node >= 0 && static_cast<std::size_t>(node) < m_treeIn.size() : isUnder(node, ancestor);
    }
    /// True when @p node hangs below the pelvis in the anatomical tree: what a ground contact
    /// must be (a merged follower's scene node sits beside the pelvis at the origin and once
    /// read as "planted").
    bool descendsFromPelvis(int node) const {
        return node >= 0 && static_cast<std::size_t>(node) < m_underPelvis.size() && m_underPelvis[static_cast<std::size_t>(node)] != 0;
    }
    /// isPelvisBone()'s test for one node (uncached).
    bool hangsBothLegs(int node) const;
    /// True when a foot-class joint (low at bind) hangs anywhere below @p node: a leg's joint, the
    /// pelvis bone — never a bone of the spine.
    bool hasFootBelow(int node) const {
        return node >= 0 && static_cast<std::size_t>(node) < m_footBelow.size() && m_footBelow[static_cast<std::size_t>(node)] != 0;
    }
    /// REAL MASS: a joint with more than a token mass by its own segment OR by what hangs off it (a
    /// hand whose class share a helper bone halved still carries its fingers) — kTokenBoneMass and
    /// kTokenLimbMass, the token-limb promotion's pair and the contact rules' test. A finger, a toe,
    /// a face bone are token: they count through the joint they ride, never on their own.
    bool realMass(int node) const;
    /// @p node is the neck's first bone (neckBase()) or hangs below it: the neck, the head, the face.
    bool inHeadChain(int node) const;
    /// The REST SPAN of the limb from @p node up to @p junction (not included): its chain's rest
    /// offsets summed as VECTORS — a hanging arm's shoulder-to-hand offset; its length is how far
    /// the limb reaches when straight.
    glm::vec3 limbRestSpan(int node, int junction) const;
    /// A real-mass joint with no real-mass joint below it (a hand, a foot, the head).
    bool isLimbTip(int node) const {
        return node >= 0 && static_cast<std::size_t>(node) < m_limbTip.size() && m_limbTip[static_cast<std::size_t>(node)] != 0;
    }
    /// The per-node structure above, computed (build caches them: constants of the skeleton that the
    /// policy asked for every tick, each an O(n x depth) walk).
    bool computeDescendsFromPelvis(int node) const;
    /// A joint of an ARM (or the head): its limb hangs from a junction above the hips, where a
    /// leg's is the pelvis. (The sit's rule — a floor sitter's arms are no supports under a trunk
    /// drag — in seedPoseContacts and updateContacts.)
    bool limbHangsAboveHips(int node) const {
        return m_bindPos[static_cast<std::size_t>(limbJunction(node))].y >
               m_bindPos[static_cast<std::size_t>(m_pelvis)].y + kArmJunctionHeight * m_sizeScale;
    }
    bool computeHasFootBelow(int node) const;
    bool computeIsLegJointAboveFoot(int node) const;
    bool computeIsLimbTip(int node) const;
    int  computeLegOf(int node) const;

    /// Summed bone rest lengths from @p node up to the pelvis (the one metric distance used by
    /// leashes, reach clamps, and suspension alike).
    float pathLenToRoot(int node) const;

    /// pathLenToEffector against an effector's ancestor @p chain with its cumulative @p chainLen.
    float pathLenToChain(int node, const std::vector<int>& chain, const std::vector<float>& chainLen) const;
    /// belowEffectorInItsLimb with @p effector in the effector's place.
    bool belowInItsLimb(int node, int effector) const;

    // ---- ikrigvolumes.cpp: the body volumes' fit and the drag-start mask.
    /// Builds m_bodyVolumes / m_volumeClearance from the roles and the bind pose (build()), fitted
    /// to the body mesh sample when there is one (ikrigvolumes.cpp). @p names only label its trace.
    void buildBodyVolumes(const std::vector<std::string>& names, const std::vector<BodyMeshPoint>* mesh);
    struct VolumeFitter; ///< The fit's working state and parts (ikrigvolumes.cpp).
    /// Rebuilds m_dragVolumes from the pose the drag starts in (see dragVolumes()).
    void maskOverlappingVolumes(const std::vector<glm::vec3>& positions);

    // ---- ikrigskin.cpp: the skin shell's parts, pairs and allowances.
    /// A part of the body, to the skin shell's pair rules.
    enum class SkinPart : unsigned char { None = 0, Trunk, Head, UpperArm, Forearm, Hand, Thigh, Shin, Foot };
    /// A limb's part on one side (or the trunk, or the head): the bones of it that are probed,
    /// and those that carry a field.
    struct SkinGroup {
        std::vector<int> probed;
        std::vector<int> fielded;
        int              limb = -1; ///< 0 / 1 the arms (left, right), 2 / 3 the legs, 4 the trunk, 5 the head.
        SkinPart         part = SkinPart::None;
    };
    static SkinPart skinPartOf(RigRole role);
    /// Whether the probes of @p probes are asked about the fields of @p fields (the file
    /// comment's rules); @p joined: as for two limbs pinned to each other.
    static bool skinPairRule(const SkinGroup& probes, const SkinGroup& fields, bool joined);
    /// Builds m_skin and the groups, pairs and bind allowances from the roles and the mesh sample (build()).
    void buildSkinShell(const std::vector<BodyMeshPoint>* mesh);
    /// A drag's pairs (the rig's, and those of limbs pinned to each other) and the depth each
    /// probe is found at as it begins (beginDrag; the rotations are setBoneRotations').
    void beginSkinDrag(const std::vector<glm::vec3>& positions);
    /// The limb (SkinGroup::limb) @p node is a bone of, or -1.
    int skinLimbOf(int node) const;
    /// Every probe of @p pairs that stands within @p margin of the paired part's skin in the
    /// pose given (less what the pair is allowed, where asked), handed to @p found(probeBone,
    /// fieldBone, probeIndex, probeLocal, world, inFieldFrame, normalInFieldFrame, distance,
    /// allowed, validity). @p exempt (optional, per bone): bones left out on either side;
    /// @p onlyProbes (optional, per bone): the only bones whose probes are asked about.
    /// @p deepestOfCluster: @p found is told of each cluster's deepest probe alone (the first of
    /// equals), in the order the clusters' first probes within the margin stand in. Defined in
    /// ikrigskin.cpp, for its own callers.
    template <class Fn>
    void walkSkin(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, float margin,
                  const std::vector<std::pair<int, int>>& pairs, bool bindAllowance, bool dragAllowance,
                  const std::vector<char>* exempt, const std::vector<char>* onlyProbes, bool deepestOfCluster, Fn&& found) const;

    // ---- ikrigdrag.cpp: a drag's start — the contacts planted, pinned, and the stance captured.
    /// The drag-start contact capture, reusable for a LANDING: @p contactNodes (joints the
    /// caller found on the floor) become the planted set — minus the effector's own lift reach
    /// and non-body nodes — the most proximal planted contact of each limb a ground-healed,
    /// leashed pin, @p userPins hard pins (replacing a coinciding contact), the airborne root
    /// fallback when nothing is planted, the live-contact arrays reset, the support polygon,
    /// the stepping state (footprints, steppable feet, the stance shape), the pose's own floor
    /// contacts seeded as live pins (seedPoseContacts), the active set rebuilt, and the drag-start
    /// reference (m_startPose) taken at @p positions, healed by the ground snap. Assumes
    /// m_effector / m_effAncestor are set (beginDrag).
    /// @p dragStart: a foot the user lifted (kFootLiftedHeight) is left lifted; a landing out
    /// of a lift (false) plants whatever has come down.
    void plantContacts(const std::vector<int>& contactNodes,
                       const std::vector<glm::vec3>& positions,
                       const std::vector<int>* userPins, bool dragStart = false);
    // plantContacts' five steps, in its order:
    /// 1. Which of @p contactNodes are planted FEET (@p planted) — foot-class body joints under the
    /// pelvis the drag does not lift; at a drag's start less the feet the user lifted and a lift's
    /// hanging feet — or whether she is IN THE AIR instead (@p airborne: nothing is planted).
    void selectPlantedFeet(const std::vector<int>& contactNodes, const std::vector<glm::vec3>& positions,
                           bool dragStart, std::vector<int>& planted, bool& airborne) const;
    /// 2. m_pins = one ground-healed, leashed pin per planted foot (its ankle); @p support gets
    /// every planted contact's point, @p snapSum / @p snapCount what the healing moved them by.
    void pinPlantedFeet(const std::vector<int>& planted, const std::vector<glm::vec3>& positions, bool dragStart,
                        std::vector<glm::vec2>& support, float& snapSum, int& snapCount);
    /// 3. The USER's pins as hard pins (m_pinUser; only a pin ON a dragged joint sits out), and
    /// the SEAT among them (m_seatPin). Returns how many hold in this drag.
    std::size_t addUserPins(const std::vector<int>* userPins, const std::vector<glm::vec3>& positions);
    /// 4. The per-STANCE state at rest for the pins just made: no live contact, the support polygon
    /// of @p support, no balance effort, suspension, intent or step in flight; healing by the snap.
    void resetStanceState(std::vector<glm::vec2> support, float snapSum, int snapCount);
    /// 5. The stepping state: each pin's footprint, the steppable standing feet, the stance shape
    /// and its offset from the root.
    void captureFootprintsAndStance(const std::vector<int>& planted, const std::vector<glm::vec3>& positions);
    /// The top of the FOOT @p node belongs to: the highest joint reached by climbing while the
    /// parent is a foot-class body joint under the pelvis (the ankle, from a toe). With @p held,
    /// the climb also stops below an effector of the drag and below a joint the drag lifts — the
    /// joint a planted foot's PIN goes to.
    int footTop(int node, bool held) const;

    // ---- ikrigpolicy.cpp: the per-tick intents and the lift-off (suspension) test.
    /// Whether a LIMB drag toward @p target reads as a decisive DOWNWARD push: the target 15cm
    /// below the effector with the limb TAUT toward it (its junction-to-effector reach past 90%
    /// of its rest span — a hand far below its cursor with the arm still folded is not pushing
    /// the body down); trunk effectors are always "taut".
    bool limbDownIntent(const glm::vec3& target, const std::vector<glm::vec3>& positions) const;
    /// The SUSPENSION (lift-off) test, run from updateIntent: a sustained (~0.25s), mostly
    /// vertical pull on a target GEOMETRICALLY beyond the leash-bound body's reach — farther
    /// from the root than the fully extended grab-to-root chain plus a margin, never the
    /// instantaneous drag error — confirms over kSuspendConfirmTicks and then releases the
    /// contact pins (user pins stay), clears the support polygon and makes every real-mass
    /// segment active (token-mass bones — the face, the fingers — keep their pose and ride).
    void updateSuspension(const glm::vec3& target, const std::vector<glm::vec3>& positions);

    // ---- ikrigstepping.cpp: the stepper and the support polygon.
    /// Rebuilds m_supportHull from the pins' footprints at their CURRENT targets, excluding
    /// @p excludePin's contribution (the foot in flight supports nothing).
    void rebuildSupportHull(int excludePin);

    /// Lands the in-flight step: pin onto m_stepTo, leash recomputed against the current root,
    /// support hull rebuilt, step + trigger state cleared. Shared by the swing's final tick and
    /// landPendingStep's instant completion at mouse-up.
    void landStep(const std::vector<glm::vec3>& positions);

    /// Advances an in-flight step / evaluates the step trigger (see the .cpp): the sustained
    /// balance EFFORT, or a steppable foot far from its anchored stance spot. @p anchorXZ, when
    /// non-null, is the EXPLICIT stance anchor — a pelvis drag's target, where the user is
    /// taking the body — that steps aim at and are reach-clamped against; null anchors on the
    /// CoM (upper-body drags, where balance is the intent signal).
    void updateStepping(const std::vector<glm::vec3>& positions, bool allowTrigger,
                        const glm::vec2* anchorXZ);

    // ---- ikrigcontacts.cpp: live contacts, landings, the pin set's maintenance, and the drag's
    //      lift reach (which contacts the dragged joint lifts).
    /// True when the drag itself lifts contact @p node: it is within kEffectorLiftReach of the
    /// effector by tree path — UNLESS it hangs below an effector that is not itself foot-class.
    /// Dragging a foot (or a toe, promoted to it) lifts the foot and its toes; dragging the KNEE
    /// leaves the foot below it planted, which is the gesture: the knee swung out, in or forward
    /// over a standing foot. (Released, the leg below a dragged knee rode it rigidly: a knee
    /// taken 15cm forward was a goose step with the STANDING knee bent 21 degrees to pay for it,
    /// 10cm inward ran the thigh's twist to its 75-degree limit, and a knee raise stopped 17cm
    /// short of the cursor.)
    bool liftedByDrag(int node) const;
    /// True when @p node hangs below the drag effector AND the effector is a joint of the limb the
    /// node ends (a knee over its foot, an elbow over its hand) — never a trunk joint, which has
    /// every limb below it.
    bool belowEffectorInItsLimb(int node) const;

    /// Summed bone rest lengths along the tree path from @p node to the drag effector (up one
    /// side to their lowest common ancestor, down the other — see m_effAncestor); a huge value
    /// for a node outside the body tree. The contact-release reach is measured with it.
    float pathLenToEffector(int node) const;
    /// The least path length from @p node to the effector or any secondary.
    float pathLenToAnyEffector(int node) const;
    /// liftedByDrag for ONE effector (@p effector, with its ancestor chain).
    bool liftedByEffector(int node, int effector, const std::vector<int>& chain, const std::vector<float>& chainLen) const;

    /// A joint's height above the floor through its lowest riding part (see
    /// m_ridingDescendants), each part measured against its own floor clearance: 0 = touching.
    float contactHeight(int node, const std::vector<glm::vec3>& positions) const;
    /// True when @p joint is the KNEE over @p pinned: the real joint the pinned one hangs from.
    bool kneeOver(int joint, int pinned) const;
    /// A CONTACT CANDIDATE, the rule seedPoseContacts and detectContacts share: a real-mass body
    /// joint under the pelvis that is neither an effector of the drag nor a helper — and the root
    /// itself only on a rig whose root is its seat (m_rootIsSeat).
    bool contactCandidate(int node) const;
    /// A joint that RESTS on the floor under a PELVIS drag and props nothing: the pelvis's own
    /// girdle, a spine joint, the neck and the head (the seed's and the detection's shared rule).
    bool restsUnderPelvisDrag(int node) const;
    bool servedByPinAbove(int node) const;    ///< A pin at or above the joint on its path makes it no contact of its own — a hand under an elbow excepted.
    bool servedByHandBelow(int node, const std::vector<glm::vec3>& positions) const; ///< A hand on the floor below an arm joint makes the joint (an elbow) no contact of its own.

    /// The live contacts' HARD flag and leash for this tick (updateIntent). A contact below the
    /// dragged joint on its own limb (what a dragged elbow swivels about) and a planted knee under
    /// a knee drag of the other leg are HARD — held in full by the solve, not unilaterally. While
    /// the drag takes the body DOWN, a knee planted ABOVE its still-pinned foot — a leg held at
    /// both ends, with nothing left to give — is hard too, so a dragged root stops where the leg
    /// runs out instead of the leg buckling into a compromise, and each live contact carries the
    /// socket-centered leash every standing foot has (the lift-off test alone reads a leash:
    /// updateSuspension). Under any other intent both are lifted again (the 1e9 leash sentinel,
    /// soft): standing up must be able to lift a hand or a knee off, which the lift-off rule then
    /// decides. Hands stay soft: an arm folds.
    void boundLivePins(const std::vector<glm::vec3>& positions);
    /// A LANDING mid-drag (out of suspension, or a foot touching down): every body joint under
    /// the contact height of @p applied is re-planted through plantContacts (the surviving
    /// user pins kept), and the drag-start reference moves horizontally under the landed body
    /// (m_startPose, stanceShift()) — the figure stands back up where it landed, not in the
    /// pose it touched down in. Sets the flag takeLanded() reports.
    void landAt(const std::vector<glm::vec3>& applied);

    // updateContacts' three phases, in its order:
    /// LANDING: a suspended figure hangs clear of the floor, or its foot has come back down and
    /// every contact is re-planted (landAt). True when it landed.
    bool landIfTouchedDown(const std::vector<glm::vec3>& pose);
    /// LIFT-OFF and SLIDE of the live contacts: sets @p changed when a pin was removed,
    /// @p hullDirty when a pin's place on the floor moved.
    void liftAndSlideContacts(const std::vector<glm::vec3>& pose, bool& changed, bool& hullDirty);
    /// DETECT: each joint that has reached the floor becomes a live pin (@p changed). True when a
    /// FOOT touching down re-planted the whole contact set instead (landAt).
    bool detectContacts(const std::vector<glm::vec3>& pose, bool& changed);

    /// Adds a LIVE contact pin at @p node held at @p target (see updateContacts) with its
    /// footprint from the riding parts near the floor; the caller rebuilds the derived state.
    void addLivePin(int node, const glm::vec3& target, const std::vector<glm::vec3>& positions);
    /// A contact's FOOTPRINT: the joint itself and its riding descendants that stand within
    /// kLiveFootprintBand of the floor, as offsets from the pin's target in the floor's plane.
    std::vector<glm::vec2> footprintOf(int node, const glm::vec3& target, const std::vector<glm::vec3>& positions) const;
    /// The floor contacts the POSE made — a kneeling knee, a hand on the floor: any real-mass
    /// joint that is not foot-class and sits on the floor in @p positions — become LIVE pins, as
    /// if the drag had brought them down itself (plantContacts calls this; see there).
    void seedPoseContacts(const std::vector<glm::vec3>& positions);

    /// Removes pin @p index from m_pins and every array parallel to it.
    void removePin(std::size_t index);

    /// m_active = the paths joining the effector and every pin to the root.
    void rebuildActiveSet();

    // =============================================================================================
    // THE DATA. NOT sorted by lifetime: the members stand in the order they were added, which is
    // the object's layout and construction order, and a regrouping must not change it. The
    // lifetimes a member can have:
    //   A  BUILT ONCE with the rig (build): the skeleton, the masses, the roles, the per-node
    //      caches, the flesh points, the body volumes;
    //   B  PER DRAG (beginDrag / plantContacts; a landing re-plants the per-stance part): the
    //      effector, the pins and the arrays parallel to them, the start pose, the stance;
    //   C  SET BY THE ARMATURE before a drag or each tick: m_scoped, m_incidentalContact,
    //      m_hangingFoot, m_riseUnloaded, m_liftOffDeferred (and m_floorClearance above the feet,
    //      which setBoneRotations re-reads off the flesh every tick);
    //   D  PER TICK, the rig's own memory across ticks: the intents, suspension, the last poses;
    //   E  THE STEPPER's state (a step in flight, the trigger's count).
    // =============================================================================================
    // Built once per figure:
    SkeletonGraph                m_graph;
    std::vector<int>             m_parents;        ///< Anatomical hierarchy.
    std::vector<std::vector<int>> m_children;      ///< Per bone: anatomical children, ascending.
    std::vector<glm::vec3>       m_bindPos;        ///< Bind joint positions (model space).
    std::vector<glm::vec3>       m_edgeRestDir;    ///< Per bone: rest direction parent -> bone.
    std::vector<float>           m_edgeRestLen;    ///< Per bone: rest length of that edge.
    std::vector<float>           m_masses;         ///< Per bone: segment mass (balance).
    std::vector<float>           m_subtreeMass;    ///< Per bone: own + descendants' mass.
    std::vector<float>           m_floorClearance; ///< Per bone: see floorClearance().
    /// Per bone: the EXTREME points of the skin it dominates, about its joint (bind frame, metres) —
    /// the support of its flesh; empty for a bone without a fit (foot-class, token, too little skin).
    std::vector<std::vector<glm::vec3>> m_fleshPoints;
    std::vector<char>                   m_fleshBorrowed; ///< Per bone: its flesh points are a neighbour's (see fleshPoints()).
    /// Per bone: the flesh points it was FITTED with, kept the first time floor flesh is added to it
    /// (addFloorFlesh) — what its extremes are found again over (with what is added) — and whether
    /// they are kept.
    std::vector<std::vector<glm::vec3>> m_fleshFitted;
    std::vector<char>                   m_fleshFittedKept;
    /// The floor flesh added to the joints (addFloorFlesh), in the order it came: whose, which joint,
    /// and the points (about the joint, bind frame).
    struct FloorFlesh {
        const void*            owner = nullptr;
        int                    node = -1;
        std::vector<glm::vec3> points;
    };
    std::vector<FloorFlesh>             m_floorFlesh;
    /// @p node's extremes found again over its fitted flesh and every addition to it, in order; the
    /// clearances read off the rotations as they stand (addFloorFlesh, removeFloorFlesh).
    void refitFloorFlesh(std::size_t node);
    std::vector<char>                   m_incidentalContact; ///< Per bone: see setIncidentalContacts().
    std::vector<char>                   m_hangingFoot;       ///< Per bone: see setHangingFeet().
    std::vector<int>                    m_joinedNodes;       ///< See setJoinedNodes().
    std::vector<char>                   m_riseUnloaded;      ///< Per bone: see setRiseUnloadedContacts().
    std::vector<char>                   m_liftOffDeferred;   ///< Per bone: see setLiftOffDeferred().
    std::vector<char>                   m_fleshRows;         ///< Per bone: see fleshPoints().
    // Per-node STRUCTURE the policy asks for every tick, cached at build (constants of the skeleton):
    std::vector<char>      m_underPelvis;     ///< See descendsFromPelvis().
    std::vector<char>      m_footBelow;       ///< See hasFootBelow().
    std::vector<char>      m_legAboveFoot;    ///< See isLegJointAboveFoot().
    std::vector<char>      m_limbTip;         ///< See isLimbTip().
    std::vector<int>       m_legOfNode;       ///< See legOf().
    std::vector<glm::vec3> m_lastAppliedPrev; ///< updateContacts: the tick before m_lastApplied (swapped, never reallocated).
    /// True for a drag of a figure SEATED ON THE FLOOR by a joint of her upper body (set where the
    /// pose's contacts are seeded): her arms are no supports in it (seedPoseContacts).
    bool                                m_seatedTrunkDrag = false;
    std::vector<char>            m_helperNode;     ///< Per bone: IkRigBone::helper — a twist helper, never a contact (helperNode()).
    bool                         m_rootIsSeat = false; ///< The rig has no pelvis bone: the root's own flesh is the seat, and the root a contact candidate (see the contact rules).
    bool                         m_standardNamed = false; ///< Every bone the standard names carries that name (a conformed FBX rig, or one authored to the standard): massed by role.
    std::vector<char>            m_bodyNode;       ///< False for the figure-node chain above the
                                                   ///< pelvis: no edges, contacts, or mass.
    /// Per bone: its token-mass descendants — the parts that ride it rigidly whenever it is not
    /// itself on an effector path (a hand's fingers, the head's face bones, a foot's toes). The
    /// live contact detection reads a joint's height through them: a hand has "reached the
    /// floor" when its lowest fingertip has.
    std::vector<std::vector<int>> m_ridingDescendants;
    int                          m_pelvis = -1;    ///< The FBIK root (see rootNode()).
    float                        m_sizeScale = 1.0f; ///< See sizeScale().
    float                        m_groundOffsetY = 0.0f; ///< World-floor height in model space (per drag).

    // Per-drag state. Pin targets are captured at DRAG START and only ever moved by policy (a
    // step, a slide, a live contact settling, a re-seat, a landing) — never re-read from the pose,
    // which would let any residual relocate the stance tick by tick.
    int                     m_effector = -1; ///< The solved effector — see dragEffector().
    int                     m_grabbed = -1;  ///< The joint beginDrag() was given, before any promotion.
    bool                    m_girdleGrab = false; ///< See girdleGrab().
    int                     m_seatPin = -1;       ///< See seatPin().
    bool                    m_scoped = false;     ///< See setScoped().
    RigRoles                m_roles;              ///< See roles().
    int                     m_headNode = -1;      ///< See headNode().
    mutable int             m_pelvisBoneNode = -2; ///< See isPelvisBone(): -2 = not looked for yet, -1 = none.
    int                     m_neckBase = -1;      ///< See neckBase().
    float                   m_effectorChainLen = 0.0f; ///< pathLenToRoot(m_effector): drag-invariant.
    /// The effector's ancestor chain (effector first) with the cumulative rest length to each:
    /// the tree-path metric of pathLenToEffector(), captured once per drag after the promotion.
    std::vector<int>        m_effAncestor;
    std::vector<float>      m_effAncestorLen;
    /// THE GROUP's secondary effectors (see secondaryEffectors()), each with its ancestor chain
    /// and cumulative lengths as the effector's: pathLenToAnyEffector reads them all.
    std::vector<int>                m_secondaries;
    std::vector<std::vector<int>>   m_secAncestor;
    std::vector<std::vector<float>> m_secAncestorLen;
    std::vector<IkEffector> m_pins;        ///< Planted contacts (or the airborne root fallback).
    std::vector<char>       m_active;      ///< Per node: on a path joining the effector or a pin to the root (rebuildActiveSet).
    std::vector<glm::vec2>  m_supportHull; ///< XZ support polygon of the planted contacts.
    /// The DRAG-START joint positions (ground-healed; moved with the stance by every landed
    /// step and landing): the reference the intents measure against (a pelvis drag below its
    /// start height is a crouch).
    std::vector<glm::vec3>  m_startPose;
    /// The balance EFFORT (XZ), low-passed across ticks: how far the solved pose's centre of
    /// mass sits outside its support — the step policy's balance trigger.
    glm::vec2               m_balanceCorrection{0.0f};
    /// How far outside its support the centre of mass stood when the drag BEGAN, metres. The
    /// drag-start pose is the contract — the solve's balance row never asks that imbalance back
    /// (Armature: m_jsBalanceBase), and the step policy's effort is measured OVER it: a bow let go
    /// of, a loaded pose that leans, stood 6cm out by the row's measure, and grabbing her HAND —
    /// the cursor still — walked her three steps, her head 29cm. Gone once a step has landed (the
    /// new stance is the rig's own, centred under the weight).
    float                   m_startImbalance = 0.0f;
    // SUSPENSION (lift-off): a sustained, mostly-vertical pull beyond the leashed body's reach
    // means the user is deliberately lifting the figure — the contact pins release and the
    // Armature's solve hangs the root below the grab point (suspended() / suspendHang()).
    bool                    m_suspended = false;
    int                     m_suspendTicks = 0;
    float                   m_suspendStrainLast = 0.0f; ///< Last tick's strain beyond reach: a trunk's count runs only while the body has stopped gaining on the cursor.
    bool                    m_lastUpIntent = false; ///< A limb pulled above itself: no new steps.
    /// The last tick's intent was DOWN — a crouching root drag (the target below the drag-start
    /// pelvis and not on its way back up) or a decisive downward push on a taut limb
    /// (updateIntent). While it holds, a knee over its planted foot plants from the kneel band and
    /// is held in full (detectContacts, boundLivePins), a pelvis drag lets go of no contact it
    /// comes down onto (liftAndSlideContacts), and a trunk drag sets no stance anchor of its own
    /// (updateStepPolicy).
    bool                    m_lastDownIntent = false;
    /// The lowest a pelvis drag's target has been in this drag (model space): "going down" ends
    /// once the target is brought back up from it (updateIntent).
    float                   m_lowestPelvisTarget = 1.0e9f;
    /// The applied joint positions updateContacts saw last tick (is a knee COMING DOWN?).
    std::vector<glm::vec3>  m_lastApplied;
    float                   m_suspendHang = 0.0f; ///< Grab-point→root chain length (root hangs here).

    std::vector<float>      m_volumeSegmentRadius;      ///< See volumeSegmentRadius().
    std::vector<int>        m_riderHand;                ///< See riderHand().
    float                   m_riderClearance = kRiderClearance; ///< See riderClearance().
    std::vector<BodyVolume> m_dragVolumes;              ///< See dragVolumes().

    std::vector<BodyVolume> m_bodyVolumes;     ///< See bodyVolumes().
    std::vector<float>      m_volumeClearance; ///< See volumeClearance().
    // THE SKIN SHELL (ikrigskin.cpp). Built once per figure: the shell (shared with every rig of
    // the same figure), the groups, each bone's group, the pairs of groups, and what a pair of
    // bones may keep of the bind pose. Per drag: the pairs asked about (the rig's and those of
    // joined limbs) and, per pair of bones, the depth each probe is still allowed.
    std::shared_ptr<const SkinShell>                      m_skin;
    std::vector<SkinGroup>                                m_skinGroups;
    std::vector<int>                                      m_skinGroupOf;
    /// Per bone: the group of its limb's part BY ITS ROLE, whether or not the bone carries skin of
    /// its own (-1: none, or no such group) — whose limb a joint is (skinLimbOf).
    std::vector<int>                                      m_skinGroupByRole;
    std::vector<char>                                     m_skinFinger;    ///< Per bone: a finger's (it asks nothing between two arms: walkSkin).
    std::vector<std::vector<char>>                        m_skinArmpit;    ///< Per bone, per probe: an upper arm's probe in the armpit — no part of its pair with the trunk (ikrigskin.cpp, kArmpitShare).
    std::vector<int>                                      m_skinEndJoint;  ///< Per bone: see skinEndJoint().
    /// Per dragged joint of this drag: where its target last stood once out of the skin, the
    /// target it was asked for then, and whether the skin stood in its way (clampOutOfSkin).
    struct SkinClampState {
        int       node = -1;
        glm::vec3 at{0.0f};
        glm::vec3 asked{0.0f};
        bool      contact = false;
        bool      rounding = false; ///< The walk is on its way ROUND THE HEAD to roundGoal (clampOutOfSkin) ...
        glm::vec3 roundGoal{0.0f};  ///< ... the place on the skin over the cursor, as it was when the walk set out for it.
        bool      onHead = false;   ///< The answer is a place ON THE HEAD: its skin stood in a step's way, this tick or before with the head still holding the answer back (skinTargetOnHead).
        glm::vec3 headAt{0.0f};     ///< ... and where the head stood then, and how it was turned: a place on the head goes with the head
        glm::mat3 headTurn{1.0f};   ///<     from one tick to the next (clampOutOfSkin carries `at` and `roundGoal` along).
        float     stillBest = 1.0e9f; ///< On the head, under a cursor that stands: the nearest the walk has come to where it is going ...
        int       stillStall = 0;     ///< ... and for how many ticks it has come no nearer (kHeadStallTicks: then it comes no further IN).
    };
    mutable std::vector<SkinClampState>                   m_skinClampState;
    mutable std::vector<SkinClampState>                   m_volumeClampState; ///< ... and the same for the body volumes (walkOutOfVolumes).
    std::vector<std::pair<int, int>>                      m_skinPairs;
    std::vector<std::pair<int, int>>                      m_skinLegPairs;  ///< ... and with every part of the two legs against the other's: a leg that is dragged or turned.
    std::vector<std::pair<int, int>>                      m_skinArmExtra;  ///< The pairs an ARM that is dragged or turned adds: each forearm against the other forearm and upper arm.
    std::vector<std::pair<int, int>>                      m_skinMovedPairs; ///< m_skinLegPairs and m_skinArmExtra: what a dial's turn is read against (skinDepth).
    std::vector<std::pair<int, int>>                      m_skinEveryPair; ///< ... and every pair two limbs pinned to each other would add.
    std::unordered_map<std::uint64_t, float>              m_skinBindAllow;
    /// Per bone: its field's FIRM CORE where the skin gives (setSkinGive), else null. Empty: none.
    std::vector<std::shared_ptr<const SkinField>>         m_skinFirm;
    /// What the shell's promise reads of a bone's skin: its firm core where it gives, else the skin as built.
    const SkinField& skinFieldOf(int bone) const;
    /// Set while a MEASURE of the pose itself walks the skin (skinGapToTrunk): the skin as built, never a firm core.
    mutable bool                                          m_walkSkinAsBuilt = false;
    std::vector<std::pair<int, int>>                      m_dragSkinPairs;
    bool                                                  m_dragSkinPairsValid = false;
    bool                                                  m_dragSkinLegs = false; ///< This drag holds a leg: the two legs are the skin's (skinLegsInForce).
    bool                                                  m_dragSkinArms = false; ///< This drag holds an arm: the two forearms are the skin's (skinArmsInForce).
    bool                                                  m_dragUpperArmOff[2] = {false, false}; ///< Per arm: this drag has no hold of its elbow or upper arm, or a joined pin is in it — its upper arm against the trunk is the capsules' in this drag (skinUpperArmOffInDrag).
    /// Per bone: a THIGH's field as the OTHER LEG reads it — its soft flesh given way (buildSkinLegGive) — else null.
    std::vector<std::shared_ptr<const SkinField>>         m_skinLegSoft;
    /// The field @p probeBone's skin is kept out of at @p fieldBone: the soft thigh for the other
    /// leg's skin, else skinFieldOf.
    const SkinField& skinFieldFor(int probeBone, int fieldBone) const;
    /// Builds m_skinLegSoft (buildSkinShell, after the groups).
    void buildSkinLegGive();
    /// Whether the thighs read soft to each other now: in a drag that holds a leg, or a dial's turn.
    bool legsSoftNow() const { return m_dragSkinLegs || m_skinTurning; }
    mutable bool m_skinTurning = false; ///< Set while skinDepth reads a TURN (SkinLegsSoft).
    /// Sets m_skinTurning for the scope of a reading (skinDepth with its `moved`).
    struct SkinLegsSoft {
        const IkRig& rig;
        bool         was;
        SkinLegsSoft(const IkRig& r, bool on) : rig(r), was(r.m_skinTurning) { rig.m_skinTurning = was || on; }
        ~SkinLegsSoft() { rig.m_skinTurning = was; }
        SkinLegsSoft(const SkinLegsSoft&) = delete;
        SkinLegsSoft& operator=(const SkinLegsSoft&) = delete;
    };
    std::unordered_map<std::uint64_t, float>              m_skinDragAllow;
    std::vector<glm::mat3>                                m_boneRot; ///< The bones' world rotations, as last handed over (setBoneRotations).
    /// True when this drag began with ground-HEALED (snapped) pins — a hovering figure being
    /// pulled back onto the floor (beginDrag). No step is triggered while it heals: the feet are
    /// still on their way down to the floor.
    bool                    m_healing = false;
    bool                    m_justLanded = false; ///< See takeLanded().
    /// Suspension only: true once every foot has cleared the floor (the figure really hangs),
    /// which a LANDING requires — at the moment a lift confirms, the feet are still on the
    /// floor, and landing on them re-planted the figure before it ever rose.
    bool                    m_airborne = false;
    // BALANCE-DRIVEN STEPPING (foot re-planting): when a sustained drag holds the CoM outside
    // the support polygon beyond what leaning can absorb, the figure re-plants a foot at its
    // BALANCED stance position — the drag-start stance shape re-centered on the current CoM —
    // with an animated swing (eased glide + lift arc on the pin target). Captured at drag
    // start: which pins are steppable standing feet, each pin's XZ offset from the stance
    // center (the stance SHAPE), and each pin's footprint (its limb's planted-contact offsets,
    // so the support polygon can be rebuilt around a moved pin).
    std::vector<std::vector<glm::vec2>> m_pinFootprint;
    std::vector<glm::vec2>              m_pinStanceOffset;
    /// The stance center's drag-start XZ offset from the ROOT: an explicit (pelvis-drag)
    /// anchor is offset by it, so the walk re-creates the stance the figure actually held
    /// under its hip (the feet naturally sit a few centimetres behind it) rather than one
    /// centered under the hip. Balance-driven steps stay centered on the CoM itself — that IS
    /// the re-centering they exist for (offsetting them cost two of a chest drag's four steps).
    glm::vec2                           m_stanceRootOffset{0.0f};
    std::vector<char>                   m_pinSteppable;
    std::vector<char>                   m_pinUser; ///< Parallel to m_pins: 1 = user pin.
    std::vector<char>                   m_pinLive; ///< Parallel to m_pins: 1 = live contact.
    std::vector<int>                    m_liveErrTicks; ///< Parallel: ticks over the release error.
    /// Parallel: a live pin's limb REST SPAN — the straight-line length of its chain's rest
    /// offsets from the pin up to its junction (a hanging arm's shoulder-to-hand distance):
    /// the socket farther from the pin than this is a limb being pulled taut.
    std::vector<float>                  m_liveSpan;
    /// Per node: 1 while a released live contact must clear the floor before re-planting.
    std::vector<char>                   m_contactBlocked;
    int       m_stepPin = -1;      ///< Index into m_pins of the foot in flight (-1 = none).
    glm::vec3 m_stepFrom{0.0f};    ///< The step's start (the pin target it left) ...
    glm::vec3 m_stepTo{0.0f};      ///< ... and its landing spot (model space).
    float     m_stepHeight = 0.0f; ///< The swing's lift arc height (m).
    int       m_stepTick = 0;      ///< Ticks into the swing ...
    int       m_stepTotal = 0;     ///< ... of this many (kStepSpeed pacing).
    int       m_imbalanceTicks = 0; ///< Consecutive ticks of above-threshold balance need.
    int       m_stepsTaken = 0;    ///< See stepsTaken(). Per DRAG (beginDrag), not per stance.
    glm::vec3 m_stanceShift{0.0f}; ///< See stanceShift(). Per DRAG (beginDrag), not per stance.
    /// Built once per figure: per bone, the DFS entry number and the exit number of its subtree in
    /// the anatomical tree — isUnder()'s test. (Here, after the stepping state, because they were
    /// added last: the order of the data members is the object's layout and is left alone.)
    std::vector<int> m_treeIn;
    std::vector<int> m_treeOut;
};

} // namespace pose

#endif // IKRIG_H
