// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturesoftbody.h
 * @brief The Armature's SOFT-BODY state types (namespace pose::armaturestate): a breast's mass (on
 *        a pectoral bone, or boneless), a boneless breast's delta field, a cheek's mass, a
 *        thigh's, the acceleration reader the masses share, and a limb's fold (a knee, an elbow:
 *        where two skins press). Plain data; the class names them as its own (`using`, in
 *        armature.h). The model is armaturebreasts.cpp's, armaturebreastfield.cpp's,
 *        armaturebuttocks.cpp's, armaturethighs.cpp's and armaturefoldcontact.cpp's; the common
 *        entry points are armaturesoftbody.cpp's.
 *        Qt-free (std + GLM).
 */

#ifndef ARMATURE_SOFT_BODY_H
#define ARMATURE_SOFT_BODY_H

#include <glm/glm.hpp>

#include <vector>

namespace pose::armaturestate {

/// WHICH SIDE OF A BREAST A LIMB PART IS ON (armaturebreastcontact.cpp: THE PARTS THAT HOLD IT
/// UP): how much the part (a bone of a limb) holds the breast up, 0 .. 1 — kept from reading to
/// reading for a part that has sunk into it, where its touches' normals no longer say which side
/// it came from.
struct HeldUpPart {
    int   bone = -1;
    float under = 0.0f;
};

/// One touch of the limbs' skin on the trunk's skin at the EDGE of a bone-carried breast's patch
/// (armaturebreastcontact.cpp: breastContactProject), as a pose has it: IkRig::SkinTouch's fields,
/// how far the touch is to be trusted, and what the re-read where that skin has gone takes from
/// the touch's own place as built.
struct BreastEdgeTouch {
    int       probeBone = -1;   ///< IkRig::SkinTouch: whose skin ...
    glm::vec3 world{0.0f};      ///< ... where the probe stands in the pose ...
    glm::vec3 local{0.0f};      ///< ... and in the field bone's frame ...
    glm::vec3 outward{0.0f};    ///< ... the way out of the skin there ...
    float     distance = 0.0f;  ///< ... and how far it is from it (m; negative: inside).
    float     trust = 1.0f;     ///< How far it is real skin (kTrunkBulge*, kTrunkDeep*).
    float     shareAt = 0.0f;   ///< breastSkinShareAt at the touch as built ...
    float     moveAt = 0.0f;    ///< ... breastMoveShareAt there (at the cache's `squash`) ...
    glm::vec3 acrossAt{1.0f};   ///< ... and breastAcross there: the first pass of the re-read.
};

/// THE BREAST'S EDGE AS ONE POSE HAS IT (armaturebreastcontact.cpp: breastContactProject). The
/// trunk's skin round a bone-carried breast's patch is read AS BUILT, the same for every reading
/// the contact makes of one pose — ten or eleven a tick while a limb is on the breast — so what
/// of the limbs touches it, how far each touch is to be trusted and what the re-read takes from
/// each touch's place are found once a pose and kept here, keyed by everything the finding reads.
struct BreastEdgeCache {
    bool                         valid = false;
    const void*                  rig = nullptr;   ///< The IkRig the touches were found with ...
    const void*                  shell = nullptr; ///< ... and its skin shell.
    float                        reach = 0.0f;    ///< How far from the skin a touch was looked for (m).
    float                        squash = 0.0f;   ///< The squash's share `moveAt` was taken at.
    std::vector<int>             bones;           ///< The fields read: the breast's share bones, in order.
    std::vector<glm::vec3>       positions;       ///< The pose: every joint ...
    std::vector<glm::mat3>       rotations;       ///< ... and every bone's world rotation.
    std::vector<int>             starts;          ///< Where each field's touches begin in `touches` (one more than `bones`).
    std::vector<BreastEdgeTouch> touches;         ///< In the order the readings take them; a touch not trusted at all is left out.
};

/// THE ACCELERATION READER the soft body's masses read their jolt with (armaturebreasts.cpp,
/// armaturebuttocks.cpp, armaturethighs.cpp — one reader a mass, at the place of its flesh):
/// a point's velocity SMOOTHED before it is differenced and the acceleration smoothed after, so
/// a millimetre of tick-to-tick tremble (a g and a half raw) reads as nothing while a jolt keeps
/// its impulse; then the dead band and the cap.
struct SoftBodyAccelReader {
    glm::vec3 pos{0.0f}, vel{0.0f}, accel{0.0f}; ///< The last position and smoothed velocity (world), the smoothed acceleration (g).
    int       samples = 0;
    bool      fromRest = false; ///< The next sample is a sequence's first, taken of a body that STOOD STILL until now (startAtRest).
    void      reset() { pos = vel = accel = glm::vec3(0.0f); samples = 0; fromRest = false; }
    /// A SEQUENCE OF TICKS BEGINS WITH THE BODY AT REST (2026-12-07): a drag's first tick, a fall's,
    /// a figure move's. The first sample is then taken as the place of a point whose velocity is
    /// KNOWN to be nothing, so the next one reads the whole change of velocity as the acceleration
    /// it is. With reset() alone the first sample only stored the place and the second ADOPTED the
    /// velocity it found with no acceleration read — the impulse a sequence begins with was thrown
    /// away while the one it ends with was read whole: the flesh hardly lagged as a quick move
    /// began and overshot as it stopped (a 12-tick carry trailed 4.5mm and overshot 10 on the base
    /// figure). A landing's kick keeps reset(): the kick IS that stop's impulse.
    /// POSESTUDIO_SOFTBODY_READER_COLD_START=1 is the A/B.
    void startAtRest() {
        reset();
        fromRest = true;
    }
    /// One tick: the acceleration the mass feels (g, world) after the band and the cap, @p magOut its magnitude.
    /// @p dt is the time the point REALLY travelled for since the last sample — never the springs'
    /// clamped integration step (tickSoftBody keeps the two apart).
    glm::vec3 sample(const glm::vec3& p, float dt, float velSmooth, float accelSmooth, float deadG, float maxG, float& magOut);
};

/// A BREAST's mass (armaturebreasts.cpp): what carries it, how full it is, where it hangs from,
/// and the spring's state.
struct Breast {
    int       bone = -1;         ///< The pectoral that carries the breast; -1 for a BONELESS breast (`field`).
    int       field = -1;        ///< A boneless breast's delta field (0 left, 1 right: m_breastFields); -1 where a bone carries it.
    int       parent = -1;       ///< The chest: the bone whose frame the mass moves in (the pectoral's parent, or the field's spine link).
    float     size = 0.0f;       ///< Its fullness: 0 (a flat chest: no motion) .. 1 (the base female) .. 3, off the skin's profile (setupBreasts) or, boneless, the chest's silhouette (BreastField::size).
    glm::vec3 pivotTopBind{0.0f}; ///< Its upper attachment on the chest wall (model space at bind), kBreastLever over the nipple: the swing's pivot.
    float     protrusion = 0.0f; ///< The nipple's distance forward of the base (m).
    float     lever = 0.05f;     ///< The nipple's distance from the swing's pivot (m).
    float     side = 1.0f;       ///< +1 the left breast (outward is +x), -1 the right.
    glm::vec3 disp{0.0f};        ///< The FREE mass's displacement from the sculpt (m, chest frame: sideways, along the chest, out along the tether): the jiggle's own, with nothing of a limb in it (`contact`).
    glm::vec3 vel{0.0f};
    // THE JOLT IS READ AT THE FLESH (2026-12-07): each breast reads the acceleration of ITS OWN
    // place on the chest — the middle of its body, carried by the chest as it stands — and feels
    // its own effective gravity. Read at the chest JOINT, as it was (one reader for both), a
    // turn of the chest about its own joint jolted nothing: a torso twisted or rolled quickly
    // carried two breasts as still as stones, and the two could never move against each other.
    SoftBodyAccelReader reader;                  ///< The acceleration of the breast's own place (Armature::breastMassPoint).
    glm::vec3           gravity{0.0f, -1.0f, 0.0f}; ///< Effective gravity in g (world): g less that acceleration, smoothed.
    // WHAT PRESSES ON IT (armaturebreastcontact.cpp): where the breast stands — its apex and the
    // chest wall behind it at bind (model space) and how far it reaches across the chest — and
    // what a limb in its way has done to it.
    glm::vec3 apexBind{0.0f};    ///< The breast's furthest point forward at bind (the nipple).
    glm::vec3 baseBind{0.0f};    ///< The chest wall straight behind it.
    float     reachIn = 0.07f;   ///< How far the breast reaches from the apex toward the sternum (m) ...
    float     reachOut = 0.08f;  ///< ... toward the armpit ...
    float     reachUp = 0.09f;   ///< ... up the chest ...
    float     reachDown = 0.05f; ///< ... and down to the fold.
    // A LIMB'S PUSH IS A LAYER OF ITS OWN (2026-12-05, armaturebreastcontact.cpp: THE PUSH FOLLOWS):
    // what the skin shows is the free mass's place PLUS `contact`, in a tick sequence and between
    // ticks alike. The jiggle never sees a limb, and the push never jiggles: it is led to where
    // the contact wants the breast (`contactTarget`, held with a little slack) and follows without
    // overshoot (`contactVel`).
    glm::vec3 contact{0.0f};          ///< What a limb in the breast's way adds to where the free mass has it (m, chest frame): zero with nothing on it.
    glm::vec3 contactVel{0.0f};       ///< ... and how fast it is following its target (m/s; a tick sequence's, zero between ticks).
    glm::vec3 contactTarget{0.0f};    ///< Where the push is being led: the contact's reading, held with slack (kBreastHeldBall) so that a reading that hunts by a hair leads nowhere.
    bool      contactSettled = true;  ///< The push has reached its target and stands (a tick sequence's "at rest" for the contact).
    float     contactPush = 0.0f;     ///< How far the push has the skin from where the free mass would show it (m): 0 with nothing in its way.
    glm::vec3 contactWay{0.0f};       ///< THE ONE WAY the last reading of what touches it sent it (the chest's frame; zero: none): the next reading's first choice, so that the way does not flip between two that cost the same.
    std::vector<HeldUpPart> heldUp;   ///< THE LIMB PARTS THAT HOLD IT UP, as the last reading left them: a part that came at it from below is still under it once it has sunk in (rememberHeldUp).
    float     contactResidual = 0.0f; ///< ... and how deep a limb still stands in the breast after it (m): what its limits did not let it give.
    int       contactTouches = 0;     ///< ... and how many points of the limbs' skin were in its way.
    float     contactMoved = 0.0f;    ///< How far the last tick moved the push (m): the trace's.
    float     contactBall = 0.0f;     ///< The slack the target is held with, where a hunt wider than kBreastHeldBall has widened it (m; 0 = the plain one).
    glm::vec3 contactWent{0.0f};      ///< The last step the held target took (m, chest frame): a step that goes back on it is the reading hunting between two places.
    float     contactStillCap = -1.0f; ///< Under a STILL POSE, the most the held target may step (m; negative: no cap): halved at each step that goes back on the one before (holdBreastPush), dropped the moment a joint moves ...
    int       contactStillRun = 0;     ///< ... or after kBreastStillRunFree steps in a row that did not go back: the target is going somewhere.
    bool      contactRedraw = false;  ///< BETWEEN TICKS: the last reading changed what the skin shows (its contact or its squash): the pectoral's skin transform is to be written again.
    // THE SKIN'S SHARE OF THE BREAST'S MOTION (a breast a BONE carries; armaturebreastcontact.cpp):
    // skin weights blend across the edge of the pectoral's patch — half the breast's motion AT the
    // edge, all of it a few centimetres inside, none a few centimetres out on the chest — and a
    // limb is let into the skin, and the contact answers a touch, by that share. A small grid over
    // the patch and its surroundings at bind; empty for a boneless breast (its field's weight says it).
    glm::vec3          shareOrigin{0.0f}; ///< The grid's first node (model space at bind).
    float              shareCell = 0.0f;  ///< Its spacing (m).
    glm::ivec3         shareSize{0};      ///< Its nodes per axis.
    std::vector<float> share;             ///< Per node (x fastest): 0 .. 1.
    std::vector<float> skinNear;          ///< Per node: how far the nearest real skin sample (the patch's or the trunk's) is (m). Where a skin FIELD reads a probe as inside, real skin must be near it (armaturebreastcontact.cpp: kTrunkBulge*).
    std::vector<int>   shareBones;        ///< The trunk bones, other than `bone`, whose skin stands in the edge: their skin gives too, by its share.
    mutable BreastEdgeCache edge;         ///< What of the limbs touches that edge, as the last pose read had it (breastContactProject).
    // THE CHEST WALL ROUND THE BREAST (a breast a bone carries): a plane through the trunk's own
    // skin about its patch, z = wallPlane.x + wallPlane.y * x + wallPlane.z * y at bind — the rib
    // cage falls away toward the armpit, and a breast's outer half stands out of THAT, not out of
    // a wall straight across the chest — and how far the apex stands out of it (m).
    glm::vec3 wallPlane{0.0f};
    float     wallDepth = 0.0f; ///< 0: no plane (the wall is taken straight across, behind the breast's body).
    // THE SQUASH (armaturebreastsquash.cpp): a breast a limb presses on CHANGES SHAPE — it is
    // compressed along the push, its far side staying where it is attached, and bulges out
    // across it — by its size. Where its body stands at bind, how much of a push it takes up by
    // changing shape, and the shape it is in.
    glm::vec3 squashCentre{0.0f};     ///< The middle of the breast's body at bind (model space).
    glm::vec3 squashRadii{0.0f};      ///< Its half-extents there (m): sideways, along the chest, out of it. Zero: this breast is not squashed.
    float     squashShare = 0.0f;     ///< How much of a limb's push it takes up by changing shape (0 = it moves as one piece .. 1 = its far side stays), before the tab's Squish.
    float     squashSoft = 1.0f;      ///< How soft it is to a limb, by its size (1 = the base female): what its give is scaled by.
    float     squashHeld = 0.0f;      ///< 1 while a limb's push is on it (`contact` is not zero), else 0: the shape is the PUSH's alone, and grows and goes with it.
    glm::vec3 squashShift{0.0f};      ///< The part of the mass's displacement the skin shows as a change of SHAPE and not as a move (m, chest frame, in what the skin shows).
    glm::vec3 squashCarry{0.0f};      ///< A bone-carried breast: the move a limb's push gives its BODY as one (m, chest frame) — the carry fields' weight; the skin transform shows it by the skin weights, the fields the rest.
    float     squash[6] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}; ///< The strain it is in, in the chest's frame at bind: xx yy zz xy xz yz (the twelve squash fields' weights: Armature::softBodyWeight).
};

/// A BONELESS breast's delta field (armaturebreastfield.cpp): where the breast stands on the
/// chest's own skin, how full it is, and how far the field reaches.
struct BreastField {
    bool      valid = false;       ///< This side's breast is a field: its apex is carried by no pectoral bone, and it is full enough to move.
    int       chest = -1;          ///< The spine link that owns the skin at the apex: the frame the mass moves in.
    float     size = 0.0f;         ///< Its fullness, on Breast::size's scale (0 flat .. 1 the base female .. 3).
    glm::vec3 apexBind{0.0f};      ///< The breast's furthest point forward at bind (model space): the field's centre.
    float     wallZ = 0.0f;        ///< The ribs under the fold (bind z): the chest wall behind the breast.
    float     radiusIn = 0.07f;    ///< The field's reach from the apex toward the sternum (m) ...
    float     radiusOut = 0.08f;   ///< ... toward the armpit ...
    float     radiusUp = 0.09f;    ///< ... up the chest ...
    float     radiusDown = 0.05f;  ///< ... and down to the fold.
};

/// A FOLD of a limb (armaturefoldcontact.cpp): a knee or an elbow, whose two segments' skins
/// press against each other once it is folded far enough — the joint, its fold channel, and the
/// ladder of angles the Model baked a contact field for (foldcontactfields.cpp).
struct FoldJoint {
    static constexpr int kMaxSamples = 12; ///< The most rungs a fold's ladder has.
    int   bone = -1;      ///< The fold's own bone: the shin, the forearm.
    int   upper = -1;     ///< The bone of the segment above it: the thigh, the upper arm.
    int   end = -1;       ///< The limb's end below it: the foot, the hand.
    int   axis = 0;       ///< The fold channel (0/1/2 = x/y/z) ...
    float sign = 1.0f;    ///< ... and its sense: the fold in degrees is sign * the channel's value.
    float mostDeg = 0.0f; ///< The fold at the channel's limit.
    int   samples = 0;    ///< The rungs baked (0: the two segments never meet, or nothing was baked) ...
    float sampleDeg[kMaxSamples] = {}; ///< ... at these folds, ascending ...
    float onsetDeg = 0.0f; ///< ... the first of them fading in from here: under it the skins do not touch.
};

/// A CHEEK's mass (armaturebuttocks.cpp).
struct Buttock {
    float     side = 1.0f;     ///< +1 the left cheek (outward is +x), -1 the right.
    glm::vec3 apexBind{0.0f};  ///< The cheek's fullest point at bind (model space): the field's centre.
    glm::vec3 massBind{0.0f};  ///< Where its jolt is read (model space at bind): part of the way from the hip joint to the apex — the middle of the cheek's flesh.
    glm::vec3 disp{0.0f};      ///< The mass's displacement (m, hips frame: sideways, along the trunk; z unused).
    glm::vec3 vel{0.0f};
    SoftBodyAccelReader reader; ///< The acceleration of the cheek's own place (the jolt at the flesh: armaturebuttocks.cpp).
};

/// A THIGH's mass (armaturethighs.cpp): where the thigh lies at bind — the field is laid out
/// along it — and the spring's state.
struct Thigh {
    float     side = 1.0f;      ///< +1 the left thigh (outward is +x), -1 the right.
    int       bone = -1;        ///< The thigh bone: the frame the mass moves in.
    int       knee = -1;        ///< The shin: the far joint of the segment.
    glm::vec3 hipBind{0.0f};    ///< The thigh's joint at bind (model space) ...
    glm::vec3 kneeBind{0.0f};   ///< ... and the knee's.
    glm::vec3 axisBind{0.0f, -1.0f, 0.0f}; ///< The unit direction from the one to the other ...
    float     length = 0.4f;    ///< ... and the distance (m).
    glm::vec3 softBind{0.0f};   ///< The limb's soft side at bind, square to the bone: toward the other leg and a little back.
    glm::vec3 disp{0.0f};       ///< The mass's displacement (m, the thigh's frame = the bind's axes).
    glm::vec3 vel{0.0f};
    SoftBodyAccelReader reader; ///< The acceleration of the thigh's middle.
};

} // namespace pose::armaturestate

#endif // ARMATURE_SOFT_BODY_H
