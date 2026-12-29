// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hair.h
 * @brief THE HAIR — a figure's hair cards (or a VRM avatar's own spring-bone chains) turned into
 *        GUIDE CHAINS that hang, swing and lie on the body, in place of the skin weights a file
 *        carried for them. Qt-free (std + GLM).
 *        This header is the system's MAP; its declarations are in hairbuild.h (what is built),
 *        hairround.h (the cards rounded for drawing) and hairsim.h (what moves), which it
 *        includes — include this one.
 *
 * WHY. A file's hair is skinned like any skin: the part on the skull to the head, the part that
 * hangs to the neck and the chest bones, by weights a tool painted. Posed, such hair is the
 * skeleton's — a bow carries a bob's hanging ends round with the chest, a turned head drives its
 * hanging locks through the shoulders. Real hair HANGS from the head: what lies on the skull goes
 * with the skull, what hangs below it falls the way gravity says and rests on what it meets.
 *
 * THE FILES (this folder, scene/hair/; namespace pose::hair):
 *   hairbuild.h         WHAT IS BUILT, the interface: the guides, where each vertex goes, and
 *                       buildGuides, which makes them once, at import.
 *   haircards.cpp       ... step 1: what reads as hair (nameIsHair), a zone's CARDS and their
 *                       centerlines (isCardZone, zoneCards).
 *   hairbuild.cpp       ... steps 2-4: buildGuides, an orchestrator over named steps — the
 *                       cranium, the cards, the locks, a guide per lock, the binding with each
 *                       node's spread.
 *   hairchains.cpp      ... step 5: a file's own CHAINS of bones (a VRM avatar's spring bones)
 *                       made into guides, a chain each, and the vertices their bones carry bound.
 *   hairropes.h/.cpp    ... step 5b: which of a fitted hairstyle's OWN chains of bones carry a
 *                       BRAID (findRopeChains: a thin tube of hair about an unbranched chain) —
 *                       handed to the builder as chains the hair hangs from, marked as ropes.
 *   hairbraids.cpp      ... steps 1b and 6: braids read from their own SHAPE (tubeRopes: round,
 *                       slender pieces, the strands of one braid and its pieces end to end made
 *                       one, a guide each), and what RIDES the hair (beads, ties, tufts,
 *                       flyaway strands).
 *   hairbuild_detail.h  ... what the builder's files share: a card, the grid of the head's skin
 *                       points, a place along a guide, the hold, the binding at a place, a node's
 *                       spread.
 *   hairround.h/.cpp    THE CARDS ROUNDED, for drawing (roundCards: step 0 below). Apart from the
 *                       builder, which reads whatever cards it is handed.
 *   hairsim.h           WHAT MOVES, the interface: the Sim, and what its caller hands it each
 *                       tick (the settings; the collision, which is the caller's).
 *   hairsim.cpp         ... the Sim's life: setup, the style hold's stiffness, sleep and waking,
 *                       a tick (step: the floor's line, the substeps, the joints, rest), rigid,
 *                       settle.
 *   hairsubstep.cpp     ... ONE SUBSTEP, stage by stage (its file comment has them in order).
 *   hairframes.cpp      ... the chain's FRAMES: each segment's rotation down the chain, rolled
 *                       so that its cards lie flat on the floor; how far a node's cards reach
 *                       below it; the hair joints.
 *   hairsim_detail.h    ... what the Sim's files share: every constant of the motion with its
 *                       reason, the small helpers.
 * Outside the folder: the Armature's side in three files over armaturehair_detail.h —
 * scene/armaturehair.cpp (the lifecycle: the guides taken in, the dials' settings, the soft-body
 * tick, the settle, a pose that arrives, the joints after the bones', and the six calls that
 * treat her own hair and what she wears AS ONE, which is all the soft body's common entry points
 * know of hair), scene/armaturehaircollide.cpp (the collision against the figure's own
 * skin and the floor) and scene/armaturehairtrace.cpp (the traces, the scripted tests' measures);
 * scene/modelhair.{h,cpp} (the Model's: which zones are hair, the cards rounded and the build at
 * import, a zone's vertices bound to the hair); viewport/vulkanwindow_hair.cpp (fitting a hair
 * preset onto a figure, taking it off, undo); tools/hair/check_hair.cpp with check_braids.cpp
 * (the check: PoseStudioHairCheck, CTest hair-check).
 *
 * THE BUILD AND THE MOTION ARE COMPARED BYTE FOR BYTE between builds (PoseStudioHairCheck
 * --digest hashes the builder's output and every scenario's nodes, tick by tick): when a step is
 * moved or split, its arithmetic stays in its order.
 *
 * WHAT IS DRAWN (roundCards, once, at import, before the build):
 *   0. THE CARDS, ROUNDED. A hairstyle's curls are modelled as a few straight pieces, and drawn so
 *      a curl is a row of steps on every strand of its sheet. Each card that is a regular grid in
 *      the texture is cut finer ALONG ITS LENGTH where it turns (by 8 degrees or more: up to
 *      eight pieces a turn), each new point on the curve through the four modelled points round
 *      it (centripetal Catmull-Rom: the modelled points do not move). Straight cards, and cards
 *      that are no grids, are left as they are. The guides are built from the rounded cards.
 *
 * WHAT IS BUILT (buildGuides, once, at import):
 *   1. CARDS. A hair zone is a set of strips (cards), each a connected piece of the mesh, its
 *      long axis the texture's v. Per card a CENTERLINE: the mean of each row of vertices that
 *      share a v, in arc-length order from the ROOT — the end nearer the head's skin by 2 cm or
 *      more, else the end the zone's cards vote for (a tool lays most of a zone's cards out the
 *      same way round). A card whose rows of equal v are no rows across it — they hold one vertex
 *      each, or the line read through them goes from edge to edge and back (a quarter of its turns
 *      reverse it: a braided bun's pieces read as 1.2 to 2.8 m of "card" in a 14 cm box) — is read
 *      by GEODESIC distance from its root end instead (geodesicCenterline).
 *   2. LOCKS. The cards are grouped by their whole shape (their places at fixed lengths along
 *      them, k-means), so that the cards of a lock lie together from root to tip — over their
 *      first 30 cm, and in hair long enough at 40 and 52 cm too: long hair parts at the
 *      shoulders, and a lock of cards from both sides of one had a guide through it. A lock's
 *      GUIDE is its cards' centerlines averaged by arc length, made to FLOW (smoothed along its
 *      length over more than a curl: the guide is the path the lock takes, its curls are its
 *      cards' to carry), a node every 2 cm or a little less, reaching as far as its cards do.
 *   3. WHAT IS HELD. A guide is held rigidly to the head from its root for as long as it lies on
 *      the CRANIUM (within 3 cm of the head's skin above the ears); below that it is free. A
 *      lock shorter than 8 cm is held whole: short hair rides the head.
 *   4. THE BINDING. Each vertex of a card follows its lock's guide where its card LIES along it
 *      — each point of the card's centerline placed at the nearest place on the guide, searched
 *      on from the point before it — the chain's segment there (a hair JOINT), blended smoothly
 *      with the segment before and the one after (quadratic B-spline weights over the three, the
 *      head standing in before the first: a strand hung on a lock that bends turns evenly along
 *      it, where a blend with one neighbour by a straight ramp broke its direction half way
 *      along every segment). (At the card's own arc length, as first built, a wavy card's length
 *      ran ahead of its lock's and a card that grows lower on the head started behind it: half the
 *      vertices of a test figure's hanging locks rode a part of the lock 5 mm to 6 cm from where
 *      they lie, and bent where the lock did not.) The cards of a lock held whole ride the head
 *      rigidly (kBindToHead).
 *   5. CHAINS. Hair a file hangs from chains of bones of its own — a VRM avatar's spring bones,
 *      each chain from the head a lock its artist placed and weighted by hand — is not read as
 *      cards: each chain's line (its joints, and the end of its last bone: the file's, else as far
 *      as that bone's own vertices reach) is a guide, held as a lock's is (3); each vertex its
 *      bones carry follows it where those bones lie along it, for the share the file gave them,
 *      and the rest of the vertex stays the head's — up to kBindSlots joints a vertex: two of its
 *      chain's, one of a second chain's (hair between two strands), the head's.
 *
 * BRAIDS, AND WHAT RIDES THE HAIR. Steps 1 to 4 are right for hair that GROWS FROM THE SCALP. A
 * braid is hair bound into one body: its lower links grow from nothing, and read as loose hair
 * each was a lock of its own whose root rides the head half a metre away (or, shorter than a
 * hand, a lock that rides the head whole) — posed, the braid came apart piece by piece and its
 * beads and ties stayed in the air. A braid is a ROPE (Guide::rope): one guide of its own, never
 * grouped with its neighbours, every vertex of it bound where it lies along that guide.
 *   5b. BONE ROPES (hairropes.h; the Model's findHairRopes). A fitted hairstyle's own unbranched
 *      chain of bones whose vertices lie in a THIN TUBE about it is a braid's: handed in as a
 *      chain (5) marked a rope. A hairstyle's other bones are posing handles on broad sheets of
 *      hair and stay what they were.
 *   1b. TUBE ROPES (hairbraids.cpp's tubeRopes, before the locks are grouped). A braid with no
 *      bones is told by its SHAPE: a connected piece whose cross-section is round and that is
 *      slender is a LINK; links wound round each other, or two copies of one tube, are one
 *      STRAND; strands that continue each other end to end (a bead between them) are joined;
 *      and what is then 15 cm long or more is a rope, rooted at its end by the head. Three rules,
 *      each from a hairstyle that broke without it: links of very different thickness are never
 *      one strand (a braid tucked under a scarf); two ends that meet ON THE SCALP are a parting,
 *      never a continuation; and a rope that lies on the head for nearly all its length, or is
 *      coiled by it (a scarf, a wrap, a braided crown), is the head's own and rides it whole.
 *   6. RIDERS. A card that FLOATS — rooted well off the head's skin, or short and off it: a tuft
 *      at a braid's end, a flyaway strand, a hair tie's cards — rides the nearest guide that
 *      hangs there within reach (a lock's, a rope's, a chain's), and a guide is carried on
 *      through a tuft that hangs from its tip. A small SOLID piece nothing has bound (a bead, a
 *      ring, a tie), off the head and by a guide that hangs, rides that guide.
 * A rope MOVES as one smooth, heavy body (hairsim_detail.h's kRopeStaticFriction): it is kept its
 * own RADIUS from her skin (a thick plait rests on her at its surface, not sunk to its middle),
 * slides where loose hair clings, and is held from folding sharply. Hair with no rope and
 * nothing that floats is built and moved exactly as before (the check's digest).
 *
 * KNOWN LIMITS OF WHAT IS BUILT AND MOVED: the locks pass through each other (nothing keeps one
 * out of another); a guide is its lock's MEAN, so a lock's cards stand 2 to 5 cm off it and are
 * kept out of the skin only as far as the guide's own margin does; the bend spring (below) reads
 * how MUCH a node is bent, not which way, so a lock pushed into bending the other way by as much
 * is at rest to it — the style spring, which reads places, is what brings it back. Of the braids:
 * ropes pass through each other and through the locks; a tube shorter than 15 cm is no rope; a
 * braid modelled as flat strips with no bones of its own is read as locks; a rope's root rides
 * the head wherever it was modelled; and a bead or a tie further than 5 cm from every guide that
 * hangs keeps the skin its file gave it.
 *
 * WHAT MOVES (Sim): the free nodes, as a chain under gravity — each node drawn toward its place
 * in the styled shape RE-HUNG (THE HANG, hairsubstep.cpp's 1a: past the part the head holds, each
 * segment keeps the direction it was modelled in against the world's down, turned with the head's
 * HEADING and not with its tilt, from where the head carries the held part — so hair on a head
 * bent back, forward or to the side falls until it hangs or the body holds it, and a figure
 * standing as imported, whose head has no tilt, holds it exactly as modelled; carried whole with
 * the head, as first built, long hair stood out from a tilted head in the air) — and a lock
 * modelled LEANING, draped over the bust or the shoulders, keeps that lean only while what it
 * leaned on is still there: HAIR FALLS STRAIGHT DOWN (Sim::support, hairsim_detail.h's
 * kLeanKeptWithin — her skin's distance, hair::Skin, at the place the lock leans at and at the
 * place it would hang at plumb, each against that distance as she was modelled, and the head's
 * tilt from upright; as those part the lock's TREND is turned to plumb, so in a lean or a bow the
 * hair hangs straight down from the head and not at the angle of a body no longer under it) —
 * by a stiffness
 * that is strong just past the held part and weak at the tips (the STYLE HOLD), the styled
 * shape's own sag taken out; inextensible (follow the
 * leader, with its velocity correction); drawn toward the bend it was modelled with at each node
 * and never folded back on itself (the bend, the fold limit); kept out of the body's skin and the
 * floor by the caller's collision — each node a MARGIN from the skin, what the skin fields read
 * at its rest place, the fields' rim included, so that no node rests where a field would push it
 * (a margin taken only where a field read the place validly left a lock at a test figure's nape
 * pushed 2 cm by a field it entered as it moved, and it never came to rest); damped, and put to
 * sleep once it has lain still. A pose that ARRIVES rather than being dragged to (a pose file,
 * Undo, a project opened) is SETTLED: the hair is run at its own damping, the Sway at most 1, until
 * every free lock sleeps (Sim::settle) — stopped sooner, it went on creeping into its hang over
 * the next seconds, up to 22 cm on a test figure on her back at Weight 200. The Soft
 * Body tab's dials scale it (Settings): the Style Hold that stiffness, the Weight gravity, the
 * Sway how far the hair is carried with the head's own motion (under 1) or how lightly it is
 * damped (over 1). Each segment's joint is then the rotation that takes
 * its rest direction to where it points now, carried from the head down the chain — no twist of
 * its own, but for the roll that lays its cards flat where it lies on the floor (hairframes.cpp).
 */

#ifndef HAIR_H
#define HAIR_H

#include "hairbuild.h" // what is built: the guides, the bindings, buildGuides
#include "hairround.h" // what is drawn: the cards cut finer where they turn, roundCards
#include "hairsim.h"   // what moves: the Sim, its settings, the collision it calls

#endif // HAIR_H
