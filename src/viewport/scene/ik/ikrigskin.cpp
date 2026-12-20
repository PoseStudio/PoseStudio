// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file ikrigskin.cpp
 * @brief IkRig's side of THE SKIN SHELL (skinshell.h): which bones' skin makes a field and which is
 *        probed (buildSkinShell, by the rig standard's roles), WHICH PARTS ARE ASKED ABOUT WHICH
 *        (the pair rules, below), what a pair may keep of the overlap it was found in (the bind's
 *        allowance; a drag's — beginSkinDrag, updateSkinAllowances), and the two readings of the
 *        shell in a pose: its contacts (skinContacts: the solve's one-sided rows) and its deepest
 *        penetration (skinDepth: the FK collision stop's measure, the harness's).
 *
 * THE PAIR RULES. The body volumes (ikrigvolumes.cpp) keep an arm out of the torso and the head,
 * a leg out of the other leg and an arm out of the other arm, by their joints and segments. The
 * shell is asked about what they leave open:
 *   - an ARM against a LEG, either side, every part against every part, both ways (a hand through a
 *     thigh, a forearm through a shin);
 *   - a FOOT against the other leg, and the other leg against it (the capsules have no foot) —
 *     and for a leg that is MOVED (the drag has hold of it; a dial turns it) every part against
 *     every part of the other leg: between the legs the capsules stand for the INNER surface less
 *     a flesh margin, and a knee dragged into the other knee went 15-50mm in. Two legs that both
 *     stand keep the foot's rule (beginSkinDrag has why: skin against skin they sway as a pair).
 *     Where a leg is moved the leg capsules stand down between the two (skinCovers,
 *     kSkinCoversMovedLegs: kept beside the skin their joint rows' flesh margin held a knee off the
 *     other leg), and THE THIGHS GIVE to each other (buildSkinLegGive: rigid, two legs met where they
 *     are widest, high on the inner thighs, and the knees stood 4-13cm apart — 2026-12-06);
 *   - a HAND against the other arm, and the other arm against it (the capsules have no hand) —
 *     and for an ARM that is MOVED (the drag has hold of it; a dial turns it) each FOREARM against
 *     the other too: between the arms the capsules stand OUTSIDE the skin, and two wrists brought
 *     together stopped 5-7mm apart, a hand dragged to the other wrist held 9cm short of the
 *     pointer ("the hands and wrists collide before touching", 2026-12-06). Where an arm is moved
 *     the forearm capsules stand down for the other arm's wrist, hand and forearm middle
 *     (kSkinCoversMovedArms); the elbows and the upper arms stay the capsules'. (Every part of
 *     the two arms, the capsules standing down for all of it, was tried first and taken back: it
 *     moved the tied-wrist gestures, whose second arm came to rest with its elbow elsewhere.)
 *     AND EACH FOREARM AGAINST THE OTHER UPPER ARM (2026-12-07), beside the capsules, which stay:
 *     an upper arm's capsule stands at its median radius — inside the skin of a full or a
 *     muscular arm — and crossed arms sank 7-10mm into each other on four of the reference rigs
 *     and 13-32 on eight characters (the touch matrix);
 *   - a SHIN or a FOOT against the trunk and the head (a heel into a buttock, a knee into the chest);
 *   - a FOREARM or a HAND against the TRUNK (2026-12-04) — and here the shell takes the capsules'
 *     place instead of filling a gap they left: the torso's volumes are a HULL of capsules, five
 *     centimetres off the skin in the small of the back and on the upper chest and six to ten off
 *     the lower belly (and under it at the buttocks), and a hand brought to the body stopped on the
 *     hull — "it seems to collide too early and never meets the body". For the hand, its riders and
 *     the forearm's own joints the torso volumes YIELD (BodyVolume::skinCovers, read by every
 *     reader that also reads the skin: the solve's rows, the drag target's clamp, the dials' stop,
 *     the harness's measure) — AND THE UPPER ARM against the trunk, beyond the armpit (2026-12-08):
 *     the hull stood five centimetres off the waist and the small of the back and INSIDE the skin at
 *     the side of the chest, so an elbow drawn in to the waist stopped on the hull 27mm short of the
 *     pointer while the upper arm stood 19mm inside the chest, and behind the back 23mm, the trunk
 *     leaning 6-11cm away from its own arm (the touch matrix). The upper arm's probes nearer the
 *     shoulder than kArmpitShare of the way to the elbow are not asked (m_skinArmpit: there its skin
 *     runs into the chest's, the armpit's fold), and for the ELBOW and the upper arm's middle the
 *     torso's capsules yield as for the hand (IK_SKIN_NO_UPPER_ARM_TRUNK=1 is the A/B). The upper
 *     arm may sink kUpperArmTrunkGive, half a centimetre, into the trunk's skin — an arm pressed to
 *     the body; held at the skin itself, a reach across the belly ran out of arm and the trunk
 *     leaned after the hand. ONLY WHERE THE DRAG HAS HOLD OF THAT ARM'S ELBOW OR UPPER ARM, and NOT
 *     FOR AN ARM WITH A JOINED PIN IN IT (joined wrists, points at the wrists, a hand joined to a knee): elsewhere
 *     beginSkinDrag keeps the capsules for it (kSkinCoversUpperArm) — under a hand's drag the upper
 *     arm's rows on the chest carried the cursor's pull into the body, which leaned away from its
 *     own arm (IK_SKIN_UPPER_ARM_TRUNK_ANY_DRAG=1 is the A/B), and a tie holds the arm across the
 *     body, its upper arm held to the chest's skin turning every tied gesture of one generation
 *     into another (IK_SKIN_UPPER_ARM_TRUNK_JOINED=1). The dials stop at the skin. An arm that
 *     HANGS idle is none of the solve's unknowns and its post-step keeps the capsules;
 *   - a FOREARM or a HAND against the HEAD AND THE NECK (2026-12-07), the same way: the head's
 *     volume is ONE capsule from the base of the neck to the crown, as wide as the skull — the
 *     face and the forehead stand two to four centimetres outside it and the neck two to six
 *     inside, so a hand laid on a cheek, the forehead or the top of the head sank 7-45mm into it
 *     and a hand brought to the side of the neck stopped 17-64mm short (the touch matrix,
 *     tools/ikharness/realphases_matrix.cpp, on the eight reference rigs). The head's capsule
 *     yields for the hand, its riders and the forearm's own joints as the torso's do
 *     (IK_SKIN_NO_ARM_HEAD=1 is the A/B). AND THE FACE IS THE HEAD'S SKIN: the head bone's own
 *     skin is the scalp and little else — the cheeks, the lips, the jaw, the brows and the lids
 *     are the FACE RIG's bones' — so every bone under the head (the Jaw, Eye and Face roles, and
 *     the helpers below them) is part of the head and its skin part of the head's ONE field,
 *     rigid with the head as a carpal's is with its hand (the face is not posed). Without it the
 *     head's field had no face, and a hand passed through a cheek once the capsule stood down;
 *   - and, for a drag, EVERY part of two limbs that are PINNED TO EACH OTHER against every part of
 *     the other (the body volumes stand down between such limbs — maskOverlappingVolumes — because
 *     a capsule's keep-out and a tie's pull met in a contact that chattered; the skin itself is
 *     what tied limbs rest against).
 * Never two parts of one limb (a joint's own limits keep those apart; a fold's flesh is the fold
 * contact's), and never a thigh against the trunk (a deep hip flexion presses them together).
 *
 * A SKIN THAT GIVES (setSkinGive; 2026-12-04). A field may be handed a give — how far a limb may
 * sink into the skin at each of its points — and every reading that keeps a limb OUT of that skin
 * (the rows, the clamp, the dials' stop) then reads the field with its nodes raised by it: the
 * firm core under soft flesh. The soft body's breasts use it (armaturebreastcontact.cpp: a limb
 * may press into a breast as far as the breast can be moved out of its way, and no further); the
 * measures (skinGapToTrunk, skinTouches, the harness's) read the skin as built.
 *
 * WHAT A PAIR MAY KEEP. A pair that touches or overlaps AT BIND is allowed that much for good (the
 * shell is rigid skin and the rig is not: a heavy figure's hands may rest in her hips as built).
 * A pair of bones found overlapping WHEN A DRAG BEGINS — a pose made with the dials, a loaded pose,
 * limbs tied closer than their skin allows — is allowed the depth it is found at, and NO MORE:
 * its rows ask only that it go no deeper, and what the pair gives back (the limb drawn out again)
 * it does not get back (updateSkinAllowances, every tick). The body volumes exempt such a pair
 * from the whole drag instead; the difference is the one between "may pass through" and "may
 * stay as it is". (ONE depth for the pair, its deepest probe's — not a depth per probe: two hands
 * found with their fingers through each other were then locked finger by finger, no probe able to
 * move without another going deeper, and a tied hand pulled 15cm took the other 1cm along.)
 *
 * Qt-free (std + GLM).
 */

#include "ikrig.h"

#include "ikrig_constants.h"
#include "skinshell.h"
#include "envlever.h"
#include "parallelfor.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace pose {

namespace {

/// IK_NO_SKIN_SHELL: the A/B probe — no shell is built, and the self-collision is the body volumes' alone.
const bool kNoSkinShell = std::getenv("IK_NO_SKIN_SHELL") != nullptr;
/// IK_SKIN_TRACE: the groups, the pairs and the bind allowances as built; a drag's allowances.
const bool kTrace = std::getenv("IK_SKIN_TRACE") != nullptr;
/// IK_SKIN_CLAMP_WHOLE_PART: the A/B of skinClampNeed's near-the-joint rule — a dragged elbow's
/// or knee's whole segment carried with the target.
const bool kClampWholePart = std::getenv("IK_SKIN_CLAMP_WHOLE_PART") != nullptr;
/// IK_SKIN_WALK_TRACE: every step of the drag target's walk (clampOutOfSkin) — how far it is
/// from the cursor, what the skin pushed it back by and whose skin that was. What to read when a
/// dragged joint will not go where it is asked.
const bool kWalkTrace = std::getenv("IK_SKIN_WALK_TRACE") != nullptr;
/// The traces' note of what a clamp last met (skinClampNeed): whose skin, against whose.
thread_local int tlClampProbe = -1, tlClampField = -1;
/// Which of the body's core the last skinClampNeed call that was asked about the trunk met: the
/// limb of the pair rules (the trunk or the head), -1 for neither (clampOutOfSkin's pace reads it).
thread_local int tlClampCore = -1;
/// IK_SKIN_NO_JOINED: the A/B probe — two limbs pinned to each other get no pairs of their own.
const bool kNoJoinedPairs = std::getenv("IK_SKIN_NO_JOINED") != nullptr;
/// IK_SKIN_NO_DRAG_ALLOWANCE: the A/B probe — a pair found overlapping at a drag's start is pushed apart.
const bool kNoDragAllowance = std::getenv("IK_SKIN_NO_DRAG_ALLOWANCE") != nullptr;
/// IK_SKIN_LEGS_FEET_ONLY: the A/B probe — a leg that is dragged or turned is asked about by its
/// FOOT alone, as two legs that stand are (its knee, shin and thigh then meet the other leg at
/// the body volumes' capsules: a knee dragged into the other knee stands 15-50mm inside it).
const bool kLegsFeetOnly = std::getenv("IK_SKIN_LEGS_FEET_ONLY") != nullptr;
/// IK_SKIN_NO_ARM_TRUNK: the A/B probe — a forearm and a hand are kept out of the TRUNK by the
/// body volumes' capsules, as until 2026-12-04, and not by the trunk's own skin.
const bool kNoArmTrunk = std::getenv("IK_SKIN_NO_ARM_TRUNK") != nullptr;
/// IK_SKIN_NO_ARM_HEAD: the A/B probe — a forearm and a hand are kept out of the HEAD and the neck
/// by the head's one capsule, as until 2026-12-07, and not by their own skin.
const bool kNoArmHead = std::getenv("IK_SKIN_NO_ARM_HEAD") != nullptr || kNoArmTrunk;
/// IK_SKIN_LIMB_BY_SKIN: the A/B probe — a joint's limb is that of the nearest bone at or above it
/// that carries skin, as until 2026-12-07 (IkRig::skinLimbOf).
const bool kSkinLimbBySkin = std::getenv("IK_SKIN_LIMB_BY_SKIN") != nullptr;
/// IK_SKIN_CLAMP_HEAD_FINGERS: the drag target is placed for a hand's FINGERS against the head as
/// it is against the trunk (the rejected variant: see skinClampNeed).
const bool kClampHeadFingers = std::getenv("IK_SKIN_CLAMP_HEAD_FINGERS") != nullptr;
/// IK_SKIN_LEG_CAPSULES: the A/B probe — the leg capsules keep applying between the legs when a
/// leg is moved, as until 2026-12-06 (beside the skin, which answers for every part then).
const bool kLegCapsulesStay = std::getenv("IK_SKIN_LEG_CAPSULES") != nullptr;
/// IK_SKIN_LEGS_RIGID: the A/B probe — a thigh's flesh does not give to the other leg (m_skinLegSoft).
const bool kLegsRigid = std::getenv("IK_SKIN_LEGS_RIGID") != nullptr;
/// IK_SKIN_ARMS_HAND_ONLY: the A/B probe — an arm that is dragged or turned is asked about by its
/// HAND alone against the other arm, as until 2026-12-06, and the forearm capsules keep applying
/// between the two forearms (two wrists brought together stopped 5-7mm apart).
const bool kArmsHandOnly = std::getenv("IK_SKIN_ARMS_HAND_ONLY") != nullptr;
/// IK_SKIN_ARMS_NO_UPPER: the A/B probe — an arm that is dragged or turned adds each forearm
/// against the other FOREARM alone, not against the other upper arm, as before 2026-12-07.
const bool kArmsNoUpper = std::getenv("IK_SKIN_ARMS_NO_UPPER") != nullptr;
/// IK_SKIN_NO_UPPER_ARM_TRUNK: the A/B probe — the UPPER ARM is kept out of the trunk by the torso's
/// capsules alone, its elbow with it, as until 2026-12-08 (THE UPPER ARM AGAINST THE TRUNK, the
/// file comment: an elbow drawn in to the waist stopped on the hull 27mm short of the pointer with
/// the upper arm 19mm inside the chest, and the trunk leaned 6-11cm away from its own arm).
const bool kNoUpperArmTrunk = std::getenv("IK_SKIN_NO_UPPER_ARM_TRUNK") != nullptr;
/// THE ARMPIT IS NOT ASKED: of the upper arm's probes, those nearer the shoulder joint than this
/// share of the way to the elbow are no part of the upper arm's pair with the trunk (IK_SKIN_ARMPIT_SHARE).
/// There the arm's skin runs INTO the chest's — the armpit's fold, which closes flesh on flesh as the
/// arm comes down, as a folded knee's does — and its bind overlap would have made the pair's one
/// allowance (WHAT A PAIR MAY KEEP) as deep as the armpit, holding nothing anywhere else.
const float kArmpitShare = envOr("IK_SKIN_ARMPIT_SHARE", 0.4f);
/// THE UPPER ARM PRESSES INTO THE SIDE (IK_SKIN_UPPER_ARM_GIVE, m, figure-scaled): how far an
/// upper arm may sink into the trunk's skin — the two fleshes compressing, an arm laid along the
/// side of the chest or reaching across it. Held at the skin itself, a hand reached to the other
/// shoulder ran out with the upper arm on the chest and the trunk leaned away to make up for it.
const float kUpperArmTrunkGive = envOr("IK_SKIN_UPPER_ARM_GIVE", 0.006f);
/// IK_SKIN_UPPER_ARM_TRUNK_JOINED: the A/B probe of the rule's one exception — an arm with a
/// JOINED PIN in it (joined wrists, points at the wrists, a hand pinned to a knee) keeps the upper arm against the
/// trunk too, its capsules standing down, as in the first build of 2026-12-08 (see beginSkinDrag:
/// a tied arm's upper arm held on the chest's skin moved every tied gesture of one generation).
const bool kUpperArmTrunkJoined = std::getenv("IK_SKIN_UPPER_ARM_TRUNK_JOINED") != nullptr;
/// IK_SKIN_UPPER_ARM_TRUNK_ANY_DRAG: the A/B probe of the rule's scope — the upper arm against the
/// trunk in every drag, not only one that has hold of that arm's elbow or upper arm (see
/// beginSkinDrag: under a HAND's drag the upper arm's rows on the chest carried the cursor's pull
/// into the body, which leaned away from its own arm).
const bool kUpperArmTrunkAnyDrag = std::getenv("IK_SKIN_UPPER_ARM_TRUNK_ANY_DRAG") != nullptr;
/// IK_SKIN_CLAMP_PALM_ONLY: the A/B probe — against the trunk a dragged hand's target is placed
/// for its palm alone, its fingers and its forearm left to the solve's rows (skinClampNeed).
const bool kClampPalmOnly = std::getenv("IK_SKIN_CLAMP_PALM_ONLY") != nullptr;
/// A/B probe: a finger's skin is asked about against the OTHER ARM too (see IkRig::m_skinFinger).
const bool kFingersAgainstArms = std::getenv("IK_SKIN_FINGERS_VS_ARMS") != nullptr;
/// A/B probe: every probe within a field's reach is put to the field, as before the clusters
/// were asked about first (walkSkin). The answers are the same to the bit: this is the cost's A/B.
const bool kNoClusterCull = std::getenv("IK_SKIN_NO_CLUSTER_CULL") != nullptr;
/// A/B probe of THE UNITS ON THE POOL (walkSkin, 2026-12-08): the walk's (probe bone, field bone)
/// units are walked one after the other on the calling thread, as before. The answers are the same
/// to the bit (the finds are told in the units' order either way): this is the cost's A/B.
const bool kWalkSerial = std::getenv("IK_SKIN_WALK_SERIAL") != nullptr;
/// Fewer units than this are walked on the calling thread (waking the pool costs more than they do).
const int kWalkParallelLeast = envIntOr("IK_SKIN_WALK_PARALLEL_LEAST", 4);
/// IK_SKIN_NO_FINGER_ROWS_ON_TRUNK: a finger's skin makes no rows against the trunk — a COST
/// switch, not the default: such a row weighs a ten-thousandth of a plane row and holds nothing
/// (the drag target is placed for the fingers: skinClampNeed), and with both hands at the body
/// the fingers are an eighth of the walk's time; but a finger within the margin is also what
/// first counts a hand as touching (m_jsSkinEndTouched), and without it a hand taken in one
/// stroke from the hip to the top of the head jumped 103mm on one generation where it jumps 94.
const bool kFingerRowsAgainstTrunk = std::getenv("IK_SKIN_NO_FINGER_ROWS_ON_TRUNK") == nullptr;

// The limbs of the pair rules.
constexpr int kArmLeft = 0, kArmRight = 1, kLegLeft = 2, kLegRight = 3, kTrunk = 4, kHead = 5;
/// THE BODY'S CORE to an arm: the parts whose own skin a forearm and a hand are asked about, where
/// the body volumes' capsules stand down for them — the trunk, and the head with the neck.
inline bool armCore(int limb) {
    return (limb == kTrunk && !kNoArmTrunk) || (limb == kHead && !kNoArmHead);
}

/// THE THIGHS GIVE TO EACH OTHER (buildSkinLegGive): the other leg may sink into a thigh this share
/// of the flesh between the thigh's line and its skin (IK_SKIN_LEG_GIVE), at most kLegGiveMost (m,
/// figure-scaled), none toward the knee from kLegGiveKneeFrom to kLegGiveKneeGone of the way down.
constexpr float kLegGiveShare = 0.25f;
constexpr float kLegGiveMost = 0.03f;
constexpr float kLegGiveKneeFrom = 0.72f;
constexpr float kLegGiveKneeGone = 0.95f;
constexpr float kProbeCellLimb = 0.016f;  ///< A limb segment's probes: one per this (m, figure-scaled).
constexpr float kProbeCellEnd = 0.009f;   ///< A hand's and a foot's (their fingers and toes too).
constexpr float kBindTouch = 0.002f;      ///< A pair nearer than this at bind is allowed its bind depth ...
constexpr float kBindSlack = 0.002f;      ///< ... and this much more.
constexpr float kDragSlack = 0.0005f;     ///< A probe found inside at a drag's start is allowed its depth and this.
constexpr float kClusterCellLimb = 0.06f; ///< A limb segment's probes are parted into clusters of this size (m, figure-scaled) ...
constexpr float kClusterCellEnd = 0.03f;  ///< ... a hand's and a foot's of this; a finger bone's probes are one cluster.
constexpr float kMeasuredValidity = 0.5f; ///< skinDepth reads a depth only where the field is at least this much its bone's own skin.
constexpr float kRowBand = 0.001f;        ///< A cluster's row is kept while its probe is within this of the skin, or in it (m) ...
constexpr float kClampNearShare = 0.4f;   ///< Of a mid-limb joint's part, the drag clamp carries the skin within this share of the way to the next part's joint (skinClampNeed).
constexpr float kClampLeverLeast = 0.3f;  ///< Of a dragged hand's forearm against the trunk, the clamp reads the skin from this share of the way to the wrist on (skinClampNeed).
constexpr int   kRowsNear = 12;           ///< ... and a pair of parts keeps this many of its nearest clusters beyond that.
/// FINGERS GIVE. A finger's row weighs this share of a plane row (1e7 x 1e-4 = 1000 per m2): the
/// solve has no finger joint — fingers ride their hand — so a finger's row can only be answered
/// by the wrist, the arm and the body behind it, and held hard, a palm laid on a hip with its
/// relaxed fingers resting against the thigh leaned the whole trunk away (the head 58mm) while
/// the wrist stayed on its cursor. At this share a finger pressed a centimetre in asks about as
/// much as a tenth of the cursor's own bounded pull: it turns a free wrist away at once, it
/// rests a few millimetres in the flesh under a palm that is held flat, and it moves no body.
/// IK_SKIN_FINGER_SHARE is the lever.
const float kFingerRowShare = [] {
    const char* v = std::getenv("IK_SKIN_FINGER_SHARE");
    return v != nullptr && v[0] != '\0' ? static_cast<float>(std::atof(v)) : 1.0e-4f;
}();
/// ... and under a turn made by a dial (forward kinematics: the collision stop) a finger may sink
/// this deep before it stops the turn; the palm stops it at the skin.
const float kFingerGive = 0.010f;
/// The drag target's push out of the skin (IkRig::clampOutOfSkin) is given back this fast (m a tick,
/// figure-scaled): a hand lifted off a thigh it was pressed against trails its cursor by the push
/// for a few ticks, and a push that follows a turning hand cannot chase it.
const float kClampRelease = 0.004f;
/// THE WALK of the drag target (IkRig::clampOutOfSkin): its step (m, figure-scaled: under the
/// thinnest part a target may be walked through, a wrist), the most steps a tick, how much nearer
/// the target a step must get to count (a share of the step: under it the walk rests), and what a
/// walk that has fallen behind in free space makes up a tick (m: the pins' own pace).
constexpr float kSlideStep = 0.015f;
constexpr int   kSlideSteps = 40;
constexpr float kSlideLeastGain = 0.1f;
constexpr float kSlideCatchUp = 0.025f;
/// THE TARGET WAITS FOR ITS JOINT. Where skin has been met, the walk takes the target no further
/// from where the joint STANDS than this (m, figure-scaled). The walk carries the dragged joint's
/// own part and nothing else: a foot whose SHIN rests against the other leg, a hand whose forearm
/// lies on a thigh, is held back by rows the walk knows nothing of, and the target crept on along
/// the skin without it at kClampRelease a tick — 3, 8, 27cm ahead (the sweep: a heavy body's hand
/// across the lap rested 85mm from its target, a toon's 275) — to a place where the part, carried
/// there, stood deep inside the other from another side: pushed out the nearest way, the target
/// jumped 10cm back round the standing heel in one tick of a still hold and the foot after it
/// (107mm on a teen character). The palm ease's and the hanging foot's lesson a third time: a
/// target that eases from where IT was walks on while the joint stands held, and when the joint
/// can follow it follows all at once. IK_SKIN_WALK_NO_LEAD_CAP is the A/B.
/// A HAND'S AND A FOOT'S TARGET ONLY. A knee's or an elbow's drag is steered by how far its target
/// gets AHEAD of the joint (a knee's foot lets go by the target's RISE over 1-8cm; the goal the
/// solve is given is the target projected onto the limb's reach), so a target held 3cm from the
/// knee deadlocks it: a heavy character's knee, drawn up out of a kneel past the hand that hangs
/// beside it and asked 25cm up, rose 15mm for as long as the cap held every joint's target. (A
/// share-of-the-step test for 'deflected' was tried between the two: no threshold let the knee
/// through and still held a toon's hand, which slides at a shallow angle.)
constexpr float kSlideLead = 0.03f;
/// THE WALK AGAINST THE TRUNK (IkRig::clampOutOfSkin has why; the numbers are the body volumes'
/// walk's, ikrigvolumes.cpp): a cursor this far inside the trunk's skin (m, figure-scaled), or
/// with the body ending within kTrunkThin times its depth the other way, is DEEP; along the skin
/// toward a deep cursor the target travels kTrunkSlideGain times what the cursor moved, and toward
/// a shallow one kTrunkShallowPace a tick more once the cursor stands (in full under kTrunkStill
/// of cursor travel a tick, none from kTrunkMoving).
constexpr float kTrunkDeep = 0.08f;
constexpr float kTrunkThin = 2.0f;
constexpr float kTrunkSlideGain = 2.0f;
/// ... and against the HEAD (m a tick, figure-scaled): see clampOutOfSkin.
const float kHeadShallowPace = [] {
    const char* v = std::getenv("IK_SKIN_HEAD_SHALLOW_PACE");
    return v != nullptr ? static_cast<float>(std::atof(v)) : 0.010f;
}();
const bool  kHeadPaceAsTrunk = std::getenv("IK_SKIN_HEAD_PACE_AS_TRUNK") != nullptr;
const bool  kHeadWalkNeverStalls = std::getenv("IK_SKIN_HEAD_WALK_NEVER_STALLS") != nullptr; // A/B probe (clampOutOfSkin)
/// IK_SKIN_TRUNK_WALK_NEVER_STALLS: the A/B probe of the stall rule on the TRUNK (2026-12-08) — the
/// head's alone, as the rule was built (clampOutOfSkin).
const bool  kTrunkWalkNeverStalls = std::getenv("IK_SKIN_TRUNK_WALK_NEVER_STALLS") != nullptr;
/// A FOREARM'S GIVE AGAINST THE HEAD — NONE (walkSkin's allowance; IK_SKIN_FOREARM_HEAD_GIVE=<m>
/// is the lever): how far a forearm's skin may stand in the head's before a row holds it out (m,
/// figure-scaled). Built at a centimetre on 2026-12-07, while the forearm had no say in where the
/// drag target is placed against the head: a hand laid on top of the head has its forearm against
/// the side of it, the forearm props the wrist, and held out exactly the hand hung centimetres
/// over the crown. With the forearm back in the target's placing (skinClampNeed's lever) the hand
/// comes down within 5mm of the crown on every one of twelve strokes with no give at all — and
/// the give's cost was a wrist 5-8mm INTO the forehead on four of the eight reference rigs (a
/// hand laid on the forehead or the chin presses with the heel of the hand). So it is 0, and the
/// lever stays for the look.
const float kForearmHeadGive = [] {
    const char* v = std::getenv("IK_SKIN_FOREARM_HEAD_GIVE");
    return v != nullptr ? static_cast<float>(std::atof(v)) : 0.0f;
}();

/// How far under the head's skin a cursor is DEEP in the head (m, figure-scaled): the core a hand's
/// length across in the middle of it, from which there is no one way out (clampOutOfSkin).
constexpr float kHeadDeep = 0.065f;
/// The most the walk's answer is let down onto the head's skin in one tick (m, figure-scaled).
constexpr float kHeadSettleMost = 0.01f;
/// skinOverHeadPoint, for a point UNDER the head's skin and a caller that asks: the cosine between
/// the line from the middle of the part and the skin's own way out where the line crosses it —
/// up to kOverGrazing "the skin over the point" is the nearest skin, from kOverSquare the skin
/// on the line, and a blend of the two places between.
constexpr float kOverGrazing = 0.35f;
constexpr float kOverSquare = 0.7f;
/// skinOverHeadPoint, for a caller that lays a palm on the place: the line from the middle of the
/// part is followed out until it stands kOverHover clear of the skin (m, figure-scaled) and
/// meets none of the same part's flesh for kOverPocketSteps more (of 5mm, figure-scaled: 3.5cm)
/// — the slit between the lips and the bubble the field has behind them are gaps in the flesh
/// and no skin — and the way the skin faces is read that far off it.
/// IK_SKIN_OVER_FIRST_CROSSING=1 is the A/B of the whole reading: the first skin the line comes
/// to, the field's slope at the skin itself; IK_SKIN_OVER_NORMAL_AT_SKIN=1 of the slope alone.
constexpr float kOverHover = 0.010f;
constexpr int   kOverPocketSteps = 7;
const bool      kOverFirstCrossing = std::getenv("IK_SKIN_OVER_FIRST_CROSSING") != nullptr;
const bool      kOverNormalAtSkin = std::getenv("IK_SKIN_OVER_NORMAL_AT_SKIN") != nullptr;
/// ON THE HEAD, UNDER A CURSOR THAT STANDS, A WALK THAT COMES NO NEARER COMES NO FURTHER IN
/// (clampOutOfSkin): after this many ticks with no new nearest place — nearer by kHeadProgress (m,
/// figure-scaled) — to where it is going.
const int       kHeadStallTicks = [] {
    const char* v = std::getenv("IK_SKIN_HEAD_STALL_TICKS");
    return v != nullptr ? std::atoi(v) : 12;
}();
constexpr float kHeadProgress = 0.0005f;
/// How far the head must hold the walk's answer back from the cursor for an answer that was on
/// the head to stay "on the head" through a tick with no pushed step (m, figure-scaled).
constexpr float kOnHeadHeld = 0.005f;

/// IK_SKIN_HEAD_AIM_AT_CURSOR: the A/B probe — round the head the drag target's walk heads for the
/// cursor itself and nothing else, as round the trunk: stuck against the side of the head it
/// never sets out for the place on the skin over the cursor (a hand taken to the top of the head
/// in one stroke then stays against the temple).
const bool  kHeadAimAtCursor = std::getenv("IK_SKIN_HEAD_AIM_AT_CURSOR") != nullptr;
/// IK_SKIN_HEAD_AHEAD_BY_NEED=1: A/B — the head's rules of the drag target's walk hold wherever the
/// head's or the neck's skin is what puts the hand out most, whichever part the cursor is under.
const bool  kHeadAheadByNeed = std::getenv("IK_SKIN_HEAD_AHEAD_BY_NEED") != nullptr;
/// ... and how far from that place the walk must be stuck to set out for it (m, figure-scaled;
/// IK_SKIN_HEAD_ROUND_FROM): further than a feature of a face is wide. At 4cm a hand brought up
/// under a chin set out round it to its front and was still on its way when an 80-tick hold
/// ended (one reference rig: the touch matrix's rest row); at 6 and at 8 no held hand does, and
/// the temple is ten from the crown.
const float kHeadRoundFrom = [] {
    const char* v = std::getenv("IK_SKIN_HEAD_ROUND_FROM");
    return v != nullptr ? static_cast<float>(std::atof(v)) : 0.06f;
}();
const float kTrunkShallowPace = [] {
    const char* v = std::getenv("IK_SKIN_WALK_TRUNK_PACE"); // (m a tick: the lever)
    return v != nullptr && v[0] != 0 ? static_cast<float>(std::atof(v)) : 0.025f;
}();
const float kClampLeverTry = [] {
    const char* v = std::getenv("IK_SKIN_CLAMP_LEVER"); // (a share of the forearm: the lever)
    return v != nullptr && v[0] != 0 ? static_cast<float>(std::atof(v)) : -1.0f;
}();
constexpr float kTrunkStill = 0.001f;
constexpr float kTrunkMoving = 0.004f;
const bool      kTrunkAsLimb = std::getenv("IK_SKIN_WALK_TRUNK_AS_LIMB") != nullptr;
const bool      kNoSlideLead = std::getenv("IK_SKIN_WALK_NO_LEAD_CAP") != nullptr;
/// A pair of parts keeps this many of its nearest FINGER bones beyond the band (kRowsNear's twin).
const int kFingerRowsNear = 4;

std::uint64_t pairKey(int probeBone, int fieldBone) {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(probeBone)) << 32) | static_cast<std::uint32_t>(fieldBone);
}

/// IK_SKIN_TIME_TRACE: printed when the process ends — how often each reader asked the shell,
/// how long that took in all, and how many probes the walk reached, read in full and found within the
/// margin (its inner cost); and one line of the running totals at every drag's start, so that one
/// drag's share is the difference of two.
struct SkinTimeTrace {
    const bool             on = std::getenv("IK_SKIN_TIME_TRACE") != nullptr;
    std::atomic<long long> calls[3]{}, nanos[3]{}, sampled{0}, reached{0}, asked{0}, within{0};
    /// One line of the totals so far (at every drag's start: a scenario's own share is the difference of two).
    void soFar() const {
        std::fprintf(stderr, "[skin-time] so far: contacts %lld calls %.1f ms; probes reached %lld, read in full %lld, within the margin %lld\n",
                     calls[0].load(), static_cast<double>(nanos[0].load()) * 1.0e-6, reached.load(), sampled.load(), within.load());
    }
    ~SkinTimeTrace() {
        if (!on) {
            return;
        }
        static const char* const names[3] = {"contacts (the solve's rows)", "clamp (the drag target)", "depth (measures, the dials' stop)"};
        for (int i = 0; i < 3; ++i) {
            std::fprintf(stderr, "[skin-time] %-34s %8lld calls, %9.1f ms, %.1f us a call\n", names[i], calls[i].load(),
                         static_cast<double>(nanos[i].load()) * 1.0e-6,
                         calls[i].load() > 0 ? static_cast<double>(nanos[i].load()) * 1.0e-3 / static_cast<double>(calls[i].load()) : 0.0);
        }
        std::fprintf(stderr, "[skin-time] probes within a field's reach %lld, put to the field %lld, read in full %lld, within the margin %lld\n", reached.load(),
                     asked.load(), sampled.load(), within.load());
    }
};
SkinTimeTrace gSkinTime;

/// Times one call of a reader for SkinTimeTrace (nothing when the trace is off).
struct SkinTimed {
    explicit SkinTimed(int which) : m_which(which) {
        if (gSkinTime.on) {
            m_began = std::chrono::steady_clock::now();
        }
    }
    ~SkinTimed() {
        if (gSkinTime.on) {
            gSkinTime.calls[m_which].fetch_add(1, std::memory_order_relaxed);
            gSkinTime.nanos[m_which].fetch_add(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - m_began).count(), std::memory_order_relaxed);
        }
    }
    int                                   m_which;
    std::chrono::steady_clock::time_point m_began;
};

} // namespace

IkRig::SkinPart IkRig::skinPartOf(RigRole role) {
    switch (role) {
    case RigRole::Hips:
    case RigRole::Pelvis:
    case RigRole::Spine:
    case RigRole::Pectoral:
    case RigRole::Collar:
        return SkinPart::Trunk;
    case RigRole::Neck:
    case RigRole::Head:
        return SkinPart::Head;
    case RigRole::UpperArm:
    case RigRole::UpperArmTwist:
        return SkinPart::UpperArm;
    case RigRole::Forearm:
    case RigRole::ForearmTwist:
        return SkinPart::Forearm;
    case RigRole::Hand:
    case RigRole::Carpal:
    case RigRole::Finger:
        return SkinPart::Hand;
    case RigRole::Thigh:
    case RigRole::ThighTwist:
        return SkinPart::Thigh;
    case RigRole::Shin:
    case RigRole::ShinTwist:
        return SkinPart::Shin;
    case RigRole::Foot:
    case RigRole::Heel:
    case RigRole::Metatarsal:
    case RigRole::Ball:
    case RigRole::Toe:
        return SkinPart::Foot;
    default:
        return SkinPart::None;
    }
}

void IkRig::buildSkinShell(const std::vector<BodyMeshPoint>* mesh) {
    m_skin.reset();
    m_skinGroups.clear();
    m_skinGroupOf.clear();
    m_skinGroupByRole.clear();
    m_skinFinger.clear();
    m_skinArmpit.clear();
    m_skinEndJoint.clear();
    m_skinClampState.clear();
    m_skinPairs.clear();
    m_skinLegPairs.clear();
    m_skinArmExtra.clear();
    m_skinMovedPairs.clear();
    m_skinEveryPair.clear();
    m_dragSkinPairs.clear();
    m_skinBindAllow.clear();
    m_skinDragAllow.clear();
    m_skinFirm.clear();
    const std::size_t n = m_bindPos.size();
    if (kNoSkinShell || mesh == nullptr || mesh->empty() || !m_roles.built() || !m_roles.complete() || n == 0) {
        return; // (a rig the roles could not place has no parts to pair)
    }
    // 1. Each bone's part and limb, by its role. A bone the standard has no role for (a helper, a
    //    game rig's share bone) that hangs in a limb is part of what it hangs from: its skin is
    //    that part's, carried with the nearest placed bone above it.
    std::vector<SkinPart> part(n, SkinPart::None);
    std::vector<int>      limb(n, -1);
    std::vector<int>      placed(n, -1); // the bone itself, or the nearest placed bone above an unplaced one
    // (The FACE RIG's bones are the head's since 2026-12-07 — see the file comment; under the A/B
    // probe they have no part, as before.)
    const auto partOfRole = [](RigRole role) {
        if (!kNoArmHead && (role == RigRole::Jaw || role == RigRole::Eye || role == RigRole::Face)) {
            return SkinPart::Head;
        }
        return skinPartOf(role);
    };
    for (std::size_t i = 0; i < n; ++i) {
        if (!m_bodyNode[i]) {
            continue;
        }
        const RigRoleTag& tag = m_roles.tag(static_cast<int>(i));
        SkinPart          p = partOfRole(tag.role);
        int               from = static_cast<int>(i);
        if (p == SkinPart::None && (tag.role == RigRole::Helper || tag.role == RigRole::Other)) {
            for (int cur = m_parents[i]; cur >= 0 && m_bodyNode[static_cast<std::size_t>(cur)]; cur = m_parents[static_cast<std::size_t>(cur)]) {
                const RigRoleTag& up = m_roles.tag(cur);
                if (partOfRole(up.role) != SkinPart::None) {
                    p = partOfRole(up.role);
                    from = cur;
                    break;
                }
                if (up.role != RigRole::Helper && up.role != RigRole::Other) {
                    break; // (under the face rig, or outside the body)
                }
            }
        }
        if (p == SkinPart::None) {
            continue;
        }
        const RigSide side = m_roles.side(from);
        part[i] = p;
        placed[i] = from;
        switch (p) {
        case SkinPart::Trunk:
            limb[i] = kTrunk;
            break;
        case SkinPart::Head:
            limb[i] = kHead;
            break;
        case SkinPart::UpperArm:
        case SkinPart::Forearm:
        case SkinPart::Hand:
            limb[i] = side == RigSide::Left ? kArmLeft : side == RigSide::Right ? kArmRight : -1;
            break;
        default:
            limb[i] = side == RigSide::Left ? kLegLeft : side == RigSide::Right ? kLegRight : -1;
            break;
        }
        if (limb[i] < 0) {
            part[i] = SkinPart::None; // (a limb's bone with no side: not placed after all)
        }
    }
    // 2. Whose FIELD a bone's skin is part of, and whether it is PROBED.
    SkinShellInput in;
    in.bindPos = &m_bindPos;
    in.children = &m_children;
    in.mesh = mesh;
    in.sizeScale = m_sizeScale;
    in.fieldOf.assign(n, -1);
    in.probeCell.assign(n, 0.0f);
    in.clusterCell.assign(n, 0.0f);
    // (THE HEAD's field is made of the skin that shows: with the face rig's skin it carries the
    // eyeballs, the teeth and the inside of the mouth — SkinShellInput::outerOnly.)
    in.outerOnly.assign(n, 0);
    if (const int head = m_roles.find(RigRole::Head); head >= 0) {
        in.outerOnly[static_cast<std::size_t>(head)] = 1;
    }
    for (std::size_t i = 0; i < n; ++i) {
        if (part[i] == SkinPart::None) {
            continue;
        }
        const RigRole role = m_roles.role(placed[i]);
        const RigSide side = m_roles.side(placed[i]);
        // A FINGER's skin is probed and makes no field (a finger is thinner than a field's grid,
        // and curls into a fist with joints of its own); a carpal's is the hand's — one palm; a
        // heel bone's is the foot's; the TOES' is the ball's — one forefoot: the ball's own skin is
        // the strip between the toes, too little to stand as a surface, and toes barely move
        // against it; an unplaced bone's is the field of the bone it hangs from.
        int owner = placed[i];
        if (role == RigRole::Finger) {
            owner = -1;
        } else if (role == RigRole::Toe) {
            owner = m_roles.find(RigRole::Ball, side);
        } else if (role == RigRole::Carpal) {
            owner = m_roles.find(RigRole::Hand, side);
        } else if (role == RigRole::Jaw || role == RigRole::Eye || role == RigRole::Face) {
            const int head = m_roles.find(RigRole::Head);
            owner = head >= 0 ? head : owner; // (the face: one skin with the head, rigid with it)
        } else if (role == RigRole::Heel) {
            owner = m_roles.find(RigRole::Foot, side);
        }
        in.fieldOf[i] = owner;
        if (limb[i] >= kArmLeft && limb[i] <= kLegRight) {
            const bool end = part[i] == SkinPart::Hand || part[i] == SkinPart::Foot;
            in.probeCell[i] = (end ? kProbeCellEnd : kProbeCellLimb) * m_sizeScale;
            in.clusterCell[i] = role == RigRole::Finger ? 0.0f : (end ? kClusterCellEnd : kClusterCellLimb) * m_sizeScale;
        }
    }
    m_skin = SkinShell::build(in);
    if (!m_skin) {
        return;
    }
    // 3. The groups: a limb's part, by side — the bones of it that are probed and those that carry a field.
    m_skinGroupOf.assign(n, -1);
    m_skinFinger.assign(n, 0);
    m_skinEndJoint.assign(n, -1);
    for (std::size_t i = 0; i < n; ++i) {
        if (part[i] != SkinPart::Hand && part[i] != SkinPart::Foot) {
            continue;
        }
        const RigRole end = part[i] == SkinPart::Hand ? RigRole::Hand : RigRole::Foot;
        for (int cur = static_cast<int>(i); cur >= 0 && part[static_cast<std::size_t>(cur)] == part[i]; cur = m_parents[static_cast<std::size_t>(cur)]) {
            if (m_roles.role(cur) == end) {
                m_skinEndJoint[i] = cur;
                break;
            }
        }
    }
    // ... and THE ARMPIT (kArmpitShare): per probe of an upper arm's bone, whether it lies nearer
    // the shoulder joint than that share of the way to the elbow — no part of the pair with the
    // trunk (walkSkin). (Bind places: a bind is translation-only, so a probe's place in its bone's
    // frame is its offset from the bone's joint in the world.)
    m_skinArmpit.assign(n, {});
    for (std::size_t i = 0; i < n && !kNoUpperArmTrunk; ++i) {
        if (part[i] != SkinPart::UpperArm || m_skin->probes(static_cast<int>(i)).empty()) {
            continue;
        }
        const RigSide side = m_roles.side(placed[i]);
        const int     shoulder = m_roles.find(RigRole::UpperArm, side);
        const int     elbow = m_roles.find(RigRole::Forearm, side);
        if (shoulder < 0 || elbow < 0) {
            continue;
        }
        const glm::vec3  s = m_bindPos[static_cast<std::size_t>(shoulder)];
        const glm::vec3  se = m_bindPos[static_cast<std::size_t>(elbow)] - s;
        const float      len2 = glm::dot(se, se);
        const auto&      probes = m_skin->probes(static_cast<int>(i));
        std::vector<char>& mask = m_skinArmpit[i];
        mask.assign(probes.size(), 0);
        for (std::size_t k = 0; k < probes.size() && len2 > 1.0e-8f; ++k) {
            const glm::vec3 p = m_bindPos[i] + probes[k];
            mask[k] = glm::dot(p - s, se) / len2 < kArmpitShare ? 1 : 0;
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        if (part[i] == SkinPart::None) {
            continue;
        }
        m_skinFinger[i] = m_roles.role(placed[i]) == RigRole::Finger ? 1 : 0;
        const bool probed = !m_skin->probes(static_cast<int>(i)).empty();
        const bool fielded = !m_skin->field(static_cast<int>(i)).empty();
        if (!probed && !fielded) {
            continue;
        }
        int group = -1;
        for (std::size_t g = 0; g < m_skinGroups.size(); ++g) {
            if (m_skinGroups[g].limb == limb[i] && m_skinGroups[g].part == part[i]) {
                group = static_cast<int>(g);
                break;
            }
        }
        if (group < 0) {
            group = static_cast<int>(m_skinGroups.size());
            m_skinGroups.push_back({});
            m_skinGroups.back().limb = limb[i];
            m_skinGroups.back().part = part[i];
        }
        m_skinGroupOf[i] = group;
        if (probed) {
            m_skinGroups[static_cast<std::size_t>(group)].probed.push_back(static_cast<int>(i));
        }
        if (fielded) {
            m_skinGroups[static_cast<std::size_t>(group)].fielded.push_back(static_cast<int>(i));
        }
    }
    //    ... and, per bone, the group of its limb's part by its ROLE, skin of its own or none (skinLimbOf).
    m_skinGroupByRole.assign(n, -1);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t g = 0; part[i] != SkinPart::None && g < m_skinGroups.size(); ++g) {
            if (m_skinGroups[g].limb == limb[i] && m_skinGroups[g].part == part[i]) {
                m_skinGroupByRole[i] = static_cast<int>(g);
                break;
            }
        }
    }
    // 4. The pairs (the file comment's rules): the probes of the first group against the fields of the second.
    for (std::size_t a = 0; a < m_skinGroups.size(); ++a) {
        for (std::size_t b = 0; b < m_skinGroups.size(); ++b) {
            if (skinPairRule(m_skinGroups[a], m_skinGroups[b], false)) {
                m_skinPairs.emplace_back(static_cast<int>(a), static_cast<int>(b));
            }
        }
    }
    //    ... and the pairs of a leg that is MOVED (dragged: beginSkinDrag; turned by a dial: skinDepth
    //    with its `moved`): those, and every part of the two legs against every part of the other.
    m_skinLegPairs = m_skinPairs;
    for (std::size_t a = 0; a < m_skinGroups.size(); ++a) {
        for (std::size_t b = 0; b < m_skinGroups.size(); ++b) {
            const bool                legs = (m_skinGroups[a].limb == kLegLeft || m_skinGroups[a].limb == kLegRight) &&
                                             (m_skinGroups[b].limb == kLegLeft || m_skinGroups[b].limb == kLegRight);
            const std::pair<int, int> pair(static_cast<int>(a), static_cast<int>(b));
            if (legs && !kLegsFeetOnly && skinPairRule(m_skinGroups[a], m_skinGroups[b], true) &&
                std::find(m_skinLegPairs.begin(), m_skinLegPairs.end(), pair) == m_skinLegPairs.end()) {
                m_skinLegPairs.push_back(pair);
            }
        }
    }
    //    ... and the pairs of an ARM that is moved: each FOREARM against the other, and against
    //    the other UPPER ARM (the hand is asked about the other arm always). Two upper arms stay
    //    the capsules'.
    for (std::size_t a = 0; a < m_skinGroups.size() && !kArmsHandOnly; ++a) {
        for (std::size_t b = 0; b < m_skinGroups.size(); ++b) {
            const SkinGroup&          probes = m_skinGroups[a];
            const SkinGroup&          fields = m_skinGroups[b];
            const bool                arms = (probes.limb == kArmLeft || probes.limb == kArmRight) && (fields.limb == kArmLeft || fields.limb == kArmRight);
            const std::pair<int, int> pair(static_cast<int>(a), static_cast<int>(b));
            // (... AND EACH FOREARM AGAINST THE OTHER UPPER ARM, both ways — 2026-12-07,
            // IK_SKIN_ARMS_NO_UPPER is the A/B: the upper arm's capsule stands at its median
            // radius, inside the skin of a full or a muscular arm, and with the arms crossed a
            // forearm sank 13-32mm into the other upper arm on eight characters of the sweep and
            // 7-10 on four of the reference rigs (the touch matrix). The capsules stay beside the
            // skin here — they hold where they stand outside it — so this only adds.)
            const bool forearms = probes.part == SkinPart::Forearm && fields.part == SkinPart::Forearm;
            const bool withUpper = !kArmsNoUpper && ((probes.part == SkinPart::Forearm && fields.part == SkinPart::UpperArm) ||
                                                     (probes.part == SkinPart::UpperArm && fields.part == SkinPart::Forearm));
            if (arms && (forearms || withUpper) && skinPairRule(probes, fields, true) &&
                std::find(m_skinPairs.begin(), m_skinPairs.end(), pair) == m_skinPairs.end()) {
                m_skinArmExtra.push_back(pair);
            }
        }
    }
    m_skinMovedPairs = m_skinLegPairs;
    m_skinMovedPairs.insert(m_skinMovedPairs.end(), m_skinArmExtra.begin(), m_skinArmExtra.end());
    //    ... and where the shell now answers for an arm against the TORSO, the torso's capsules stand
    //    down for the readers that read the skin too (BodyVolume::skinCovers): the hand's joint, its
    //    riders and the forearm's middle. The ELBOW stays the capsules' — it is the upper arm's end,
    //    and the upper arm against the ribs is theirs.
    //    ... and between the two LEGS where a leg is moved (2026-12-06), where the skin answers for
    //    every part of one against every part of the other, the leg capsules of the one stand down
    //    for the other's joints, segments and riders in the same readers: their rows' flesh margin
    //    stands off the skin, and with the thighs' flesh giving (buildSkinLegGive) the capsules
    //    would stop the knees before the skin did.
    const auto hasProbes = [&](std::size_t i) {
        // (... where that part of that limb HAS skin to ask with: a carpal with no skin of its own
        // is still the hand's, and the hand's probes answer for it.)
        for (const SkinGroup& group : m_skinGroups) {
            if (group.limb == limb[i] && group.part == part[i] && !group.probed.empty()) {
                return true;
            }
        }
        return false;
    };
    for (BodyVolume& v : m_bodyVolumes) {
        v.skinCovers.clear();
        if (v.a < 0 || static_cast<std::size_t>(v.a) >= n || v.applies.size() != n) {
            continue;
        }
        const SkinPart volumePart = part[static_cast<std::size_t>(v.a)];
        const int      volumeLimb = limb[static_cast<std::size_t>(v.a)];
        const bool     trunkVolume = volumePart == SkinPart::Trunk;
        const bool     headVolume = volumePart == SkinPart::Head; // (the one capsule from the neck's base to the crown)
        const bool     legVolume = volumeLimb == kLegLeft || volumeLimb == kLegRight;
        const bool     forearmVolume = (volumeLimb == kArmLeft || volumeLimb == kArmRight) && volumePart == SkinPart::Forearm;
        for (std::size_t i = 0; i < n; ++i) {
            if (v.applies[i] == 0) {
                continue;
            }
            const bool arm = limb[i] == kArmLeft || limb[i] == kArmRight;
            const bool leg = limb[i] == kLegLeft || limb[i] == kLegRight;
            char       covers = 0;
            if (((trunkVolume && !kNoArmTrunk) || (headVolume && !kNoArmHead)) && arm &&
                (part[i] == SkinPart::Hand || (part[i] == SkinPart::Forearm && m_roles.role(placed[i]) != RigRole::Forearm))) {
                covers = kSkinCoversAlways; // (an arm against the torso or the head)
            } else if (trunkVolume && !kNoArmTrunk && !kNoUpperArmTrunk && arm &&
                       ((part[i] == SkinPart::Forearm && m_roles.role(placed[i]) == RigRole::Forearm) ||
                        (part[i] == SkinPart::UpperArm && m_roles.role(placed[i]) != RigRole::UpperArm))) {
                covers = kSkinCoversUpperArm; // (THE ELBOW and the upper arm's middle against the TORSO: the upper arm's own skin answers since 2026-12-08 — against the head the capsule stays; not for an arm with a joined pin: beginSkinDrag)
            } else if (legVolume && leg && limb[i] != volumeLimb && !kLegsFeetOnly && !kLegCapsulesStay) {
                covers = kSkinCoversMovedLegs; // (one leg against the other, where a leg is moved)
            } else if (forearmVolume && arm && limb[i] != volumeLimb && !kArmsHandOnly &&
                       (part[i] == SkinPart::Hand || (part[i] == SkinPart::Forearm && m_roles.role(placed[i]) != RigRole::Forearm))) {
                covers = kSkinCoversMovedArms; // (a wrist or a forearm against the other forearm, where an arm is moved — the elbow stays the capsules')
            }
            if (covers != 0 && hasProbes(i)) {
                if (v.skinCovers.empty()) {
                    v.skinCovers.assign(n, 0);
                }
                v.skinCovers[i] = covers;
            }
        }
    }
    buildSkinLegGive();
    // 5. What each pair of bones may keep of the bind pose: nearer than a touch there, it is allowed
    //    the depth it has (and a little more) for good.
    std::vector<glm::mat3>            rest(n, glm::mat3(1.0f));
    std::vector<std::pair<int, int>>& every = m_skinEveryPair; // (every pair a drag of joined limbs may ask about too: their allowances with the rest)
    for (std::size_t a = 0; a < m_skinGroups.size(); ++a) {
        for (std::size_t b = 0; b < m_skinGroups.size(); ++b) {
            if (skinPairRule(m_skinGroups[a], m_skinGroups[b], true)) {
                every.emplace_back(static_cast<int>(a), static_cast<int>(b));
            }
        }
    }
    walkSkin(m_bindPos, rest, kBindTouch * m_sizeScale, every, false, false, nullptr, nullptr, false,
             [&](int probeBone, int fieldBone, int, const glm::vec3&, const glm::vec3&, const glm::vec3&, const glm::vec3&, float d, float, float, float) {
                 float& allowed = m_skinBindAllow[pairKey(probeBone, fieldBone)];
                 allowed = std::max(allowed, -d + kBindSlack * m_sizeScale);
             });
    if (std::getenv("IK_SKIN_HULL_TRACE") != nullptr) {
        // IK_SKIN_HULL_TRACE: WHERE THE BODY VOLUMES STAND OFF THE SKIN. Round the trunk at bind,
        // every 4cm of height and 30 degrees (0 = her front, 90 = her left, 180 = her back): how
        // far from the trunk's axis the SKIN is, and how much further out a hand's joint is
        // stopped by the torso's capsules with its clearance. A palm lying on the skin has its
        // wrist a centimetre and a half off it: a stand-off of 4cm is a hand that cannot be laid
        // there, one under 0.5 a hand that sinks in.
        const int hand = m_roles.find(RigRole::Hand, RigSide::Left);
        const int low = m_pelvis, high = m_neckBase;
        if (hand >= 0 && low >= 0 && high >= 0) {
            const glm::vec3 bottom = m_bindPos[static_cast<std::size_t>(low)], top = m_bindPos[static_cast<std::size_t>(high)];
            std::fprintf(stderr, "[skin-hull] height(mm)  angle: skin radius / the hand's stand-off beyond it (mm)\n");
            for (float y = bottom.y - 0.12f * m_sizeScale; y <= top.y + 0.001f; y += 0.04f * m_sizeScale) {
                const float     s = glm::clamp((y - bottom.y) / std::max(1.0e-4f, top.y - bottom.y), 0.0f, 1.0f);
                const glm::vec3 axis(glm::mix(bottom.x, top.x, s), y, glm::mix(bottom.z, top.z, s));
                std::fprintf(stderr, "[skin-hull] %5.0f ", y * 1000.0f);
                for (int deg = 0; deg < 360; deg += 30) {
                    const float     a = glm::radians(static_cast<float>(deg));
                    const glm::vec3 dir(std::sin(a), 0.0f, std::cos(a));
                    float           skinAt = -1.0f, hullAt = -1.0f;
                    for (float r = 0.45f * m_sizeScale; r > 0.0f && (skinAt < 0.0f || hullAt < 0.0f); r -= 0.002f) {
                        const glm::vec3 p = axis + dir * r;
                        if (hullAt < 0.0f && clampJointOutOfVolumes(hand, p, m_bindPos) != p) {
                            hullAt = r;
                        }
                        if (skinAt < 0.0f) {
                            for (const SkinGroup& group : m_skinGroups) {
                                if (group.limb != kTrunk) {
                                    continue;
                                }
                                for (const int b : group.fielded) {
                                    float     d = 0.0f, validity = 0.0f, slope = 1.0f;
                                    glm::vec3 out(0.0f);
                                    if (m_skin->field(b).sample(p - m_bindPos[static_cast<std::size_t>(b)], d, out, validity, slope) && d <= 0.0f &&
                                        validity >= kMeasuredValidity) {
                                        skinAt = r;
                                    }
                                }
                            }
                        }
                    }
                    std::fprintf(stderr, " %3d:%3.0f/%+4.0f", deg, skinAt * 1000.0f, skinAt < 0.0f || hullAt < 0.0f ? 0.0f : (hullAt - skinAt) * 1000.0f);
                }
                std::fprintf(stderr, "\n");
            }
        }
    }
    if (kTrace) {
        static const char* const partNames[] = {"none", "trunk", "head", "upper arm", "forearm", "hand", "thigh", "shin", "foot"};
        static const char* const limbNames[] = {"L arm", "R arm", "L leg", "R leg", "trunk", "head"};
        for (std::size_t g = 0; g < m_skinGroups.size(); ++g) {
            std::fprintf(stderr, "[skin] group %zu: %s %s — %zu probed bones, %zu fields\n", g, limbNames[m_skinGroups[g].limb],
                         partNames[static_cast<int>(m_skinGroups[g].part)], m_skinGroups[g].probed.size(), m_skinGroups[g].fielded.size());
        }
        std::fprintf(stderr, "[skin] %zu pairs of parts (%zu between joined limbs); %zu pairs of bones touch at bind\n", m_skinPairs.size(),
                     every.size(), m_skinBindAllow.size());
        for (const auto& [key, allowed] : m_skinBindAllow) {
            std::fprintf(stderr, "[skin]   bind: bone %d in bone %d's skin, allowed %.1f mm\n", static_cast<int>(key >> 32),
                         static_cast<int>(key & 0xffffffffu), allowed * 1000.0f);
        }
    }
}

bool IkRig::skinPairRule(const SkinGroup& probes, const SkinGroup& fields, bool joined) {
    if (probes.probed.empty() || fields.fielded.empty() || probes.limb == fields.limb) {
        return false; // (nothing to ask, or two parts of one limb)
    }
    const bool probeArm = probes.limb == kArmLeft || probes.limb == kArmRight;
    const bool probeLeg = probes.limb == kLegLeft || probes.limb == kLegRight;
    const bool fieldArm = fields.limb == kArmLeft || fields.limb == kArmRight;
    const bool fieldLeg = fields.limb == kLegLeft || fields.limb == kLegRight;
    if (!probeArm && !probeLeg) {
        return false; // (the trunk and the head are asked ABOUT, never asking: the limbs' probes come to them)
    }
    if (fields.limb == kTrunk || fields.limb == kHead) {
        if (probeArm) {
            // A FOREARM AND A HAND AGAINST THE TRUNK (2026-12-04) AND THE HEAD (2026-12-07), AND THE
            // UPPER ARM AGAINST THE TRUNK (2026-12-08; beyond the armpit: m_skinArmpit): see the file comment.
            return armCore(fields.limb) && (probes.part == SkinPart::Forearm || probes.part == SkinPart::Hand ||
                                            (probes.part == SkinPart::UpperArm && fields.limb == kTrunk && !kNoUpperArmTrunk));
        }
        return probes.part == SkinPart::Shin || probes.part == SkinPart::Foot;
    }
    if (probeArm != fieldArm) {
        return true; // an arm and a leg
    }
    if (joined) {
        return true; // two arms, or two legs, pinned to each other: every part
    }
    if (probeLeg && fieldLeg) {
        return probes.part == SkinPart::Foot || fields.part == SkinPart::Foot; // two legs: the foot (a leg that is MOVED: every part — beginSkinDrag)
    }
    return probes.part == SkinPart::Hand || fields.part == SkinPart::Hand; // two arms: the hand
}

template <class Fn>
void IkRig::walkSkin(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, float margin,
                     const std::vector<std::pair<int, int>>& pairs, bool bindAllowance, bool dragAllowance,
                     const std::vector<char>* exempt, const std::vector<char>* onlyProbes, bool deepestOfCluster, Fn&& found) const {
    if (!m_skin || pairs.empty() || positions.size() != m_bindPos.size() || rotations.size() != m_bindPos.size()) {
        return;
    }
    const SkinShell& skin = *m_skin;
    // The parts' bounding spheres in this pose: of a group's probes, and of its fields.
    struct Ball {
        glm::vec3 centre{0.0f};
        float     radius = -1.0f; // < 0: nothing there
    };
    thread_local std::vector<Ball> probeBalls, fieldBalls;
    probeBalls.assign(m_skinGroups.size(), Ball{});
    fieldBalls.assign(m_skinGroups.size(), Ball{});
    const auto boneBall = [&](int bone, const glm::vec3& centre) {
        return positions[static_cast<std::size_t>(bone)] + rotations[static_cast<std::size_t>(bone)] * centre;
    };
    for (std::size_t g = 0; g < m_skinGroups.size(); ++g) {
        const SkinGroup& group = m_skinGroups[g];
        if (!group.probed.empty()) {
            glm::vec3 mid(0.0f);
            for (const int b : group.probed) {
                mid += boneBall(b, skin.probeCentre(b));
            }
            mid /= static_cast<float>(group.probed.size());
            float radius = 0.0f;
            for (const int b : group.probed) {
                radius = std::max(radius, glm::length(boneBall(b, skin.probeCentre(b)) - mid) + skin.probeRadius(b));
            }
            probeBalls[g] = {mid, radius};
        }
        if (!group.fielded.empty()) {
            glm::vec3 mid(0.0f);
            for (const int b : group.fielded) {
                mid += boneBall(b, skin.field(b).centre);
            }
            mid /= static_cast<float>(group.fielded.size());
            float radius = 0.0f;
            for (const int b : group.fielded) {
                radius = std::max(radius, glm::length(boneBall(b, skin.field(b).centre) - mid) + skin.field(b).radius);
            }
            fieldBalls[g] = {mid, radius};
        }
    }
    struct WalkUnit {
        int              a, b;
        const SkinField* field;
        bool             upperArmOnTrunk;
        float            forearmHeadGive, upperArmGive;
    };
    std::vector<WalkUnit> units;
    for (const auto& [ga, gb] : pairs) {
        const Ball& pa = probeBalls[static_cast<std::size_t>(ga)];
        const Ball& fb = fieldBalls[static_cast<std::size_t>(gb)];
        if (pa.radius < 0.0f || fb.radius < 0.0f) {
            continue;
        }
        {
            const float     reach = pa.radius + fb.radius + margin;
            const glm::vec3 apart = pa.centre - fb.centre;
            if (glm::dot(apart, apart) > reach * reach) {
                continue;
            }
        }
        // BETWEEN TWO ARMS A FINGER ASKS NOTHING: the solve has no finger joint (fingers ride their
        // hand), so a finger's row can only be answered by the wrist and the arm behind it — and
        // two hands held near each other (tied wrists above all) then lock like two rigid plates,
        // where a person's fingers simply give. The palm, the carpals and the arm keep the two
        // apart; against a leg or the trunk a finger asks as any skin does.
        const int  limbA = m_skinGroups[static_cast<std::size_t>(ga)].limb;
        const int  limbB = m_skinGroups[static_cast<std::size_t>(gb)].limb;
        const bool armOnArm = (limbA == kArmLeft || limbA == kArmRight) && (limbB == kArmLeft || limbB == kArmRight);
        const bool armOnTrunk = (limbA == kArmLeft || limbA == kArmRight) && (limbB == kTrunk || limbB == kHead);
        const bool legOnLeg = (limbA == kLegLeft || limbA == kLegRight) && (limbB == kLegLeft || limbB == kLegRight);
        const bool noFingers = (!kFingersAgainstArms && armOnArm) || (deepestOfCluster && !kFingerRowsAgainstTrunk && armOnTrunk);
        const float forearmHeadGive = m_skinGroups[static_cast<std::size_t>(ga)].part == SkinPart::Forearm && limbB == kHead ? kForearmHeadGive * m_sizeScale : 0.0f;
        const bool  upperArmOnTrunk = m_skinGroups[static_cast<std::size_t>(ga)].part == SkinPart::UpperArm && limbB == kTrunk; // (the armpit is no part of it: m_skinArmpit)
        const float upperArmGive = upperArmOnTrunk ? kUpperArmTrunkGive * m_sizeScale : 0.0f;
        for (const int b : m_skinGroups[static_cast<std::size_t>(gb)].fielded) {
            if (exempt != nullptr && (*exempt)[static_cast<std::size_t>(b)]) {
                continue;
            }
            const SkinField& field = m_walkSkinAsBuilt                                      ? skin.field(b)
                                     : legOnLeg && legsSoftNow() && static_cast<std::size_t>(b) < m_skinLegSoft.size() && m_skinLegSoft[static_cast<std::size_t>(b)]
                                         ? *m_skinLegSoft[static_cast<std::size_t>(b)] // (the other leg meets a thigh's soft flesh: buildSkinLegGive)
                                         : skinFieldOf(b);
            const glm::vec3 fieldAt = boneBall(b, field.centre);
            for (const int a : m_skinGroups[static_cast<std::size_t>(ga)].probed) {
                if ((exempt != nullptr && (*exempt)[static_cast<std::size_t>(a)]) ||
                    (onlyProbes != nullptr && !(*onlyProbes)[static_cast<std::size_t>(a)]) ||
                    (noFingers && m_skinFinger[static_cast<std::size_t>(a)])) {
                    continue;
                }
                const float     reach = skin.probeRadius(a) + field.radius + margin;
                const glm::vec3 apart = boneBall(a, skin.probeCentre(a)) - fieldAt;
                if (glm::dot(apart, apart) > reach * reach) {
                    continue;
                }
                units.push_back(WalkUnit{a, b, &field, upperArmOnTrunk, forearmHeadGive, upperArmGive});
            }
        }
    }
    // THE UNITS, ON THE POOL (2026-12-08): each (probe bone, field bone) is walked by itself, and
    // its finds are told to `found` in the units' order — the order a serial walk tells them in, so
    // every reader's answer is the same to the bit (IK_SKIN_WALK_SERIAL is the A/B: the cost's). The
    // solve asks for the contacts some forty times a tick on the GUI thread while the pool sleeps.
    const auto runUnit = [&](const WalkUnit& unit, auto&& sink) {
        const int        a = unit.a;
        const int        b = unit.b;
        const SkinField& field = *unit.field;
        const bool       upperArmOnTrunk = unit.upperArmOnTrunk;
        const float      forearmHeadGive = unit.forearmHeadGive;
        const float      upperArmGive = unit.upperArmGive;
        const glm::vec3  fieldAt = boneBall(b, field.centre);
        const glm::mat3  toField = glm::transpose(rotations[static_cast<std::size_t>(b)]);
        const glm::vec3& fieldJoint = positions[static_cast<std::size_t>(b)];
        float allowedAtBind = 0.0f;
        if (bindAllowance && !m_skinBindAllow.empty()) {
            const auto it = m_skinBindAllow.find(pairKey(a, b));
            allowedAtBind = it != m_skinBindAllow.end() ? it->second : 0.0f;
        }
        if (bindAllowance) {
            allowedAtBind += forearmHeadGive + upperArmGive; // (a forearm against the head: kForearmHeadGive; an upper arm against the trunk: kUpperArmTrunkGive)
        }
        float allowed = allowedAtBind;
        if (dragAllowance && !m_skinDragAllow.empty()) {
            const auto it = m_skinDragAllow.find(pairKey(a, b));
            allowed += it != m_skinDragAllow.end() ? it->second : 0.0f;
        }
        const std::vector<glm::vec3>& probes = skin.probes(a);
        const char* const             armpit = upperArmOnTrunk && static_cast<std::size_t>(a) < m_skinArmpit.size() &&
                                                 m_skinArmpit[static_cast<std::size_t>(a)].size() == probes.size()
                                             ? m_skinArmpit[static_cast<std::size_t>(a)].data()
                                             : nullptr;
        const glm::mat3&              fromProbe = rotations[static_cast<std::size_t>(a)];
        const glm::vec3&              probeJoint = positions[static_cast<std::size_t>(a)];
        const float                   inReach = field.radius + margin;
        // THE CLUSTERS ARE ASKED ABOUT FIRST. Most probes within a field's reach are
        // nowhere near its skin (the back of a forearm that lies on a thigh; a shin
        // inside a thigh's bounding sphere), and the solve asks for the contacts some
        // fifty times a tick. A cluster whose sphere lies wholly outside the field's
        // grid has no probe the field answers for; and one whose CENTRE reads further
        // out than the margin by more than the field can fall over the sphere's
        // radius (SkinField::steepest) has no probe within the margin. Both are passed
        // over whole. Exact, not a heuristic: a probe passed over here is one `found`
        // would never have been called for (the slack below is a thousand times the
        // arithmetic's rounding), so every reader's answer is the same to the bit.
        const std::vector<int>&       clusterOf = skin.probeClusters(a);
        // (The probe bone in the field's frame, worked out ONCE for the tests that carry
        // their own slack — a cluster's centre, a probe put to the field's floor: one
        // turn where the reading itself, which must be the reading it always was, takes
        // the probe to the world and back.)
        const glm::mat3 nearTurn = toField * fromProbe;
        const glm::vec3 nearShift = toField * (probeJoint - fieldJoint);
        thread_local std::vector<char> passedOver;
        const bool                     culling = !kNoClusterCull && field.steepest > 0.0f && !field.floorUnder.empty();
        if (culling) {
            const std::vector<glm::vec3>& centres = skin.clusterCentres(a);
            const std::vector<float>&     radii = skin.clusterRadii(a);
            passedOver.assign(centres.size(), 0);
            char* const skip = passedOver.data(); // (a thread-local is not read in a loop)
            bool        any = false;
            for (std::size_t c = 0; c < centres.size(); ++c) {
                const glm::vec3 local = nearTurn * centres[c] + nearShift; // (the short way: these tests carry their own slack)
                const float     r = radii[c] * 1.001f + 2.0e-5f;
                const float     fall = field.steepest * 1.001f * r - allowed + margin + 2.0e-5f; // (further out than this at its centre: no probe within the margin)
                float           d = 0.0f;
                if (field.outsideBy(local) > r) {
                    skip[c] = 1;
                } else if (field.floorNear(local, d) && d >= fall) {
                    skip[c] = 1; // (the floor under the field says so already: one reading of a small grid)
                } else if (field.distanceAt(local, d) && d >= fall) {
                    skip[c] = 1;
                } else {
                    any = true;
                }
            }
            if (!any) {
                return;
            }
        }
        if (deepestOfCluster && culling) {
            // ONE READING IN FULL A CLUSTER — AND ONLY THE CLUSTERS THAT WERE NOT PASSED OVER
            // ARE WALKED. A reader that keeps each cluster's deepest probe alone (the solve's
            // rows) is told of that probe alone: the distance is read at the probes of each
            // cluster still standing (SkinShell::clusterMembers: a loop over EVERY probe of
            // the bone, to skip nine in ten, was two thirds of this function's time), the
            // deepest kept as the readers kept it — the first of equals, by the same sum —
            // and only it read in full. The clusters are told of in the order their first
            // probes within the margin stand in the bone's list: the order the reader first
            // heard of them when every probe was told of.
            thread_local std::vector<std::pair<int, int>> heardOfStore; // (a cluster's first probe within the margin, its deepest)
            std::vector<std::pair<int, int>>&             heardOf = heardOfStore;
            heardOf.clear();
            const char* const skip = passedOver.data();
            const int* const  starts = skin.clusterStarts(a).data();
            const int* const  members = skin.clusterMembers(a).data();
            const std::size_t clusters = skin.clusterCentres(a).size();
            long long         reachedHere = 0, askedHere = 0;
            for (std::size_t c = 0; c < clusters; ++c) {
                if (skip[c]) {
                    continue;
                }
                int   first = -1, best = -1;
                float bestClear = 0.0f;
                for (int at = starts[c]; at < starts[c + 1]; ++at) {
                    const std::size_t k = static_cast<std::size_t>(members[at]);
                    if (armpit != nullptr && armpit[k]) {
                        continue; // (the armpit: no part of the upper arm's pair with the trunk)
                    }
                    // (THE FLOOR FIRST, and by the short way: one reading of the field's
                    // half-resolution floor says "no nearer than" for the whole cell the
                    // probe is in — SkinField::floorUnder — and four probes in five of a
                    // cluster still standing are further out than the margin.)
                    // AND A PROBE THAT CANNOT BE THE DEEPEST IS NOT READ: once the cluster has
                    // a probe within the margin, a later one changes nothing unless it reads
                    // strictly nearer — and one the floor already puts no nearer (by the
                    // same slack) is passed over as the margin passes one over.
                    float       d = 0.0f;
                    const float bar = best < 0 ? margin : bestClear; // (bestClear < margin: it got in)
                    ++reachedHere;
                    if (field.floorNear(nearTurn * probes[k] + nearShift, d) && d + allowed >= bar + 2.0e-5f) {
                        continue;
                    }
                    const glm::vec3 world = probeJoint + fromProbe * probes[k];
                    const glm::vec3 off = world - fieldAt;
                    if (glm::dot(off, off) > inReach * inReach) {
                        continue;
                    }
                    const glm::vec3 local = toField * (world - fieldJoint);
                    ++askedHere;
                    if (!field.distanceAt(local, d) || d + allowed >= margin) {
                        continue;
                    }
                    if (best < 0) {
                        first = static_cast<int>(k);
                    } else if (bestClear <= d + allowed) {
                        continue;
                    }
                    bestClear = d + allowed;
                    best = static_cast<int>(k);
                }
                if (best >= 0) {
                    heardOf.emplace_back(first, best);
                }
            }
            if (gSkinTime.on) {
                gSkinTime.reached.fetch_add(reachedHere, std::memory_order_relaxed);
                gSkinTime.asked.fetch_add(askedHere, std::memory_order_relaxed);
            }
            std::sort(heardOf.begin(), heardOf.end());
            for (const auto& [first, best] : heardOf) {
                (void)first;
                const std::size_t k = static_cast<std::size_t>(best);
                const glm::vec3   world = probeJoint + fromProbe * probes[k];
                const glm::vec3   local = toField * (world - fieldJoint);
                float             d = 0.0f, validity = 0.0f, slope = 1.0f;
                glm::vec3         out(0.0f);
                if (!field.sample(local, d, out, validity, slope) || d + allowed >= margin) {
                    continue; // (never: the two readings of the distance are one sum)
                }
                if (gSkinTime.on) {
                    gSkinTime.sampled.fetch_add(1, std::memory_order_relaxed);
                    gSkinTime.within.fetch_add(1, std::memory_order_relaxed);
                }
                sink(a, b, static_cast<int>(k), probes[k], world, local, out, d, allowed, validity, slope);
            }
            return;
        }
        const char* const skipProbe = culling ? passedOver.data() : nullptr; // (a thread-local is not read in a loop)
        for (std::size_t k = 0; k < probes.size(); ++k) {
            if ((skipProbe != nullptr && skipProbe[static_cast<std::size_t>(clusterOf[k])]) || (armpit != nullptr && armpit[k])) {
                continue;
            }
            const glm::vec3 world = probeJoint + fromProbe * probes[k];
            const glm::vec3 off = world - fieldAt;
            if (glm::dot(off, off) > inReach * inReach) {
                continue;
            }
            const glm::vec3 local = toField * (world - fieldJoint);
            float           d = 0.0f, validity = 0.0f, slope = 1.0f;
            glm::vec3       out(0.0f);
            if (gSkinTime.on) {
                gSkinTime.reached.fetch_add(1, std::memory_order_relaxed);
            }
            // (HOW FAR before WHICH WAY: two probes in three that the field answers for
            // stand beyond the margin, and the distance alone is half the reading. The
            // slack is far above the two readings' rounding; the test that decides is
            // still the one below, on sample()'s own value.)
            if (culling && (!field.noNearerThan(local, d) || d + allowed >= margin + 2.0e-5f)) {
                continue; // (the floor first: see the deepest-of-a-cluster loop above)
            }
            if (gSkinTime.on) {
                gSkinTime.asked.fetch_add(1, std::memory_order_relaxed);
            }
            if (culling && (!field.distanceAt(local, d) || d + allowed >= margin + 2.0e-5f)) {
                continue;
            }
            if (!field.sample(local, d, out, validity, slope)) {
                continue;
            }
            if (gSkinTime.on) {
                gSkinTime.sampled.fetch_add(1, std::memory_order_relaxed);
            }
            if (d + allowed >= margin) {
                continue;
            }
            if (gSkinTime.on) {
                gSkinTime.within.fetch_add(1, std::memory_order_relaxed);
            }
            sink(a, b, static_cast<int>(k), probes[k], world, local, out, d, allowed, validity, slope);
        }
    };
    if (kWalkSerial || units.size() < static_cast<std::size_t>(kWalkParallelLeast)) {
        for (const WalkUnit& unit : units) {
            runUnit(unit, found);
        }
        return;
    }
    struct WalkFound {
        int       a, b, k;
        glm::vec3 probe, world, local, normal;
        float     d, allowed, validity, slope;
    };
    thread_local std::vector<std::vector<WalkFound>> heardStore; // (the caller's: the workers write into it by reference)
    std::vector<std::vector<WalkFound>>&             heard = heardStore;
    if (heard.size() < units.size()) {
        heard.resize(units.size());
    }
    for (std::size_t i = 0; i < units.size(); ++i) {
        heard[i].clear();
    }
    parallelFor(static_cast<int>(units.size()), [&](int i) {
        std::vector<WalkFound>& into = heard[static_cast<std::size_t>(i)];
        runUnit(units[static_cast<std::size_t>(i)], [&into](int pa, int pb, int pk, const glm::vec3& probe, const glm::vec3& world, const glm::vec3& local,
                                                            const glm::vec3& normal, float d, float allowed, float validity, float slope) {
            into.push_back(WalkFound{pa, pb, pk, probe, world, local, normal, d, allowed, validity, slope});
        });
    });
    for (std::size_t i = 0; i < units.size(); ++i) {
        for (const WalkFound& f : heard[i]) {
            found(f.a, f.b, f.k, f.probe, f.world, f.local, f.normal, f.d, f.allowed, f.validity, f.slope);
        }
    }
}

void IkRig::skinContacts(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, float margin,
                         const std::vector<char>* exempt, std::vector<SkinContact>& out) const {
    out.clear();
    if (!m_skin) {
        return;
    }
    const SkinTimed timed(0);
    // ONE ROW A CLUSTER — AND WHAT A POSE COSTS MUST NOT DEPEND ON WHICH PROBES WERE PICKED. A hand
    // lying on a thigh touches it with a hundred probes, and the solve wants a handful of rows.
    // The first cut picked them greedily in each pose (the deepest, then the next deepest two
    // centimetres from every one taken, ten at most): which probes carried a row — and so the
    // cost of the pose — then changed in jumps as the pose changed (three probes in a line, the
    // middle one overtaking its neighbours: two rows become one), every step the solver tried
    // across such a change was refused at any size, and when a step did get through the pose
    // landed in another basin: two hands tied at the wrists swung round each other by 5-12cm in a
    // tick. So the PARTITION is fixed: each bone's probes are parted into clusters once, at the
    // build (SkinShellInput::clusterCell), and a cluster's row is on its DEEPEST probe — the
    // greatest of a fixed set of continuous depths, which is continuous (every row at one weight:
    // the fields close their own rims, skinshell.cpp's kRimSlope). Every cluster in the
    // skin or within kRowBand of it keeps its row; of those further out (rows that cost nothing
    // and that the solver brings into its model only once they are in contact) a pair of parts
    // keeps its kRowsNear nearest.
    const std::vector<std::pair<int, int>>& pairs = m_dragSkinPairsValid ? m_dragSkinPairs : m_skinPairs;
    thread_local std::vector<SkinContact>                         all;
    thread_local std::unordered_map<std::uint64_t, std::size_t>   byCluster;
    all.clear();
    byCluster.clear();
    walkSkin(positions, rotations, margin, pairs, true, true, exempt, nullptr, !kNoClusterCull,
             [&](int probeBone, int fieldBone, int probe, const glm::vec3& probeLocal, const glm::vec3& world, const glm::vec3& local,
                 const glm::vec3& normal, float d, float allowed, float validity, float slope) {
                 const std::uint64_t cluster = static_cast<std::uint64_t>(m_skin->probeClusters(probeBone)[static_cast<std::size_t>(probe)]);
                 const std::uint64_t key = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(probeBone)) << 40) |
                                           (static_cast<std::uint64_t>(static_cast<std::uint32_t>(fieldBone)) << 16) | (cluster & 0xffffu);
                 const auto          seen = byCluster.find(key);
                 // (The row: its residual is the field's own value — the probe's clearance, `clear`
                 // — and its gradient the field's own: a unit normal at a weight of the slope
                 // squared, the plane `clear / slope` from the probe. So the row costs
                 // weight x clear^2 whatever the slope, and which probe of a cluster costs most
                 // is simply which stands deepest.)
                 const float clear = d + allowed;
                 if (seen != byCluster.end() && all[seen->second].clear <= clear) {
                     return; // (a probe of this cluster stands deeper)
                 }
                 SkinContact  fresh;
                 SkinContact& c = seen != byCluster.end() ? all[seen->second] : fresh;
                 c.probeBone = probeBone;
                 c.fieldBone = fieldBone;
                 c.probeIndex = probe;
                 c.probe = probeLocal;
                 c.world = world;
                 c.normal = normal;
                 c.depth = -d;
                 c.validity = validity;
                 c.weight = slope * slope * (m_skinFinger[static_cast<std::size_t>(probeBone)] ? kFingerRowShare : 1.0f);
                 c.clear = clear;
                 c.surface = local - normal * (clear / slope); // the skin there, moved in by what the pair is allowed
                 if (seen == byCluster.end()) {
                     byCluster.emplace(key, all.size());
                     all.push_back(c);
                 }
             });
    if (all.empty()) {
        return;
    }
    // Each pair of PARTS, its clusters from the deepest: all that are in the skin or within the
    // band of it, and the nearest few beyond — the FINGERS' counted apart from the rest's.
    const auto partPair = [&](const SkinContact& c) {
        return (m_skinGroupOf[static_cast<std::size_t>(c.probeBone)] * 64 + m_skinGroupOf[static_cast<std::size_t>(c.fieldBone)]) * 2 +
               (m_skinFinger[static_cast<std::size_t>(c.probeBone)] ? 1 : 0);
    };
    std::sort(all.begin(), all.end(), [&](const SkinContact& x, const SkinContact& y) {
        const int gx = partPair(x);
        const int gy = partPair(y);
        if (gx != gy) {
            return gx < gy;
        }
        if (x.clear != y.clear) {
            return x.clear < y.clear;
        }
        return x.probeBone != y.probeBone ? x.probeBone < y.probeBone : x.probeIndex < y.probeIndex;
    });
    const float band = kRowBand * m_sizeScale;
    std::size_t first = 0;
    while (first < all.size()) {
        const int   group = partPair(all[first]);
        std::size_t end = first;
        while (end < all.size() && partPair(all[end]) == group) {
            ++end;
        }
        int beyond = 0;
        for (std::size_t i = first; i < end; ++i) {
            if (all[i].clear > band && ++beyond > ((group & 1) != 0 ? kFingerRowsNear : kRowsNear)) {
                break;
            }
            out.push_back(all[i]);
        }
        first = end;
    }
}

bool IkRig::skinUpperArmOffInDrag(int node) const {
    const int limb = skinLimbOf(node);
    return (limb == kArmLeft || limb == kArmRight) && m_dragUpperArmOff[limb];
}

bool IkRig::upperArmTrunkPairOff(const std::pair<int, int>& pair) const {
    const SkinGroup& probes = m_skinGroups[static_cast<std::size_t>(pair.first)];
    const SkinGroup& fields = m_skinGroups[static_cast<std::size_t>(pair.second)];
    return probes.part == SkinPart::UpperArm && fields.limb == kTrunk && (probes.limb == kArmLeft || probes.limb == kArmRight) &&
           m_dragUpperArmOff[probes.limb];
}

float IkRig::skinCostMargin() const {
    return 0.25f * kRowBand * m_sizeScale;
}

float IkRig::skinFingerGive() const {
    return kFingerGive * m_sizeScale;
}

float IkRig::skinDepth(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations,
                       const std::vector<char>* moved, int* probeBone, int* fieldBone, bool everyPair, float fingerGive) const {
    const SkinTimed timed(2);
    float worst = 0.0f;
    if (probeBone != nullptr) {
        *probeBone = -1;
    }
    if (fieldBone != nullptr) {
        *fieldBone = -1;
    }
    if (!m_skin) {
        return worst;
    }
    // (A TURN — the forward-kinematics stop, with its `moved` — is a leg moved: the legs' own pairs,
    // and the thighs' soft flesh.)
    const SkinLegsSoft soft(*this, moved != nullptr);
    // (THE MEASURE OF WHAT THE LAST DRAG HELD — the scripts' `skindepth`, 2026-12-08: the upper arm
    // against the trunk is the skin's only for an arm the drag had hold of by its elbow or its upper
    // arm, beginSkinDrag; for the other arm it is the capsules', and read by the skin anyway the
    // measure put an idle, hanging upper arm 5-13 mm "into" the chest — kept out by the hang's own
    // capsule stop, as ever, and by no row of the drag.)
    const std::vector<std::pair<int, int>>*        pairs = everyPair ? &m_skinEveryPair : moved != nullptr ? &m_skinMovedPairs : &m_skinPairs;
    thread_local std::vector<std::pair<int, int>> heldPairs;
    if (!everyPair && moved == nullptr && (m_dragUpperArmOff[0] || m_dragUpperArmOff[1])) {
        heldPairs.clear();
        for (const std::pair<int, int>& pair : m_skinPairs) {
            if (!upperArmTrunkPairOff(pair)) {
                heldPairs.push_back(pair);
            }
        }
        pairs = &heldPairs;
    }
    walkSkin(positions, rotations, 0.0f, *pairs, true, false, nullptr, nullptr, false,
             [&](int a, int b, int, const glm::vec3&, const glm::vec3&, const glm::vec3&, const glm::vec3&, float d, float allowed, float validity, float) {
                 if (moved != nullptr && ((*moved)[static_cast<std::size_t>(a)] != 0) == ((*moved)[static_cast<std::size_t>(b)] != 0)) {
                     return; // (no relative motion: this turn cannot change the pair)
                 }
                 if (validity < kMeasuredValidity) {
                     return; // (a MEASURE reads the bone's own skin: past its rim the field is its closing cone, which the next bone's field answers for)
                 }
                 const float depth = -(d + allowed) - (m_skinFinger[static_cast<std::size_t>(a)] ? fingerGive : 0.0f);
                 if (depth > worst) {
                     worst = depth;
                     if (probeBone != nullptr) {
                         *probeBone = a;
                     }
                     if (fieldBone != nullptr) {
                         *fieldBone = b;
                     }
                 }
             });
    return worst;
}

float IkRig::skinDepthHeld(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, int* probeBone,
                           int* fieldBone, const std::vector<char>* exempt) const {
    float worst = 0.0f;
    if (probeBone != nullptr) {
        *probeBone = -1;
    }
    if (fieldBone != nullptr) {
        *fieldBone = -1;
    }
    if (!m_skin) {
        return worst;
    }
    walkSkin(positions, rotations, 0.0f, m_dragSkinPairsValid ? m_dragSkinPairs : m_skinPairs, true, true,
             exempt != nullptr && exempt->size() == m_bindPos.size() ? exempt : nullptr, nullptr, false,
             [&](int a, int b, int, const glm::vec3&, const glm::vec3&, const glm::vec3&, const glm::vec3&, float d, float allowed, float validity, float) {
                 if (validity < kMeasuredValidity || m_skinFinger[static_cast<std::size_t>(a)]) {
                     return; // (a measure reads the bone's own skin — see skinDepth — and a finger gives)
                 }
                 const float depth = -(d + allowed);
                 if (depth > worst) {
                     worst = depth;
                     if (probeBone != nullptr) {
                         *probeBone = a;
                     }
                     if (fieldBone != nullptr) {
                         *fieldBone = b;
                     }
                 }
             });
    return worst;
}

float IkRig::skinDepthLegs(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations) const {
    float worst = 0.0f;
    if (!m_skin) {
        return worst;
    }
    std::vector<std::pair<int, int>> legs; // (every pair of parts of the two legs, whatever the rule in force asks about)
    for (const std::pair<int, int>& pair : m_skinEveryPair) {
        const int probes = m_skinGroups[static_cast<std::size_t>(pair.first)].limb;
        const int fields = m_skinGroups[static_cast<std::size_t>(pair.second)].limb;
        if ((probes == kLegLeft || probes == kLegRight) && (fields == kLegLeft || fields == kLegRight)) {
            legs.push_back(pair);
        }
    }
    walkSkin(positions, rotations, 0.0f, legs, true, false, nullptr, nullptr, false,
             [&](int, int, int, const glm::vec3&, const glm::vec3&, const glm::vec3&, const glm::vec3&, float d, float allowed, float validity, float) {
                 if (validity >= kMeasuredValidity) { // (a measure reads the bone's own skin: see skinDepth)
                     worst = std::max(worst, -(d + allowed));
                 }
             });
    return worst;
}

float IkRig::skinGapToTrunk(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, int node, int* fieldBone) const {
    if (fieldBone != nullptr) {
        *fieldBone = -1;
    }
    const float none = 1.0e9f;
    if (!m_skin || node < 0 || static_cast<std::size_t>(node) >= m_skinGroupOf.size()) {
        return none;
    }
    const int group = m_skinGroupOf[static_cast<std::size_t>(node)];
    if (group < 0 || m_skinGroups[static_cast<std::size_t>(group)].probed.empty()) {
        return none;
    }
    std::vector<std::pair<int, int>> pairs;
    for (std::size_t g = 0; g < m_skinGroups.size(); ++g) {
        if (m_skinGroups[g].limb == kTrunk && !m_skinGroups[g].fielded.empty()) {
            pairs.emplace_back(group, static_cast<int>(g));
        }
    }
    float least = none;
    m_walkSkinAsBuilt = true; // (a measure of the pose: the skin as built, also where a soft part's promise stands at its firm core)
    walkSkin(positions, rotations, 0.30f * m_sizeScale, pairs, false, false, nullptr, nullptr, false,
             [&](int a, int b, int, const glm::vec3&, const glm::vec3&, const glm::vec3&, const glm::vec3&, float d, float, float validity, float) {
                 if (validity < kMeasuredValidity || m_skinFinger[static_cast<std::size_t>(a)]) {
                     return; // (a measure reads the bone's own skin; the fingers are told of apart)
                 }
                 if (d < least) {
                     least = d;
                     if (fieldBone != nullptr) {
                         *fieldBone = b;
                     }
                 }
             });
    m_walkSkinAsBuilt = false;
    return least;
}

float IkRig::skinGapBetween(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, int nodeA, int nodeB,
                            int* probeBone, int* fieldBone, bool partsOnly) const {
    if (probeBone != nullptr) {
        *probeBone = -1;
    }
    if (fieldBone != nullptr) {
        *fieldBone = -1;
    }
    const float none = 1.0e9f;
    const int   limbA = m_skin ? skinLimbOf(nodeA) : -1;
    const int   limbB = m_skin ? skinLimbOf(nodeB) : -1;
    if (limbA < 0 || limbB < 0 || limbA == limbB) {
        return none;
    }
    const int groupA = static_cast<std::size_t>(nodeA) < m_skinGroupOf.size() ? m_skinGroupOf[static_cast<std::size_t>(nodeA)] : -1;
    const int groupB = static_cast<std::size_t>(nodeB) < m_skinGroupOf.size() ? m_skinGroupOf[static_cast<std::size_t>(nodeB)] : -1;
    if (partsOnly && (groupA < 0 || groupB < 0)) {
        return none;
    }
    std::vector<std::pair<int, int>> pairs; // (every part of the one against every part of the other, both ways — or the two parts)
    for (const std::pair<int, int>& pair : m_skinEveryPair) {
        if (partsOnly) {
            if ((pair.first == groupA && pair.second == groupB) || (pair.first == groupB && pair.second == groupA)) {
                pairs.push_back(pair);
            }
            continue;
        }
        const int probes = m_skinGroups[static_cast<std::size_t>(pair.first)].limb;
        const int fields = m_skinGroups[static_cast<std::size_t>(pair.second)].limb;
        if ((probes == limbA && fields == limbB) || (probes == limbB && fields == limbA)) {
            pairs.push_back(pair);
        }
    }
    float least = none;
    m_walkSkinAsBuilt = true; // (a measure of the pose: the skin as built)
    walkSkin(positions, rotations, 0.30f * m_sizeScale, pairs, false, false, nullptr, nullptr, false,
             [&](int a, int b, int, const glm::vec3&, const glm::vec3&, const glm::vec3&, const glm::vec3&, float d, float, float validity, float) {
                 if (validity < kMeasuredValidity || m_skinFinger[static_cast<std::size_t>(a)]) {
                     return; // (a measure reads the bone's own skin; fingers and toes give, and are told of apart)
                 }
                 if (d < least) {
                     least = d;
                     if (probeBone != nullptr) {
                         *probeBone = a;
                     }
                     if (fieldBone != nullptr) {
                         *fieldBone = b;
                     }
                 }
             });
    m_walkSkinAsBuilt = false;
    return least;
}

const SkinField& IkRig::skinFieldFor(int probeBone, int fieldBone) const {
    const std::size_t at = static_cast<std::size_t>(fieldBone);
    if (legsSoftNow() && at < m_skinLegSoft.size() && m_skinLegSoft[at]) {
        const int probeLimb = skinLimbOf(probeBone);
        const int fieldLimb = skinLimbOf(fieldBone);
        if ((probeLimb == kLegLeft || probeLimb == kLegRight) && (fieldLimb == kLegLeft || fieldLimb == kLegRight) && probeLimb != fieldLimb) {
            return *m_skinLegSoft[at];
        }
    }
    return skinFieldOf(fieldBone);
}

void IkRig::buildSkinLegGive() {
    // THE THIGHS GIVE TO EACH OTHER (2026-12-06; the user, of a knee drawn in toward the other: "they
    // refuse to touch at the thighs"). Two legs brought together meet first where they are widest —
    // high on the inner thighs, the legs a V — and rigid there they held the knees of a full-thighed
    // figure 5-9cm apart. Thigh flesh is soft: pressed together, thighs flatten against each other.
    // So the OTHER leg reads a thigh's field at a FIRM CORE: every node raised by kLegGiveShare of
    // the flesh between the node's direction from the bone's line and the skin there (the thigh's
    // own thickness — more on a full thigh, less on a slim one), at most kLegGiveMost, fading out
    // over the last of the thigh toward the knee (bony: kneecaps do not squash). A hand, the trunk,
    // anything that is not the other leg still meets the skin as built (skinFieldFor), and a
    // MEASURE of the pose reads the skin as built. AND ONLY WHERE A LEG IS MOVED — a drag that holds
    // a leg (m_dragSkinLegs), a dial's turn (skinDepth's `moved`): a pose a drag left pressed is then
    // found overlapping by the next drag and allowed that depth, as any overlap a drag begins in is.
    // Soft in every drag, a chest bowed with the ankles TIED went on creeping through its hold — the
    // pressed thighs' cost falling a hundredth of a percent a tick for two seconds — and two heavy
    // characters' holds never came to rest.
    m_skinLegSoft.clear();
    if (!m_skin || kLegsRigid || kLegsFeetOnly) {
        return;
    }
    static const float kShare = envOr("IK_SKIN_LEG_GIVE", kLegGiveShare);
    if (kShare <= 0.0f) {
        return;
    }
    const std::size_t n = m_bindPos.size();
    for (const SkinGroup& group : m_skinGroups) {
        if (group.part != SkinPart::Thigh || (group.limb != kLegLeft && group.limb != kLegRight)) {
            continue;
        }
        const RigSide side = group.limb == kLegLeft ? RigSide::Left : RigSide::Right;
        const int     hip = m_roles.find(RigRole::Thigh, side);
        const int     knee = m_roles.find(RigRole::Shin, side);
        if (hip < 0 || knee < 0) {
            continue;
        }
        const glm::vec3 hipAt = m_bindPos[static_cast<std::size_t>(hip)];
        const glm::vec3 line = m_bindPos[static_cast<std::size_t>(knee)] - hipAt;
        const float     length = glm::length(line);
        if (length < 1.0e-4f) {
            continue;
        }
        const glm::vec3 along = line / length;
        const float     most = kLegGiveMost * m_sizeScale;
        for (const int b : group.fielded) {
            const SkinField& built = m_skin->field(b);
            if (built.empty()) {
                continue;
            }
            auto      soft = std::make_shared<SkinField>(built);
            bool      any = false;
            const int nx = soft->nx, ny = soft->ny, nz = soft->nz;
            for (int z = 0; z < nz; ++z) {
                for (int y = 0; y < ny; ++y) {
                    for (int x = 0; x < nx; ++x) {
                        const std::size_t k = static_cast<std::size_t>(x) + static_cast<std::size_t>(nx) * (static_cast<std::size_t>(y) + static_cast<std::size_t>(ny) * static_cast<std::size_t>(z));
                        const glm::vec3 local = soft->origin + soft->cell * glm::vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
                        const glm::vec3 from = m_bindPos[static_cast<std::size_t>(b)] + local - hipAt; // (every bind is translation-only)
                        const float     s = glm::dot(from, along) / length;
                        const float     rho = glm::length(from - along * (s * length));
                        const float     thickness = std::max(0.0f, rho - built.dist[k]); // (the skin along the node's direction from the line)
                        const float     toKnee = 1.0f - glm::smoothstep(kLegGiveKneeFrom, kLegGiveKneeGone, s);
                        // (A SMOOTH cap: a min() is a kink in the field, and a contact's cost with a kink
                        // in it is a crawl for the solve — a heavy thigh, where the cap binds, kept a
                        // tied hold creeping to the end of its two seconds.)
                        const float     give = most * std::tanh(kShare * thickness / most) * toKnee;
                        if (give > 0.0f) {
                            soft->dist[k] += give;
                            any = true;
                        }
                    }
                }
            }
            if (!any) {
                continue;
            }
            finishSkinField(*soft);
            if (m_skinLegSoft.size() != n) {
                m_skinLegSoft.assign(n, nullptr);
            }
            m_skinLegSoft[static_cast<std::size_t>(b)] = soft;
        }
    }
}

const SkinField& IkRig::skinFieldOf(int bone) const {
    const std::size_t at = static_cast<std::size_t>(bone);
    return at < m_skinFirm.size() && m_skinFirm[at] ? *m_skinFirm[at] : m_skin->field(bone);
}

void IkRig::clearSkinGive() {
    m_skinFirm.clear();
}

void IkRig::setSkinGive(int fieldBone, const std::function<float(const glm::vec3& local)>& give) {
    const std::size_t n = m_bindPos.size();
    if (!m_skin || fieldBone < 0 || static_cast<std::size_t>(fieldBone) >= n || m_skin->field(fieldBone).empty() || !give) {
        return;
    }
    if (m_skinFirm.size() != n) {
        m_skinFirm.assign(n, nullptr);
    }
    // The firm core: the skin as built with every node's value raised by what the skin gives there
    // — a point that far inside the skin reads as on the surface — and the readers' culls worked
    // out afresh for the new values.
    auto      firm = std::make_shared<SkinField>(m_skin->field(fieldBone));
    bool      any = false;
    const int nx = firm->nx, ny = firm->ny, nz = firm->nz;
    for (int z = 0; z < nz; ++z) {
        for (int y = 0; y < ny; ++y) {
            for (int x = 0; x < nx; ++x) {
                const glm::vec3 at = firm->origin + firm->cell * glm::vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
                const float     g = give(at);
                if (g > 0.0f && std::isfinite(g)) {
                    firm->dist[static_cast<std::size_t>(x) + static_cast<std::size_t>(nx) * (static_cast<std::size_t>(y) + static_cast<std::size_t>(ny) * static_cast<std::size_t>(z))] += g;
                    any = true;
                }
            }
        }
    }
    if (!any) {
        m_skinFirm[static_cast<std::size_t>(fieldBone)] = nullptr;
        return;
    }
    finishSkinField(*firm);
    m_skinFirm[static_cast<std::size_t>(fieldBone)] = firm;
}

void IkRig::limbSkinBones(std::vector<LimbSkinBone>& out) const {
    out.clear();
    if (!m_skin) {
        return;
    }
    for (const SkinGroup& group : m_skinGroups) {
        if (group.limb < kArmLeft || group.limb > kLegRight) {
            continue;
        }
        for (const int bone : group.fielded) {
            out.push_back({bone, group.limb, true, false});
        }
        for (const int bone : group.probed) {
            const bool finger = static_cast<std::size_t>(bone) < m_skinFinger.size() && m_skinFinger[static_cast<std::size_t>(bone)] != 0;
            if (finger && m_skin->field(bone).empty()) {
                out.push_back({bone, group.limb, false, true});
            }
        }
    }
}

void IkRig::skinTouches(int fieldBone, const glm::vec3& shift, const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations,
                        float margin, std::vector<SkinTouch>& out) const {
    out.clear();
    const std::size_t n = m_bindPos.size();
    if (!m_skin || fieldBone < 0 || static_cast<std::size_t>(fieldBone) >= n || positions.size() != n || rotations.size() != n) {
        return;
    }
    const SkinShell& skin = *m_skin;
    const SkinField& field = skin.field(fieldBone); // (the skin AS BUILT: what is seen)
    if (field.empty()) {
        return;
    }
    const glm::mat3& turn = rotations[static_cast<std::size_t>(fieldBone)];
    const glm::mat3  toField = glm::transpose(turn);
    const glm::vec3  fieldJoint = positions[static_cast<std::size_t>(fieldBone)] + shift;
    const glm::vec3  fieldAt = fieldJoint + turn * field.centre;
    for (const SkinGroup& group : m_skinGroups) {
        if (group.limb == kTrunk || group.limb == kHead) {
            continue;
        }
        for (const int a : group.probed) {
            const glm::mat3& fromProbe = rotations[static_cast<std::size_t>(a)];
            const glm::vec3& probeJoint = positions[static_cast<std::size_t>(a)];
            {
                const float     reach = skin.probeRadius(a) + field.radius + margin;
                const glm::vec3 apart = probeJoint + fromProbe * skin.probeCentre(a) - fieldAt;
                if (glm::dot(apart, apart) > reach * reach) {
                    continue;
                }
            }
            const std::vector<glm::vec3>& probes = skin.probes(a);
            const std::vector<glm::vec3>& centres = skin.clusterCentres(a);
            const std::vector<float>&     radii = skin.clusterRadii(a);
            const std::vector<int>&       starts = skin.clusterStarts(a);
            const std::vector<int>&       members = skin.clusterMembers(a);
            for (std::size_t c = 0; c < centres.size(); ++c) {
                // (A cluster wholly outside the field's grid, or further out at its centre than the
                // field can fall over its radius: none of its probes is within the margin.)
                const glm::vec3 centre = toField * (probeJoint + fromProbe * centres[c] - fieldJoint);
                const float     r = radii[c] * 1.001f + 2.0e-5f;
                float           d = 0.0f;
                if (field.outsideBy(centre) > r || (field.steepest > 0.0f && field.distanceAt(centre, d) && d >= margin + field.steepest * 1.001f * r + 2.0e-5f)) {
                    continue;
                }
                for (int at = starts[c]; at < starts[c + 1]; ++at) {
                    const glm::vec3 world = probeJoint + fromProbe * probes[static_cast<std::size_t>(members[static_cast<std::size_t>(at)])];
                    const glm::vec3 local = toField * (world - fieldJoint);
                    if (!field.distanceAt(local, d) || d >= margin) {
                        continue;
                    }
                    float     validity = 0.0f, slope = 1.0f;
                    glm::vec3 way(0.0f);
                    if (!field.sample(local, d, way, validity, slope) || validity < kMeasuredValidity) {
                        continue; // (past the skin's rim: the next bone's skin, not this one's)
                    }
                    SkinTouch touch;
                    touch.probeBone = a;
                    touch.world = world;
                    touch.local = local;
                    touch.outward = turn * way;
                    touch.distance = d;
                    out.push_back(touch);
                }
            }
        }
    }
}

bool IkRig::skinDistanceToTrunk(const glm::vec3& point, const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, float& distance,
                                glm::vec3& outward, int* fieldBone, bool withHead) const {
    if (!m_skin || positions.size() != m_bindPos.size() || rotations.size() != m_bindPos.size()) {
        return false;
    }
    bool any = false;
    for (const SkinGroup& group : m_skinGroups) {
        if (group.limb != kTrunk && !(withHead && group.limb == kHead && !kNoArmHead)) {
            continue;
        }
        for (const int b : group.fielded) {
            const SkinField& field = m_skin->field(b);
            const glm::mat3& turn = rotations[static_cast<std::size_t>(b)];
            const glm::vec3  local = glm::transpose(turn) * (point - positions[static_cast<std::size_t>(b)]);
            float            d = 0.0f, validity = 0.0f, slope = 1.0f;
            glm::vec3        out(0.0f);
            if (!field.sample(local, d, out, validity, slope) || validity < kMeasuredValidity) {
                continue; // (out of this field's grid, or past its skin's rim: the next bone's field answers there)
            }
            if (!any || d < distance) {
                any = true;
                distance = d;
                outward = turn * out;
                if (fieldBone != nullptr) {
                    *fieldBone = b;
                }
            }
        }
    }
    return any;
}

float IkRig::skinGapOfParts(const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, int nodeA, int nodeB,
                            int* probeBone, int* fieldBone, bool partsOnly, float clearOfA, bool withFingers) const {
    if (probeBone != nullptr) {
        *probeBone = -1;
    }
    if (fieldBone != nullptr) {
        *fieldBone = -1;
    }
    const float none = 1.0e9f;
    const int   limbA = m_skin ? skinLimbOf(nodeA) : -1;
    const int   limbB = m_skin ? skinLimbOf(nodeB) : -1;
    if (limbA < 0 || limbB < 0 || limbA == limbB) {
        return none;
    }
    const auto groupOf = [&](int node) {
        if (!kSkinLimbBySkin && node >= 0 && static_cast<std::size_t>(node) < m_skinGroupByRole.size() &&
            m_skinGroupByRole[static_cast<std::size_t>(node)] >= 0) {
            return m_skinGroupByRole[static_cast<std::size_t>(node)]; // (a segment whose skin its helpers carry: its own part's group)
        }
        for (int cur = node; cur >= 0 && static_cast<std::size_t>(cur) < m_skinGroupOf.size(); cur = m_parents[static_cast<std::size_t>(cur)]) {
            if (m_skinGroupOf[static_cast<std::size_t>(cur)] >= 0) {
                return m_skinGroupOf[static_cast<std::size_t>(cur)];
            }
        }
        return -1;
    };
    const int groupA = groupOf(nodeA), groupB = groupOf(nodeB);
    // Every part of the one against every part of the other, both ways, WHATEVER the pair rules
    // say (skinPairRule is not asked): the measure of a pose, not of what a drag holds.
    std::vector<std::pair<int, int>> pairs;
    for (std::size_t a = 0; a < m_skinGroups.size(); ++a) {
        for (std::size_t b = 0; b < m_skinGroups.size(); ++b) {
            const SkinGroup& probes = m_skinGroups[a];
            const SkinGroup& fields = m_skinGroups[b];
            if (probes.probed.empty() || fields.fielded.empty()) {
                continue;
            }
            const bool between = (probes.limb == limbA && fields.limb == limbB) || (probes.limb == limbB && fields.limb == limbA);
            const bool parts = (static_cast<int>(a) == groupA && static_cast<int>(b) == groupB) ||
                               (static_cast<int>(a) == groupB && static_cast<int>(b) == groupA);
            if (partsOnly ? parts : between) {
                pairs.emplace_back(static_cast<int>(a), static_cast<int>(b));
            }
        }
    }
    float           least = none;
    const glm::vec3 jointA = positions[static_cast<std::size_t>(nodeA)];
    m_walkSkinAsBuilt = true; // (a measure of the pose: the skin as built)
    walkSkin(positions, rotations, 0.30f * m_sizeScale, pairs, false, false, nullptr, nullptr, false,
             [&](int a, int b, int, const glm::vec3&, const glm::vec3& world, const glm::vec3&, const glm::vec3&, float d, float, float validity, float) {
                 if (validity < kMeasuredValidity || (!withFingers && m_skinFinger[static_cast<std::size_t>(a)])) {
                     return; // (a measure reads the bone's own skin; fingers and toes give, and are told of apart)
                 }
                 if (clearOfA > 0.0f && glm::length(world - jointA) < clearOfA) {
                     return; // (skin by the joint itself: the armpit's, the groin's)
                 }
                 if (d < least) {
                     least = d;
                     if (probeBone != nullptr) {
                         *probeBone = a;
                     }
                     if (fieldBone != nullptr) {
                         *fieldBone = b;
                     }
                 }
             });
    m_walkSkinAsBuilt = false;
    return least;
}

bool IkRig::skinDistanceToLimbOf(int node, const glm::vec3& point, const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations,
                                 float& distance, glm::vec3& outward, int* fieldBone) const {
    const int limb = m_skin ? skinLimbOf(node) : -1;
    if (limb < 0 || positions.size() != m_bindPos.size() || rotations.size() != m_bindPos.size()) {
        return false;
    }
    bool any = false;
    for (const SkinGroup& group : m_skinGroups) {
        if (group.limb != limb) {
            continue;
        }
        for (const int b : group.fielded) {
            const SkinField& field = m_skin->field(b);
            const glm::mat3& turn = rotations[static_cast<std::size_t>(b)];
            const glm::vec3  local = glm::transpose(turn) * (point - positions[static_cast<std::size_t>(b)]);
            float            d = 0.0f, validity = 0.0f, slope = 1.0f;
            glm::vec3        out(0.0f);
            if (!field.sample(local, d, out, validity, slope) || validity < kMeasuredValidity) {
                continue; // (out of this field's grid, or past its skin's rim: the next bone's field answers there)
            }
            if (!any || d < distance) {
                any = true;
                distance = d;
                outward = turn * out;
                if (fieldBone != nullptr) {
                    *fieldBone = b;
                }
            }
        }
    }
    return any;
}

bool IkRig::skinIsHeads(int bone) const {
    return skinLimbOf(bone) == kHead;
}

bool IkRig::skinTargetOnHead(int node) const {
    for (const SkinClampState& s : m_skinClampState) {
        if (s.node == node) {
            return s.onHead;
        }
    }
    return false;
}

bool IkRig::skinOverHeadPoint(const glm::vec3& point, const std::vector<glm::vec3>& positions, const std::vector<glm::mat3>& rotations, glm::vec3& onSkin,
                              glm::vec3& outward, float& distance, int* fieldBone, bool forPalm) const {
    int bone = -1;
    if (!skinDistanceToTrunk(point, positions, rotations, distance, outward, &bone, true) || !skinIsHeads(bone)) {
        return false;
    }
    onSkin = point - outward * distance;
    const std::size_t part = static_cast<std::size_t>(bone);
    const glm::vec3   middle = positions[part] + rotations[part] * m_skin->field(bone).centre;
    glm::vec3         ray = point - middle;
    const float       length = glm::length(ray);
    const float       step = 0.005f * m_sizeScale;
    if (length >= 1.0e-4f) {
        ray /= length;
    }
    // (The skin's nearest to a point under it, the field's own way out followed twice: the slope turns on the way.)
    const auto nearestTo = [&](glm::vec3 from) {
        float     dAt = 0.0f;
        glm::vec3 outAt(0.0f);
        if (skinDistanceToTrunk(from, positions, rotations, dAt, outAt, nullptr, true)) {
            from -= outAt * dAt;
        }
        return from;
    };
    if (forPalm && !kOverFirstCrossing && length >= 1.0e-4f) {
        // FOR A PALM, THE SKIN IS THE SKIN AS A PALM MEETS IT (2026-12-07; IK_SKIN_OVER_FIRST_CROSSING
        // is the A/B: the reading below, the first skin the line comes to). A head's field is made
        // of the skin that shows and still has "outside" in it that no hand can reach: the slit
        // between closed lips, and a bubble behind them (the lips' own edges curl in and face the
        // back of the head, so the field reads the space behind them as air — a millimetre from a
        // pointer held three centimetres under the lips on one reference rig, a centimetre behind
        // it on another). Read by the first skin the line comes to, or by the field's own way out,
        // "the skin over" such a pointer was the wall of the bubble or the bottom of the slit: it
        // faced up, down, sideways or the back of the head from one tick to the next, and a hand
        // brought to the mouth swung its elbow up to 11cm a tick for a quarter of a second after
        // the pointer stopped (the touch matrix's chin gesture, whose pointer ends there on every
        // rig: its hold read 22-110mm, 8-32 while a capsule stood for the head). So the line is
        // followed out until it stands kOverHover CLEAR of the skin — a slit narrower than twice
        // that never lets it — and stays clear of THIS PART's flesh for kOverPocketSteps more (a
        // stretch of air that ends in the same part's flesh is a gap in it; another part's flesh
        // — the neck's under a jaw — ends the line where it left this one). The place is where
        // the line stood clear, less the clearance; a point that reads outside but has the part's
        // own flesh beyond it is under the skin like any other; and WHICH WAY THE SKIN FACES is
        // the field's slope where the line stands clear: the way out of the skin that shows, at
        // the scale of what is laid on it. (The field's slope AT the skin is the skin's own,
        // texel by texel.)
        const float h = kOverHover * m_sizeScale;
        const bool  startsInFlesh = distance < 0.0f;
        bool        in = startsInFlesh, under = startsInFlesh, exited = false;
        float       tFlesh = 0.0f, tExit = 0.0f, tClear = -1.0f;
        int         clear = 0;
        for (int k = 1; k <= 30; ++k) {
            const float t = step * static_cast<float>(k);
            float       dAt = 0.0f;
            glm::vec3   outAt(0.0f);
            int         boneAt = -1;
            const bool  read = skinDistanceToTrunk(point + ray * t, positions, rotations, dAt, outAt, &boneAt, true);
            if (in) {
                if (read && dAt < 0.0f) {
                    tFlesh = t;
                    continue;
                }
                in = false;
                exited = true;
                tExit = t;
                tClear = -1.0f;
                clear = 0;
            } else if (read && dAt < 0.0f) {
                // (Flesh again. Another part's — the neck's under a jaw — or a LEAF of this one's,
                // thinner than two steps on along the line — an ear, which the line from the middle
                // of the head comes to a centimetre outside the skull: the line left the part
                // where it did. A hand taken past the ear to the top of the head read "the skin
                // over the pointer" on the far side of the ear, and stayed edge-on against the
                // side of the head on one stroke of twelve.)
                bool solid = boneAt == bone;
                for (int ahead = 1; ahead <= 2 && solid; ++ahead) {
                    float     dOn = 0.0f;
                    glm::vec3 outOn(0.0f);
                    solid = skinDistanceToTrunk(point + ray * (t + step * static_cast<float>(ahead)), positions, rotations, dOn, outOn, nullptr, true) && dOn < 0.0f;
                }
                if (!solid) {
                    break;
                }
                in = true; // (a gap in the part's own flesh: on, to the skin beyond it)
                under = true;
                exited = false;
                tFlesh = t;
                continue;
            }
            if (!read || dAt >= h) {
                if (tClear < 0.0f) {
                    tClear = t;
                }
                if (++clear > kOverPocketSteps) {
                    break;
                }
            }
        }
        if (under) {
            const bool haveLine = exited && !in;
            // (THE NEAREST SKIN, for a line that only grazes the skin — a chin, a jaw; below — must
            // be skin that shows too: not for a point that stood in a gap, whose nearest skin is
            // the gap's own wall, nor where that skin, followed out its own way, comes into the
            // part's flesh again.)
            bool      nearestShows = startsInFlesh;
            glm::vec3 nearest = onSkin;
            if (nearestShows) {
                nearest = nearestTo(nearest);
                float     dAt = 0.0f;
                glm::vec3 wayOut(0.0f);
                if (skinDistanceToTrunk(nearest, positions, rotations, dAt, wayOut, nullptr, true)) {
                    for (int k = 2; k <= kOverPocketSteps && nearestShows; ++k) {
                        glm::vec3 outAt(0.0f);
                        int       boneAt = -1;
                        if (skinDistanceToTrunk(nearest + wayOut * (step * static_cast<float>(k)), positions, rotations, dAt, outAt, &boneAt, true) && dAt < 0.0f &&
                            boneAt == bone) {
                            nearestShows = false;
                        }
                    }
                }
            }
            if (!haveLine && !nearestShows) {
                return false;
            }
            glm::vec3 onLine = nearest;
            float     through = 1.0f;
            if (haveLine) {
                glm::vec3 clearAt(0.0f); // (where the line stands clear, or has just come out)
                if (tClear >= 0.0f) {
                    float lo = tClear - step, hi = tClear;
                    for (int k = 0; k < 6; ++k) {
                        const float mid = 0.5f * (lo + hi);
                        float       dAt = 0.0f;
                        glm::vec3   outAt(0.0f);
                        (skinDistanceToTrunk(point + ray * mid, positions, rotations, dAt, outAt, nullptr, true) && dAt < h ? lo : hi) = mid;
                    }
                    clearAt = point + ray * hi;
                    onLine = clearAt - ray * h;
                } else {
                    float lo = tFlesh, hi = tExit; // (it never stood clear: where it left the flesh)
                    for (int k = 0; k < 6; ++k) {
                        const float mid = 0.5f * (lo + hi);
                        float       dAt = 0.0f;
                        glm::vec3   outAt(0.0f);
                        (skinDistanceToTrunk(point + ray * mid, positions, rotations, dAt, outAt, nullptr, true) && dAt < 0.0f ? lo : hi) = mid;
                    }
                    clearAt = onLine = point + ray * hi;
                }
                if (nearestShows) {
                    // (How squarely the line meets the skin it comes out by — kOverGrazing ..
                    // kOverSquare, as below — read where it stands clear.)
                    float     dAt = 0.0f;
                    glm::vec3 outAt(0.0f);
                    if (skinDistanceToTrunk(clearAt, positions, rotations, dAt, outAt, nullptr, true)) {
                        through = glm::smoothstep(kOverGrazing, kOverSquare, glm::dot(ray, outAt));
                    }
                }
            }
            onSkin = !haveLine ? nearest : nearestShows ? glm::mix(nearest, onLine, through) : onLine;
            if (!startsInFlesh) {
                distance = -glm::length(onSkin - point); // (it stood in a gap of the flesh: under the skin by how far the skin that shows is)
            }
        }
        float d = 0.0f;
        if (!skinDistanceToTrunk(onSkin, positions, rotations, d, outward, &bone, true) || !skinIsHeads(bone)) {
            return false;
        }
        if (!kOverNormalAtSkin) {
            const std::size_t now = static_cast<std::size_t>(bone);
            glm::vec3         radial = onSkin - (positions[now] + rotations[now] * m_skin->field(bone).centre);
            const float       far = glm::length(radial);
            float             dAt = 0.0f;
            glm::vec3         outAt(0.0f);
            int               boneAt = -1;
            if (far >= 1.0e-4f && skinDistanceToTrunk(onSkin + radial * (h / far), positions, rotations, dAt, outAt, &boneAt, true) && skinIsHeads(boneAt) &&
                dAt > 0.25f * h) {
                outward = outAt;
            }
        }
        if (fieldBone != nullptr) {
            *fieldBone = bone;
        }
        return true;
    }
    if (distance < 0.0f) {
        // UNDER THE SKIN: THE SKIN ON THE LINE FROM THE MIDDLE OF THE PART — and, where the caller
        // asks (forPalm, under its A/B), THE NEAREST SKIN WHERE THAT LINE ONLY GRAZES IT. Deep in a
        // ball the nearest skin is no one place (the nearest skin of a point three centimetres
        // under the brow is the forehead on one tick and the temple on the next) and the line
        // from the middle is; but a chin or a jaw is a small thing far from the middle of the
        // head, the line from there runs ALONG its skin, and a point a centimetre under the chin
        // read "the skin over it" under the jaw one tick and beside it the next — a hand held on
        // the chin was turned back and forth for as long as it was held (the touch matrix, one
        // reference rig). How squarely the line meets the skin it comes out by says which: square
        // (the crown, the temple, a cheek) it is the line's place, grazing (kOverGrazing ..
        // kOverSquare of the cosine between the line and the skin's own way out) the nearest
        // skin, the two places blended between. (A blend by the point's DEPTH was built first:
        // a hand taken to the top of the head comes in through the temple just under the skin,
        // read "the temple" there, and stayed edge-on against the side of the head on two
        // strokes of twelve.)
        const glm::vec3 nearest = nearestTo(onSkin);
        glm::vec3       onLine = nearest;
        bool            haveLine = false;
        float           through = 1.0f;
        if (length >= 1.0e-4f) {
            // (Out along the line until the skin is crossed, then the crossing by halves.)
            float inside = 0.0f, outside = 0.0f;
            bool  crossed = false, lost = false;
            for (int k = 1; k <= 30 && !crossed && !lost; ++k) {
                float     dAt = 0.0f;
                glm::vec3 outAt(0.0f);
                outside = step * static_cast<float>(k);
                if (!skinDistanceToTrunk(point + ray * outside, positions, rotations, dAt, outAt, nullptr, true)) {
                    lost = true; // (out of every field's reach before the skin was crossed: no place to read)
                } else if (dAt >= 0.0f) {
                    crossed = true;
                } else {
                    inside = outside;
                }
            }
            if (crossed) {
                for (int k = 0; k < 6; ++k) {
                    const float mid = 0.5f * (inside + outside);
                    float       dAt = 0.0f;
                    glm::vec3   outAt(0.0f);
                    if (skinDistanceToTrunk(point + ray * mid, positions, rotations, dAt, outAt, nullptr, true) && dAt < 0.0f) {
                        inside = mid;
                    } else {
                        outside = mid;
                    }
                }
                onLine = point + ray * outside;
                haveLine = true;
                if (forPalm) {
                    float     dAt = 0.0f;
                    glm::vec3 outAt(0.0f);
                    if (skinDistanceToTrunk(onLine, positions, rotations, dAt, outAt, nullptr, true)) {
                        through = glm::smoothstep(kOverGrazing, kOverSquare, glm::dot(ray, outAt));
                    }
                }
            }
        }
        if (!haveLine && !forPalm) {
            return false;
        }
        onSkin = haveLine ? glm::mix(nearest, onLine, through) : nearest;
    }
    float d = 0.0f;
    if (!skinDistanceToTrunk(onSkin, positions, rotations, d, outward, &bone, true) || !skinIsHeads(bone)) {
        return false;
    }
    if (fieldBone != nullptr) {
        *fieldBone = bone;
    }
    return true;
}

int IkRig::skinLimbOf(int node) const {
    // WHOSE LIMB A JOINT IS, BY ITS ROLE (2026-12-07). A segment whose skin its twist helpers carry
    // — the newest generation's upper arm and thigh, an imported rig's — has no skin of its own,
    // and read by "the nearest bone at or above it that carries skin" its limb was the TRUNK's
    // (the collar, the pelvis): such a joint dragged, pinned or joined was no arm's or leg's to
    // the rules that ask (a leg that is moved, a limb that goes with this one), and the harness's
    // touch matrix read a hand brought to the other shoulder as the moved arm against its own
    // collar. The walk up is the answer for a bone with no role's part (a helper under one).
    if (!kSkinLimbBySkin && node >= 0 && static_cast<std::size_t>(node) < m_skinGroupByRole.size() &&
        m_skinGroupByRole[static_cast<std::size_t>(node)] >= 0) {
        return m_skinGroups[static_cast<std::size_t>(m_skinGroupByRole[static_cast<std::size_t>(node)])].limb;
    }
    for (int cur = node; cur >= 0 && static_cast<std::size_t>(cur) < m_skinGroupOf.size(); cur = m_parents[static_cast<std::size_t>(cur)]) {
        const int group = m_skinGroupOf[static_cast<std::size_t>(cur)];
        if (group >= 0) {
            return m_skinGroups[static_cast<std::size_t>(group)].limb;
        }
    }
    return -1;
}

void IkRig::beginSkinDrag(const std::vector<glm::vec3>& positions) {
    if (gSkinTime.on) {
        gSkinTime.soFar();
    }
    m_skinClampState.clear();
    m_skinDragAllow.clear();
    m_dragSkinPairs.clear();
    m_dragSkinPairsValid = false;
    m_dragSkinLegs = false;
    m_dragSkinArms = false;
    m_dragUpperArmOff[0] = m_dragUpperArmOff[1] = false;
    if (!m_skin || m_boneRot.size() != positions.size()) {
        return;
    }
    // The pairs of this drag: the rig's, and every part of two limbs PINNED TO EACH OTHER against
    // every part of the other (the body volumes stand down between those two: maskOverlappingVolumes).
    // A LEG THE DRAG HAS HOLD OF — its foot, its shin, its knee, alone or as one of a group — is
    // asked about part by part against the other leg (m_skinLegPairs): a knee dragged into the
    // other knee rests against it, where the volumes' capsules, which stand for the legs' inner
    // surface less a flesh margin, let it 15-50mm in. Two legs that both STAND keep the foot's
    // rule: skin against skin they move as a pair, and a sit laid down and sat up again by a
    // chest grabbed a little off its middle ended with both knees over to one side and the
    // pelvis bone bent 7 degrees (2 with the knees left to the capsules) — one leg's stronger
    // pull inward is the other's push outward, and nothing but the posture terms holds the pair.
    // An ARM THE DRAG HAS HOLD OF is asked about by its forearm too, against the other forearm
    // (m_skinArmExtra), and the forearm capsules stand down between the two: two wrists brought
    // together stopped 5-7mm apart on them, a hand dragged to the other wrist short of it.
    bool legDragged = false;
    bool armDragged = false;
    {
        const auto onLimb = [&](int node, int left, int right) {
            const int limb = skinLimbOf(node);
            return limb == left || limb == right;
        };
        legDragged = onLimb(m_effector, kLegLeft, kLegRight);
        armDragged = onLimb(m_effector, kArmLeft, kArmRight);
        for (int secondary : m_secondaries) {
            legDragged = legDragged || onLimb(secondary, kLegLeft, kLegRight);
            armDragged = armDragged || onLimb(secondary, kArmLeft, kArmRight);
        }
    }
    m_dragSkinPairs = legDragged ? m_skinLegPairs : m_skinPairs;
    m_dragSkinLegs = legDragged && !kLegsFeetOnly;
    m_dragSkinArms = armDragged && !kArmsHandOnly;
    for (std::size_t k = 0; !kNoJoinedPairs && k + 1 < m_joinedNodes.size(); k += 2) {
        const int limbA = skinLimbOf(m_joinedNodes[k]);
        const int limbB = skinLimbOf(m_joinedNodes[k + 1]);
        if (limbA < kArmLeft || limbA > kLegRight || limbB < kArmLeft || limbB > kLegRight || limbA == limbB) {
            continue; // (a joint of the trunk in the pair, or two joints of one limb)
        }
        for (std::size_t a = 0; a < m_skinGroups.size(); ++a) {
            for (std::size_t b = 0; b < m_skinGroups.size(); ++b) {
                const bool between = (m_skinGroups[a].limb == limbA && m_skinGroups[b].limb == limbB) ||
                                     (m_skinGroups[a].limb == limbB && m_skinGroups[b].limb == limbA);
                const std::pair<int, int> pair(static_cast<int>(a), static_cast<int>(b));
                if (between && skinPairRule(m_skinGroups[a], m_skinGroups[b], true) &&
                    std::find(m_dragSkinPairs.begin(), m_dragSkinPairs.end(), pair) == m_dragSkinPairs.end()) {
                    m_dragSkinPairs.push_back(pair);
                }
            }
        }
    }
    // (The forearms' pairs last, and only those not in the list already: two arms pinned to each
    // other have them all, and their rows keep the order they had.)
    for (std::size_t k = 0; m_dragSkinArms && k < m_skinArmExtra.size(); ++k) {
        if (std::find(m_dragSkinPairs.begin(), m_dragSkinPairs.end(), m_skinArmExtra[k]) == m_dragSkinPairs.end()) {
            m_dragSkinPairs.push_back(m_skinArmExtra[k]);
        }
    }
    // THE UPPER ARM AGAINST THE TRUNK IS FOR AN ARM DRAWN IN (2026-12-08): its upper arm is asked
    // about against the trunk's skin, and the torso's capsules stand down for its elbow and its
    // upper arm's middle, only where this drag has hold of THAT ARM'S ELBOW OR UPPER ARM (the
    // effector or a secondary: the Forearm role's joint — the elbow — the UpperArm's, an upper arm's
    // twist helper). Elsewhere the capsules keep them as before the rule. Under a HAND's drag the
    // upper arm's rows on the chest carry the cursor's pull into the body — the hand cannot go
    // where its arm is held off, and the body leans away from its own arm: a hand laid on the hip
    // moved a heavy character's head 97mm where it moved 3, a hand to the side of the neck another's
    // 76 where 0 (the 23-character sweep), and the tied gestures' set-ups — the hands brought
    // together in front before the tie — ended elsewhere on two generations. (The Transform dials
    // and B / S / T stop at the skin whatever the drag: a turn does not push the body.) AND AN ARM
    // WITH A JOINED PIN IN IT keeps the capsules whatever is dragged: a tied arm is held across the
    // body by its tie, and its upper arm held to the chest's skin turned every tied gesture of one
    // generation into another (pulling one tied elbow, the other hand came 15mm where it came 207).
    bool drawn[2] = {kUpperArmTrunkAnyDrag, kUpperArmTrunkAnyDrag};
    {
        const auto draws = [&](int node) {
            if (node < 0) {
                return;
            }
            const int     limb = skinLimbOf(node);
            const RigRole role = m_roles.role(node);
            if ((limb == kArmLeft || limb == kArmRight) &&
                (role == RigRole::UpperArm || role == RigRole::UpperArmTwist || role == RigRole::Forearm)) {
                drawn[limb] = true;
            }
        };
        draws(m_effector);
        for (int secondary : m_secondaries) {
            draws(secondary);
        }
    }
    m_dragUpperArmOff[0] = !drawn[0];
    m_dragUpperArmOff[1] = !drawn[1];
    for (std::size_t k = 0; !kUpperArmTrunkJoined && k < m_joinedNodes.size(); ++k) {
        const int limb = skinLimbOf(m_joinedNodes[k]);
        if (limb == kArmLeft || limb == kArmRight) {
            m_dragUpperArmOff[limb] = true;
        }
    }
    if (m_dragUpperArmOff[0] || m_dragUpperArmOff[1]) {
        m_dragSkinPairs.erase(std::remove_if(m_dragSkinPairs.begin(), m_dragSkinPairs.end(),
                                             [&](const std::pair<int, int>& pair) { return upperArmTrunkPairOff(pair); }),
                              m_dragSkinPairs.end());
        for (BodyVolume& v : m_dragVolumes) {
            for (std::size_t i = 0; i < v.skinCovers.size(); ++i) {
                if (v.skinCovers[i] == kSkinCoversUpperArm && skinUpperArmOffInDrag(static_cast<int>(i))) {
                    v.skinCovers[i] = 0;
                }
            }
        }
    }
    m_dragSkinPairsValid = true;
    // What each pair of bones is found overlapping by, as the drag begins: allowed, and no more.
    if (kNoDragAllowance) {
        return;
    }
    const float slack = kDragSlack * m_sizeScale;
    walkSkin(positions, m_boneRot, 0.0f, m_dragSkinPairs, true, false, nullptr, nullptr, false,
             [&](int a, int b, int, const glm::vec3&, const glm::vec3&, const glm::vec3&, const glm::vec3&, float d, float allowed, float, float) {
                 float& of = m_skinDragAllow[pairKey(a, b)];
                 of = std::max(of, -(d + allowed) + slack);
             });
    if (kTrace) {
        for (const auto& [key, allowed] : m_skinDragAllow) {
            std::fprintf(stderr, "[skin] drag start: bone %d stands %.1f mm inside bone %d's skin: allowed that, and no more\n",
                         static_cast<int>(key >> 32), (allowed - slack) * 1000.0f, static_cast<int>(key & 0xffffffffu));
        }
    }
}

glm::vec3 IkRig::skinClampNeed(int node, glm::vec3 target, const std::vector<glm::vec3>& positions, bool* trunkMet) const {
    if (trunkMet != nullptr) {
        *trunkMet = false;
        tlClampCore = -1;
    }
    const std::size_t n = m_bindPos.size();
    if (!m_skin || node < 0 || static_cast<std::size_t>(node) >= n || positions.size() != n || m_boneRot.size() != n) {
        return target;
    }
    // A LIMB's joint only: a trunk joint carries both arms and the head, and what stands in its
    // way is the solve's to answer with the whole body (carried rigidly to the target, a hanging
    // arm meeting a thigh would throw the chest's target about).
    const int limb = skinLimbOf(node);
    const int ownGroup = m_skinGroupOf[static_cast<std::size_t>(node)];
    if (limb < kArmLeft || limb > kLegRight || ownGroup < 0) {
        return target;
    }
    // ... and never out of a limb that GOES WITH this one: a limb pinned to it (the tie takes it
    // along: read as an obstacle, a tied hand could not be pushed anywhere by its partner) and a
    // limb the same drag has hold of (THE GROUP: both go where the cursor goes). The solve's rows
    // keep those apart.
    bool withLimb[kHead + 1] = {false, false, false, false, false, false};
    auto goesWith = [&](int other) {
        const int l = skinLimbOf(other);
        if (l >= kArmLeft && l <= kLegRight && l != limb) {
            withLimb[l] = true;
        }
    };
    for (std::size_t k = 0; k + 1 < m_joinedNodes.size(); k += 2) {
        if (skinLimbOf(m_joinedNodes[k]) == limb) {
            goesWith(m_joinedNodes[k + 1]);
        } else if (skinLimbOf(m_joinedNodes[k + 1]) == limb) {
            goesWith(m_joinedNodes[k]);
        }
    }
    if (dragActive()) {
        goesWith(m_effector);
        for (int secondary : m_secondaries) {
            goesWith(secondary);
        }
    }
    // The node's own PART, moved with it to the target as it stands: the hand with its palm, the
    // foot with its toes, a forearm, a shin — and never a FINGER, nor the parts further down the
    // limb (fingers give, and the parts below are kept out by the solve's rows).
    thread_local std::vector<char>      carried;
    thread_local std::vector<glm::vec3> moved;
    carried.assign(n, 0);
    bool any = false;
    for (std::size_t i = 0; i < n; ++i) {
        carried[i] = m_skinGroupOf[i] == ownGroup && !m_skinFinger[i] && isAtOrUnder(static_cast<int>(i), node) &&
                             !m_skin->probes(static_cast<int>(i)).empty()
                         ? 1
                         : 0;
        any = any || carried[i];
    }
    if (!any) {
        return target;
    }
    // AGAINST THE TRUNK A HAND CARRIES ITS FINGERS TOO, AND ITS FOREARM COMES WITH IT (2026-12-04;
    // IK_SKIN_CLAMP_PALM_ONLY is the A/B). The target is where the cursor's row pulls the wrist,
    // and that pull is bounded, not small: whatever of the arm the body holds back from it carries
    // the pull INTO the body. Against a leg that is a hand resting on a thigh; against the trunk it
    // was the figure pushing herself over — a hand brought to the chest, its target placed for the
    // palm alone, had its fingers a centimetre in the breast and its forearm across the other one,
    // their rows held it off the target, and the trunk leaned away from its own arm (the head 8cm;
    // 14 with the forearm raised under the breasts). The capsules' clamp had asked the same of the
    // hand's riders. So against the TRUNK's skin the fingers go where the hand goes, and the forearm
    // PIVOTS about the elbow as it stands so that the wrist is at the target: skin of it further
    // than kClampLeverLeast of the way to the wrist moves the target out by its depth over that
    // lever; nearer the elbow it is the elbow's to move (the solve's rows).
    thread_local std::vector<char>      trunkOnly; // 1: a finger; 2: the forearm, pivoted — both carried against the trunk alone
    thread_local std::vector<glm::mat3> turnedStore;
    trunkOnly.assign(n, 0);
    int elbow = -1;
    if (!kNoArmTrunk && !kClampPalmOnly && m_skinGroups[static_cast<std::size_t>(ownGroup)].part == SkinPart::Hand && (limb == kArmLeft || limb == kArmRight) &&
        m_roles.role(node) == RigRole::Hand) {
        int forearmGroup = -1;
        for (std::size_t g = 0; g < m_skinGroups.size(); ++g) {
            if (m_skinGroups[g].limb == limb && m_skinGroups[g].part == SkinPart::Forearm) {
                forearmGroup = static_cast<int>(g);
            }
        }
        elbow = m_roles.find(RigRole::Forearm, m_roles.side(node));
        for (std::size_t i = 0; i < n; ++i) {
            if (m_skin->probes(static_cast<int>(i)).empty()) {
                continue;
            }
            if (m_skinFinger[i] && m_skinGroupOf[i] == ownGroup && isAtOrUnder(static_cast<int>(i), node)) {
                carried[i] = 1;
                trunkOnly[i] = 1;
            } else if (elbow >= 0 && forearmGroup >= 0 && m_skinGroupOf[i] == forearmGroup) {
                carried[i] = 1;
                trunkOnly[i] = 2;
            }
        }
    }
    // OF A MID-LIMB JOINT'S PART, ONLY THE SKIN ABOUT THE JOINT GOES WHERE THE TARGET GOES. A hand
    // carries its palm and a foot its toes wherever they are dragged; an elbow or a knee does not
    // carry its forearm or its shin — the far end stays with a hand on the floor or a planted foot
    // and the segment PIVOTS. Carried whole, a forearm whose wrist end rested against the knee
    // (all fours on a short body: the hands land by the knees) stopped its own elbow dead: every
    // step of the walk put the wrist end into the shin and was refused, and the elbow, asked 6cm
    // out, went nowhere (two small characters of the sweep). So for a joint with another part of
    // its limb below it, the probes within kClampNearShare of the way to that part's joint are
    // the ones tested; the rest of the segment is the solve's rows'. IK_SKIN_CLAMP_WHOLE_PART is
    // the A/B.
    float nearReach = -1.0f; // < 0: the whole part
    if (!kClampWholePart) {
        float nextJoint = 1.0e30f;
        for (std::size_t i = 0; i < n; ++i) {
            const int group = m_skinGroupOf[i];
            if (group < 0 || group == ownGroup || m_skinFinger[i] || !isAtOrUnder(static_cast<int>(i), node)) {
                continue;
            }
            nextJoint = std::min(nextJoint, glm::length(positions[i] - positions[static_cast<std::size_t>(node)]));
        }
        if (nextJoint < 1.0e29f) {
            nearReach = kClampNearShare * nextJoint;
        }
    }
    const std::vector<std::pair<int, int>>& pairs = m_dragSkinPairsValid ? m_dragSkinPairs : m_skinPairs;
    const float                             skin = 0.0005f * m_sizeScale; // (the target rests this far off the skin)
    const std::vector<glm::mat3>*           turned = &m_boneRot;
    if (elbow >= 0) {
        turnedStore = m_boneRot;
        turned = &turnedStore;
    }
    for (int round = 0; round < 4; ++round) {
        const glm::vec3 shift = target - positions[static_cast<std::size_t>(node)];
        moved = positions;
        for (std::size_t i = 0; i < n; ++i) {
            if (isAtOrUnder(static_cast<int>(i), node)) {
                moved[i] += shift;
            }
        }
        // (The forearm, pivoted about the elbow so that the wrist is at the target.)
        glm::vec3 elbowAt(0.0f), toWrist(0.0f);
        float     toWrist2 = 0.0f;
        if (elbow >= 0) {
            elbowAt = positions[static_cast<std::size_t>(elbow)];
            const glm::vec3 from = positions[static_cast<std::size_t>(node)] - elbowAt;
            toWrist = target - elbowAt;
            toWrist2 = glm::dot(toWrist, toWrist);
            glm::mat3       pivot(1.0f);
            const glm::vec3 axis = glm::cross(from, toWrist);
            const float     sine = glm::length(axis);
            if (sine > 1.0e-9f && toWrist2 > 1.0e-8f) {
                pivot = glm::mat3(glm::rotate(glm::mat4(1.0f), std::atan2(sine, glm::dot(from, toWrist)), axis / sine));
            }
            for (std::size_t i = 0; i < n; ++i) {
                if (trunkOnly[i] == 2) {
                    moved[i] = elbowAt + pivot * (positions[i] - elbowAt);
                    turnedStore[i] = pivot * m_boneRot[i];
                }
            }
        }
        float     most = 0.0f; // how far the target must go, along `out`, for the part that needs it most
        glm::vec3 out(0.0f);
        bool      byTrunk = false;
        int       coreLimb = -1; // which of the core the deepest contact is with (the trunk or the head)
        walkSkin(moved, *turned, 0.0f, pairs, true, true, nullptr, &carried, false,
                 [&](int a, int b, int, const glm::vec3&, const glm::vec3& world, const glm::vec3&, const glm::vec3& normal, float d, float allowed, float, float) {
                     if (isAtOrUnder(b, node)) {
                         return;
                     }
                     if (nearReach >= 0.0f && glm::dot(world - target, world - target) > nearReach * nearReach) {
                         return; // (skin of the segment that pivots, not of the joint that is dragged)
                     }
                     const int group = m_skinGroupOf[static_cast<std::size_t>(b)];
                     if (group >= 0 && withLimb[m_skinGroups[static_cast<std::size_t>(group)].limb]) {
                         return;
                     }
                     float      lever = 1.0f;
                     const char only = trunkOnly[static_cast<std::size_t>(a)];
                     if (only != 0) {
                         if (group < 0 || !armCore(m_skinGroups[static_cast<std::size_t>(group)].limb)) {
                             return; // (against a leg or the other arm fingers give and the forearm is the rows': as before)
                         }
                         // AGAINST THE HEAD THE FINGERS GIVE (2026-12-07). The trunk is broad: a
                         // target placed for the fingers too is a hand's breadth further out and
                         // on the same side. The head is a ball a hand's length across: placed
                         // for straight, rigid fingers that arrive first (a hand raised to the
                         // cheek from the hip comes fingers up) the target was pushed a finger's
                         // length out and ROUND the head, and the body leaned after it — the head
                         // 7cm from where it was on the base figure, 1.8 with the palm and the
                         // forearm alone (measured with the solve's skin rows switched off too:
                         // it was the target's own travel, not a push). A finger's row asks next
                         // to nothing, so a fingertip dips into the scalp as it does into a thigh.
                         if (only == 1 && m_skinGroups[static_cast<std::size_t>(group)].limb == kHead && !kClampHeadFingers) {
                             return;
                         }
                         if (only == 2) {
                             lever = toWrist2 > 1.0e-8f ? glm::dot(world - elbowAt, toWrist) / toWrist2 : 0.0f;
                             if (lever < (kClampLeverTry >= 0.0f ? kClampLeverTry : kClampLeverLeast)) {
                                 return; // (by the elbow: the wrist cannot take it out of the skin)
                             }
                             lever = std::min(lever, 1.0f);
                         }
                     }
                     const float clear = d + allowed;
                     if (clear >= -skin) {
                         return;
                     }
                     const float need = (skin - clear) / lever;
                     if (need > most) {
                         most = need;
                         out = m_boneRot[static_cast<std::size_t>(b)] * normal;
                         byTrunk = group >= 0 && armCore(m_skinGroups[static_cast<std::size_t>(group)].limb);
                         coreLimb = byTrunk ? m_skinGroups[static_cast<std::size_t>(group)].limb : -1;
                         if (kTrace || kWalkTrace) {
                             tlClampProbe = a;
                             tlClampField = b;
                         }
                     }
                 });
        if (most <= 0.0f) {
            break;
        }
        target += out * most;
        if (trunkMet != nullptr && byTrunk) {
            *trunkMet = true;
            tlClampCore = coreLimb;
        }
    }
    return target;
}

glm::vec3 IkRig::clampOutOfSkin(int node, const glm::vec3& target, const std::vector<glm::vec3>& positions, bool advance) const {
    const SkinTimed   timed(1);
    const std::size_t n = m_bindPos.size();
    if (!m_skin || node < 0 || static_cast<std::size_t>(node) >= n || positions.size() != n || m_boneRot.size() != n) {
        return target;
    }
    {
        const int limb = skinLimbOf(node);
        if (limb < kArmLeft || limb > kLegRight || m_skinGroupOf[static_cast<std::size_t>(node)] < 0) {
            return target; // (a limb's joint only: skinClampNeed)
        }
    }
    // COLLIDE AND SLIDE. The answer is not "the target, pushed out of whatever it is in" — pushed
    // out by the NEAREST way, a target dragged through a leg left it on the far side the moment it
    // passed the leg's middle: the foot, which the solve's rows rightly kept on the near side, was
    // then asked across, stood still until the pull found a way round, and went 11-14cm in one
    // tick (a foot dragged across the other foot, on every rig). The answer is WALKED TO from the
    // last one: steps of kSlideStep toward the target, each put back outside the skin
    // (skinClampNeed, the part's own skin carried there as it is turned now), until the target is
    // reached, a step gets no nearer, the tick's travel is spent, or — along the skin — the answer
    // would stand further ahead of the joint itself than kSlideLead. So a target taken into
    // another part stops ON it, on the side it came from, and one taken through it slides round
    // — a continuous path, which is one the solve can follow.
    // THE TRAVEL A TICK is what the target itself moved, and kSlideCatchUp for a walk that has
    // fallen behind in free space; where the skin stood in the way, kClampRelease instead: what a
    // target needs is read off the part's skin as it is turned NOW, and a hand that arrives on a
    // thigh is still turning — followed at once the answer changed with the turn, the hand turned
    // back, and a hand held against a thigh shook 18mm a tick through a still hold. The walk goes
    // OUT of the skin at once and comes back in toward it only at that pace.
    SkinClampState* state = nullptr;
    for (SkinClampState& s : m_skinClampState) {
        if (s.node == node) {
            state = &s;
        }
    }
    const float scale = m_sizeScale;
    // (A PLACE ON THE HEAD GOES WITH THE HEAD — IK_SKIN_WALK_STAYS_IN_ROOM is the A/B: where the
    // last answer was a place on the head's own skin, it and the place the walk is on its way round
    // to are carried by whatever the head has moved since. The cursor row's target rides the head
    // inside a solve (ikCursorRows); kept in the room from one tick to the next, the answer was put
    // out of a head that had moved by a hair, the arm followed, the body's balance answered the
    // arm, the head moved again — a hand held on top of the head wandered for as long as the
    // button was down and never came to rest.)
    static const bool kWalkStaysInRoom = std::getenv("IK_SKIN_WALK_STAYS_IN_ROOM") != nullptr; // A/B probe
    const int         headBone = m_roles.find(RigRole::Head);
    const bool        carried = !kWalkStaysInRoom && state != nullptr && state->onHead && headBone >= 0;
    const auto        withHead = [&](const glm::vec3& was) {
        const std::size_t hb = static_cast<std::size_t>(headBone);
        return positions[hb] + m_boneRot[hb] * (glm::transpose(state->headTurn) * (was - state->headAt));
    };
    glm::vec3   cur = state != nullptr ? (carried ? withHead(state->at) : state->at) : positions[static_cast<std::size_t>(node)];
    const float asked = state != nullptr ? glm::length(target - state->asked) : glm::length(target - cur);
    bool        contact = state != nullptr && state->contact;
    float       left = asked + (contact ? kClampRelease : kSlideCatchUp) * scale;
    bool        met = false;
    // AGAINST THE TRUNK THE TARGET SLIDES ONLY AS THE CURSOR DOES (2026-12-04; the body volumes'
    // walk had the rule a day, IkRig::walkOutOfVolumes, and it came here with the hand: the trunk
    // is the one part a cursor can be DEEP inside — a hand held with the pointer in the middle of
    // the belly). At the release pace the target kept creeping along the skin toward the point
    // nearest the cursor for as long as the button was down: two seconds of a hand sliding over the
    // belly with the mouse still, and a drag that never came to rest. So where the trunk's skin is
    // what stands in the way: toward a cursor deep inside it (kTrunkDeep, or as near one side as
    // the other) the target travels kTrunkSlideGain times what the cursor moved and NOTHING while
    // it stands; toward one only just under the skin (a hand laid ON the body) it goes on along the
    // skin at kTrunkShallowPace once the cursor stands, until a step gets it no nearer. Against a
    // limb the walk is as it was. IK_SKIN_WALK_TRUNK_AS_LIMB is the A/B.
    bool      trunkDeep = false, trunkAhead = false;
    float     trunkSlide = 0.0f, trunkShallow = 0.0f;
    bool      stalled = false;   // (on the head or the trunk, under a still cursor: the walk has come no nearer for kHeadStallTicks)
    bool      stallable = false; // (... a walk the stall rule is for: against the head's skin or the trunk's)
    bool      waited = false;  // (this tick the target waited for its joint: kSlideLead)
    glm::vec3 direct = target; // (the cursor put out of the skin the nearest way)
    bool      headAhead = false;
    if (!kTrunkAsLimb) {
        direct = skinClampNeed(node, target, positions, &trunkAhead);
        headAhead = trunkAhead && tlClampCore == kHead;
        // (THE HEAD IS AHEAD WHERE THE CURSOR ITSELF IS THE HEAD'S — 2026-12-07,
        // IK_SKIN_HEAD_AHEAD_BY_NEED is the A/B. Whose skin puts the hand out most is read off
        // the hand as it is turned, and where the neck meets the trunk that is one part's on one
        // tick and the other's on the next: a hand laid on the upper chest stands under the jaw
        // with its fingers by the neck, a hand laid on the side of the neck rests its heel on
        // the shoulder. With it the head's own rules, the target's ride on the head among them,
        // came and went for as long as the hand was held: on three characters of the sweep a
        // hand on the upper chest never came to rest, and on a fourth a hand on the side of the
        // neck lost the ride for good, pushed the head 12cm away and sprang 29cm when the button
        // was let go. The head's rules are for a cursor at or under the HEAD's skin — the head's
        // or the neck's is the skin nearest it, the deepest it is under — whatever else the hand
        // touches; under the trunk's skin the trunk's rules hold, whatever the fingers touch. A
        // function of the cursor and the pose. Where the cursor is in reach of no skin at all,
        // whose skin the hand is put out of says it, as it did.)
        if (trunkAhead && !kHeadAheadByNeed) {
            float     dAt = 0.0f;
            glm::vec3 outAt(0.0f);
            int       boneAt = -1;
            if (skinDistanceToTrunk(target, positions, m_boneRot, dAt, outAt, &boneAt, true)) {
                headAhead = skinIsHeads(boneAt);
            }
        }
        if (trunkAhead) {
            const glm::vec3 outOf = direct - target;
            trunkDeep = glm::length(outOf) >= kTrunkDeep * scale;
            if (!trunkDeep) {
                const glm::vec3 across = target - outOf * kTrunkThin;
                trunkDeep = glm::length(skinClampNeed(node, across, positions) - across) < 1.0e-6f; // (the body ends that near the other way: no one way out)
            }
            // (IN THE HEAD, DEEP IS THE CURSOR'S OWN DEPTH UNDER THE SKIN — IK_SKIN_HEAD_DEEP_BY_NEED
            // is the A/B. `direct` is the cursor put out as far as the HAND needs, as it is turned: a
            // cursor five centimetres under the crown read 7.9cm "deep" with the hand one way and
            // 8.1 with it a few degrees on, either side of kTrunkDeep, and a hand held on top of the
            // head went round a three-tick cycle for as long as the button was down — deep, so the
            // walk stood still and lost its contact; not in contact, so it set off at the free
            // pace; shallow again — the fingers 15-20mm a tick. The head is a ball: a cursor is deep
            // in it by how far under the skin it stands, and nothing else.)
            static const bool kHeadDeepByNeed = std::getenv("IK_SKIN_HEAD_DEEP_BY_NEED") != nullptr; // A/B probe
            if (headAhead && !kHeadDeepByNeed) {
                glm::vec3 onSkin(0.0f), outward(0.0f);
                float     under = 0.0f;
                if (skinOverHeadPoint(target, positions, m_boneRot, onSkin, outward, under)) {
                    trunkDeep = -under >= kHeadDeep * scale;
                }
            }
            const float standing = 1.0f - glm::smoothstep(kTrunkStill * scale, kTrunkMoving * scale, asked);
            trunkSlide = kTrunkSlideGain * asked;
            // (ON THE HEAD THE LAST OF THE WAY IS TAKEN SLOWER, kHeadShallowPace — 2026-12-07,
            // IK_SKIN_HEAD_PACE_AS_TRUNK is the A/B: the trunk is broad and a target that goes
            // on 2.5cm a tick along it turns nothing; round a chin or a jaw the same pace carried
            // the target round the feature in two ticks and the arm swivelled after it, the
            // elbow 6cm a tick for four ticks of a still hold on the reference rigs.)
            const float pace = headAhead && !kHeadPaceAsTrunk ? kHeadShallowPace : kTrunkShallowPace;
            trunkShallow = std::max(trunkSlide, asked + pace * scale * standing);
            if (contact) {
                left = trunkDeep ? trunkSlide : trunkShallow;
            }
            // ON THE HEAD, UNDER A CURSOR THAT STANDS, A WALK THAT COMES NO NEARER COMES NO FURTHER
            // IN (2026-12-07; IK_SKIN_HEAD_WALK_NEVER_STALLS is the A/B). What a place needs is read
            // off the hand as it is turned NOW, and a hand that follows the target onto a chin, a
            // jaw or the side of the neck turns as it comes: the walk went in a centimetre, the hand
            // turned into the skin, the walk was put out a centimetre and a half, the hand turned
            // back — for as long as the button was down (the touch matrix: a hand held on the chin
            // moved 5-30mm a tick through the whole of an 80-tick hold on one reference rig, and
            // stepped again when the button was let go on three). While the walk is still getting
            // somewhere — a new nearest place to where it is going, every few ticks — it goes on as
            // it did, put-backs and all; once kHeadStallTicks have brought none it takes no step IN
            // (and is not let down onto the skin) until the cursor moves. It is still put OUT of
            // the skin at once, so from there the answer can only go one way, and comes to rest.
            // (A pace halved at each put-back was tried first: the put-backs of the way THERE
            // stalled a hand two or three centimetres short of the chin on two rigs.)
            // (AND ON THE TRUNK — 2026-12-08, IK_SKIN_TRUNK_WALK_NEVER_STALLS is the A/B. The
            // same cycle met the trunk's shallow walk: a hand laid on the upper chest with its
            // forearm across a breast — the forearm's skin against the breast's firm core is what
            // puts the target out — went round 54-63mm from its cursor, a millimetre or two a tick,
            // for as long as the button was down, and the hold never came to rest (one character of
            // the sweep under the softer breast defaults; the walk's own trace: "1.9mm nearer" each
            // tick, put back by as much as the forearm turned). A walk that is still getting
            // somewhere is untouched, as on the head; one that has converged takes no step anyway.)
            stallable = headAhead || (!kTrunkWalkNeverStalls && !trunkDeep);
            stalled = stallable && state != nullptr && asked <= kTrunkStill * scale && state->stillStall >= kHeadStallTicks &&
                      !(headAhead && kHeadWalkNeverStalls);
            if (stalled) {
                left = 0.0f;
                met = contact; // (it rests where it rested: no step is tried, and none is needed to say so)
            }
        }
    }
    // STUCK AGAINST THE SIDE OF THE HEAD, THE WALK SETS OUT ROUND IT (2026-12-07;
    // IK_SKIN_HEAD_AIM_AT_CURSOR is the A/B). A hand taken from the hip to the top of the head in
    // ONE stroke meets the side of the head on the way, and its cursor ends a few centimetres
    // under the crown: from the temple that cursor lies almost straight BEHIND the skin — a step
    // toward it is put straight back out, 1.2mm nearer for 15 — so the walk took the hand to be
    // resting, and it stayed edge-on against the temple, ten centimetres from the cursor (the
    // hands gallery's hand on the head, which lay flat on the crown while one rounded shape stood
    // for the head: its dome let the same step slide). A cursor only just under the skin means
    // "here, on it", and where that is, is no question: the skin over the cursor (`place`,
    // below). The head is a ball a hand's length across, so where the walk toward
    // the cursor comes to nothing more than kHeadRoundFrom from that place, it sets out for the
    // PLACE instead — along the skin, at the head's own pace, the hand waiting for a joint that is
    // held back as ever — and a hand that met the temple goes on over the crown. Once it has set
    // out it goes on for as long as the hand stays against the head (stopped again where it came
    // within kHeadRoundFrom, as first built, it rested that far short of the place); while the
    // cursor moves the place is read afresh, and once the cursor stands it is KEPT as it was,
    // carried with the head (a goal that moves under a still cursor is never reached). ONLY WHERE
    // IT IS STUCK FAR FROM IT: heading for the place always, as first built, a hand held on a cheek, a
    // chin or the neck — which the walk toward the cursor brings within a centimetre or two of
    // the place and lets rest — went on creeping after it for the whole of an 80-tick hold on
    // seven of the eight reference rigs (the touch matrix: 14-60 ticks of motion before). Round
    // the TRUNK the walk heads for the cursor and nothing else: the place over a cursor that lies
    // under the far side of a body is half way round it, and a hand that meets the belly head-on
    // rests there.
    const bool mayRound = headAhead && !trunkDeep && !kHeadAimAtCursor;
    // (THE PLACE: the head's skin over the joint's own target — not `direct`, the target put out
    // the nearest way FROM WHERE IT IS: that is read off the hand as it is turned and the forearm
    // as it stands, and for a hand edge-on at the temple with its elbow low in front it lay in
    // front of the forehead; the hand went over the crown and on down the brow, and pushed the
    // head 4cm back.)
    static const bool kRoundToDirect = std::getenv("IK_SKIN_HEAD_ROUND_TO_DIRECT") != nullptr; // A/B probe
    glm::vec3         place = direct;
    if (mayRound && !kRoundToDirect) {
        glm::vec3 onSkin(0.0f), outward(0.0f);
        float     under = 0.0f;
        if (skinOverHeadPoint(target, positions, m_boneRot, onSkin, outward, under)) {
            // (... the point of the skin itself, whichever way the hand is turned: every step of
            // the walk toward it is put out of the skin by what the palm needs THERE, so the hand
            // goes round touching and comes to rest touching. A place read off the hand's turn
            // (IK_SKIN_HEAD_PLACE_BY_NEED, the A/B) moves as the hand turns onto it; one stood the
            // joint's clearance off the skin left the palm hanging a centimetre over the crown
            // wherever the arm ran out short of it.)
            static const bool kPlaceByNeed = std::getenv("IK_SKIN_HEAD_PLACE_BY_NEED") != nullptr; // A/B probe
            place = kPlaceByNeed ? skinClampNeed(node, onSkin, positions) : onSkin;
        }
    }
    bool      rounding = state != nullptr && state->rounding && contact && mayRound;
    glm::vec3 goal = !rounding ? target : asked <= kTrunkStill * scale ? (carried ? withHead(state->roundGoal) : state->roundGoal) : place;
    const SkinPart ownPart = m_skinGroups[static_cast<std::size_t>(m_skinGroupOf[static_cast<std::size_t>(node)])].part;
    const bool     leadCapped = !kNoSlideLead && (ownPart == SkinPart::Hand || ownPart == SkinPart::Foot);
    tlClampProbe = tlClampField = -1;
    for (int k = 0; k < kSlideSteps; ++k) {
        const glm::vec3 to = goal - cur;
        const float     dist = glm::length(to);
        if (dist < 1.0e-5f || left <= 1.0e-6f) {
            break;
        }
        const float     step = std::min({dist, kSlideStep * scale, left});
        const glm::vec3 straight = cur + to * (step / dist);
        bool            byTrunk = false;
        const glm::vec3 cand = skinClampNeed(node, straight, positions, &byTrunk);
        const bool      pushed = glm::length(cand - straight) > 1.0e-5f;
        if (pushed && !met) {
            met = true;
            if (byTrunk && trunkAhead) {
                left = std::min(left, trunkDeep ? trunkSlide : trunkShallow); // (the trunk's own rule, above)
            } else {
                left = std::min(left, asked + kClampRelease * scale); // (the skin is in the way: the slower pace from here)
            }
        }
        if (kWalkTrace) {
            std::fprintf(stderr, "[skin-walk] node %d step %d: %.1f mm to go, a step of %.1f, pushed %.1f mm by the skin, %.2f mm nearer (bone %d's skin against bone %d's)\n",
                         node, k, dist * 1000.0f, step * 1000.0f, glm::length(cand - straight) * 1000.0f,
                         (dist - glm::length(goal - cand)) * 1000.0f, tlClampProbe, tlClampField);
        }
        if (dist - glm::length(goal - cand) < kSlideLeastGain * step) {
            if (pushed && glm::length(cand - cur) > step) {
                cur = cand; // (the part's turn has put the place it stood inside the skin: out at once)
            }
            if (mayRound && !rounding && glm::length(place - cur) > kHeadRoundFrom * scale) {
                rounding = true; // (stuck far from the place over the cursor: round the head to it)
                goal = place;
                continue;
            }
            break; // (no nearer: it rests against the skin, or has slid as near as the skin lets it)
        }
        if ((met || contact) && leadCapped) {
            // (kSlideLead: along the skin a hand's or a foot's target waits for a joint that something holds back.)
            const glm::vec3& here = positions[static_cast<std::size_t>(node)];
            const float      lead = glm::length(cand - here);
            if (lead > kSlideLead * scale && lead > glm::length(cur - here)) {
                waited = true;
                break;
            }
        }
        left -= byTrunk && pushed && trunkAhead ? glm::length(cand - cur) : step; // (along the trunk: what the target really went, as the volumes' walk counts it)
        cur = cand;
    }
    // ON THE HEAD, WHERE THE WALK STOPS THE HAND IS LET DOWN ONTO THE SKIN (2026-12-07;
    // IK_SKIN_HEAD_NO_SETTLE is the A/B). The walk stops where a step gets no nearer, or where the
    // joint is held back and the target waits for it (kSlideLead) — and that place is as far off
    // the skin as the last push-out left it, which was made for the hand a step further on: on top
    // of the head, where the arm runs out three centimetres short of the place over the cursor and
    // the crown falls away under the hand, the whole hand hung 12mm over the skin, on every one of
    // twelve strokes. The answer is lowered along the way the skin under it faces for as far as the
    // hand, carried there as it is turned, is still clear (by halves: the last place nothing
    // pushes it out of), so it rests touching; where it touches already, nothing moves.
    static const bool kHeadNoSettle = std::getenv("IK_SKIN_HEAD_NO_SETTLE") != nullptr; // A/B probe
    if (!kHeadNoSettle && headAhead && (met || contact) && !stalled) {
        glm::vec3 onSkin(0.0f), outward(0.0f);
        float     off = 0.0f;
        if (skinOverHeadPoint(cur, positions, m_boneRot, onSkin, outward, off) && off > 1.0e-4f) {
            const auto clearAt = [&](float down) {
                const glm::vec3 at = cur - outward * down;
                return glm::length(skinClampNeed(node, at, positions) - at) < 1.0e-5f;
            };
            float clear = 0.0f, most = std::min(off, kHeadSettleMost * scale);
            if (clearAt(most)) {
                clear = most;
            } else {
                for (int k = 0; k < 6; ++k) {
                    const float mid = 0.5f * (clear + most);
                    (clearAt(mid) ? clear : most) = mid;
                }
            }
            cur -= outward * clear;
        }
    }
    {
        // (Where it rests must itself be outside: the part may have turned since the last tick.)
        const glm::vec3 out = skinClampNeed(node, cur, positions);
        met = met || glm::length(out - cur) > 1.0e-5f;
        cur = out;
    }
    if (advance) {
        if (state == nullptr) {
            m_skinClampState.push_back({});
            state = &m_skinClampState.back();
            state->node = node;
        }
        state->at = cur;
        state->asked = target;
        state->contact = met;
        state->rounding = rounding && met;
        state->roundGoal = goal;
        // (ON THE HEAD: the head's skin stood in a step's way this tick — or it did before, and the
        // head still holds the answer back from the cursor. A tick in which no step was pushed
        // — the walk took none, or the hand had turned clear for a moment — is not a tick off
        // the head: read by the tick's own steps alone the answer was "on the head" every other
        // tick of a hold, the cursor row's ride came and went with it, and a walk that stalled
        // on such a tick was off the head for good, the head pushed three centimetres by a hand
        // that stood a centimetre short of the cheek.)
        state->onHead = headAhead && (met || (state->onHead && glm::length(target - cur) > kOnHeadHeld * scale));
        if (!(stallable && asked <= kTrunkStill * scale)) {
            state->stillBest = 1.0e9f;
            state->stillStall = 0;
        } else if (glm::length(goal - cur) < state->stillBest - kHeadProgress * scale) {
            state->stillBest = glm::length(goal - cur);
            state->stillStall = 0;
        } else if (!waited) {
            ++state->stillStall; // (a tick spent waiting for the joint is no tick of coming no nearer)
        }
        if (headBone >= 0) {
            state->headAt = positions[static_cast<std::size_t>(headBone)];
            state->headTurn = m_boneRot[static_cast<std::size_t>(headBone)];
        }
        if (kTrace && glm::length(cur - target) > 1.0e-4f) {
            std::fprintf(stderr, "[skin-clamp] node %d's target stands %.1f mm from the one asked (the skin in its way: %d; last met: bone %d's skin against bone %d's)\n",
                         node, glm::length(cur - target) * 1000.0f, met ? 1 : 0, tlClampProbe, tlClampField);
        }
    }
    return cur;
}

void IkRig::updateSkinAllowances(const std::vector<glm::vec3>& positions) {
    if (!m_skin || m_skinDragAllow.empty() || m_boneRot.size() != positions.size()) {
        return;
    }
    const float slack = kDragSlack * m_sizeScale;
    for (auto it = m_skinDragAllow.begin(); it != m_skinDragAllow.end();) {
        const int a = static_cast<int>(it->first >> 32);
        const int b = static_cast<int>(it->first & 0xffffffffu);
        float     allowedAtBind = 0.0f;
        {
            const auto bind = m_skinBindAllow.find(it->first);
            allowedAtBind = bind != m_skinBindAllow.end() ? bind->second : 0.0f;
        }
        // What the pair has given back it does not get back: its allowance follows its deepest probe DOWN.
        const SkinField&              field = skinFieldFor(a, b);
        const std::vector<glm::vec3>& probes = m_skin->probes(a);
        const glm::mat3               toField = glm::transpose(m_boneRot[static_cast<std::size_t>(b)]);
        float                         deepest = 0.0f;
        for (const glm::vec3& probe : probes) {
            const glm::vec3 world = positions[static_cast<std::size_t>(a)] + m_boneRot[static_cast<std::size_t>(a)] * probe;
            const glm::vec3 local = toField * (world - positions[static_cast<std::size_t>(b)]);
            float           d = 0.0f, validity = 0.0f, slope = 1.0f;
            glm::vec3       out(0.0f);
            if (field.sample(local, d, out, validity, slope)) {
                deepest = std::max(deepest, -(d + allowedAtBind));
            }
        }
        if (deepest > 0.0f) {
            it->second = std::min(it->second, deepest + slack);
            ++it;
        } else {
            it = m_skinDragAllow.erase(it);
        }
    }
}

} // namespace pose
