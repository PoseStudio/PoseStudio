// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairsim_detail.h
 * @brief PRIVATE to the Sim's translation units (hairsim.h is its interface): EVERY constant of
 *        the motion, each with the reason it has the value it has — the numbers are the model —
 *        and the small helpers more than one of the files uses.
 *
 * THE FILES: hairsim.cpp (the Sim's life and a tick), hairsubstep.cpp (one substep, in its
 * stages), hairframes.cpp (the chain's frames, the cards' reach, the joints). An A/B lever (the
 * behaviour before a rule, read from the environment by util/envlever.h) lives in the one file
 * that reads it — and here, the one that two of them read (kAirAsContact).
 *
 * Everything is in pose::hair::detail. std + GLM.
 */

#ifndef HAIRSIM_DETAIL_H
#define HAIRSIM_DETAIL_H

#include "hairsim.h"

#include "envlever.h"

#include <glm/glm.hpp>

namespace pose::hair::detail {

/// The hair in free air damped as a node the body or the floor holds, as before 2026-12-19: it
/// swings back past its rest after a quick turn of the head, five times
/// (POSESTUDIO_HAIR_AIR_AS_CONTACT; Settings::airDamping's note). Read by the tick (hairsim.cpp:
/// which damping the free air's is) and by the substep (hairsubstep.cpp: damped on its speed as it is).
inline const bool kAirAsContact = pose::envSet("POSESTUDIO_HAIR_AIR_AS_CONTACT");
/// THE HANG off: the styled shape carried whole by the head, tilt and all, as before 2026-12-19
/// (POSESTUDIO_HAIR_STYLE_RIDES_HEAD; kHangLength's note: long hair on a tilted head stands out in
/// the air) — the substep's arithmetic as it was, to the bit.
inline const bool kStyleRidesHead = pose::envSet("POSESTUDIO_HAIR_STYLE_RIDES_HEAD");

// --- The chain: gravity, the style hold's stiffness, the substep -------------------------------------

constexpr float kGravity = 9.81f;
/// The sag a free tip would take, at a style hold of 1, on its spring alone (m): the tip's
/// stiffness is g over it. Turned over (a hold of 1, the head upside down) a tip moves about
/// twice this toward the floor, less what the chain's length and the body allow.
constexpr float kTipSag = 0.10f;
/// How much stiffer the hair is just past the held part than at the tip, and over how long
/// (m of arc) the stiffness falls from the one to the other.
constexpr float kRootStiffening = 10.0f;
constexpr float kStiffFall = 0.06f;
/// A partly held node's extra stiffness at a hold of 1 (1/s^2): its share of the held part.
constexpr float kHeldStiffness = kGravity / 0.005f;
/// THE HANG (hairsubstep.cpp's hang): HAIR FALLS. Past the part the head holds, a lock's styled
/// shape is the shape it was modelled in RE-HUNG: each segment keeps the direction it was modelled
/// in against the world's down — turned with the head's HEADING, not with its tilt — from where
/// the head carries the held part. Its styled direction goes over from the head's to the hung one
/// as 1 - e^(-arc / length) along the lock past the held part, this the length (m of arc, at a
/// style hold of 1; it grows with the hold): the hair leaves the scalp as it was styled and hangs
/// from there. (At 5 cm the locks of the nape left a bowed head level for a hand's width before
/// they fell; at 1 cm nothing more is gained.) (Carried whole by the head, as first built, a node could sag kTipSag from its styled
/// place and no further: long hair on a head bent back, forward or to the side stood out from it
/// as stiff as a board, 40 cm of it in the air.)
constexpr float kHangLength = 0.02f;
/// THE FLOAT (Sim::floating, the scripts' `hairfloat`): the segments counted lie at least this far
/// past the held part (m of arc) — nearer the head a lock still leaves it as it was styled.
constexpr float kFloatPast = 0.10f;
/// THE LEAN (Sim::leaning, the scripts' `hairlean`): a lock is counted with at least this many
/// such segments that nothing pushed.
constexpr int kLeanLeast = 4;
/// ... of a lock that HANGS as modelled: those segments within this cosine of the world's down in
/// the shape it was styled in (a lock styled level or rising — gathered to a tie, a flick — is held
/// by its styling, and how it stands says nothing of how the hair falls).
constexpr float kLeanHangs = 0.5f;

/// HAIR FALLS STRAIGHT DOWN (Sim::support, Sim::hungPlaces; 2026-12-21). THE HANG keeps each
/// segment at the angle it was MODELLED at against the world's down — and a long lock is modelled
/// leaning: forward over the bust, out over a shoulder, back over the shoulder blades, because the
/// body it was styled on holds it there. Lean her forward and that body is gone from under the
/// lock, which then hung in the air at the angle of a bust that was no longer there (a long curly
/// hairstyle in a bow: its whole hanging mass 20 degrees forward of plumb). A LOCK LEANS ONLY
/// WHILE WHAT IT LEANED ON IS STILL THERE: each free node compares her skin's distance at its
/// styled place, as the pose has her, with that distance as modelled; while the two agree within
/// kLeanKeptWithin the lean is the style's and is kept whole — a figure standing as imported
/// holds her hair exactly as modelled — and as they part, by kLeanGoneFrom (both m, at a style
/// hold of 1; they grow with the hold) the node's TREND is turned to plumb: the hair hangs straight
/// down from where the head lets go of it, and lies on the body where the body is in the way.
/// (Nearer counts as farther does: a lean whose surroundings changed is no longer the style's.)
/// (POSESTUDIO_HAIR_LEAN_WITHIN / POSESTUDIO_HAIR_LEAN_GONE, metres, are the levers.)
inline const float kLeanKeptWithin = pose::envOr("POSESTUDIO_HAIR_LEAN_WITHIN", 0.01f);
inline const float kLeanGoneFrom = pose::envOr("POSESTUDIO_HAIR_LEAN_GONE", 0.06f);
/// AND A TILTED HEAD HANGS ITS HAIR ANEW: near the head her skin is always about as near as it
/// was (hair hanging before a bowed face stands as far from the face as it stood from the neck),
/// so the distances alone left the first hand's width of a bowed head's locks a third of their
/// lean. What a lock's lean was styled for is a head held UPRIGHT; as the head tilts from that —
/// by kLeanTiltFrom degrees none of it, by kLeanTiltGone all (POSESTUDIO_HAIR_LEAN_TILT_FROM /
/// _GONE) — the lean is given up, whatever is near. (A turn of the head is no tilt.)
inline const float kLeanTiltFrom = pose::envOr("POSESTUDIO_HAIR_LEAN_TILT_FROM", 10.0f);
inline const float kLeanTiltGone = pose::envOr("POSESTUDIO_HAIR_LEAN_TILT_GONE", 30.0f);
/// The TREND a lock is turned to plumb by: its modelled direction smoothed over this much of its
/// free length either way (m, a Gaussian's sigma) — so what goes plumb is the way the lock runs,
/// and the waves it makes about that way stay in it as it hangs. (Each segment turned to plumb by
/// itself, a wavy lock would hang as a straight line.)
constexpr float kTrendLength = 0.06f;
/// Only a trend that DESCENDS is turned to plumb, wholly from kFallsFull (the cosine of its angle
/// to the world's down as modelled) and not at all at kFallsNone and beyond: a lock that RISES — a
/// crest, an upswept fringe, a loop over a bun — is held up by its styling, not by her body.
constexpr float kFallsNone = -0.5f;
constexpr float kFallsFull = 0.1f;
/// Her skin's distance is asked for no further than this (m): beyond it nothing is near.
constexpr float kNearMost = 0.30f;
/// The lean kept whatever became of what it leaned on, as before 2026-12-21
/// (POSESTUDIO_HAIR_LEAN_KEPT; kLeanKeptWithin's note) — the step's arithmetic as it was, to the bit.
inline const bool kLeanKept = pose::envSet("POSESTUDIO_HAIR_LEAN_KEPT");
/// POSESTUDIO_HAIR_LEAN_ONE_PLACE=1: her skin asked at the leaning place alone (Sim::support's
/// note: the A/B of the second, plumb place).
inline const bool kLeanOnePlace = pose::envSet("POSESTUDIO_HAIR_LEAN_ONE_PLACE");

/// The HEADING of the rotation @p q about the world's @p up (unit): its twist about it — what is
/// left of the rotation once its tilt is taken out. (A head turned upside down has no heading:
/// none is taken.)
inline glm::quat headingOf(const glm::quat& q, const glm::vec3& up) {
    const float d = glm::dot(glm::vec3(q.x, q.y, q.z), up);
    const float len = std::sqrt(q.w * q.w + d * d);
    if (len < 1.0e-4f) {
        return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    return glm::quat(q.w / len, up * (d / len));
}
/// The velocity correction's share (Mueller et al. use 0.9-1).
constexpr float kFtlDamping = 0.9f;
/// A node still MOVES above this speed (m/s).
constexpr float kMovingSpeed = 0.01f;
/// The longest substep (s).
constexpr float kSubstep = 1.0f / 240.0f;

// --- The bend, and the fold limit (hairsubstep.cpp) --------------------------------------------------

/// How firmly a segment keeps its styled bend relative to the segment before it: the spring's
/// stiffness at a hold of 1 (1/s^2: the pull on a node per metre it stands off its styled place
/// at the end of its segment), damped to kBendDampingShare of critical across the segment.
constexpr float kBendStiffness = 2000.0f;
constexpr float kBendDampingShare = 0.5f;
/// The bend stiffens from kFoldFrom of the most a segment may turn, by kFoldStiffen times the
/// square of how far past it (in shares of the most) — but never past what the explicit substep
/// keeps stable: a chain of angle springs of stiffness K swings fastest as a zig-zag, at 4 sqrt(K)
/// a second, and the step holds it while that times the substep stays under kBendStableShare (of
/// the 2 at which it breaks). (Capped at 20000/s^2, ten times the bend, the zig-zag ran away at a
/// 1/240 s substep: a lock that folded under the head thrashed for good.)
constexpr float kFoldFrom = 0.5f;
constexpr float kFoldStiffen = 40.0f;
constexpr float kBendStableShare = 1.2f;
/// The most a segment may stand turned from its styled bend: per metre of its length, and in all
/// (radians) — and the most the chain may turn at a node at all. A lock bends round a shoulder; it
/// does not fold back on itself in two centimetres: past this the follow-the-leader step turns the
/// segment back to it (THE FOLD LIMIT, a limit on the place, which no substep can overshoot).
constexpr float kMostBendPerMetre = 52.0f; // (60 degrees for a 2 cm segment)
constexpr float kMostBend = 1.5708f;
constexpr float kFoldMost = 2.618f; // (150 degrees)

// --- Contact: friction, the floor's line, lying flat, the squash and the pinch ----------------------

/// A node the collision pushed slides along the body's skin losing this share of its speed a
/// second, as e^-(kFriction t).
constexpr float kFriction = 30.0f;
/// COULOMB FRICTION where the collision pushed a node: it does not slide on the surface while its
/// motion along it over the substep is under kStaticFriction of how far the surface pushed it
/// back (the substep's normal force), and slides losing kSlidingFriction of it when it does — and
/// what friction took of its slip is taken from its velocity too (hairsubstep.cpp's velocities).
/// (Friction as a drag on the speed alone holds nothing still: a lock lying on a slope, or pulled
/// along the floor by its style, slid at a steady speed for good.) THE GRIP: hair lies where it is
/// laid. (At 0.6 and 0.4, as first built, hair damped as light hair is in free air slid off the
/// edges it lay over: laid down at a style hold of 0, it never came to rest.)
constexpr float kStaticFriction = 1.0f;
constexpr float kSlidingFriction = 0.7f;
/// A ROPE (Guide::rope: a braid) SLIDES where loose hair clings: it is one smooth, heavy body, and
/// the grip that lets limp hair lie where it is laid held a braid in whatever loop its way down
/// had left it — bowed, two of a test hairstyle's five braids stood curled into rings at the nape,
/// held there on her back by friction, and hung straight with none.
constexpr float kRopeStaticFriction = 0.25f;
constexpr float kRopeSlidingFriction = 0.15f;
/// ... and does not KINK: the most a rope's segment may stand turned from its styled bend, per
/// metre of its length (30 degrees for a 2 cm segment: a curl no tighter than 4 cm across its
/// middle) — half a lock's.
constexpr float kRopeMostBendPerMetre = 26.0f;
/// How far a node's cards' reach below it may stand under the line the floor keeps it up by before
/// the line comes down to it (m). The reach is read once a tick from the lock as it lay when the
/// tick began, and the line rises to it at once; read at every substep from the lock as it moved,
/// and followed both ways, the line was a pump — a push turned the lock, the turn moved the line,
/// the line pushed again — and a lock lying on the floor never came to rest.
constexpr float kReachBand = 0.003f;
/// The line RISES toward the cards' reach at once as far as the node stands clear of it (the floor
/// then has nothing to push), and past that — where rising would push the node up — at no more than
/// kReachRise (m/s). (Risen at once also there, a lock whose tip turned onto its cards' edge was
/// thrown off the floor by the width of its cards in one tick.)
constexpr float kReachRise = 0.1f;
/// LYING FLAT: near the floor a segment ROLLS about itself so that its cards lie as flat as they
/// can — the side of its cross-section that stands out least turned to the floor — wholly once its
/// widest side could reach the floor, from kFlatBand above that; by less where rolling would bring
/// its cards up by under kFlatGain. The chain carries a segment's roll on to the ones after it. (The
/// roll a segment takes from the chain's bends alone is no ribbon's: a lock lying on the floor
/// stood its cards on their edge or laid them flat as the chain above it moved, the floor's line
/// under it rose and fell by the cards' width, every rise threw the chain, and limp hair lying on
/// the floor never came to rest. A ribbon on a floor lies flat.)
constexpr float kFlatBand = 0.02f;
constexpr float kFlatGain = 0.002f;
/// The side the floor laid down is kept while it stands within kFlatKeepTurn of the way down as
/// the chain carries it and stands out by no more than kFlatKeepShare of the section's span over
/// the side that stands out least: a lock lying flat does not flip over because the chain above
/// it turned a little.
constexpr float kFlatKeepTurn = 2.356f; // (135 degrees)
constexpr float kFlatKeepShare = 0.25f;
/// THE SQUASH: where the floor holds a node up, its margins from the skin (how far it stood off
/// the head and the body as modelled) give way — kSquashTake of what is left of them a substep —
/// and come back over kSquashRelease seconds once the floor no longer holds it. (Kept in full, a
/// lock lying under the back of the head was pushed down by the head's margin and up by the floor
/// on alternate substeps, and went between the two for good. Hair the head lies on is crushed.)
constexpr float kSquashTake = 0.5f;
constexpr float kSquashRelease = 1.0f;
/// THE PINCH: a node the skin alone pushed back the other way from the substep before (its push
/// turned by more than kPinchTurn) is caught where it cannot keep its margins on both sides — in a
/// crease of the skin narrower than they are, behind an ear — and they give way as under the
/// floor's squash. (Kept in full, a lock lying behind the ear was pushed off the skull and back off
/// the ear at alternate substeps, a millimetre or two each way, and limp hair carried the shake
/// down the lock and never came to rest.)
constexpr float kPinchTurn = 2.0944f; // (120 degrees)

// --- Rest: sleep, the still ball, the rest damping, waking (hairsim.cpp) ----------------------------

/// SLEEP: a guide whose every node travelled less than kSleepSpeed over each of kSleepTicks ticks
/// in a row stops where it lies — its velocities nothing, no substep spent on it — until the head
/// moves or turns by more than kWakeMove / kWakeTurn, the world's down turns, the style hold
/// changes, or the caller says what it lies on moved (wake). (A lock lying on a shoulder or the
/// floor held its place to a twentieth of a millimetre a tick and never quite stopped: the contact
/// took back a little of the chain's tension at each substep and the chain gave it again. As a
/// physics engine puts a body at rest to sleep, the hair does.)
constexpr float kSleepSpeed = 0.008f;
constexpr int   kSleepTicks = 20;
/// ... and a guide whose every node stayed within kStillBall of where it stood kStillTicks ticks ago
/// sleeps too, whatever it does inside that: hair lying still does not shake, and what is left of a
/// contact's give and take at the skin's creases and rims (a node a tenth of a millimetre to a
/// millimetre each way, a tick) was each time another lock's and kept the hair awake for good.
constexpr float kStillBall = 0.002f;
constexpr int   kStillTicks = 30;
/// COMING TO REST: once nothing has woken the hair for kRestFrom seconds (the head still, nothing
/// it lies on moving), the damping of the nodes the body or the floor holds and the free nodes'
/// drag (Settings::damping) rise by up to kRestDamping a second, wholly from kRestFull — not the
/// free nodes' damping against the head's motion (POSESTUDIO_HAIR_REST_DAMPS_AIR: what still
/// falls into place falls slower), and not without the drag (POSESTUDIO_HAIR_DRAG_NO_REST: a lock
/// laid on the floor on its cards' edges never comes to rest, still at 10 cm a second after ten
/// seconds).
constexpr float kRestFrom = 0.75f;
constexpr float kRestFull = 2.0f;
constexpr float kRestDamping = 25.0f;
/// THE WAKE MARKS: the head gone a hundredth of a millimetre, or turned a ten-thousandth of a
/// radian, FROM WHERE IT WAS WHEN THE HAIR LAST WOKE. (From where the last tick left it, as it was
/// until 2026-12-21 — POSESTUDIO_HAIR_WAKE_BY_TICK — a head that crept by less than the mark a tick
/// never woke the hair, however far it went in all: a sleeping lock stays where it lies in the
/// room, so it was left behind by the head it hangs from — its roots off the scalp by three
/// millimetres after ten seconds of a creep of five microns a tick, the hair check's.)
constexpr float kWakeMove = 1.0e-5f;
constexpr float kWakeTurn = 1.0e-4f;
/// THE SETTLE (Sim::settle: a pose loaded, an undo, a reset): the hair stepped from rigid with the
/// head until every free lock sleeps, at most kSettleMostTicks ticks (ten seconds of the hair's
/// time; the hair check's settles take 20 to 380 ticks — a few to some 150 milliseconds of the
/// computer's in the application).
constexpr int kSettleMostTicks = 600;

// --- Angles, and the helpers the files share -------------------------------------------------------

constexpr float kTwoPi = 6.2831853f;
constexpr float kQuarterTurn = 1.5707963f;

/// @p p carried by the transform @p m.
inline glm::vec3 apply(const glm::mat4& m, const glm::vec3& p) { return glm::vec3(m * glm::vec4(p, 1.0f)); }

/// The angle of a cross-section's step @p k (from its u toward its v).
inline float sectionAngle(int k) { return kTwoPi * static_cast<float>(k) / static_cast<float>(kSectionSteps); }

} // namespace pose::hair::detail

#endif // HAIRSIM_DETAIL_H
