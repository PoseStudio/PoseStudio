// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturesoftbodyshared.h
 * @brief What the soft body's translation units share — armaturesoftbody.cpp, armaturebreasts.cpp,
 *        armaturebreastfield.cpp, armaturebuttocks.cpp, armaturethighs.cpp — and nobody else
 *        includes: the trace switches (and, through it, util/envlever.h, the reader of the
 *        look's levers), when a mass counts as
 *        at rest, how many substeps a tick takes, and the DELTA-FIELD MASS's integration step (a
 *        cheek's, a thigh's).
 *
 * Each part's MODEL and its tuning constants stay in its own file. The breasts' integrator (a
 * floor below the sculpt, a wall about the pose's rest, a tether) is deliberately not the
 * delta-field masses': the two were calibrated apart. Qt-free (std + GLM).
 */

#ifndef ARMATURE_SOFT_BODY_SHARED_H
#define ARMATURE_SOFT_BODY_SHARED_H

#include "envlever.h" // envNonEmptyOr: the look's levers

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace pose {

// THE LOOK'S A/B LEVERS (POSESTUDIO_BREAST_*, POSESTUDIO_BUTTOCK_*, POSESTUDIO_THIGH_*) are read
// with envNonEmptyOr (util/envlever.h): the variable's value, or the default when it is unset
// or EMPTY. Read once by each caller, at start-up.

/// POSESTUDIO_BREAST_TRACE=1: what the set-up read off the figure — each breast's profile and the
/// fullness it was given, a boneless breast's field, the cheeks' apexes, the thighs. =2: the first
/// breast's, the left cheek's and the left thigh's mass per tick as well.
inline const bool kSoftBodyTrace = envSet("POSESTUDIO_BREAST_TRACE");
inline const bool kSoftBodyTickTrace = kSoftBodyTrace && std::getenv("POSESTUDIO_BREAST_TRACE")[0] == '2';

/// THE JOLT IS READ AT THE FLESH (2026-12-07): a breast and a cheek read the acceleration of
/// their OWN place on the body — which a turn of the chest or the pelvis about its own joint moves,
/// and moves differently on the two sides — where they read their JOINT's (the chest joint for
/// both breasts, the hip joint for both cheeks). POSESTUDIO_SOFTBODY_JOLT_AT_JOINT=1 is the A/B:
/// the joints' reading, to the bit as before (the two readers of a pair then sample one point).
inline const bool kSoftBodyJoltAtJoint = envSet("POSESTUDIO_SOFTBODY_JOLT_AT_JOINT");
/// POSESTUDIO_SOFTBODY_READER_COLD_START: the A/B probe — a sequence's first two samples read no
/// acceleration, as until 2026-12-07 (SoftBodyAccelReader::startAtRest).
inline const bool kSoftBodyReaderColdStart = envSet("POSESTUDIO_SOFTBODY_READER_COLD_START");
/// THE DEAD BAND HAS A KNEE (2026-12-07; POSESTUDIO_SOFTBODY_DEAD_BAND_HARD=1 is the A/B): what is
/// felt comes in over the band's own top quarter — nothing at the band, all of it from
/// kSoftBodyDeadBandKnee times the band. As a hard threshold the felt jolt STEPPED from nothing to
/// the whole band's worth as the reading crossed it (a rest that jumped 1-2mm a tick), and a
/// sustained acceleration that hovered there toggled the rest at the tick rate: a shiver that
/// never came to rest. A jolt well over the band is felt exactly as it was.
inline const bool      kSoftBodyDeadBandHard = envSet("POSESTUDIO_SOFTBODY_DEAD_BAND_HARD");
inline constexpr float kSoftBodyDeadBandKnee = 1.25f;
/// A mass is STILL MOVING while it stands further than this from its rest (m), or travels faster
/// than this (m/s): what the settle's tail and the fall's tail wait for.
constexpr float kSoftBodyRestDistance = 0.0003f;
constexpr float kSoftBodyRestSpeed = 0.003f;
/// THE PUSH FOLLOWS (2026-12-05; armaturebreastcontact.cpp, tickBreasts). What a limb does to a
/// breast is a layer of its own beside the jiggle: each tick the contact says where the breast
/// should stand to be out of the limb's way (the TARGET), and the push is LED there — never put
/// there. Three numbers shape how it moves.
/// THE SLACK the target is held with (m): the contact's reading hunts by a hair in every scheme
/// that puts things back outside each other — a breast just clear of a limb reads "nothing on it",
/// comes back by its step, is put out again a few tenths of a millimetre from where it stood — and
/// a target held with this much slack is led nowhere by that. (It was the "held ball" a mass at
/// rest against a limb was judged by, while the push still lived in the spring's own state.)
constexpr float kBreastHeldBall = 7.5e-4f;
/// ... and the widest that slack grows to hold a HUNT: a target that goes back, tick by tick, on
/// the step it has just taken is going nowhere either, however wide the two places stand apart —
/// a millimetre on one rig, between a tied forearm's six points of skin and its nine. Past this
/// it is motion.
constexpr float kBreastHuntBall = 2.5e-3f;
/// ... AND UNDER A STILL POSE A HUNT OF ANY WIDTH SETTLES (2026-12-08). With nothing moving — no
/// joint gone kBreastStillPose since the last tick — the contact's reading is a function of where
/// the breast stands alone, and where that function is not a fixed point the target went round a
/// CYCLE: a tied forearm on the base figure's breast, the hand held to the side, led the push up
/// the chest and back, 15.5 → 23.2 → 18.2 mm, every seven ticks for as long as the button was down
/// (the reading from where the breast stood put it out further than a reading from there would,
/// and the steps back brought it in again), with every joint of the figure still. Under a still
/// pose each step that goes back on the one before HALVES what the target may step from then on
/// (Breast::contactStillCap), so a cycle of any width shrinks onto a place between its ends and
/// stops; a target still going somewhere — steps the same way — is not held back, and the cap goes
/// the moment a joint moves. POSESTUDIO_BREAST_TARGET_STILL_FREE=1 is the A/B. (The rule the seat's
/// fade and the resting hand lay already follow, armatureiksolvepinscontact.cpp / _cursor.cpp.)
constexpr float kBreastStillPose = 1.0e-4f;
/// ... and the cap is let go after this many steps in a row that did not go back on the one before:
/// a reading that keeps going one way is going somewhere — the free mass still settling under a
/// limb, a breast coming to lie on it — and held to a cap a cycle had left (0.04 mm), a 4 mm move
/// of the base figure's pressed breast crept on for 120 ticks where it took six (the cycle the cap
/// is for turns back every three or four ticks).
constexpr int kBreastStillRunFree = 8;
inline const bool kBreastTargetStillFree = envSet("POSESTUDIO_BREAST_TARGET_STILL_FREE");
/// HOW FAST THE PUSH FOLLOWS ITS TARGET: a critically damped follower (no overshoot, ever), this
/// quick (rad/s) on the way OUT — a limb pressing in: nine tenths of the way in a tenth of a
/// second, and a breast that trails a hand moving 10 cm/s by half a centimetre — and this quick on
/// the way BACK, as the limb gives way: tissue comes back more slowly than it is pushed, and with
/// no bounce. Applied raw, as it was for a day, every change of the reading was a jump: a breast
/// under a moving arm reversed its travel thirty to forty times in a second and went up to 15 mm
/// in a tick (the user: "movement causes the breast to twitch and jump around, deformation should
/// be more dampened"). POSESTUDIO_BREAST_PUSH_OUT / _BACK are the levers,
/// POSESTUDIO_BREAST_PUSH_UNFILTERED=1 the A/B (the target taken at once).
inline const float kBreastPushOut = envNonEmptyOr("POSESTUDIO_BREAST_PUSH_OUT", 38.0f);
inline const float kBreastPushBack = envNonEmptyOr("POSESTUDIO_BREAST_PUSH_BACK", 20.0f);
inline const bool  kBreastPushUnfiltered = envSet("POSESTUDIO_BREAST_PUSH_UNFILTERED");
/// ... and the push has ARRIVED within this of its target (m) at under this speed (m/s).
constexpr float kBreastPushArrived = 2.0e-5f;
constexpr float kBreastPushStill = 1.0e-3f;
/// ... AND THE TARGET ITSELF MOVES NO FASTER THAN THIS (m/s): whatever the reading does between
/// one tick and the next — a limb that arrives at speed, a breast with two ways to stand that
/// takes the other — the push is led there at a pace a breast moves at, not handed a new place.
/// POSESTUDIO_BREAST_PUSH_LEAD is the lever (0: no limit).
inline const float kBreastPushLead = envNonEmptyOr("POSESTUDIO_BREAST_PUSH_LEAD", 0.30f);
/// ... and in a tick the target comes back toward the breast's free place by at most this many of
/// the contact's steps back (armaturebreastcontact.cpp's kSettleBack each: a limb that gives way
/// at up to a metre a second is followed tick by tick; one that is simply gone sends it home).
constexpr int kBreastTickBackSteps = 3;
/// THE TWO BREASTS MEET (2026-12-07; Armature::breastMeetGiveBack, armaturebreasts.cpp):
/// POSESTUDIO_BREASTS_PASS=1 is its A/B — each breast falls, sways and is pushed across the chest
/// as if the other were not there, as before. kBreastMeetRoom scales the room the two bodies have
/// before they touch (1 = the bodies' own inner sides), kBreastMeetGive is how far they press
/// together once they do, as a share of their half-widths (LOOKED AT in the Clay mode on the
/// fullest test bust lying on her side: at 0.15 the upper breast's rim still cut a line across
/// the lower one, at 0.06 the two met in a crease with a hair of air in it; 0.08).
inline const bool  kBreastsPass = envSet("POSESTUDIO_BREASTS_PASS");
inline const float kBreastMeetRoom = envNonEmptyOr("POSESTUDIO_BREAST_MEET_ROOM", 1.0f);
inline const float kBreastMeetGive = envNonEmptyOr("POSESTUDIO_BREAST_MEET_GIVE", 0.08f);
/// THE FLOOR UNDER A BREAST (2026-12-07; Armature::breastOverFloor): POSESTUDIO_BREAST_THROUGH_FLOOR=1
/// is its A/B — a breast hangs out of a chest that faces the floor however near the floor is, as before.
inline const bool kBreastThroughFloor = envSet("POSESTUDIO_BREAST_THROUGH_FLOOR");
/// THE SQUASH (armaturebreastsquash.cpp): POSESTUDIO_BREAST_NO_SQUASH=1 is its A/B — a pressed
/// breast moves as one piece and gives no further than its jiggle goes, as before 2026-12-05.
/// (The shape is the PUSH's alone since the same day: it grows and goes with the push, which is
/// led, so it needs no ease of its own.)
inline const bool kBreastNoSquash = envSet("POSESTUDIO_BREAST_NO_SQUASH");
/// Under a limb a bone-carried breast's BODY goes as one: skin whose weight on the breast's bone
/// is kBreastMoveFull or more takes all of the push, skin under kBreastMoveFrom none, smoothly
/// between (armaturebreastcontact.cpp's breastMoveShareAt for the contact, the carry fields'
/// deltas for the skin itself: armaturebreastsquash.cpp).
constexpr float kBreastMoveFrom = 0.10f;
constexpr float kBreastMoveFull = 0.55f;
/// ... and SIDEWAYS by how far the skin stands out of the chest wall about the breast, as a share
/// of how far its apex does (Armature::breastAcross, breastOutOfWall): none of a sideways push at
/// the wall, all of it from kBreastBodyFull — the breast shears from its base. The same measure
/// says where the breast's BASE IS FIRM to a limb, whichever way it pushes (Armature::breastFirmness).
/// POSESTUDIO_BREAST_BODY_BY_WEIGHT=1 is the A/B: the body by its skin weight alone, no firm base.
inline const float kBreastBodyFrom = envNonEmptyOr("POSESTUDIO_BREAST_BODY_FROM", 0.0f);
inline const float kBreastBodyFull = envNonEmptyOr("POSESTUDIO_BREAST_BODY_FULL", 0.45f);
/// ... except its UNDERSIDE, which is not firm (the fold under a breast lifts with it): from this
/// far below the middle of the breast's body (a share of its half-height) ...
inline const float kBreastUnderFrom = envNonEmptyOr("POSESTUDIO_BREAST_UNDER_FROM", 0.0f);
inline const float kBreastUnderFull = envNonEmptyOr("POSESTUDIO_BREAST_UNDER_FULL", 0.45f);
/// ... within the breast's own width (shares of its half-width from its middle): beside it the
/// skin under the breast's level is the chest's side.
inline const float kBreastUnderWide = envNonEmptyOr("POSESTUDIO_BREAST_UNDER_WIDE", 0.80f);
inline const float kBreastUnderWideGone = envNonEmptyOr("POSESTUDIO_BREAST_UNDER_WIDE_GONE", 1.15f);
inline const bool kBreastBodyByWeight = envSet("POSESTUDIO_BREAST_BODY_BY_WEIGHT");

/// True once a mass has come to REST: within kSoftBodyRestDistance of where it is drawn to
/// (@p fromRest: its displacement less its rest, either way round) and slower than
/// kSoftBodyRestSpeed (@p vel).
inline bool softBodyAtRest(const glm::vec3& fromRest, const glm::vec3& vel) {
    return !(glm::length(fromRest) > kSoftBodyRestDistance || glm::length(vel) > kSoftBodyRestSpeed);
}

/// How many SUBSTEPS a tick's spring integration takes: @p perUnit of them for every unit of
/// @p span — seconds at a rate per second (the thighs), or 60 Hz ticks at a count per tick (the
/// breasts) — and never fewer than @p least. A longer tick (the fall's and the landing's
/// wall-clock dt) takes proportionally more, so a frame stall never lengthens a substep:
/// semi-implicit Euler holds only while omega × the substep is well under 2. (The span comes in
/// the caller's own unit because each caller's product is kept as it was written, to the bit —
/// the two orders round apart just where the ceiling is taken: 1/60 s as a float is a hair OVER a
/// sixtieth, and at the 60 Hz tick (dt · 60) · 10 comes out exactly 10, ten substeps, where
/// dt · 600 is 10.000001 and would take eleven.)
inline int softBodySubsteps(float span, float perUnit, int least) {
    return std::max(least, static_cast<int>(std::ceil(span * perUnit)));
}

/// ONE SUBSTEP OF A DELTA-FIELD MASS (a cheek, a thigh): a damped spring toward @p rest that
/// STIFFENS with the excursion — by 1 + e² / cap², capped at @p stiffenMax: past the cap the
/// tissue runs out — integrated semi-implicitly over @p h seconds (the velocity first, then the
/// displacement by the new velocity). @p omega is the spring's angular frequency (rad/s),
/// @p damping its damping ratio.
inline void softBodyStiffenedStep(glm::vec3& disp, glm::vec3& vel, const glm::vec3& rest, float omega, float damping, float cap,
                                  float stiffenMax, float h) {
    const glm::vec3 excursion = disp - rest;
    const float     stiffen = std::min(stiffenMax, 1.0f + glm::dot(excursion, excursion) / (cap * cap));
    vel += (omega * omega * stiffen * (rest - disp) - 2.0f * damping * omega * vel) * h;
    disp += vel * h;
}

/// A LARGE BREAST (Breast::size, the fullness): the rules of a breast HELD UP FROM BELOW — the
/// dent's share of a press from below (armaturebreastcontact.cpp), the flow over what holds it up
/// (breastdent.cpp), the squash's share from below (armaturebreastsquash.cpp) — come in from
/// kLargeBreastFrom and are whole from kLargeBreastFull (the base female, 1.05, takes a tenth of
/// them). One pair, where three files had each typed it.
constexpr float kLargeBreastFrom = 0.9f;
constexpr float kLargeBreastFull = 1.6f;

} // namespace pose

#endif // ARMATURE_SOFT_BODY_SHARED_H
