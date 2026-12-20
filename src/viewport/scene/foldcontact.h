// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file foldcontact.h
 * @brief FOLD CONTACT — where a limb folds onto itself (the calf against the back of the thigh, the
 *        forearm against the upper arm) the two skins PRESS: each flattens against the other along
 *        one contact surface and its flesh comes out at the sides. This file is the geometry of one
 *        fold in one pose: given the skin of the two segments as posed, it returns how far each
 *        point of it has to move. Qt-free and Vulkan-free (std + GLM).
 *
 * Skinning alone carries each segment's skin rigidly with its bones, so past the angle at which
 * the two meet they simply pass through each other. Nothing in a rig says where flesh is — the
 * answer is read off the mesh:
 *
 *   THE FRAME (makeFrame). The joint, the hinge axis, and the plane that BISECTS the fold: the
 *   upper segment's bone stands half the fold's opening over that plane and the lower one's half
 *   under it. Coordinates are (u along the fold, away from the joint; v across, along the hinge;
 *   z off the plane, + toward the upper segment).
 *
 *   TWO HEIGHT FIELDS over (u, v): the upper segment's skin where it faces the lower one — its
 *   lowest surface — and the lower segment's where it faces the upper — its highest. Where the
 *   second stands over the first the two segments are inside each other, by that much.
 *
 *   THE CONTACT SURFACE lies between them at EQUAL STRAIN: each side gives in proportion to the
 *   flesh it has between its skin and its bone there, so a thick thigh gives more centimetres
 *   than a calf and neither is ever pressed past its own bone.
 *
 *   THE PRESS is a smooth warp of each segment, not a projection of its vertices, and it is
 *   CONFINED TO THE CONTACT: skin well inside it goes to the surface (less a hair's gap), the
 *   press comes in over a RIM inside the contact's edge, and at the edge itself — and everywhere
 *   beyond it — nothing moves. So the line along which the two skins meet, which is all of the
 *   contact that is seen from outside, stays the tight crease it was: inside the rim the skins
 *   still stand a little in each other, where nobody sees it. (Until 2026-12-01 the pressed skin
 *   came back to the unpressed BESIDE the contact at a bounded slope — a drape. It opened a groove
 *   along the crease that ended in a notch where the points' weights fade toward the joint: the
 *   user's first look, "weird pinching … too much squishing … it is ok if some intersecting is
 *   occurring as long as it looks right from the side".) The press fades across the segment's
 *   thickness, nothing at its far side.
 *
 *   THE SPREAD: what a slice of the segment loses under the press comes out at its two sides,
 *   strongest beside the contact — flesh keeps its volume.
 *
 *   THE LIP: and it comes out BESIDE THE CONTACT'S EDGE, all round it — each skin swells along
 *   its own normal there: nothing at the edge itself, most a centimetre and a half from it, and
 *   a long gentle way back to the limb's own shape over the rest of its reach. It is what makes
 *   the two read as PRESSED: the line they meet along becomes a cleft between two rounded lips,
 *   where without it one skin runs flat into the other and the eye reads a limb passing through
 *   a limb (the user's second look: "it is looking a bit like it is intersecting"; the press
 *   itself is hidden — the overlap is by definition where each skin is inside the other
 *   segment). Where the two skins face each other across the wedge beside the contact the lips
 *   close part of it and never more (each no further than its share of the room there); where
 *   one runs out — a calf's side under a wider thigh — the other's flesh swells down beside it.
 *   Three things keep a lip a natural shape, each from a picture that was not: it is SMOOTHED
 *   OVER THE SKIN (a lip is a few vertices wide and every factor is read per vertex: unsmoothed,
 *   a calf's outline seen from behind was notched); skin that is HIDDEN — a side wall running on
 *   inside the other segment — does not swell (it came out through the other's skin as flecks
 *   beside the crease); and the far way back is LONG (steep, it showed as a second line beside
 *   the crease on an untextured figure — a welt, not a bulge).
 *
 *   WHAT THE SWELL TRUSTS, lip and spread alike: a contact whose two facing skins are the limb's
 *   own. Toward the hip a thigh's skin becomes the buttock's, its weight falls under what the
 *   height fields take, and the contact "ends" there with the two still deep in each other —
 *   the region's edge, not a line the skins part along; nothing swells beside it (a calf's did,
 *   as a lumpy ridge where it runs into the buttock). And nothing swells by the joint itself:
 *   there is tendon there, not flesh to squeeze out, and a rig whose weights end abruptly at the
 *   joint ended the bulge in a step.
 *
 *   THE SHADING (Shading): each point that FACES the other segment is occluded by how little
 *   room is left between the two there — nothing where they touch, open from occlusionReach on:
 *   a thin contact shadow in the crease. And each point's normal is turned by the rotation its
 *   surface's own normal made between the skin as posed and the skin as SWELLED — the spread and
 *   the lips, which are what is seen, and smooth; never the press: the pressed interior is
 *   hidden, its triangles are slivers, and their turned normals were what lit the first cut's
 *   groove with bright ridges and a white patch. A lip that is not lit as a lip is not seen
 *   from the side at all (its swell is along the line of sight there).
 *
 * Being a warp of space the result is the same for two vertices at one place (a UV seam does not
 * open), for a layer of clothing over the skin, and at any tessellation.
 *
 * WHO CALLS IT: the Model at import (foldcontactfields.cpp), once per fold and sample angle, and
 * stores each answer as a delta field the GPU blends by the joint's angle; and measure(), for the
 * scripted tests' "how far are the two segments inside each other" (`foldoverlap.<bone>`).
 *
 * WHERE IT IS: foldcontact.cpp (the frame, the measure, and solve as an orchestrator over its
 * steps), foldcontactlattice.cpp (the height fields and the 2D field operations),
 * foldcontactshading.cpp (THE SHADING); foldcontact_detail.h is what the three share.
 * PoseStudioFoldContactCheck (tools/foldcontact) is its guard, on a limb made in the tool.
 */

#ifndef FOLDCONTACT_H
#define FOLDCONTACT_H

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace pose::foldcontact {

/// A fold's frame in the pose it is solved in (model space; see the file comment).
struct Frame {
    glm::vec3 origin{0.0f}; ///< The joint.
    glm::vec3 along{0.0f};  ///< u: along the fold's bisector, from the joint out between the two segments.
    glm::vec3 across{0.0f}; ///< v: the hinge axis.
    glm::vec3 normal{0.0f}; ///< z: off the bisecting plane, toward the UPPER segment.
    float     tanHalf = 0.0f; ///< The tangent of half the fold's opening: a bone stands u * tanHalf off the plane.
    float     foldDeg = 0.0f; ///< How far the joint is folded from straight (degrees).
    bool      valid = false;  ///< False for a limb that is straight (no fold: no frame).
};

/// The frame of the fold at @p joint between the segment toward @p upperJoint (the hip, the
/// shoulder) and the one toward @p lowerEnd (the ankle, the wrist), as posed.
Frame makeFrame(const glm::vec3& joint, const glm::vec3& upperJoint, const glm::vec3& lowerEnd);

/// The skin of one fold, as posed. Every pointer is borrowed for the call.
struct Input {
    const std::vector<glm::vec3>*   positions = nullptr; ///< Per point: where it stands (model space).
    const std::vector<glm::vec3>*   normals = nullptr;   ///< Per point: its outward normal as posed.
    const std::vector<signed char>* side = nullptr;      ///< Per point: +1 the upper segment's skin, -1 the lower's, 0 neither.
    /// Per point, 0..1: how much of the answer it takes (a point half the limb's and half the
    /// trunk's moves half as far). A point under kRasterWeight is not part of the height fields.
    const std::vector<float>*       weight = nullptr;
    const std::vector<uint32_t>*    triangles = nullptr; ///< Point indices, three a triangle.
    Frame                           frame;
    float                           scale = 1.0f;        ///< The figure's size against the reference (every length below is times it).
};

/// The model's numbers (metres at scale 1 unless said otherwise). The bake reads the ones that were
/// tuned by looking through environment levers (foldcontactfields.cpp: bakeParams); a member that
/// is 0 or 1 by default and seems to do nothing is a rejected variant kept behind its lever.
struct Params {
    float cell = 0.004f;        ///< The height fields' cell.
    int   mostCells = 320;      ///< ... which grows for a limb that would need more cells than this either way (the fields are not worth more).
    float latticeMargin = 0.04f; ///< The lattice reaches this far beyond the limb's skin: room for the lips' reach and the fields' blurs beside it ...
    float latticeBefore = 0.08f; ///< ... and begins no further than this before the joint (what lies further toward the front of the joint is its cap, never the fold).
    float gap = 0.0008f;        ///< The two skins rest this far apart: never one plane (no flicker), and a crease that reads as one.
    float facing = 0.15f;       ///< A triangle FACES the other segment when its normal's share along the fold's normal passes this.
    float minFlesh = 0.010f;    ///< A skin is read as at least this far from its bone.
    float maxStrain = 0.92f;    ///< The most of its flesh a side is pressed by.
    float rim = 0.012f;         ///< The press comes in over this distance INSIDE the contact's edge: nothing at the edge, whole from here ...
    float rimShare = 0.6f;      ///< ... and over no more than this share of the contact's own inradius (a narrow contact keeps a pressed middle).
    int   smoothPasses = 4;     ///< The press field is blurred this many times (3 x 3 binomial: about a cell and a half at 4).
    int   holeReach = 2;        ///< A hole of the contact up to twice this many cells wide is closed before the rim is measured (a triangle left out of the height fields is no edge of the contact).
    float pressFrom = 0.10f;    ///< Across the segment's thickness (0 its pressed side, 1 its far side) the press is whole to here ...
    float pressTo = 0.65f;      ///< ... and nothing from here: the bone, and what lies beyond it, stays.
    float lip = 1.0f;           ///< THE LIP: beside the contact's edge each skin swells along its own normal by this share of the press there (smoothed over lipWide) ...
    float lipMost = 0.010f;     ///< ... never by more than this (6 mm read as the first look's crossing line with a little shading; 18 as a ridge with a highlight of its own) ...
    float lipReach = 0.080f;    ///< ... within this distance of the edge (and no more than 1.5 of the contact's inradius) ...
    float lipPeak = 0.18f;      ///< ... nothing AT the edge, most at this share of the reach, nothing from the reach on: a quick rise into the cleft and a long, gentle way back to the limb's own shape (at 12 mm within 50, most at 15, the way back was steep enough to show as a second line beside the crease on an untextured figure — a welt, not a bulge).
    float lipWide = 0.016f;     ///< The distance the press is smoothed over for the lip's amount.
    int   rimHeightBlur = 2;    ///< The height the two skins meet at along the contact's edge, carried outward for the lips, is blurred this many times (3 x 3 binomial).
    float seenBeside = 2.0f;    ///< Only skin that is SEEN swells: skin beside the contact, in full from this many cells outside it ...
    float seenUnder = 0.002f;   ///< ... or skin on its own side of the height the two meet at: nothing from this far (m) on the other side of it ...
    float seenOver = 0.004f;    ///< ... in full from this far on its own.
    float lipTrustFrom = 0.50f; ///< No swell (lip or spread) from a contact cell where either facing skin's weight is under this (the region's skin running out is no edge of the contact) ...
    float lipTrustTo = 0.95f;   ///< ... the whole of it from here.
    float lipWedge = 0.40f;     ///< In the wedge beside the contact a lip takes at most this share of the room between the two skins (two lips: under 1, so they do not cross at the tab's Amount of 100).
    float wedgeFacingFrom = 0.05f; ///< ... a bound that comes in as the point FACES the other segment (its normal's share toward it): nothing under this ...
    float wedgeFacingTo = 0.25f;   ///< ... the whole of it from here ...
    float wedgeShare = 0.5f;       ///< ... and as the lattice cells about the point have both skins facing each other: the whole of it from this share of them.
    int   lipSmooth = 2;        ///< The lips are smoothed over the skin this many times (each point half way to the mean of its neighbours): a lip is a few vertices wide.
    float swellFrom = 0.015f;   ///< Along the fold from the joint the swell (lip and spread) begins here ...
    float swellTo = 0.060f;     ///< ... and is whole from here: by the joint there is tendon, not flesh to squeeze out, and a rig whose weights end abruptly there ended the bulge in a step.
    float shadeGain = 1.0f;     ///< The normals turn as the surface would under this many times the swell (1 = as it moved; 1.6 with smaller lips was tried and was no better than honest ones — the value stands for looking again: POSESTUDIO_FOLD_SHADE_GAIN).
    float spread = 0.50f;       ///< The share of a slice's lost cross-section that comes out at its sides (the rest goes along the limb; 0.85, then 0.70, until the user's first look: "too much squishing").
    float spreadHeight = 0.42f; ///< ... over this share of the slice's thickness on each side (the spread's effective height).
    float spreadMost = 0.22f;   ///< ... and never more than this share of the slice's half-width (0.30 until the user's first look: it is the cap that binds at a deep fold — 17 mm a side on the base figure's calf at the knee's limit — and from behind a kneel flared the thighs; 13 mm now, and the tab's Amount takes it further for whoever wants it).
    float spreadAway = 0.0f;    ///< ... and, where set, comes in over this distance from the line the two skins meet along (0 = whole right up to it. Tried at 20 and 35 mm for a rounder roll under a thigh seen from behind: on a mesh of centimetre edges the turn back toward the line is one vertex, and the calf's edge came out more angular, not less — kept for looking again: POSESTUDIO_FOLD_SPREAD_AWAY, in mm).
    float spreadFrom = 0.30f;   ///< The spread is whole from the pressed side up to this share of the thickness ...
    float spreadTo = 0.85f;     ///< ... and nothing from here.
    float sideFrom = 0.20f;     ///< Across the slice (0 its middle, 1 its edge) the spread begins here ...
    float sideTo = 0.90f;       ///< ... and is whole from here.
    float sliceSmooth = 0.012f; ///< The slices' profiles (and their spread) are smoothed along the fold over this distance each way, twice: a slice is a cell thick and the profiles are read at every vertex.
    float mostPush = 0.14f;     ///< No point moves further than this.
    float mostTurnDeg = 40.0f;  ///< No normal is turned further than this (degrees); 0 = the normals are left as posed (see THE SHADING).
    float occlusionReach = 0.012f; ///< A facing skin is occluded while the other segment's stands nearer than this; fully where they touch (0.030 until the user's first look: a dark band on both flanks).
    float occlusionMost = 0.60f;   ///< ... by this much at most (0.85 until then; 0.50 until the lips: a cleft between two rounded lips is a shade darker than a line).
    float occlusionFrom = 0.15f;   ///< Across the segment's thickness the occlusion is whole to here ...
    float occlusionTo = 0.55f;     ///< ... and nothing from here: the far side sees the sky.
};

/// How the moved skin is to be LIT (see the file comment), per point of the input.
struct Shading {
    std::vector<glm::vec3> normal;    ///< The point's normal as SWELLED (unit, model space): the input's, turned as its surface turned under the spread and the lips — never under the press.
    std::vector<float>     occlusion; ///< 0 = as open as it was .. 1: the share of the environment's light the other segment takes away.
};

/// What a solve found.
struct Report {
    float overlapDepth = 0.0f;  ///< The deepest the two segments stood inside each other (m).
    float overlapVolume = 0.0f; ///< ... and the volume they shared (m^3).
    float overlapArea = 0.0f;   ///< ... over this much of the bisecting plane (m^2).
    float mostPress = 0.0f;     ///< The furthest a point was pressed (m).
    float mostSpread = 0.0f;    ///< The furthest a point was spread sideways (m).
    float mostLip = 0.0f;       ///< The furthest a point swelled beside the contact's edge (m).
    int   moved = 0;            ///< The points that moved at all.
};

/// A point under this weight is carried along but is not part of the height fields: skin that is
/// mostly another part's (the buttock's, the shoulder's) must not define where the limb's is.
constexpr float kRasterWeight = 0.25f;

/// Solves one fold in one pose: @p displacement gets, per point of @p in, how far it moves (model
/// space; zero for a point the fold leaves alone, and all zero for a pose in which the two segments
/// do not touch). Returns false — everything zero — for an invalid frame or an empty input.
/// With @p shading, how the moved skin is to be lit (the input's normals and no occlusion where
/// nothing moved). With @p sideways the answer comes in its TWO PARTS: @p displacement gets the
/// PRESS alone (along the fold's normal) and @p sideways the SWELL — the spread along the hinge
/// and the lips beside the contact's edge — their sum is the whole move. They are kept apart by
/// the caller that scales them apart: past the amount at which the two skins touch, more press
/// only opens a gap between them, while more swell is more flesh beside the contact.
bool solve(const Input& in, const Params& params, std::vector<glm::vec3>& displacement, Report& report,
           Shading* shading = nullptr, std::vector<glm::vec3>* sideways = nullptr);

/// Only measures: how far the two segments of @p in stand inside each other (Report's three
/// overlap numbers; the rest zero).
Report measure(const Input& in, const Params& params);

} // namespace pose::foldcontact

#endif // FOLDCONTACT_H
