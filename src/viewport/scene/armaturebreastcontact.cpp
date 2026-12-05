// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturebreastcontact.cpp
 * @brief A LIMB PRESSES A BREAST (2026-12-04; the user: "the breasts seem to intersect with the
 *        arms and hands ... is it possible to have the breasts squish when an arm or leg contacts
 *        them, since they are the softest elements in the soft body chain. A forearm coming up
 *        from underneath should move the breast upward"): the breast GIVES — its mass is moved out
 *        of the limb's way, as far as tissue goes, and springs back when the limb leaves — and the
 *        posing lets the limb that far into the breast as it was sculpted, and no further.
 *
 * TWO HALVES, ONE MEASURE.
 *   THE POSING'S HALF is the skin shell's (ik/skinshell.h, ik/ikrigskin.cpp): a forearm and a hand
 *   are kept out of the trunk by the trunk's own skin, and a breast's skin is part of it. Where
 *   the breasts are on, that skin GIVES (IkRig::setSkinGive, updateBreastGive here): the shell's
 *   promise for the breast stands at a FIRM CORE — where the breast still is once it has gone out
 *   of the way of a limb at that place, most of the way to its limit — so the solve's rows, the
 *   drag target's walk and the dials' stop let an arm sink into the breast as built by what the
 *   breast can make room for. With the breasts off the skin is firm and an arm rests on it.
 *   THE SOFT BODY'S HALF is the mass's (armaturebreasts.cpp): whatever of the limbs' skin stands
 *   inside the breast AS IT IS SHOWN — the sculpted skin carried by the mass's displacement — moves
 *   the mass the least way that takes it out (breastContactProject), within the same limits:
 *   across the chest its give about where it stands freely (breastGiveRadii), and into the chest
 *   the press-in's limit. THE PUSH IS A LAYER OF ITS OWN (Breast::contact; THE PUSH FOLLOWS,
 *   below): what the skin shows is the free mass's place — the jiggle's, which never sees a limb —
 *   plus the push, in a tick sequence (tickBreasts) and between ticks (refreshBreastContacts, from
 *   computeSkinMatrices) alike.
 *
 * WHAT IS MOVED. The mass's displacement: how far the breast's skin AT THE CONTACT goes. A breast
 * pushed up from below lifts; pushed from the side it goes toward the other; pressed from the
 * front it sinks toward the chest wall — and since 2026-12-05 it CHANGES SHAPE as it does
 * (armaturebreastsquash.cpp: compressed along the push, bulging across it, sheared from its base),
 * where it moved as one piece. It is still one mass: it is not dented where a fingertip presses.
 *
 * FIVE THINGS THE SQUASH'S ROUND CHANGED HERE (2026-12-05), each from a full bust it failed on.
 * (1) THE FIRM CORE IS WHERE THE BREAST STILL IS ONCE IT HAS GONE OUT OF A LIMB'S WAY
 * (updateBreastGive): "the skin moved in by its give" is no body once the give is deeper than the
 * breast is thick, and a forearm went through the middle of a full breast and pressed it down from
 * above. A limb may stand at a place if the breast, moved away from that place as seen from the
 * chest wall behind the nipple — kCoreShare of the way to its limits that way: the limits' ellipse
 * across the chest, and the press-in with it for a place in front — is no longer there. (The first
 * cut let a limb in wherever ANY of the breast's moves uncovered the place: a thumb under a full
 * breast and the palm of the same hand over it, each by a move of its own. That rule is still a
 * SLIGHT breast's, kCoreSlightFrom: a low dome is pressed wherever a limb lies on it, and by the
 * limb's own move a slight bust gave half of what it had before the round.) (2) THE ONE WAY: what
 * stands DEEP in the breast's body (kDeepTouch) is answered along one way for all of it — the one
 * that takes the body off the deepest touches for the least of the mass's room, walked through the
 * field — not along the skin's normal at each point (deep in a body the nearest skin is whichever
 * side happens to be nearest) and not each point for itself (the points of one hand lying through
 * a full breast asked for five different ways, and cancelled). A limb in the sculpted breast whose
 * own way out is AGAINST that way is on the breast's far side and takes no part in the move.
 * (3) THE BREAST'S BASE IS FIRM (Armature::breastFirmness, kFullSayShare): skin by the chest wall
 * neither makes room for a limb nor sends the breast anywhere when one stands in it — an upper arm
 * against the outer base of a full breast had thrown the whole breast to its limits — except under
 * the breast, where the fold lifts with it; and as a GUARD (below) wall skin has no say at all.
 * (4) THE BREAST IS LEFT WHERE IT WAS (breastPushTarget, kSettleBack): read from the pose's rest
 * at every dial step, a breast a hand had lifted was found pressed down under the hand one step
 * later, once that was the shorter way out; and a tick sequence and the reading between ticks
 * share the one push (Breast::contact) and the one way of reading it, so nothing moves where a
 * drag ends. (5) THE
 * MASS MAY GO WELL PAST WHAT THE POSING LETS A LIMB IN BY (kCoreShare 0.7 of its limits, where the
 * round began at 0.8 with the gives a seventh smaller): a limb that touches a breast in two places
 * asks for two moves at once, and with a fifth of its room to spare the mass could not make both.
 * AND NOTHING IS ANSWERED BY A MOVE OUT OF THE CHEST (the sweep's `easiest.z`, a guard's `itsWay`):
 * a breast is never drawn out, and a hand lying on its top no longer takes back the press of the
 * palm in front.
 * WHAT IS LEFT: a hand that GRIPS a full breast — the forearm lying over one side of it, the palm
 * pressed in, the thumb round the other side — asks for moves that no single move is, and stays
 * 1-3 cm in it (the fullest bust of the sweep). A squeeze — the breast narrowed between the two
 * sides and swollen out between them — is the shape that answers it, and is not built.
 *
 * THE PUSH FOLLOWS (2026-12-05, the same day; the user, of the squash as first built, with a
 * picture of a breast pushed across the chest by an upper arm that barely lay against it: "the
 * breast deforms before contact is made, also movement causes the breast to twitch and jump
 * around, deformation should be more dampened, seems too reactive ... breasts should deform
 * smoothly, no jitteriness"). MEASURED before anything was changed (a breast under a moving arm,
 * tick by tick): it reversed its travel 30 to 118 times in a segment of a second or two, went up
 * to 15 mm in one tick, and an upper arm a millimetre into its outer base walked it four
 * centimetres across the chest. FOUR THINGS, each from that trace. (1) A LIMB NEVER MOVES A BREAST
 * FURTHER THAN IT HAS GONE INTO IT (kPushGain; the ask's `need`): what a touch may ask of the mass
 * in all is its own intrusion into the breast where no limb has moved it, by its say — skin that
 * goes a fifth of the way with the mass used to ask for five times its depth, again at every
 * reading, until the breast stood at its limit. (2) THE PUSH IS LED, NEVER PUT (tickBreasts): the
 * reading gives a TARGET — out of what presses on the breast where it stands, and back toward its
 * free place wherever nothing holds it (breastPushTarget) — which is held with a little slack
 * (holdBreastPush), moves no faster than a breast does (kBreastPushLead), and is followed by a
 * critically damped follower, quicker out than back (kBreastPushOut / kBreastPushBack). While the
 * push lived in the spring's own state the mass was put outside the limb after each tick's
 * integration and pulled back in by the spring: a twitch at rest and a jump at every change of the
 * reading. (3) BETWEEN LIMBS THAT ASK OPPOSITE THINGS THE BREAST SETTLES (kSweepsInFull): the
 * sweeps give less of what is missing each time round, so a palm that pushes a breast toward
 * fingers in its way leaves it between the two, where the last ask's last word used to throw it
 * from one end of its room to the other. (4) THE SHAPE IS THE PUSH'S ALONE
 * (armaturebreastsquash.cpp): measured from where the mass stands freely, in full from the first
 * millimetre — a breast that only jiggles keeps its shape, on a limb or off it, and nothing is
 * eased in or lingers. Gone with it: the held ball and its anchor, the speed a held mass kept, the
 * jiggle's bounds standing down under a limb, the squash's ease and its linger — each was a way
 * of calming a push that lived in the spring.
 *
 * WHAT TOUCHES. Every probe of the limbs' skin (IkRig::skinTouches: the arms and the legs, fingers
 * and toes too) against the breast's own skin as built — the pectoral bone's field, or for a
 * boneless breast the chest link's field where the breast's delta field has weight. FINGERS GIVE
 * (kFingerAsks, since 2026-12-05), as they do in the posing: a finger or a toe nudges the breast
 * by a few millimetres and beyond that sinks in; it is the palm, a forearm or a leg that moves it.
 *
 * WHICH WAY IT GOES is the way it is freest: each touch asks for its depth along its own way, and
 * is given it along that way weighted by the SQUARE of the mass's room per chest axis (easiestWay)
 * — a forearm coming up from in front and below would, by its own normal, press the breast mostly
 * into the ribs, where it has a centimetre; it has three upward, and goes up.
 * THREE RULES OF THE ANSWER, each from a body it failed on. (1) A BONELESS breast shows the mass's
 * travel across the chest through its field's soft cap (breastFieldShown), so its touches are
 * answered in what the skin SHOWS and taken back to the mass at the end, and the give the posing
 * allows is what can be shown: answered in the mass's own travel, a limb was let in 30mm where the
 * skin made room for 21. (2) DO NO HARM: the breast is never moved INTO a limb that stood outside
 * it as sculpted — a forearm lifting it from below under a hand that lies on top of it. Such limbs
 * are on the list from the start, with the room they have, and are asked last in every sweep
 * (listed only once they were pressed, they came and went from round to round and the last round
 * decided). What they refuse is left as a limb still standing in the breast (the report's
 * `residual`): a breast squeezed between two limbs gives way to one and stays against the other —
 * one mass cannot be compressed. (3) Skin that faces INTO the chest (the fold under a heavy breast,
 * the inside of a layer of clothing skinned with it) is not the breast's front: a limb's skin
 * behind it is passed over (kBehindTheSkin), since no way the mass may go takes the breast off it.
 *
 * POSESTUDIO_BREAST_NO_CONTACT=1 is the A/B (the breasts as before: nothing gives, nothing is
 * pushed); POSESTUDIO_BREAST_CONTACT_TRACE=1 prints each breast's contact as it changes. The
 * (=2: every reading's one way, each round's move with what the presses and the guards added to
 * it, and what still stands in the breast at the end.) The squash round's A/Bs:
 * POSESTUDIO_BREAST_NO_SQUASH=1 (all of it: the breast as one piece, read from the rest every
 * time), POSESTUDIO_BREAST_CORE_BY_GIVE=1, POSESTUDIO_BREAST_CORE_ANY_MOVE=1,
 * POSESTUDIO_BREAST_CORE_SLIGHT_AS_FULL=1, POSESTUDIO_BREAST_DEEP_BY_NORMAL=1, POSESTUDIO_BREAST_CONTACT_EACH_FOR_ITSELF=1 (no one way),
 * POSESTUDIO_BREAST_GUARDS_IN_FULL=1 / _GUARDS_BY_UNDERSIDE=1 (a guard's say as it was),
 * POSESTUDIO_BREAST_NO_GUARDS=1 (diagnosis only), POSESTUDIO_BREAST_FINGERS_AS_LIMBS=1,
 * POSESTUDIO_BREAST_OUTWARD_ANSWERS=1, POSESTUDIO_BREAST_BODY_BY_WEIGHT=1 (no firm
 * base, no shear), POSESTUDIO_BREAST_STATIC_FROM_SCRATCH=1; and its levers, each read once:
 * POSESTUDIO_BREAST_CORE_SHARE, POSESTUDIO_BREAST_SQUASH_UP / _SIDE / _DOWN / _IN (the give, as
 * shares of the breast's extent), POSESTUDIO_BREAST_SHARE_BLEND, POSESTUDIO_BREAST_CONTACT_ROUNDS
 * / _SWEEPS. THE PUSH FOLLOWS': POSESTUDIO_BREAST_PUSH_UNCAPPED=1 (a touch asks for whatever takes
 * its skin off the limb), POSESTUDIO_BREAST_PUSH_UNFILTERED=1 (the target taken at once),
 * POSESTUDIO_BREAST_SWEEPS_IN_FULL=1, POSESTUDIO_BREAST_WAY_BY_ROOM=1 (the one way by the least
 * share of the breast's room, not the shortest it has room for), POSESTUDIO_BREAST_ANSWER_POWER=2
 * (a touch answered toward the breast's room squared); levers POSESTUDIO_BREAST_PUSH_GAIN, _PUSH_OUT, _PUSH_BACK
 * (rad/s), _PUSH_LEAD (m/s).
 * Qt-free (std + GLM).
 */

#include "armature.h"
#include "armaturesoftbodyshared.h"

#include "ikmath.h" // normalizedFrame
#include "ikrig.h"
#include "skinshell.h"
#include "softbodysettings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace pose {

namespace {

const bool kNoBreastContact = envSet("POSESTUDIO_BREAST_NO_CONTACT");
const bool kContactTrace = envSet("POSESTUDIO_BREAST_CONTACT_TRACE");
const bool kContactTraceAsks = envNonEmptyOr("POSESTUDIO_BREAST_CONTACT_TRACE", 0.0f) >= 2.0f; // (=2: every round's move, and what each limb's skin still asks at the end)
/// A touch whose way into the breast points OUT of the chest by more than this share is of skin
/// that faces into the body: not the breast's to answer (breastContactProject).
constexpr float kBehindTheSkin = 0.5f;
// (The trace's: the deepest touch of the last reading.)
thread_local int       tlDeepestBone = -1;
thread_local float     tlDeepestWeight = 0.0f, tlDeepestAsBuilt = 0.0f;
thread_local glm::vec3 tlDeepestWay(0.0f);

/// Pushed DOWN the chest the mass goes this share of the jiggle's ceiling (the sculpt is the
/// breast at the end of its stretch under standing gravity: from above it is squashed a little,
/// it is not hung lower).
const float kContactDownShare = envNonEmptyOr("POSESTUDIO_BREAST_CONTACT_DOWN", 0.4f);
/// Across the chest the breast gives in full within this share of its reach from the apex and
/// not at all at the reach itself: toward its rim the skin is the chest wall's.
constexpr float kGiveFullShare = 0.7f;
/// THE EDGE of a bone-carried breast's patch (setupBreastSkinShare): the skin's WEIGHT on the
/// breast's bone, estimated where the contact needs it (the armature has each point's dominant
/// bone, not its weights) — kShareAtEdge at the patch's edge, where a point is as far from the
/// patch's skin as from the trunk's, and linear in that difference of distances over
/// kShareBlend (m, by the figure's scale and the breast's linear size). MEASURED against the
/// real weights of a base figure and a full bust of the same generation
/// (POSESTUDIO_BREAST_SHARE_TRACE): the weight goes 0.15 .. 0.75 over 43 mm on the one and
/// 0.25 .. 0.65 over 39 on the other, straight — a blend seven to ten centimetres wide, where a
/// first guess of a 5 cm smooth step read 0.74 for a real 0.55 and 0.02 for a real 0.15.
const float kShareBlend = envNonEmptyOr("POSESTUDIO_BREAST_SHARE_BLEND", 0.072f);
constexpr float kShareAtEdge = 0.45f;
/// A touch of skin that takes less than this of the breast's motion moves no breast.
constexpr float kLeastEdgeShare = 0.08f;
const char* const kTraceLineEnd = "\n";
/// The contact is read in this many rounds — each moves the mass by what the limbs in it ask at
/// the place it has reached — and each round's answer in this many sweeps over what touches.
const int kRounds = static_cast<int>(envNonEmptyOr("POSESTUDIO_BREAST_CONTACT_ROUNDS", 3.0f));
const int kSweeps = static_cast<int>(envNonEmptyOr("POSESTUDIO_BREAST_CONTACT_SWEEPS", 4.0f));
/// A point of a limb this far inside the breast, or nearer the surface, asks nothing (m).
constexpr float kContactSkin = 0.0005f;
/// A boneless breast's skin moves by its field's weight: where that is under this, a limb's
/// touch is the chest wall's and moves no breast.
constexpr float kLeastFieldWeight = 0.25f;
/// The mass may be pushed this much past what the posing lets a limb in by, so that a limb the
/// solve holds a hair inside the firm core is still answered in full.
constexpr float kLimitSlack = 1.1f;
/// THE SQUASH'S GIVE (armaturebreastsquash.cpp; breastGiveRadii): how far a limb may push the
/// skin of a breast that changes shape, as a share of the breast's own extent that way at the
/// base female's softness — up from below (its height), sideways (its width), down from above
/// (its height: the sculpt hangs at the end of its stretch, but its top can be pressed down),
/// and into the chest (its depth; never more than kSquashGiveInMost of it, however soft) — and
/// how much more of all that the tab's Squish gives per 100 % above 100.
const float kSquashGiveUp = envNonEmptyOr("POSESTUDIO_BREAST_SQUASH_UP", 0.34f);
const float kSquashGiveSide = envNonEmptyOr("POSESTUDIO_BREAST_SQUASH_SIDE", 0.30f);
const float kSquashGiveDown = envNonEmptyOr("POSESTUDIO_BREAST_SQUASH_DOWN", 0.23f);
const float kSquashGiveIn = envNonEmptyOr("POSESTUDIO_BREAST_SQUASH_IN", 0.41f);
constexpr float kSquashGiveInMost = 0.50f;
/// ... and the most of the breast's extent any softness or Squish lets a limb in by: sideways and
/// up (two thirds of the way to its middle), and down from above.
constexpr float kSquashGiveMost = 0.38f;
constexpr float kSquashGiveDownMost = 0.29f;
constexpr float kSquishOverGive = 0.35f;
/// A touch's share of a move of the mass is read off a step this long (m), and is never taken
/// for less or more than these (the first-order reading of a strain that turns with the push).
constexpr float kShareProbeStep = 0.002f;
constexpr float kShareLeast = 0.3f;
constexpr float kShareMost = 1.5f;
/// How far a squashed breast's skin may swell out past where its move alone has it (m): what the
/// search for the limbs' skin near it reaches further by.
constexpr float kSwellReach = 0.02f;
/// THE FIRM CORE OF A BREAST THAT SQUASHES is where the breast still is once it has gone out of
/// a limb's way (updateBreastGive): a limb may stand at a place if the breast, MOVED as a limb at
/// that place moves it — away from it as seen from the chest wall behind the nipple, this share
/// of the way to its limit that way — is no longer there. (Short of all the way: every probe of
/// a limb is asked alone, and the mass has one move for all of them.)
/// POSESTUDIO_BREAST_CORE_BY_GIVE=1 is the core as it was — the skin's field raised by the give
/// along that way, which is no core at all once the give is deeper than the breast is thick: a
/// full bust's let a forearm through its middle. POSESTUDIO_BREAST_CORE_ANY_MOVE=1 is the first
/// cut of this round — a limb let in wherever ANY move of the breast uncovers the place (coreMoves)
/// — which let a thumb in under a full breast and the palm of the same hand in over it, each by a
/// move of its own: one breast answers one of them, and the other stayed 2-4 cm inside.
/// THE SHARE: 0.7 of the limits (with the gives of kSquashGive* a seventh larger than the round
/// began with at 0.8, so a limb is let in as far as it was): a hand and the forearm behind it ask
/// a breast for two moves at once, and the mass needs room past what each was let in by — at 0.8
/// six full-busted characters of the sweep kept a wrist or a thumb 4-9 mm in a breast at its
/// limits; at 0.7 one does (the fullest, in a grip: the file's header).
const float kCoreShare = envNonEmptyOr("POSESTUDIO_BREAST_CORE_SHARE", 0.7f);
const bool      kCoreByGive = envSet("POSESTUDIO_BREAST_CORE_BY_GIVE");
const bool      kCoreAnyMove = envSet("POSESTUDIO_BREAST_CORE_ANY_MOVE");
/// A SLIGHT BREAST IS A LOW DOME, and "the move a limb here makes of it" reads it wrongly: seen
/// from the chest wall behind the nipple most of a low dome lies SIDEWAYS, where a limb laid on it
/// presses it into the chest, and a low dome moved sideways uncovers next to nothing — a palm was
/// let 5 mm into a slight breast that the round before had let it 13 mm into, and four slight
/// busts of the reference rigs and the sweep moved half as far under a pressed hand as they had
/// (found while the round's numbers were written up: the gates read "moved at least 3 mm"). So by
/// its softness to a limb (Breast::squashSoft: 0.5 on those, 1 on the base female) a breast's core
/// goes from the any-move rule — a limb may stand wherever one of the breast's sampled moves
/// uncovers the place, whose fault is a FULL breast's (one hand let in from two sides by two
/// moves) and which keeps every slight bust of those sets at or over what it gave before the round
/// — in full up to kCoreSlightFrom, to the limb's own move from kCoreSlightTo on.
/// POSESTUDIO_BREAST_CORE_SLIGHT_AS_FULL=1 is the A/B: the limb's own move for every size.
constexpr float kCoreSlightFrom = 0.55f;
constexpr float kCoreSlightTo = 0.8f;
const bool      kCoreSlightAsFull = envSet("POSESTUDIO_BREAST_CORE_SLIGHT_AS_FULL");
/// A touch this deep in the breast as it is read (m) is no longer answered along the skin's own
/// normal there — deep in a body the nearest skin is whichever side happens to be nearest, the
/// front of a breast a forearm has come up into from below — but along the way that takes the
/// skin off it for the least of the mass's room (the search in breastContactProject).
/// POSESTUDIO_BREAST_DEEP_BY_NORMAL=1 is the A/B.
constexpr float kDeepTouch = 0.012f;
const bool      kDeepByNormal = envSet("POSESTUDIO_BREAST_DEEP_BY_NORMAL");
/// THE ONE WAY (breastContactProject): the way a breast goes for what stands in its body is
/// settled once for all of it — over the kVoters deepest touches of skin that takes at least
/// kVoteShare of the mass's move — and a limb in the sculpted breast whose own way out points
/// against it (their dot under kOpposedWay) takes no part in the move.
/// POSESTUDIO_BREAST_CONTACT_EACH_FOR_ITSELF=1 is the A/B: every touch asks its own way.
const bool        kEachForItself = envSet("POSESTUDIO_BREAST_CONTACT_EACH_FOR_ITSELF");
constexpr std::size_t kVoters = 12;
constexpr float   kVoteShare = 0.5f;
constexpr float   kOpposedWay = -0.2f;
/// FINGERS GIVE, here as in the posing (ikrigskin.cpp: no joint of the solve answers a finger's
/// row, so a finger is never held out of anything): a finger or a toe NUDGES a breast — it asks
/// for no more than this (m) however deep it stands — and beyond that it sinks in, which is what
/// a fingertip pressed into a breast looks like on a surface that cannot dent. It has no vote on
/// the one way, is no guard, takes no part against the way the breast is going, and is not "a
/// limb left standing in the breast". Asked in full — as the round before had it — a thumb that
/// stood up under a full breast shoved the whole breast 58 mm up and out, the thumb of a hand
/// laid on a breast asked it two opposite ways at once, and of what the sweep counted as left in
/// a breast most was a thumb's skin. POSESTUDIO_BREAST_FINGERS_AS_LIMBS=1 is the A/B.
constexpr float   kFingerAsks = 0.006f;
const bool        kFingersAsLimbs = envSet("POSESTUDIO_BREAST_FINGERS_AS_LIMBS");
/// ... the search takes the skin's own way where that costs under this share of the room it has,
/// and another way only where it costs under kDeepBetter of the skin's own.
constexpr float kDeepOwnWayEnough = 0.35f;
constexpr float kDeepBetter = 0.85f;
/// HOW MUCH A TOUCH HAS TO SAY, by how much of the breast's motion the skin it touches takes: all
/// of its depth from this share up, none of it at the least share that is listed at all. An upper
/// arm lying against the outer EDGE of a full breast stands 20 mm in skin that goes a tenth of the
/// way with the mass — asked for in full, that is two hundred millimetres of mass, and the breast
/// was thrown to its limit toward the sternum for a touch no move of it could answer.
constexpr float kFullSayShare = 0.55f;
const bool      kNoGuards = envSet("POSESTUDIO_BREAST_NO_GUARDS"); // (diagnosis: nothing a breast is moved out of the way of objects to where it goes)
const bool      kGuardsByUnderside = envSet("POSESTUDIO_BREAST_GUARDS_BY_UNDERSIDE"); // (A/B: a guard's say by the breast's firmness as a press's is, the underside's exception included)
const bool      kGuardsInFull = envSet("POSESTUDIO_BREAST_GUARDS_IN_FULL");
const bool      kOutwardAnswers = envSet("POSESTUDIO_BREAST_OUTWARD_ANSWERS"); // (A/B: a touch may be answered by a move OUT of the chest, which the limits then take back) // (A/B: a guard objects in full whatever share of the mass's move its skin takes)
/// BETWEEN TICKS THE BREAST IS LEFT WHERE IT WAS (refreshBreastContacts): from where the last
/// reading had it, it is let back toward its rest this far at a time (m) — less than a finger is
/// thick, so that it comes to lie on the limb from the side it was on and is never carried through
/// one — for at most kSettleSteps steps a reading. POSESTUDIO_BREAST_STATIC_FROM_SCRATCH=1 is the
/// A/B: every reading from the pose's rest, as before 2026-12-05 (a breast an arm had lifted was
/// found UNDER the arm one dial step later, once that was the shorter way out).
constexpr float kSettleBack = 0.006f;
constexpr int   kSettleSteps = 8;
constexpr float kSettleStill = 3.0e-4f;
const bool      kStaticFromScratch = envSet("POSESTUDIO_BREAST_STATIC_FROM_SCRATCH");
/// ... and it SLIPS OFF the limb — the reading from the pose's rest is taken instead — where
/// staying on its side leaves the limb this much deeper in the breast (m) than slipping would.
constexpr float kSlipDeeper = 0.004f;
/// ... AND no more than this share of it is left there once it has slipped: a breast at the end of
/// its room with a limb deep in it has several ways to stand, each a few millimetres better or
/// worse than the next as the limb moves, and slipping for four millimetres it went from one side
/// of a hand to the other and back within a third of a second.
constexpr float kSlipShare = 0.5f;
/// A LIMB NEVER MOVES A BREAST FURTHER THAN IT HAS GONE INTO IT (2026-12-05; the user, with a
/// picture of a breast pushed toward the sternum and squashed by an upper arm that barely lay
/// against its outer side, the hand a hand's breadth below it: "the breast deforms before contact
/// is made ... seems too reactive"). Every touch asks for the move that takes the SKIN it stands in
/// off it, and skin that goes a fifth of the way with the mass — the breast's outer base, which
/// shears — asked for five times its depth, again at every reading, until the breast stood at its
/// limit: a millimetre of an upper arm in the base sent the whole breast four centimetres across
/// the chest over a few ticks (`say`, below, only slowed that). So what a touch may ask of the mass
/// IN ALL — measured from where the breast stands with no limb on it — is how far the limb's skin
/// stands in the breast THERE (the ask's `need`: its intrusion along its way), times this, times
/// the touch's say: skin that goes with the breast's body is cleared as before, and a limb in the
/// firm base stays in it (which is the posing's to prevent, and what an arm against the side of a
/// chest looks like). POSESTUDIO_BREAST_PUSH_UNCAPPED=1 is the A/B, POSESTUDIO_BREAST_PUSH_GAIN
/// the lever.
const float kPushGain = envNonEmptyOr("POSESTUDIO_BREAST_PUSH_GAIN", 1.15f);
const bool  kPushUncapped = envSet("POSESTUDIO_BREAST_PUSH_UNCAPPED");
/// BETWEEN TWO LIMBS THAT ASK OPPOSITE THINGS THE BREAST SETTLES — it does not side with whoever
/// was asked last. The move is found in sweeps over the touches, each given what is still missing
/// of its ask, the limbs the breast must not be moved into (the guards) last in every sweep; where
/// a palm pushes a breast toward fingers that stand in its way, no move satisfies both, and taken
/// in full the last sweep's last word decided: the breast stood at one end of its room at one
/// tick and at the other three ticks on, as the two asks traded a millimetre. Each sweep now gives
/// a smaller share of what is missing (all of it in the first, then three quarters, a half, a
/// quarter), so the move comes to rest BETWEEN asks that cannot both be met, and moves smoothly as
/// they change. POSESTUDIO_BREAST_SWEEPS_IN_FULL=1 is the A/B.
const bool kSweepsInFull = envSet("POSESTUDIO_BREAST_SWEEPS_IN_FULL");
/// THE ONE WAY IS THE SHORTEST THE BREAST HAS ROOM FOR. Which way a breast goes for what stands
/// deep in it was the way that cost the least SHARE of its room — and a full breast has twice the
/// room sideways that it has into the chest, so a palm pressed into the front of one, which a
/// centimetre and a half of flattening answers, sent it four centimetres across the chest
/// instead, onto the other breast (the user: "seems too reactive"). Among the ways the breast can
/// get off the limb at all within its room, it now takes the one that moves it LEAST; only where
/// none does (the limb is deeper than the breast can give any way) the one that falls short by
/// the least share. A forearm from below still lifts it — into the chest there is no getting off
/// a forearm — and a hand from the side still leans it over. POSESTUDIO_BREAST_WAY_BY_ROOM=1 is
/// the A/B.
const bool kWayByRoom = envSet("POSESTUDIO_BREAST_WAY_BY_ROOM");

/// THE MASS GOES WHERE IT IS FREE TO GO. Its limits are an ellipsoid in the chest's frame (x
/// sideways, y up the chest, z out of it; the half-axes by the side asked: up or down, in or out),
/// and a push along the unit direction @p push is answered by the move that costs the least of
/// that room — @p push with each axis weighted by its limit squared (easiestWay): a forearm that
/// comes at the breast from in front and below, where a move straight along the push would press
/// the breast into the ribs, LIFTS it (the limit up the chest is twice the one into it), as flesh
/// goes up over an arm rather than through a rib cage.
glm::vec3 easiestWay(const glm::vec3& push, float side, float up, float down, float in) {
    const float ly = glm::mix(down, up, glm::smoothstep(-0.3f, 0.3f, push.y));
    const float lz = glm::mix(in, side, glm::smoothstep(-0.3f, 0.3f, push.z));
    return glm::vec3(push.x * side * side, push.y * ly * ly, push.z * lz * lz);
}

/// ... AND THE WAY A TOUCH IS ANSWERED: @p push leaned toward where the mass has room — by the
/// room itself (kAnswerPower 1), where it used to be the room SQUARED (easiestWay, which is the
/// limits' own geometry and stays for giveAlong). Squared, a full breast — twice the room across
/// the chest that it has into it — answered a palm pressed into its front mostly SIDEWAYS: four
/// centimetres across the chest for a press that a centimetre and a half of flattening takes up
/// (the user: "seems too reactive"). By the room, a press from the front mostly flattens it, a
/// forearm from below still lifts it (into the chest there is no getting off a forearm, and the
/// limits end that way first), and what the breast cannot give one way it still gives another.
/// POSESTUDIO_BREAST_ANSWER_POWER is the lever (2 = as it was).
const float kAnswerPower = envNonEmptyOr("POSESTUDIO_BREAST_ANSWER_POWER", 1.0f);
glm::vec3 answerWay(const glm::vec3& push, float side, float up, float down, float in) {
    const float ly = glm::mix(down, up, glm::smoothstep(-0.3f, 0.3f, push.y));
    const float lz = glm::mix(in, side, glm::smoothstep(-0.3f, 0.3f, push.z));
    // (On the squared form's scale, so that every caller's thresholds read as they did.)
    const float widest = std::max({side, ly, lz, 1.0e-6f});
    const auto  lean = [&](float room) { return widest * widest * std::pow(std::max(room, 0.0f) / widest, kAnswerPower); };
    return glm::vec3(push.x * lean(side), push.y * lean(ly), push.z * lean(lz));
}

/// ... and how far a limb may come along @p push before the mass, going that way, is at its
/// limits: the ellipsoid's reach along the push (its support), which is what the posing lets a
/// limb into the breast by from that side.
float giveAlong(const glm::vec3& push, float side, float up, float down, float in) {
    return std::sqrt(std::max(0.0f, glm::dot(push, easiestWay(push, side, up, down, in))));
}

/// A skin field's value at @p q (the bone's frame), carried on past the grid's box by the distance
/// outside it: the grid's faces stand clear of the skin, and beyond them is further out still.
float distanceBeyond(const SkinField& field, const glm::vec3& q) {
    const glm::vec3 most = field.cell * (glm::vec3(static_cast<float>(field.nx - 1), static_cast<float>(field.ny - 1), static_cast<float>(field.nz - 1)) - 1.0e-3f);
    const glm::vec3 inGrid = glm::clamp(q, field.origin, field.origin + most);
    float           d = 0.0f;
    field.distanceAt(inGrid, d);
    return d + glm::length(q - inGrid);
}

/// THE MOVES A BREAST MAY MAKE, sampled (the chest's frame at bind, which is the model's): the
/// ends and the diagonals of its room across the chest, each as it stands and pressed into the
/// chest as well, and the press alone. @p out takes kCoreMoves of them.
constexpr int kCoreMoves = 17;
void coreMoves(float side, float up, float down, float in, glm::vec3* out) {
    static const float kAcross[8][2] = {{1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f},
                                        {0.7071f, 0.7071f}, {-0.7071f, 0.7071f}, {0.7071f, -0.7071f}, {-0.7071f, -0.7071f}};
    int n = 0;
    for (int pressed = 0; pressed < 2; ++pressed) {
        for (const auto& a : kAcross) {
            out[n++] = kCoreShare * glm::vec3(a[0] * side, a[1] * (a[1] > 0.0f ? up : down), pressed != 0 ? -in : 0.0f);
        }
    }
    out[n++] = kCoreShare * glm::vec3(0.0f, 0.0f, -in);
}

} // namespace

void Armature::breastGiveRadii(const Breast& b, float& side, float& up, float& down, float& in) const {
    // By the tab's Softness, as everything the breasts do (never past one and a half times: the
    // posing lets a limb in by this, and a breast pushed further than its own depth is a hole).
    const float strength = glm::clamp(softbody::breastStrength(), 0.0f, 1.5f);
    const float cap = breastCapOf(b) * strength;
    side = std::max(cap, 1.0e-4f);
    up = std::max(cap, 1.0e-4f);
    down = std::max(kContactDownShare * cap, 1.0e-4f);
    in = std::max(breastPressMostOf(b) * std::min(strength, 1.0f), 1.0e-4f);
    // A BREAST THAT SQUASHES GIVES FURTHER (armaturebreastsquash.cpp): its far side stays where
    // it is attached, so the skin under the limb may go a share of the breast's own extent that
    // way — by how soft its size makes it — where the whole breast, moved as one piece, may go
    // no further than its jiggle. By the tab's Squish: none of it at 0, this at 100 %, and above
    // that kSquishOverGive more of it per 100 %. Never less than it gave as one piece.
    const float squish = kBreastNoSquash ? 0.0f : softbody::breastSquish();
    if (squish > 0.0f && b.squashRadii.x > 0.0f) {
        const glm::vec3 body = 2.0f * b.squashRadii; // (wide, high, deep)
        const float     soft = b.squashSoft * strength;
        const float     blend = std::min(squish, 1.0f), over = 1.0f + kSquishOverGive * std::max(squish - 1.0f, 0.0f);
        const auto      squashed = [&](float asOnePiece, float asShape) { return std::max(asOnePiece, glm::mix(asOnePiece, asShape, blend) * over); };
        // (... and never so far that the limb reaches the breast's middle: past it the nearest
        // skin is the far side's, and a forearm let 56 mm up into a full bust 148 mm high came out
        // on top of it and pressed it DOWN into a disc.)
        side = std::min(squashed(side, kSquashGiveSide * body.x * soft), std::max(side, kSquashGiveMost * body.x));
        up = std::min(squashed(up, kSquashGiveUp * body.y * soft), std::max(up, kSquashGiveMost * body.y));
        down = std::min(squashed(down, kSquashGiveDown * body.y * soft), std::max(down, kSquashGiveDownMost * body.y));
        in = std::min(squashed(in, kSquashGiveIn * body.z * b.squashSoft * std::min(strength, 1.0f)), std::max(in, kSquashGiveInMost * body.z));
    }
    if (b.field >= 0) {
        // A BONELESS breast shows the mass's travel across the chest through its field's soft cap
        // (breastFieldShown): what a limb may be let in by, and what the contact can ask for, is
        // what the skin can show — the lesser of the two sideways ways, since `side` is both.
        side = std::max(std::min(std::abs(breastFieldShown(b, 0, side)), std::abs(breastFieldShown(b, 0, -side))), 1.0e-4f);
        up = std::max(std::abs(breastFieldShown(b, 1, up)), 1.0e-4f);
        down = std::max(std::abs(breastFieldShown(b, 1, -down)), 1.0e-4f);
    }
}

float Armature::breastGiveAt(const Breast& b, const glm::vec3& bindPoint, float weight) const {
    if (weight <= 0.0f) {
        return 0.0f;
    }
    // WHICH WAY a limb at this point pushes the breast: away from where it is, as seen from the
    // chest wall behind the nipple — up from under the breast, toward the sternum from its outer
    // side, into the chest from its front.
    const glm::vec3 from = bindPoint - b.baseBind;
    const float     length = glm::length(from);
    if (length < 1.0e-4f) {
        return 0.0f;
    }
    float side = 0.0f, up = 0.0f, down = 0.0f, in = 0.0f;
    breastGiveRadii(b, side, up, down, in);
    return weight * giveAlong(-from / length, side, up, down, in);
}

void Armature::setupBreastSkinShare(Breast& b, float scale) const {
    b.shareOrigin = glm::vec3(0.0f);
    b.shareCell = 0.0f;
    b.shareSize = glm::ivec3(0);
    b.share.clear();
    b.shareBones.clear();
    b.wallPlane = glm::vec3(0.0f);
    b.wallDepth = 0.0f;
    if (b.bone < 0 || m_bodyMesh.empty() || !m_ikRig) {
        return;
    }
    // THE PATCH (the skin the breast's bone weighs most on) and the trunk's skin round it.
    std::vector<glm::vec3> inside, outside;
    std::vector<int>       outsideBone;
    glm::vec3              lo(1.0e9f), hi(-1.0e9f);
    for (const BodyMeshPoint& p : m_bodyMesh) {
        if (p.bone == b.bone) {
            inside.push_back(p.pos);
            lo = glm::min(lo, p.pos);
            hi = glm::max(hi, p.pos);
        }
    }
    if (inside.size() < 8) {
        return;
    }
    const float blend = kShareBlend * scale * std::sqrt(std::max(0.3f, (12.0f + 27.0f * b.size) / 39.0f)); // (by the breast's linear size: armaturebreastsquash.cpp)
    const float edge = kShareAtEdge * blend; // (how far out on the trunk the weight reaches)
    lo -= glm::vec3(edge + 0.01f * scale);
    hi += glm::vec3(edge + 0.01f * scale);
    const RigRoles& roles = m_ikRig->roles();
    for (const BodyMeshPoint& p : m_bodyMesh) {
        if (p.bone == b.bone || p.bone < 0 || static_cast<std::size_t>(p.bone) >= m_breastFieldSkin.size() ||
            m_breastFieldSkin[static_cast<std::size_t>(p.bone)] == 0 || roles.role(p.bone) == RigRole::Pectoral) {
            continue; // (the trunk's own skin only; another pectoral's is another breast's)
        }
        if (glm::any(glm::lessThan(p.pos, lo)) || glm::any(glm::greaterThan(p.pos, hi))) {
            continue;
        }
        outside.push_back(p.pos);
        outsideBone.push_back(p.bone);
    }
    // THE CHEST WALL about the breast: the plane of least squares through the trunk's skin round
    // the patch (z over x and y, in double: the sums are of metres squared).
    if (outside.size() >= 12) {
        double sx = 0.0, sy = 0.0, sz = 0.0;
        for (const glm::vec3& p : outside) {
            sx += p.x;
            sy += p.y;
            sz += p.z;
        }
        const double count = static_cast<double>(outside.size());
        const double mx = sx / count, my = sy / count, mz = sz / count;
        double       xx = 0.0, xy = 0.0, yy = 0.0, xz = 0.0, yz = 0.0;
        for (const glm::vec3& p : outside) {
            const double dx = p.x - mx, dy = p.y - my, dz = p.z - mz;
            xx += dx * dx;
            xy += dx * dy;
            yy += dy * dy;
            xz += dx * dz;
            yz += dy * dz;
        }
        const double det = xx * yy - xy * xy;
        if (det > 1.0e-12 * xx * yy && xx > 0.0 && yy > 0.0) {
            const double slopeX = (xz * yy - yz * xy) / det, slopeY = (yz * xx - xz * xy) / det;
            b.wallPlane = glm::vec3(static_cast<float>(mz - slopeX * mx - slopeY * my), static_cast<float>(slopeX), static_cast<float>(slopeY));
            b.wallDepth = std::max(b.apexBind.z - (b.wallPlane.x + b.wallPlane.y * b.apexBind.x + b.wallPlane.z * b.apexBind.y), 0.01f * scale);
        }
    }
    // A grid of the weight over that box: kShareAtEdge at the patch's edge — where a point is as
    // far from the patch's skin as from the trunk's — and linear in that difference either way.
    const float cell = 0.01f * scale;
    b.shareSize = glm::min(glm::ivec3(glm::ceil((hi - lo) / cell)) + 1, glm::ivec3(48));
    b.shareCell = cell;
    b.shareOrigin = lo;
    const auto nearest = [](const std::vector<glm::vec3>& points, const glm::vec3& at) {
        float best = 1.0e18f;
        for (const glm::vec3& p : points) {
            const glm::vec3 d = p - at;
            best = std::min(best, glm::dot(d, d));
        }
        return std::sqrt(best);
    };
    b.share.resize(static_cast<std::size_t>(b.shareSize.x) * static_cast<std::size_t>(b.shareSize.y) * static_cast<std::size_t>(b.shareSize.z));
    std::size_t node = 0;
    for (int z = 0; z < b.shareSize.z; ++z) {
        for (int y = 0; y < b.shareSize.y; ++y) {
            for (int x = 0; x < b.shareSize.x; ++x, ++node) {
                const glm::vec3 at = lo + cell * glm::vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
                const float     toPatch = nearest(inside, at);
                const float     toTrunk = outside.empty() ? toPatch + blend : nearest(outside, at);
                b.share[node] = glm::clamp(kShareAtEdge + (toTrunk - toPatch) / blend, 0.0f, 1.0f);
            }
        }
    }
    // The trunk bones whose skin stands in the edge: their fields give too.
    for (std::size_t i = 0; i < outside.size(); ++i) {
        if (std::find(b.shareBones.begin(), b.shareBones.end(), outsideBone[i]) == b.shareBones.end() && breastSkinShareAt(b, outside[i]) > 0.05f) {
            b.shareBones.push_back(outsideBone[i]);
        }
    }
    if (kSoftBodyTrace) {
        std::string names;
        for (const int bone : b.shareBones) {
            names += (names.empty() ? "" : ", ") + m_boneNames[static_cast<std::size_t>(bone)];
        }
        std::fprintf(stderr, "[breast-share] %s: %zu points of skin on the breast's bone, %zu of the trunk's round it; a grid of %d x %d x %d; the edge's skin is %s's\n",
                     b.side > 0.0f ? "L" : "R", inside.size(), outside.size(), b.shareSize.x, b.shareSize.y, b.shareSize.z, names.empty() ? "nobody" : names.c_str());
        std::fprintf(stderr, "[breast-share] %s: the chest wall round it falls %.2f back per metre outward and %.2f per metre up; the apex stands %.0f mm out of it%s",
                     b.side > 0.0f ? "L" : "R", static_cast<double>(-b.wallPlane.y * b.side), static_cast<double>(-b.wallPlane.z), static_cast<double>(b.wallDepth * 1000.0f), kTraceLineEnd);
    }
}

float Armature::breastSkinShareAt(const Breast& b, const glm::vec3& bindPoint) const {
    if (b.share.empty() || b.shareCell <= 0.0f) {
        return 0.0f;
    }
    const glm::vec3 g = (bindPoint - b.shareOrigin) / b.shareCell;
    const glm::vec3 most = glm::vec3(b.shareSize - 1);
    if (glm::any(glm::lessThan(g, glm::vec3(0.0f))) || glm::any(glm::greaterThan(g, most))) {
        return 0.0f; // (off the grid: not the breast's)
    }
    const glm::ivec3 i0 = glm::min(glm::ivec3(g), b.shareSize - 2);
    const glm::vec3  f = g - glm::vec3(i0);
    const auto       at = [&](int x, int y, int z) {
        return b.share[(static_cast<std::size_t>(z) * static_cast<std::size_t>(b.shareSize.y) + static_cast<std::size_t>(y)) * static_cast<std::size_t>(b.shareSize.x) +
                       static_cast<std::size_t>(x)];
    };
    const float x00 = glm::mix(at(i0.x, i0.y, i0.z), at(i0.x + 1, i0.y, i0.z), f.x), x10 = glm::mix(at(i0.x, i0.y + 1, i0.z), at(i0.x + 1, i0.y + 1, i0.z), f.x);
    const float x01 = glm::mix(at(i0.x, i0.y, i0.z + 1), at(i0.x + 1, i0.y, i0.z + 1), f.x),
                x11 = glm::mix(at(i0.x, i0.y + 1, i0.z + 1), at(i0.x + 1, i0.y + 1, i0.z + 1), f.x);
    return glm::mix(glm::mix(x00, x10, f.y), glm::mix(x01, x11, f.y), f.z);
}

float Armature::breastSkinWeightAt(const Breast& b, int fieldBone, const glm::vec3& bindPoint, glm::vec3* across) const {
    if (across != nullptr) {
        *across = glm::vec3(1.0f); // (how much of the weight a move along each axis has there: breastAcross)
    }
    if (b.bone < 0) {
        // A BONELESS breast: its field's weight on the chest link's skin.
        if (fieldBone != b.parent || b.field < 0 || b.field > 1) {
            return 0.0f;
        }
        float both[2] = {0.0f, 0.0f};
        breastFieldWeights(bindPoint, fieldBone, both);
        return both[b.field];
    }
    const bool own = fieldBone == b.bone;
    if (!own && std::find(b.shareBones.begin(), b.shareBones.end(), fieldBone) == b.shareBones.end()) {
        return 0.0f;
    }
    // A pectoral's patch is the breast and the chest wall round it: the weight is the breast's —
    // whole about the apex, none at its reach to the sides and up the chest — times the skin's own
    // share of the breast's motion there, which is what ends it DOWNWARD: all of it on the breast's
    // underside, half at the patch's lowest row, and on into the trunk's own skin under the fold
    // by what is left of it there. (Cut by a reach downward too, the breast's lowest skin gave two
    // thirds and the chest's skin under it nothing: a hand coming up from below stopped against
    // the fold with the breast barely lifted.)
    const float dx = bindPoint.x - b.apexBind.x, dy = bindPoint.y - b.apexBind.y;
    const float rx = dx * b.side < 0.0f ? b.reachIn : b.reachOut;
    const float up = dy > 0.0f ? dy / b.reachUp : 0.0f;
    const float reach = 1.0f - glm::smoothstep(kGiveFullShare, 1.0f, std::sqrt((dx * dx) / (rx * rx) + up * up));
    // (Between ticks a limb on the breast HAS been on it: the squash's share of the motion in full.)
    if (b.share.empty()) {
        return reach * (own ? 1.0f : 0.0f);
    }
    const float squashed = kBreastNoSquash ? 0.0f : std::min(softbody::breastSquish(), 1.0f);
    if (across != nullptr) {
        *across = glm::mix(glm::vec3(1.0f), breastFirmness(b, bindPoint), squashed); // (the give's: the base is firm)
    }
    return reach * breastMoveShareAt(b, bindPoint, squashed);
}

float Armature::breastMoveShareAt(const Breast& b, const glm::vec3& bindPoint, float squashed) const {
    // HOW MUCH OF A LIMB'S PUSH THE SKIN TAKES. As one piece (squashed 0): its weight on the
    // breast's bone, as the skin transform carries it. Squashed, the breast's BODY goes as one —
    // all of it from kBreastMoveFull of weight, none under kBreastMoveFrom: the skin of the lower
    // pole, half the chest's by its weights, sits on an arm that lifts it, and the stretch is
    // taken by the fold behind it (armaturebreastsquash.cpp: the carry fields). (Axis by axis the
    // skin takes breastAcross of this again: the callers' `across`.)
    const float weight = breastSkinShareAt(b, bindPoint);
    return glm::mix(weight, breastBodyShare(weight), glm::clamp(squashed, 0.0f, 1.0f));
}

float Armature::breastSkinShareOf(int side, const glm::vec3& bindPoint) const {
    for (const Breast& b : m_breasts) {
        if ((side == 0) == (b.side > 0.0f)) {
            return breastSkinShareAt(b, bindPoint);
        }
    }
    return 0.0f;
}

void Armature::updateBreastGive() {
    if (!m_ikRig) {
        return;
    }
    m_ikRig->clearSkinGive();
    if (kNoBreastContact || !softbody::breastMotion() || !m_breastsReady || m_breasts.empty() || m_ikRig->skin() == nullptr) {
        return;
    }
    // One give per FIELD BONE: a pectoral carries one breast, a chest link may carry both boneless
    // ones — and the trunk's links whose skin stands in a bone-carried breast's edge give there too.
    std::vector<int> fieldBones;
    const auto       add = [&](int bone) {
        if (bone >= 0 && static_cast<std::size_t>(bone) < m_bones.size() && std::find(fieldBones.begin(), fieldBones.end(), bone) == fieldBones.end()) {
            fieldBones.push_back(bone);
        }
    };
    for (const Breast& b : m_breasts) {
        add(b.bone >= 0 ? b.bone : b.parent);
        for (const int bone : b.shareBones) {
            add(bone);
        }
    }
    // THE FIRM CORE of a breast that squashes: a point is in it while NO move the breast may make
    // takes its skin off the point — the skin as built read where each of the moves would have
    // carried it from (the skin there going its share of the move), and the greatest of those
    // readings is the core's. For a give that is small beside the breast it is the skin moved in
    // by the give, which is what the core was; for a full bust, whose give upward is a third of its
    // height and deeper than the breast is thick, it is still a body — the middle of the breast
    // against the chest wall, which no lift, press or push to the side uncovers.
    const bool                           byMoves = !kCoreByGive && !kBreastNoSquash && softbody::breastSquish() > 0.0f;
    std::vector<std::array<glm::vec3, kCoreMoves>> moves(m_breasts.size());
    std::vector<glm::vec4>                         rooms(m_breasts.size()); // (side, up, down, in)
    for (std::size_t i = 0; i < m_breasts.size(); ++i) {
        float side = 0.0f, up = 0.0f, down = 0.0f, in = 0.0f;
        breastGiveRadii(m_breasts[i], side, up, down, in);
        coreMoves(side, up, down, in, moves[i].data());
        rooms[i] = glm::vec4(side, up, down, in);
    }
    for (const int fieldBone : fieldBones) {
        const glm::vec3  fieldBind = m_ikBindPos[static_cast<std::size_t>(fieldBone)];
        const SkinField& built = m_ikRig->skin()->field(fieldBone);
        m_ikRig->setSkinGive(fieldBone, [this, fieldBone, fieldBind, byMoves, &built, &moves, &rooms](const glm::vec3& local) {
            const glm::vec3 bindPoint = fieldBind + local; // (binds are translation-only: the bone's frame is the model's)
            float           give = 0.0f;
            float           here = 0.0f;
            const bool      inGrid = byMoves && built.distanceAt(local, here);
            for (std::size_t i = 0; i < m_breasts.size(); ++i) {
                const Breast& b = m_breasts[i];
                glm::vec3     across(1.0f);
                const float   weight = breastSkinWeightAt(b, fieldBone, bindPoint, &across);
                if (weight <= 0.0f) {
                    continue;
                }
                if (!byMoves || b.squashRadii.x <= 0.0f) {
                    give += breastGiveAt(b, bindPoint, weight);
                    continue;
                }
                if (!inGrid) {
                    continue; // (the grid's last faces: clear of the skin as they are)
                }
                float uncovered = here;
                // (A slight breast's core by ANY of its moves, a full one's by the limb's own:
                // kCoreSlightFrom.)
                const float byAnyMove = kCoreAnyMove ? 1.0f : kCoreSlightAsFull ? 0.0f : 1.0f - glm::smoothstep(kCoreSlightFrom, kCoreSlightTo, b.squashSoft);
                if (byAnyMove > 0.0f) {
                    float any = here;
                    for (const glm::vec3& move : moves[i]) {
                        any = std::max(any, distanceBeyond(built, local - weight * across * move));
                    }
                    uncovered = here + byAnyMove * (any - here);
                }
                if (!kCoreAnyMove) {
                    // THE MOVE A LIMB HERE MAKES OF IT: away from the limb as seen from the chest
                    // wall behind the nipple — up from under the breast, toward the sternum from
                    // its outer side, into the chest from its front — to the mass's limit that way
                    // (the limits' ellipsoid's own point along the push: easiestWay over giveAlong).
                    const glm::vec3 from = bindPoint - b.baseBind;
                    const float     length = glm::length(from);
                    if (length > 1.0e-4f) {
                        // (The mass's limits are an ellipse ACROSS the chest and a depth INTO it,
                        // each for itself — withinLimits — so the move furthest along a push is
                        // the ellipse's own point that way and, for a push that goes into the
                        // chest, the press-in with it: a forearm that comes from in front and
                        // below both lifts the breast and presses it.)
                        const glm::vec3 push = -from / length;
                        const float     sideMost = rooms[i].x, upMost = push.y >= 0.0f ? rooms[i].y : rooms[i].z, inMost = rooms[i].w;
                        const float     acrossPush = std::sqrt(push.x * push.x + push.y * push.y);
                        const float     reach = std::sqrt(push.x * push.x * sideMost * sideMost + push.y * push.y * upMost * upMost);
                        glm::vec3       move(0.0f);
                        if (reach > 1.0e-9f) {
                            const float share = glm::smoothstep(0.15f, 0.5f, acrossPush);
                            move.x = share * push.x * sideMost * sideMost / reach;
                            move.y = share * push.y * upMost * upMost / reach;
                        }
                        move.z = -inMost * glm::smoothstep(0.15f, 0.5f, -push.z);
                        uncovered = std::max(uncovered, distanceBeyond(built, local - weight * across * (kCoreShare * move)));
                    }
                }
                give = std::max(give, uncovered - here);
            }
            return give;
        });
    }
}

glm::vec3 Armature::breastContactProject(const Breast& b, const glm::vec3& free, const glm::vec3& disp, float* residual, int* touches, glm::vec3* way) const {
    if (residual != nullptr) {
        *residual = 0.0f;
    }
    if (touches != nullptr) {
        *touches = 0;
    }
    const int fieldBone = b.bone >= 0 ? b.bone : b.parent;
    if (kNoBreastContact || !m_ikRig || m_ikRig->skin() == nullptr || b.parent < 0 || fieldBone < 0 ||
        static_cast<std::size_t>(fieldBone) >= m_bones.size() || m_poseGlobal.size() != m_bones.size()) {
        return disp;
    }
    const std::size_t n = m_bones.size();
    thread_local std::vector<glm::vec3>         at;
    thread_local std::vector<glm::mat3>         turned;
    thread_local std::vector<IkRig::SkinTouch>  found;
    at.resize(n);
    turned.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        at[i] = glm::vec3(m_poseGlobal[i][3]);
        turned[i] = normalizedFrame(m_poseGlobal[i]);
    }
    const glm::mat3 chest = turned[static_cast<std::size_t>(b.parent)];
    const bool      rigid = b.bone >= 0; // (a pectoral's skin goes with the mass as one piece; a boneless breast's by its field's weight)
    const glm::vec3 fieldBind = m_ikBindPos[static_cast<std::size_t>(fieldBone)];
    // What a touch asks: the breast's skin there moved by `depth` along `way` (the way INTO the
    // breast, away from the limb, in the chest's frame), the skin there going `weight` of what the
    // mass goes.
    struct Ask {
        glm::vec3 way{0.0f};
        float     depth = 0.0f;
        float     weight = 1.0f;
        bool      guard = false; ///< A limb that stands OUTSIDE the breast as sculpted: the breast is not to be moved into it.
        bool      direct = false; ///< A DEEP touch: `way` is already the way the skin is to go (searched), not the skin's normal to be weighed by the mass's room.
        glm::vec3 across{1.0f}; ///< How much of `weight` the skin there takes of a move of the mass along each axis of the chest's frame (a squashed breast shears from its base: breastAcross).
        int       bone = -1;    ///< (the trace's: whose skin)
        float     say = 1.0f;   ///< How much a GUARD has to say (a press's depth is scaled by it as it is listed): kFullSayShare.
        glm::vec3 added{0.0f};  ///< (the trace's: what it added to the round's move)
        bool      opposed = false; ///< In the breast's body on its FAR side from the way it is going (THE ONE WAY): counted, never answered.
        float     need = 0.0f;     ///< How far the limb's skin stands in the breast's skin WHERE NO LIMB HAS MOVED IT (the free place), along `way` (m): what it may ask of the mass in all is measured against it (kPushGain).
        bool      finger = false;  ///< A finger's or a toe's: it nudges (kFingerAsks in all).
    };
    /// One skin field the reading takes in: the breast's own, or the trunk's at the edge of its patch.
    struct FieldRead {
        int              bone = -1;
        bool             own = false;
        glm::vec3        bind{0.0f};
        const SkinField* field = nullptr;
        glm::mat3        chestToField{1.0f};
    };
    struct Met {
        IkRig::SkinTouch touch;
        std::size_t      field = 0;
    };
    thread_local std::vector<Ask>         asks;
    thread_local std::vector<FieldRead>   fields;
    thread_local std::vector<Met>         met;
    thread_local std::vector<std::size_t> voters;
    const bool      oneWay = !kBreastNoSquash && !kEachForItself;
    const auto      isFinger = [&](int bone) {
        return !kFingersAsLimbs && !kBreastNoSquash && bone >= 0 && static_cast<std::size_t>(bone) < m_boneClass.size() &&
               static_cast<BoneClass>(m_boneClass[static_cast<std::size_t>(bone)]) == BoneClass::Digit;
    };
    const glm::vec3 lastWay = way != nullptr ? *way : glm::vec3(0.0f);
    glm::vec3       one(0.0f); // THE ONE WAY of this reading, once settled (the chest's frame)
    bool            wayKnown = false;
    if (way != nullptr) {
        *way = glm::vec3(0.0f);
    }
    float                         side = 0.0f, up = 0.0f, down = 0.0f, in = 0.0f;
    breastGiveRadii(b, side, up, down, in);
    // (How far the breast's skin can be moved at all: a limb's skin further from it than this is
    // out of the question.)
    // THE SQUASH (armaturebreastsquash.cpp): a share of what a limb has PUSHED the mass by —
    // its displacement from where it stands freely (@p free: the pose's rest between ticks, the
    // jiggle's own place in a tick sequence) — is a change of the breast's SHAPE, not a move of
    // it. The contact's unknown stays what it was — how far the skin AT THE CONTACT goes — and
    // every reading takes the skin where the move AND the shape have it. (The shape is the push's
    // alone and in full from its first millimetre: it grows with the push, which is led —
    // tickBreasts — so nothing eases it in, and the skin's shares of a move are the same from the
    // first touch on. Eased in over a few ticks, as it was for a day, the first reading of a touch
    // took the skin by its weight on the breast's bone, a quarter at the patch's edge, and asked
    // the mass for four times the touch's depth.)
    const bool      squashes = !kBreastNoSquash && b.squashRadii.x > 0.0f && softbody::breastSquish() > 0.0f;
    const float     squashShare = squashes ? std::min(softbody::breastSquish(), 1.0f) : 0.0f; // (how far the breast's body goes as one under a limb: breastMoveShareAt)
    const glm::vec3 freeShown = breastShownOf(b, free); // (what the skin shows of the mass with no limb on it)
    const float     reach = kLimitSlack * std::max({side, up, in}) + (squashes ? kSwellReach : 0.0f);
    const auto      read = [&](const glm::vec3& x, float& deepest, int& pressing) {
        const BreastSquash shape = squashes ? breastSquashOf(b, x, freeShown, 1.0f) : BreastSquash();
        const glm::vec3    shift = chest * (x - shape.shift); // (what the skin shows as a MOVE, in the pose's space; the resting tilt is the rendering's)
        // (Of that move, what the pose's gravity and the jiggle do — the free mass's — reaches a
        // bone-carried breast's skin by its weight on the bone; what the limb does reaches the
        // breast's BODY whole.)
        const glm::vec3 hung = glm::clamp(x, glm::min(glm::vec3(0.0f), freeShown), glm::max(glm::vec3(0.0f), freeShown));
        const glm::vec3 carried = x - shape.shift - hung;
        asks.clear();
        deepest = 0.0f;
        pressing = 0;
        // The limbs' skin IN the breast as it stands, and what stands within the breast's reach
        // of it: a limb just outside does not press, but the breast is not to be moved into it,
        // and it must be on the list BEFORE that happens — listed only once it was pressed, it
        // came and went from round to round and the last round decided. (A pectoral's skin goes
        // with the mass as one piece: its field is read shifted. A boneless breast's skin is the
        // chest's own and moves by a share of the mass: read as built, each touch then taken as
        // far as its share of the shift carries the skin there.)
        // (... and for a breast a BONE carries, the trunk's own skin in the edge of its patch too —
        // the fold under it, the chest wall beside it: read as built, like a boneless breast's,
        // each touch by the share of the breast's motion the skin there takes.)
        const std::size_t fieldCount = 1 + (rigid ? b.shareBones.size() : 0);
        // (Every field's touches first: the breast has ONE move for all of them, and which way it
        // goes is settled over them together — THE ONE WAY, below.)
        fields.clear();
        met.clear();
        for (std::size_t fi = 0; fi < fieldCount; ++fi) {
            FieldRead f;
            f.bone = fi == 0 ? fieldBone : b.shareBones[fi - 1];
            f.own = rigid && fi == 0; // (the pectoral's own skin: read where the mass has carried it)
            f.bind = m_ikBindPos[static_cast<std::size_t>(f.bone)];
            f.field = &m_ikRig->skin()->field(f.bone);
            f.chestToField = glm::transpose(turned[static_cast<std::size_t>(f.bone)]) * chest;
            fields.push_back(f);
            m_ikRig->skinTouches(f.bone, f.own ? shift : glm::vec3(0.0f), at, turned, reach, found);
            for (const IkRig::SkinTouch& touch : found) {
                met.push_back(Met{touch, fi});
            }
        }
        // How far the skin must travel along @p way (the chest's frame) before it is off a probe
        // that stands in it — walked through the field — or, not off it within @p most, at least
        // how much further than that.
        const auto offAfter = [](const FieldRead& f, const IkRig::SkinTouch& touch, const glm::vec3& way, float most) {
            const glm::vec3 step = f.chestToField * way;
            const float     stride = std::max(f.field->cell, most / 24.0f);
            float           inside = touch.distance, gone = 0.0f;
            while (gone < most) {
                const float next = std::min(gone + stride, most);
                const float d = distanceBeyond(*f.field, touch.local - step * next);
                if (d >= 0.0f) {
                    return gone + (next - gone) * (inside / (inside - d));
                }
                inside = d;
                gone = next;
            }
            return most - inside;
        };
        // THE ONE WAY. A breast has one move to make, and a limb that lies THROUGH it — a wrist and
        // a hand pressed flat into a full breast, a forearm under one that hangs low — touches it on
        // every side at once: asked each for itself, the points of one hand sent the breast up, down,
        // toward the sternum, away from it and into the chest, their asks cancelled, and a wrist
        // stayed 27-38 mm inside a breast that had moved a quarter of what it could (seven
        // full-busted characters of the sweep). So the way is settled ONCE for all of them: the one
        // that takes the breast's body off the deepest of what stands in it for the least of the
        // mass's room that way (the worst of them decides) — the way the last reading took first,
        // then the touches' own, then the ways the mass may go, and another only where it is
        // clearly cheaper. The body's skin votes; the edge of the patch does not.
        // (What a way costs: kWayByRoom, above. `widest` only puts the two kinds on one scale.)
        const float widest = kLimitSlack * std::max({side, up, down, in});
        const auto  wayCost = [&](float travel, float room) {
            if (kWayByRoom) {
                return travel / room;
            }
            return travel < 0.999f * room ? travel / widest : 1.0f + travel / room;
        };
        if (oneWay && !wayKnown) {
            voters.clear();
            for (std::size_t i = 0; i < met.size(); ++i) {
                const Met&       m = met[i];
                const FieldRead& f = fields[m.field];
                if (-m.touch.distance <= kContactSkin || (rigid && !f.own) || isFinger(m.touch.probeBone)) {
                    continue;
                }
                const glm::vec3 bindPoint = f.bind + m.touch.local;
                const float     weight = rigid ? (b.share.empty() ? 1.0f : breastMoveShareAt(b, bindPoint, squashShare)) : breastSkinWeightAt(b, f.bone, bindPoint);
                if (weight >= kVoteShare) {
                    voters.push_back(i);
                }
            }
            if (voters.size() > kVoters) {
                std::nth_element(voters.begin(), voters.begin() + static_cast<std::ptrdiff_t>(kVoters), voters.end(),
                                 [&](std::size_t l, std::size_t r) { return met[l].touch.distance < met[r].touch.distance; });
                voters.resize(kVoters);
            }
            if (!voters.empty()) {
                glm::vec3 candidates[16];
                int       count = 0;
                if (glm::dot(lastWay, lastWay) > 0.25f) {
                    candidates[count++] = glm::normalize(lastWay);
                }
                glm::vec3 own(0.0f);
                for (const std::size_t i : voters) {
                    const glm::vec3 way = glm::transpose(chest) * -met[i].touch.outward;
                    if (way.z <= kBehindTheSkin) {
                        own += answerWay(way, side, up, down, in) * -met[i].touch.distance;
                    }
                }
                if (glm::dot(own, own) > 1.0e-20f) {
                    candidates[count++] = glm::normalize(own);
                }
                const glm::vec3 fixed[13] = {glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(-1.0f, 0.0f, 0.0f),
                                             glm::vec3(0.0f, 0.0f, -1.0f), glm::normalize(glm::vec3(0.0f, up, -in)), glm::normalize(glm::vec3(0.0f, -down, -in)),
                                             glm::normalize(glm::vec3(side, 0.0f, -in)), glm::normalize(glm::vec3(-side, 0.0f, -in)), glm::normalize(glm::vec3(side, up, 0.0f)),
                                             glm::normalize(glm::vec3(-side, up, 0.0f)), glm::normalize(glm::vec3(side, -down, 0.0f)), glm::normalize(glm::vec3(-side, -down, 0.0f))};
                for (const glm::vec3& way : fixed) {
                    candidates[count++] = way;
                }
                float bestScore = 1.0e9f;
                bool  any = false;
                for (int c = 0; c < count; ++c) {
                    const glm::vec3& way = candidates[c];
                    const float      room = giveAlong(way, side, up, down, in) * kLimitSlack;
                    if (room < 1.0e-5f) {
                        continue;
                    }
                    const float bar = any ? bestScore * kDeepBetter : 1.0e9f;
                    float       score = 0.0f;
                    for (const std::size_t i : voters) {
                        score = std::max(score, wayCost(offAfter(fields[met[i].field], met[i].touch, way, room), room));
                        if (score >= bar) {
                            break;
                        }
                    }
                    if (score < bar) {
                        bestScore = score;
                        one = way;
                        any = true;
                    }
                }
                wayKnown = any;
                if (kContactTraceAsks && any) {
                    std::fprintf(stderr, "[breast-contact]     the one way: %+.2f %+.2f %+.2f (the worst of the %zu deepest costs %.2f)%s", one.x, one.y, one.z, voters.size(),
                                 bestScore, kTraceLineEnd);
                }
            }
        }
        for (const Met& m : met) {
            const FieldRead&        f = fields[m.field];
            const IkRig::SkinTouch& touch = m.touch;
            const int               readBone = f.bone;
            const bool              ownField = f.own;
            Ask                     ask;
            ask.bone = touch.probeBone;
            ask.way = glm::transpose(chest) * -touch.outward; // (in the chest's frame, where the mass's limits are)
            const glm::vec3 bindPoint = f.bind + touch.local;
            if (rigid && !b.share.empty()) {
                ask.across = glm::max(glm::mix(glm::vec3(1.0f), breastAcross(b, bindPoint), squashShare), glm::vec3(0.02f));
            }
            const glm::vec3 across = ask.across; // (what the skin there takes of a move of the mass, axis by axis, over its `weight`)
            // (... and so the room the SKIN there has each way.)
            const float sideHere = side * across.x, upHere = up * across.y, downHere = down * across.y, inHere = in * across.z;
            const bool deep = !kDeepByNormal && -touch.distance > kDeepTouch;
            if (!deep && ask.way.z > kBehindTheSkin) {
                // (Skin that faces INTO the chest — the fold under a heavy breast, the inner side of
                // a layer of clothing skinned with it: a limb's skin "behind" it is in the body, and
                // no way the mass can go takes the breast off it — a breast is never drawn out.)
                continue;
            }
            ask.depth = -touch.distance;
            if (deep) {
                // A DEEP TOUCH. The skin's normal says which of the breast's sides is NEAREST, and
                // deep in a body that is no guide: a forearm come up into a full breast from below
                // has the breast's front nearer than its underside, and answered along the normal
                // the breast is pressed flat into the ribs under an arm it should be lying on. It
                // is answered along THE ONE WAY — how far the skin must travel that way before it
                // is off the probe (walked through the field). (Where no way was settled — nothing
                // of the breast's body is touched, or POSESTUDIO_BREAST_CONTACT_EACH_FOR_ITSELF —
                // each deep touch searches for itself: the skin's own way first, and another of
                // the ways the mass may go only where that one is dear.)
                float     bestCost = 1.0e9f, bestTravel = ask.depth;
                glm::vec3 bestWay = ask.way;
                const auto consider = [&](const glm::vec3& way, float worth) {
                    const float room = giveAlong(way, sideHere, upHere, downHere, inHere) * kLimitSlack;
                    if (room < 1.0e-5f) {
                        return;
                    }
                    const float travel = offAfter(f, touch, way, room);
                    const float cost = wayCost(travel, room);
                    if (cost < bestCost * worth) {
                        bestCost = cost;
                        bestTravel = travel;
                        bestWay = way;
                    }
                };
                if (wayKnown) {
                    consider(one, 1.0f);
                } else {
                    bool ownWay = false;
                    if (ask.way.z <= kBehindTheSkin) {
                        const glm::vec3 easiest = answerWay(ask.way, sideHere, upHere, downHere, inHere);
                        const float     length = glm::length(easiest);
                        if (length > 1.0e-12f) {
                            consider(easiest / length, 1.0f);
                            ownWay = true;
                        }
                    }
                    if (!ownWay || bestCost > kDeepOwnWayEnough) {
                        const glm::vec3 others[9] = {glm::vec3(0.0f, 1.0f, 0.0f),  glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f),
                                                     glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f), glm::normalize(glm::vec3(0.0f, upHere, -inHere)),
                                                     glm::normalize(glm::vec3(0.0f, -downHere, -inHere)), glm::normalize(glm::vec3(sideHere, 0.0f, -inHere)),
                                                     glm::normalize(glm::vec3(-sideHere, 0.0f, -inHere))};
                        for (const glm::vec3& way : others) {
                            consider(way, ownWay ? kDeepBetter : 1.0f);
                        }
                    }
                }
                if (bestCost > 1.0e8f) {
                    continue; // (no way the mass may go at all)
                }
                ask.way = bestWay;
                ask.depth = bestTravel;
                ask.direct = true;
            }
            float sculpted = touch.distance; // how far the limb's skin stands from the breast AS SCULPTED
            // ... and `need`: how far it stands IN the breast's skin where no limb has moved it —
            // the reading's depth, taken back by what the skin there has gone since along the way.
            const float raw = ask.depth;
            if (rigid && !b.share.empty()) {
                // A BONE-CARRIED breast's skin: by its weight for the hang, by its share of a
                // limb's push for the rest (breastMoveShareAt; sideways by `across` of that) —
                // which is also what it takes of whatever the mass does next.
                const float weight = breastSkinShareAt(b, bindPoint);
                ask.weight = breastMoveShareAt(b, bindPoint, squashShare);
                if (ask.weight < kLeastEdgeShare) {
                    continue;
                }
                const float gone = weight * glm::dot(ask.way, hung) + ask.weight * glm::dot(ask.way, across * carried); // (how far the skin there has gone along the way, chest frame)
                if (ownField) {
                    sculpted += glm::dot(touch.outward, shift);
                    ask.depth += glm::dot(ask.way, hung + carried) - gone; // (the field was read as if all of it had gone all the way)
                    ask.need = raw + glm::dot(ask.way, hung + carried) - weight * glm::dot(ask.way, freeShown);
                } else {
                    ask.depth -= gone; // (the trunk's skin in the edge: read as built)
                    ask.need = raw - weight * glm::dot(ask.way, freeShown);
                }
            } else if (ownField && rigid) {
                sculpted += glm::dot(touch.outward, shift);
                ask.need = raw + glm::dot(ask.way, x - shape.shift - freeShown);
            } else {
                ask.weight = breastSkinWeightAt(b, readBone, bindPoint);
                if (ask.weight < kLeastFieldWeight) {
                    continue;
                }
                ask.depth += ask.weight * glm::dot(touch.outward, shift); // (the skin there has gone that far already; both in the pose's space)
                ask.need = raw - ask.weight * glm::dot(ask.way, freeShown);
            }
            ask.guard = sculpted > 0.0f;
            const bool finger = isFinger(touch.probeBone);
            ask.finger = finger;
            if (finger && ask.guard) {
                continue; // (FINGERS GIVE: a breast moved onto a finger takes it in)
            }
            // AGAINST THE ONE WAY: a limb that stands in the breast as sculpted and whose own way
            // out is the opposite of the way the breast is going is on its FAR side — the top of a
            // wrist that lies under it, the rib skin in the fold below it (which is the trunk's, and
            // was asking a lifted breast back down). It takes no part in the move. Where it is the
            // breast's body it still counts as a limb standing in it, if the move leaves it there;
            // the patch's edge is the trunk's own skin and the posing's to keep a limb out of. (A
            // limb that stood OUTSIDE the sculpted breast is a guard and always has its say.)
            if (wayKnown && !ask.guard && !ask.direct && glm::dot(ask.way, one) < kOpposedWay) {
                if ((rigid && !ownField) || ask.weight < kVoteShare || finger) {
                    continue;
                }
                ask.opposed = true;
            }
            // (Of the breast's motion along the touch's own way: what its say goes by, below. A
            // touch on the skin at the breast's base has as little to say as the skin there has
            // to give: breastFirmness.)
            // A GUARD's say goes by how far the skin stands OUT of the chest wall, every way: the
            // skin of the fold under a full breast is the wall's — it is drawn a little way up with
            // a lifted breast, and a wrist lying in that fold then "stood in its way" and took the
            // whole lift back (the fullest bust of the sweep: a wrist left 20 mm in a breast that
            // had 49 mm of room upward).
            const glm::vec3 firm = ask.guard && !kGuardsByUnderside ? glm::vec3(breastAcross(b, bindPoint).x) : breastFirmness(b, bindPoint);
            const float share = ask.weight * (rigid && !b.share.empty() ? glm::dot(ask.way * ask.way, glm::mix(glm::vec3(1.0f), firm, squashShare)) : 1.0f);
            if (squashes) {
                // ... and the skin there has gone where the breast's change of shape takes it: in
                // toward the chest under a limb that flattens it, out where it swells beside one.
                const glm::vec3 lever = breastSquashLever(b, bindPoint);
                const glm::vec3 swell = shape.any ? breastSquashMove(shape.strain, lever) : glm::vec3(0.0f);
                ask.depth -= ask.weight * glm::dot(ask.way, across * swell);
                // HOW MUCH OF A MOVE OF THE MASS REACHES THIS SKIN. As one piece: all of it (or the
                // field's weight). Squashed, the skin at the pole of a push still goes all the way,
                // the skin half way round it half as far, and skin beside it swells the other way —
                // read off a short step of the mass the way this touch would send it.
                const glm::vec3 easiest = ask.direct ? ask.way / across : answerWay(ask.way, side, up, down, in) * across;
                const float     easiestLength = glm::length(easiest);
                if (easiestLength > 1.0e-12f) {
                    const glm::vec3    step = easiest * (kShareProbeStep / easiestLength);
                    const float        asOnePiece = glm::dot(ask.way, across * step);
                    const BreastSquash stepped = breastSquashOf(b, x + step, freeShown, 1.0f);
                    const glm::vec3    went = step - (stepped.shift - shape.shift) + breastSquashMove(stepped.strain, lever) - swell;
                    if (asOnePiece > 1.0e-6f) {
                        ask.weight *= glm::clamp(glm::dot(ask.way, across * went) / asOnePiece, kShareLeast, kShareMost);
                    }
                }
            }
            if (!kBreastNoSquash) {
                // (kFullSayShare: the edge's skin has little to say — as a press, and as a guard:
                // skin that goes a twelfth of the way with the mass is entered by a millimetre and
                // a half when the breast is lifted twenty, and asked for in full that guard took
                // ten millimetres of the lift back.)
                ask.say = glm::smoothstep(rigid ? kLeastEdgeShare : kLeastFieldWeight, kFullSayShare, share);
                if (ask.depth > 0.0f && (!ask.guard || kGuardsInFull)) {
                    ask.depth *= ask.say; // (a guard's is taken in the sweep, off what the move has entered it by)
                }
            }
            // (What it counts for as a limb standing in the breast: a guard's by its say — the
            // wall's skin under a lifted breast is not the breast.)
            const float counted = ask.guard && !kGuardsInFull ? ask.depth * ask.say : ask.depth;
            if (counted <= kContactSkin) {
                if (ask.guard) {
                    asks.push_back(ask); // (room left: it speaks once the move reaches it)
                }
                continue;
            }
            if (finger) {
                // (A finger: it nudges, and is not counted as left standing — kFingerAsks.)
                ask.depth = std::min(ask.depth, kFingerAsks);
                ++pressing;
                asks.push_back(ask);
                continue;
            }
            if (kContactTrace && counted > deepest) {
                tlDeepestBone = touch.probeBone;
                tlDeepestWeight = ask.weight;
                tlDeepestWay = ask.way;
                tlDeepestAsBuilt = -sculpted;
            }
            deepest = std::max(deepest, counted);
            ++pressing;
            asks.push_back(ask);
        }
    };
    // (A boneless breast: everything below is in what the skin SHOWS of the mass's displacement —
    // the touches are of the skin — and the answer is taken back to the mass at the end.)
    const auto shownOf = [&](glm::vec3 d) {
        if (!rigid) {
            d.x = breastFieldShown(b, 0, d.x);
            d.y = breastFieldShown(b, 1, d.y);
        }
        return d;
    };
    const glm::vec3 restPose = freeShown; // (the limits are the PUSH's: about where the mass stands freely)
    const glm::vec3 shownStart = shownOf(disp);
    const auto      withinLimits = [&](glm::vec3 x) {
        // Across the chest: no further from its FREE place than the mass may be pushed that way.
        glm::vec2       e(x.x - restPose.x, x.y - restPose.y);
        const float     ly = (e.y >= 0.0f ? up : down) * kLimitSlack, lx = side * kLimitSlack;
        const float     q = std::sqrt((e.x * e.x) / (lx * lx) + (e.y * e.y) / (ly * ly));
        if (q > 1.0f) {
            e /= q;
        }
        x.x = restPose.x + e.x;
        x.y = restPose.y + e.y;
        // Into the chest: no further than the press-in goes (and never drawn OUT by a touch).
        x.z = glm::clamp(x.z, std::min(shownStart.z, -in * kLimitSlack), std::max(shownStart.z, restPose.z));
        return x;
    };
    glm::vec3 x = shownStart;
    float     deepest = 0.0f;
    int       touching = 0, pressing = 0;
    for (int round = 0; round < kRounds; ++round) {
        read(x, deepest, pressing);
        touching = std::max(touching, pressing);
        if (pressing == 0) {
            break;
        }
        // The move that answers every touch at the least cost of the mass's room: each in turn asks
        // for what is still missing of its depth along its own way, and is given it along the way
        // the mass goes most freely (a few sweeps: the touches of one limb ask much the same).
        // DO NO HARM: a breast moved out of one limb's way is never moved INTO another — a forearm
        // lifting it from below under a hand that lies on top of it. The limbs that stand in the
        // breast as sculpted ask first, the ones that stand outside it (the guards) last in every
        // sweep: what the guards refuse is left to the first kind as a limb still standing in the
        // breast (the report's `residual`), which is where it stood before there was any contact.
        glm::vec3 move(0.0f);
        glm::vec3 byPresses(0.0f), byGuards(0.0f); // (the trace's: what each kind added up to)
        for (int sweep = 0; sweep < kSweeps; ++sweep) {
            const float relaxed = kSweepsInFull ? 1.0f : 1.0f - static_cast<float>(sweep) / static_cast<float>(std::max(kSweeps, 1)); // (kSweepsInFull, above)
            for (const bool guards : {false, true}) {
                for (Ask& ask : asks) {
                    if (ask.guard != guards) {
                        continue;
                    }
                    if (ask.opposed || (kNoGuards && ask.guard && ask.depth <= 0.0f)) {
                        continue;
                    }
                    // (The skin there takes `weight` of the mass's move, and `across` of that
                    // again axis by axis: the move asked for is the one that costs the least of
                    // the mass's room and still takes the SKIN the missing way.)
                    const glm::vec3& across = ask.across;
                    // (A GUARD on skin that faces partly INTO the chest — the top of a breast where
                    // it joins the chest wall — is not entered by a press into the chest: for it
                    // only what the mass does ACROSS the chest counts.)
                    glm::vec3 itsWay = ask.way;
                    if (ask.guard && itsWay.z > 0.0f && !kOutwardAnswers) {
                        itsWay.z = 0.0f;
                    }
                    float           missing = ask.depth - ask.weight * glm::dot(itsWay, across * move);
                    if (missing <= 0.0f) {
                        continue;
                    }
                    if (ask.guard && !kGuardsInFull) {
                        missing *= ask.say; // (what the move has entered it by, as far as the skin there has a say)
                    }
                    glm::vec3 easiest = ask.direct ? ask.way / across : answerWay(ask.way, side, up, down, in) * across;
                    // (NOTHING IS ANSWERED BY A MOVE OUT OF THE CHEST: a breast is never drawn out
                    // (the limits below), and what has pressed it in lets it back by no longer
                    // asking. A hand lying on top of a breast, which objects to the breast being
                    // lifted into it, was "answered" mostly outward — where the mass's room was
                    // taken for the sideways one — and that took back the whole press into the
                    // chest of the palm in front: a breast under a hand laid flat on it did not
                    // flatten.)
                    if (easiest.z > 0.0f && !kOutwardAnswers) {
                        easiest.z = 0.0f;
                    }
                    const float     along = glm::dot(itsWay, across * easiest);
                    if (along > 1.0e-12f) {
                        float much = relaxed * missing / (ask.weight * along);
                        if (!kPushUncapped && (!ask.guard || ask.depth > 0.0f)) {
                            // A LIMB NEVER MOVES A BREAST FURTHER THAN IT HAS GONE INTO IT
                            // (kPushGain): of the mass's push along this touch's way — in all,
                            // from its free place — no more than the touch's `need` there, by its
                            // say; a finger's no more than its nudge.
                            const float most = std::min(kPushGain * ask.say * ask.need, ask.finger ? kFingerAsks : 1.0e9f);
                            const float gain = glm::dot(itsWay, easiest); // (of the push along the way, per unit of the move)
                            if (gain > 1.0e-12f) {
                                much = std::min(much, (most - glm::dot(itsWay, x + move - freeShown)) / gain);
                            }
                            if (much <= 0.0f) {
                                continue;
                            }
                        }
                        const glm::vec3 added = easiest * much;
                        move += added;
                        ask.added += added;
                        (ask.guard && ask.depth <= 0.0f ? byGuards : byPresses) += added;
                    }
                }
            }
        }
        if (kContactTraceAsks) {
            const glm::vec3 asked = x + move, given = withinLimits(asked);
            std::fprintf(stderr, "[breast-contact]     round %d: %d pressing of %zu listed, deepest %.1f mm; asked %+.1f %+.1f %+.1f, given %+.1f %+.1f %+.1f mm (the presses added %+.1f %+.1f %+.1f, the guards %+.1f %+.1f %+.1f)%s", round, pressing, asks.size(),
                         deepest * 1000.0f, asked.x * 1000.0f, asked.y * 1000.0f, asked.z * 1000.0f, given.x * 1000.0f, given.y * 1000.0f, given.z * 1000.0f,
                         byPresses.x * 1000.0f, byPresses.y * 1000.0f, byPresses.z * 1000.0f, byGuards.x * 1000.0f, byGuards.y * 1000.0f, byGuards.z * 1000.0f, kTraceLineEnd);
            for (const Ask& ask : asks) {
                if (glm::length(ask.added) > 0.004f) {
                    std::fprintf(stderr, "[breast-contact]       %s %s added %+.1f %+.1f %+.1f: %.1f mm along %+.2f %+.2f %+.2f, weight %.2f, say %.2f%s%s", ask.guard ? (ask.depth <= 0.0f ? "guard" : "outside-as-sculpted") : "press",
                                 ask.bone >= 0 ? m_boneNames[static_cast<std::size_t>(ask.bone)].c_str() : "?", ask.added.x * 1000.0f, ask.added.y * 1000.0f, ask.added.z * 1000.0f,
                                 ask.depth * 1000.0f, ask.way.x, ask.way.y, ask.way.z, ask.weight, ask.say, ask.direct ? ", searched" : "", kTraceLineEnd);
                }
            }
        }
        x = withinLimits(x + move);
    }
    if (touching == 0) {
        return disp; // (nothing on it: the mass as it was, to the bit)
    }
    read(x, deepest, pressing); // (what is left: the limits', or two limbs asking opposite ways)
    if (kContactTraceAsks && deepest > 0.003f) {
        for (const Ask& ask : asks) {
            if (ask.depth > 0.003f || (ask.guard && ask.depth > -0.002f)) {
                std::fprintf(stderr, "[breast-contact]     %s %s: %.1f mm along %+.2f %+.2f %+.2f, the skin goes %.2f (x %.2f %.2f %.2f) of the mass%s%s", ask.guard ? "guard" : "still in",
                             ask.bone >= 0 ? m_boneNames[static_cast<std::size_t>(ask.bone)].c_str() : "?", ask.depth * 1000.0f, ask.way.x, ask.way.y, ask.way.z, ask.weight,
                             ask.across.x, ask.across.y, ask.across.z, ask.direct ? ", searched" : "", kTraceLineEnd);
            }
        }
    }
    if (kContactTrace && deepest > 0.003f && tlDeepestBone >= 0) {
        std::fprintf(stderr, "[breast-contact]   left inside: %s's skin, %.1f mm (%.1f mm in the breast as sculpted; the skin there goes %.2f of the mass; its way %+.2f %+.2f %+.2f; give side %.1f up %.1f down %.1f in %.1f mm)\n",
                     m_boneNames[static_cast<std::size_t>(tlDeepestBone)].c_str(), deepest * 1000.0f, tlDeepestAsBuilt * 1000.0f, tlDeepestWeight,
                     tlDeepestWay.x, tlDeepestWay.y, tlDeepestWay.z, side * 1000.0f, up * 1000.0f, down * 1000.0f, in * 1000.0f);
    }
    if (way != nullptr && wayKnown) {
        *way = one;
    }
    if (residual != nullptr) {
        *residual = deepest;
    }
    if (touches != nullptr) {
        *touches = touching;
    }
    if (!rigid) {
        x.x = breastFieldUnshown(b, 0, x.x);
        x.y = breastFieldUnshown(b, 1, x.y);
    }
    return x;
}

glm::vec3 Armature::breastPushTarget(const Breast& b, const glm::vec3& free, const glm::vec3& pushed, int backSteps, glm::vec3& way, float& residual, int& touches) const {
    // WHERE THE PUSH SHOULD BE for the pose as it stands, given where it is (@p pushed, on top of
    // the mass's FREE place): out of the way of whatever presses on the breast where it stands —
    // from there, so that it stays on the side of the limb it is on — and BACK toward its free
    // place wherever nothing holds it.
    glm::vec3 kept = way;
    float     left = 0.0f;
    int       met = 0;
    glm::vec3 x = breastContactProject(b, free, free + pushed, &left, &met, &kept);
    int       most = met;
    float     away = glm::length(x - free);
    // MAY IT COME BACK? It is let back toward its free place a little at a time (kSettleBack: less
    // than a finger is thick, so that it comes to lie on a limb from the side it was on and is
    // never carried through one) and put out of the limbs' way from there — and that is taken only
    // where it ends NEARER its free place. So a breast against a limb stays against it, one whose
    // limb gives way follows it back, and nothing a reading does carries it further out for want
    // of a touch: read only where it stood, a breast a reading had put a hair too far out was
    // "touched by nothing" and came back on its spring into the limb, to be thrown out again — the
    // twitch — and one that an arm had thrown across the chest stayed there for as long as any
    // skin at all still grazed it.
    for (int step = 0; step < backSteps && away > 1.0e-6f; ++step) {
        glm::vec3       stepWay = kept;
        float           stepLeft = 0.0f;
        int             stepMet = 0;
        const glm::vec3 from = away > kSettleBack ? x + (free - x) * (kSettleBack / away) : free;
        const glm::vec3 next = breastContactProject(b, free, from, &stepLeft, &stepMet, &stepWay);
        const float     nextAway = glm::length(next - free);
        most = std::max(most, stepMet);
        if (nextAway > away - kSettleStill || glm::length(next - from) > kSettleBack) {
            // (No nearer: it lies against what holds it. Or the step back put it INTO something
            // that sent it somewhere else altogether — nearer its free place, as it happens, but
            // on another side of the limb: taken, that was a jump of half the breast's width
            // between two ticks, and back again a few ticks on.)
            break;
        }
        x = next;
        away = nextAway;
        left = stepLeft;
        met = stepMet;
        kept = stepWay;
    }
    if (most == 0 && away > 1.0e-6f) {
        // Nothing on it where it stands nor a step back from there. With nothing in the way of
        // its free place either it is on its way HOME — all the way, at the follower's own pace.
        glm::vec3 homeWay(0.0f);
        float     homeLeft = 0.0f;
        int       homeMet = 0;
        breastContactProject(b, free, free, &homeLeft, &homeMet, &homeWay);
        if (homeMet == 0) {
            x = free;
            left = 0.0f;
            kept = glm::vec3(0.0f);
        }
        most = homeMet;
    }
    if (met > 0 && left > kSlipDeeper) {
        // IT SLIPS OFF — the reading from its free place stands — where staying on its side would
        // leave the limb this much deeper in it (the limb has gone further than the breast can
        // follow). The follower makes a move of that too.
        glm::vec3       freshWay(0.0f);
        float           freshLeft = 0.0f;
        int             freshMet = 0;
        const glm::vec3 fresh = breastContactProject(b, free, free, &freshLeft, &freshMet, &freshWay);
        if (freshLeft + kSlipDeeper < left && freshLeft < kSlipShare * left) {
            x = fresh;
            left = freshLeft;
            kept = freshWay;
            most = std::max(most, freshMet);
        }
    }
    way = kept;
    residual = left;
    touches = most;
    return x - free;
}

void Armature::holdBreastPush(Breast& b, const glm::vec3& target, bool home) {
    // THE TARGET IS HELD WITH SLACK (kBreastHeldBall): it steps only as far as the reading has
    // left the slack behind, so a reading that hunts by a hair leads the push nowhere; a step that
    // goes back on the one before is a hunt between two places, and the slack widens to hold both
    // (kBreastHuntBall at most) until the reading really goes somewhere.
    if (home) {
        b.contactTarget = glm::vec3(0.0f); // (nothing on it: all the way home, no slack left standing)
        b.contactBall = 0.0f;
        b.contactWent = glm::vec3(0.0f);
        return;
    }
    const glm::vec3 off = target - b.contactTarget;
    const float     apart = glm::length(off);
    float           slack = std::max(b.contactBall, kBreastHeldBall);
    if (apart <= slack) {
        return;
    }
    glm::vec3 step = off * (1.0f - slack / apart);
    if (glm::dot(step, b.contactWent) < 0.0f) {
        slack = std::min(kBreastHuntBall, std::max(slack, 1.05f * apart));
        b.contactBall = slack;
        if (apart <= slack) {
            return;
        }
        step = off * (1.0f - slack / apart);
    } else if (b.contactBall > 0.0f) {
        b.contactBall = 0.0f; // (going somewhere: the plain slack again)
        step = off * (1.0f - kBreastHeldBall / apart);
    }
    b.contactTarget += step;
    b.contactWent = step;
}

void Armature::refreshBreastContacts() {
    if (m_breasts.empty()) {
        return;
    }
    const bool on = !kNoBreastContact && softbody::breastMotion() && m_breastsReady && m_ikRig && m_ikRig->skin() != nullptr;
    for (Breast& b : m_breasts) {
        b.contactRedraw = false;
        if (!on) {
            b.contact = b.contactVel = b.contactTarget = b.contactWent = glm::vec3(0.0f);
            b.contactPush = b.contactResidual = b.contactBall = 0.0f;
            b.contactTouches = 0;
            b.contactSettled = true;
            b.squashHeld = 0.0f;
            updateBreastSquash(b);
            continue;
        }
        if (m_breastDynamic) {
            continue; // (while a tick sequence runs the push is the tick's to lead: tickBreasts)
        }
        // BETWEEN TICKS (a dial, a pose step, the frame after a drag ends) there is no time to
        // follow in: the push goes where its target is held — from where the last reading, or the
        // tick sequence that has just ended, left it (THE PUSH FOLLOWS: the same reading, the same
        // slack, so nothing moves where a drag ends) — and the reading is taken twice where the
        // breast squashes (each takes the touches' shares of a move as they stand at the place it
        // starts from; a tick sequence has the next tick for that).
        const glm::vec3 rest = breastRestDisplacement(b);
        const float     before = b.contactPush;
        const bool      shown = b.contact != glm::vec3(0.0f); // (what the skin was last written with)
        const glm::vec3 from = kStaticFromScratch ? glm::vec3(0.0f) : b.contact;
        glm::vec3       way = kStaticFromScratch ? glm::vec3(0.0f) : b.contactWay;
        glm::vec3       target = breastPushTarget(b, rest, from, kSettleSteps, way, b.contactResidual, b.contactTouches);
        if (b.contactTouches > 0 && !kBreastNoSquash && b.squashRadii.x > 0.0f && softbody::breastSquish() > 0.0f) {
            int again = 0;
            target = breastPushTarget(b, rest, target, kSettleSteps, way, b.contactResidual, again);
            b.contactTouches = std::max(b.contactTouches, again);
        }
        b.contactTarget = from;
        holdBreastPush(b, target, b.contactTouches == 0 && target == glm::vec3(0.0f));
        b.contact = b.contactTarget;
        b.contactVel = glm::vec3(0.0f);
        b.contactSettled = true;
        b.contactWay = b.contactTouches > 0 ? way : glm::vec3(0.0f);
        b.contactPush = glm::length(breastShownOf(b, rest + b.contact) - breastShownOf(b, rest));
        b.squashHeld = b.contact != glm::vec3(0.0f) ? 1.0f : 0.0f;
        updateBreastSquash(b);
        b.contactRedraw = shown || b.contact != glm::vec3(0.0f);
        if (kContactTrace && std::abs(b.contactPush - before) > 1.0e-4f) {
            float side = 0.0f, up = 0.0f, down = 0.0f, in = 0.0f;
            breastGiveRadii(b, side, up, down, in);
            std::fprintf(stderr, "[breast-contact] %s at rest: pushed %.1f mm (%+.1f %+.1f %+.1f), %d touches, %.1f mm still inside; rest %+.1f %+.1f %+.1f; give side %.1f up %.1f down %.1f in %.1f mm; squashed %.0f %%\n",
                         b.side > 0.0f ? "L" : "R", b.contactPush * 1000.0f, b.contact.x * 1000.0f, b.contact.y * 1000.0f, b.contact.z * 1000.0f, b.contactTouches,
                         b.contactResidual * 1000.0f, rest.x * 1000.0f, rest.y * 1000.0f, rest.z * 1000.0f, side * 1000.0f, up * 1000.0f, down * 1000.0f,
                         in * 1000.0f, breastSquashPct(b.side > 0.0f ? 0 : 1));
        }
    }
}

void Armature::forgetBreastContacts() {
    // A pose from elsewhere (a pose file, undo, a reset, a mirror): where the breasts were left
    // says nothing about it — the next reading is from the pose's rest.
    for (Breast& b : m_breasts) {
        b.contact = b.contactVel = b.contactTarget = b.contactWent = glm::vec3(0.0f);
        b.contactWay = glm::vec3(0.0f);
        b.contactBall = 0.0f;
        b.contactSettled = true;
    }
}

float Armature::breastContactPushMm(int side) const {
    const Breast* b = breastOfSide(side);
    return b != nullptr ? 1000.0f * b->contactPush : 0.0f;
}

float Armature::breastContactResidualMm(int side) const {
    const Breast* b = breastOfSide(side);
    return b != nullptr ? 1000.0f * b->contactResidual : 0.0f;
}

int Armature::breastContactTouches(int side) const {
    const Breast* b = breastOfSide(side);
    return b != nullptr ? b->contactTouches : 0;
}

float Armature::breastFullnessOf(int side) const {
    const Breast* b = breastOfSide(side);
    return b != nullptr ? b->size : 0.0f;
}

bool Armature::breastApexPosed(int side, glm::vec3& apex) const {
    const Breast* b = breastOfSide(side);
    if (b == nullptr || b->parent < 0 || static_cast<std::size_t>(b->parent) >= m_poseGlobal.size()) {
        return false;
    }
    // (Every bind is translation-only: the chest's pose applied to the apex's place in the chest's bind frame.)
    const std::size_t chest = static_cast<std::size_t>(b->parent);
    apex = glm::vec3(m_poseGlobal[chest] * glm::vec4(b->apexBind - m_ikBindPos[chest], 1.0f));
    return true;
}

float Armature::breastGiveUpOf(int side) const {
    const Breast* b = breastOfSide(side);
    if (b == nullptr || !softbody::breastMotion()) {
        return 0.0f;
    }
    float sideways = 0.0f, up = 0.0f, down = 0.0f, in = 0.0f;
    breastGiveRadii(*b, sideways, up, down, in);
    return up;
}

} // namespace pose
