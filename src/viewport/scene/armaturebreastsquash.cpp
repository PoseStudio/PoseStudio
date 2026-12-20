// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturebreastsquash.cpp
 * @brief THE SQUASH — a breast a limb presses on CHANGES SHAPE (2026-12-05; the user, of the
 *        limb-on-breast contact of the day before: "the effect is a little too subtle,
 *        especially for large breasts which would squish far more with collisions. Also, an arm
 *        coming up from the bottom of the breast should lift the breast upward causing it to
 *        squish and deform a bit like a bag filled with water. This should be more pronounced
 *        the larger the breasts are.").
 *
 * WHAT WAS MISSING. A limb in a breast's way moved the breast's MASS (armaturebreastcontact.cpp),
 * and the skin showed that as a move of the whole breast: one rigid patch (a pectoral bone's skin
 * transform) or one field. Two things followed. The breast kept its shape — lifted from below it
 * rode up the chest like a block — and it gave no further than its jiggle goes (30 mm by the
 * square root of its weight, 36 at most), since a whole breast slid further than that looks torn
 * off: a full bust gave hardly more than the base figure's.
 *
 * WHAT A PRESSED BREAST DOES NOW. It is COMPRESSED ALONG THE PUSH AND BULGES OUT ACROSS IT, its
 * far side staying where it is attached: lifted from below its underside rises on the arm, its
 * top stays, and it swells forward and to the sides; pressed from the front it flattens against
 * the chest and spreads. Of the mass's displacement under a limb (how far the skin AT THE CONTACT
 * is moved: unchanged, the contact's unknown) a share is taken up by that change of shape and the
 * rest is the move of the whole it always was — the share by the breast's size (squashShare: a
 * small breast mostly moves, a full one mostly squashes), and BECAUSE the far side stays, the
 * breast may give much further: by a share of its own extent along the push, times how soft its
 * size makes it (breastGiveRadii in armaturebreastcontact.cpp reads kSquashGive*): about a third
 * of its height upward (three eighths at most), a quarter down, up to half its depth into the
 * chest.
 *
 * THE BODY GOES AS ONE, AND IT IS ATTACHED. A bone-carried breast's skin weights fade over
 * centimetres round its patch — its lower pole is half the chest's — so moved by the bone alone
 * the pole followed half of a lift. Under a limb the breast's BODY takes the whole push
 * (breastBodyShare: all of it from kBreastMoveFull of skin weight) — the CARRY fields, three a
 * breast, add what the skin transform leaves of it — and SIDEWAYS it shears from its base
 * (breastAcross: by how far the skin stands out of the chest wall about the breast, a plane
 * fitted through the trunk's skin round the patch: the rib cage falls away toward the armpit).
 * Carried whole to its patch's edge, a full breast an arm pushed toward the sternum left a
 * stretched, dark sheet of skin between itself and the chest wall.
 *
 * THE SHAPE is a STRAIN — one symmetric tensor for the whole breast, E = bulge·I − (compress +
 * bulge)·d dᵀ for a push along d — about an ANCHOR on the chest wall behind the breast's middle
 * (the wall does not move: a lifted breast swells forward, never back into the ribs), applied to
 * each point's LEVER from that anchor: the point's place brought in to the breast's own body
 * (an ellipsoid about its middle: squashCentre, squashRadii — skin beyond it goes as the body's
 * surface there does, so the far side of the push stays put all the way up the chest). The bulge
 * keeps the volume (1 / sqrt(1 − compress) − 1 across, each way), so the more a breast is
 * compressed the more it swells, and a deeper breast swells further forward. One smooth field:
 * no dent, no rim, no step — "be careful not to deform in a way that causes pinching or
 * unnatural shapes" (the fold contact's lesson).
 *
 * HOW IT REACHES THE SKIN. A dual quaternion carries no scale, so the shape cannot ride the
 * pectoral's skin transform: it is TWELVE SOFT-BODY DELTA FIELDS (softBodyFieldsOf; six a breast,
 * one per component of the strain — xx yy zz xy xz yz), each a render vertex's share (its skin
 * weight on the breast's bone, or a boneless breast's field weight) times that component's move
 * of its lever, with the NORMAL's turn beside it (−share · E n: a flattened breast is lit as
 * flattened), blended by the GPU before skinning at the strain the breast is in
 * (Breast::squash, Armature::softBodyWeight). The part of the displacement that is shape and not
 * move (Breast::squashShift) is taken off the shift the skin transform or the boneless field
 * shows. The shadow, the outline, the Rendered mode and a final render get it with no code of
 * their own, as with every soft-body field.
 *
 * THE CONTACT KNOWS THE SHAPE (breastContactProject): each reading of what touches the breast
 * takes the skin where the shift AND the strain have it (to first order: the strain's move of
 * the touched point along the way out), and each touch's share of a move of the mass is what
 * really reaches the skin there — so a limb is left no deeper in a squashed breast than in one
 * that moved, and a bulge that would swell into another limb is answered like any other touch.
 *
 * ONLY A LIMB'S PUSH. The shape is read off what a limb has added to where the mass stands
 * freely (Breast::contact — the pose's rest between ticks, the jiggle's own place in a tick
 * sequence), and off nothing else: it is there with the first millimetre of a push and gone with
 * the last, and a breast that only jiggles keeps its shape, on a limb or off it (the soft-breast
 * rounds' "more solid, less like a bag of liquid" stands for motion). As first built the same day
 * it was read off the mass's whole displacement from the pose's rest once a limb had touched it,
 * eased in by a flag — so under a limb every jolt of the chest was a change of shape, and a
 * finger's touch switched the whole thing on (the user: "the breast deforms before contact is
 * made"). The push itself is led (armaturebreastcontact.cpp: THE PUSH FOLLOWS), so nothing here
 * needs easing.
 *
 * THE TAB'S SQUISH (softbody::breastSquish, 0-200 %): 0 = the breast as one piece with the give
 * it had; 100 = this; above, more give and more bulge. POSESTUDIO_BREAST_NO_SQUASH=1 is the A/B.
 * Levers, each read once: POSESTUDIO_BREAST_SQUASH_SHARE (the share at size 0),
 * POSESTUDIO_BREAST_SQUASH_BULGE (1 = the volume kept), POSESTUDIO_BREAST_SQUASH_MOST (the most
 * compression), POSESTUDIO_BREAST_BODY_FROM / _FULL (the sideways shear: shares of the apex's
 * distance out of the chest wall), POSESTUDIO_BREAST_UNDER_FROM / _FULL / _WIDE / _WIDE_GONE (where
 * the underside counts as under the breast), and the give's in armaturebreastcontact.cpp.
 * POSESTUDIO_BREAST_BODY_BY_WEIGHT=1: no shear and no firm base (the body by its skin weight alone).
 * Qt-free (std + GLM).
 */

#include "armature.h"
#include "armaturesoftbodyshared.h"

#include "softbodysettings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace pose {

namespace {

/// How much of a push a breast of no size at all would take up by changing shape, and how much
/// more per unit of fullness (the base female, 1.05: 0.81; from 1.8 on: all of it).
const float kSquashShareBase = envNonEmptyOr("POSESTUDIO_BREAST_SQUASH_SHARE", 0.55f);
constexpr float kSquashSharePerSize = 0.25f;
/// A PUSH FROM BELOW CARRIES THE BREAST: of a push whose way is up the chest (from kSquashUnderFrom
/// to kSquashUnderFull of it) only this share of the size's own is shape; the rest lifts the
/// breast as one. A hanging breast is stretched by its weight, and a limb under it takes the
/// weight off: it rises, its underside resting on the limb (the dent and the flow, breastdent.cpp,
/// lay it over the support) — where all of a full bust's push from below was compression, its
/// lower pole went up and its upper pole stayed, and the nipple turned up (the user, 2026-12-06:
/// "a large breast held up from below will lift"). A LARGE breast's rule, as every rule of a
/// breast held from below (fullness kSquashUnderSizeFrom → kSquashUnderSizeFull; the base female
/// a tenth of it): for every bust it took a forearm raised under the base figure's breasts from a
/// squash of 17 % to 6.
const float     kSquashUnder = envNonEmptyOr("POSESTUDIO_BREAST_SQUASH_UNDER", 0.35f);
constexpr float kSquashUnderFrom = 0.3f;
constexpr float kSquashUnderFull = 0.8f;
constexpr float kSquashUnderSizeFrom = kLargeBreastFrom;
constexpr float kSquashUnderSizeFull = kLargeBreastFull;
/// The most a breast is compressed along a push (of its extent there): approached softly.
const float kSquashMost = envNonEmptyOr("POSESTUDIO_BREAST_SQUASH_MOST", 0.34f);
/// The bulge across the push, as a share of what keeps the volume.
const float kSquashBulge = envNonEmptyOr("POSESTUDIO_BREAST_SQUASH_BULGE", 1.0f);
/// THE BODY, where the mesh does not say: half its width at the base female's size (m, by the
/// figure's scale and the breast's linear size), and how far its middle stands over its
/// underside (the underside is measured: the patch's lowest point under the apex).
constexpr float kBodyHalfWidth = 0.062f;
constexpr float kBodyHalfHeight = 0.058f;
constexpr float kBodyHalfHeightShare = 1.3f;
/// The profile area a fullness stands for (cm² at the figure's scale: armaturebreasts.cpp's
/// kBreastAreaFlat .. kBreastAreaFull is 0 .. 1), and the base female's.
constexpr float kAreaAtFlat = 12.0f;
constexpr float kAreaPerFullness = 27.0f;
constexpr float kAreaAtBase = 39.0f;
constexpr float kPi = 3.14159265358979f;
/// Toward the body's midline a point's lever is cut to the room it has there (less this, m) over
/// the most a breast's bulge comes to (breastSquashLever).
constexpr float kMidlineClear = 0.002f;
constexpr float kMidlineBulgeMost = 0.6f;

} // namespace

void Armature::setupBreastSquash(Breast& b, float scale, float bottom) const {
    b.squashCentre = glm::vec3(0.0f);
    b.squashRadii = glm::vec3(0.0f);
    b.squashShare = 0.0f;
    b.squashSoft = 1.0f;
    b.squashHeld = 0.0f;
    b.squashShift = glm::vec3(0.0f);
    for (float& e : b.squash) {
        e = 0.0f;
    }
    if (b.size <= 0.0f || scale <= 0.0f) {
        return;
    }
    // HOW BIG, in one number: the profile's area the fullness was read off (or stands for, where
    // it was read another way), and its square root against the base female's — the breast's
    // LINEAR size, 1.0 there, 1.16 at a fullness of 1.5, 1.27 at 1.9, 0.72 at 0.3.
    const float area = kAreaAtFlat + kAreaPerFullness * b.size; // cm² at scale 1
    const float linear = std::sqrt(area / kAreaAtBase);
    // THE BODY: its underside is where the mesh has it; its middle stands a little over the apex
    // (a breast's fullest point is below its middle); its width is its size's; its depth is the
    // profile's area over its height (a half ellipse: area = pi/4 · height · depth), and never
    // less than the nipple stands forward of the ribs under the fold — which reads 21 mm on the
    // base female, whose profile is 4 cm deep: the fold's ribs stand forward of the wall higher up.
    bottom = glm::clamp(bottom, 0.02f * scale, 0.10f * scale);
    // (Its height is by its underside or by its size, whichever is more: the patch a breast's bone
    // weighs most on is the same skin on a full bust as on the base figure, stretched — its lowest
    // row stands as far under the apex — while the breast itself hangs further.)
    const float halfHeight = glm::clamp(std::max(kBodyHalfHeightShare * bottom, kBodyHalfHeight * scale * linear), 0.045f * scale, 0.11f * scale);
    const float halfWidth = std::min(kBodyHalfWidth * scale * linear, std::max(0.03f * scale, std::abs(b.apexBind.x)));
    const float depthByArea = 2.0f * (area * 1.0e-4f * scale * scale) / (kPi * halfHeight);
    const float depth = glm::clamp(std::max(b.protrusion, depthByArea), 0.01f * scale, 0.10f * scale);
    b.squashRadii = glm::vec3(halfWidth, halfHeight, 0.5f * depth);
    b.squashCentre = glm::vec3(b.apexBind.x, b.apexBind.y + (halfHeight - bottom), b.apexBind.z - 0.5f * depth);
    b.squashShare = glm::clamp(kSquashShareBase + kSquashSharePerSize * b.size, 0.0f, 1.0f);
    // HOW SOFT TO A LIMB: by its linear size, and less than that for a small breast (firm tissue
    // over the ribs: "none for very small" is the soft body's rule).
    b.squashSoft = glm::clamp(0.35f + 0.65f * b.size, 0.35f, 1.0f) * linear;
    if (kSoftBodyTrace) {
        std::fprintf(stderr, "[breast-squash] %s: body %.0f x %.0f x %.0f mm (wide, high, deep; the nipple %.0f mm forward of the fold's ribs), its middle %.0f mm over the apex; takes %.2f of a push as shape, softness %.2f\n",
                     b.side > 0.0f ? "L" : "R", 2000.0f * halfWidth, 2000.0f * halfHeight, 1000.0f * depth, 1000.0f * b.protrusion,
                     1000.0f * (halfHeight - bottom), b.squashShare, b.squashSoft);
    }
}

Armature::BreastSquash Armature::breastSquashOf(const Breast& b, const glm::vec3& shown, const glm::vec3& restShown) const {
    BreastSquash    out;
    const glm::vec3 radii = b.squashRadii;
    const float     squish = softbody::breastSquish();
    float           share = b.squashShare * std::min(squish, 1.0f);
    // THE PUSH THAT COMPRESSES is what takes the breast BEYOND where it goes freely. Between the
    // sculpt and where the pose's gravity rests it — hanging out of a chest that leans forward,
    // fallen to the side of one that lies on its side — the mass is only carried back along the
    // way it came, and a limb that does that takes the hang out of the breast, not its shape: per
    // chest axis, the displacement less its nearest value in that span. (Read as the whole push
    // from the pose's rest, a large bust hanging 3 cm out of a chest leaned 20 degrees and
    // pushed back to the wall was "compressed" by 5 cm of its 7: a disc.)
    const glm::vec3 pushed = shown - glm::clamp(shown, glm::min(glm::vec3(0.0f), restShown), glm::max(glm::vec3(0.0f), restShown));
    const float     length = glm::length(pushed);
    if (kBreastNoSquash || radii.x <= 0.0f || share <= 0.0f || length < 1.0e-6f) {
        return out;
    }
    out.pushed = pushed;
    const glm::vec3 way = pushed / length;
    share *= glm::mix(1.0f, kSquashUnder, glm::smoothstep(kSquashUnderFrom, kSquashUnderFull, way.y) *
                                              glm::smoothstep(kSquashUnderSizeFrom, kSquashUnderSizeFull, b.size)); // (from below: carried)
    // The body's extent along the push (the ellipsoid's, through its middle) ...
    const float span = 2.0f / std::sqrt((way.x * way.x) / (radii.x * radii.x) + (way.y * way.y) / (radii.y * radii.y) + (way.z * way.z) / (radii.z * radii.z));
    // ... and how far it is compressed there: the share of the push that is shape, over that
    // extent — softly no further than kSquashMost.
    const float compress = kSquashMost * std::tanh(share * length / (span * kSquashMost));
    const float taken = compress * span; // (of `length`: what the change of shape takes up at the contact)
    // WHAT IS NOT A MOVE. The strain is about the anchor on the chest wall, and the skin at the
    // contact — the body's pole against the push — must go `length` in all: the move is the push
    // less what the strain does there. Pressed straight in, all of `taken` (the wall is the far
    // side: nothing moves but the shape); lifted or pushed sideways, half of it (the far pole
    // stays, the middle goes half way).
    out.shift = way * (taken * (0.5f - radii.z * way.z / span));
    // ACROSS THE PUSH it swells by what keeps its volume (each way), by the lever and the tab's Squish.
    const float bulge = kSquashBulge * std::max(squish, 1.0f) * (1.0f / std::sqrt(1.0f - std::min(compress, 0.9f)) - 1.0f);
    const float along = compress + bulge;
    out.strain[0] = bulge - along * way.x * way.x;
    out.strain[1] = bulge - along * way.y * way.y;
    out.strain[2] = bulge - along * way.z * way.z;
    out.strain[3] = -along * way.x * way.y;
    out.strain[4] = -along * way.x * way.z;
    out.strain[5] = -along * way.y * way.z;
    out.compress = compress;
    out.bulge = bulge;
    out.any = true;
    return out;
}

glm::vec3 Armature::breastSquashLever(const Breast& b, const glm::vec3& bindPoint, float* beyond) const {
    const glm::vec3 radii = b.squashRadii;
    if (beyond != nullptr) {
        *beyond = 1.0f;
    }
    if (radii.x <= 0.0f) {
        return glm::vec3(0.0f);
    }
    // Brought in to the body: a point outside the ellipsoid stands, for the strain, where the
    // line to it from the body's middle leaves the body.
    glm::vec3   fromMiddle = bindPoint - b.squashCentre;
    const float out = glm::length(fromMiddle / radii);
    if (out > 1.0f) {
        fromMiddle /= out;
        if (beyond != nullptr) {
            *beyond = out;
        }
    }
    // TOWARD THE OTHER BREAST the lever is no longer than the room there is: skin swells toward
    // the body's midline by the bulge times its lever, and with the whole lever a full bust's
    // inner side — a centimetre from the midline, eight from the body's middle — swelled two
    // centimetres through the other breast's. With the lever cut to the room over the most a
    // breast bulges, two breasts lifted together close the cleavage and no more.
    const float inward = -b.side * fromMiddle.x; // (+ toward the midline)
    if (inward > 0.0f) {
        const float room = std::max(0.0f, b.side * bindPoint.x - kMidlineClear);
        fromMiddle.x = -b.side * std::min(inward, room / kMidlineBulgeMost);
    }
    return fromMiddle + glm::vec3(0.0f, 0.0f, radii.z); // (from the anchor: the chest wall behind the middle)
}

glm::vec3 Armature::breastSquashMove(const float strain[6], const glm::vec3& lever) {
    return glm::vec3(strain[0] * lever.x + strain[3] * lever.y + strain[4] * lever.z, strain[3] * lever.x + strain[1] * lever.y + strain[5] * lever.z,
                     strain[4] * lever.x + strain[5] * lever.y + strain[2] * lever.z);
}

glm::vec3 Armature::breastShownOf(const Breast& b, glm::vec3 d) const {
    if (b.bone < 0) {
        d.x = breastFieldShown(b, 0, d.x);
        d.y = breastFieldShown(b, 1, d.y);
    }
    return d;
}

void Armature::updateBreastSquash(Breast& b) {
    BreastSquash shape;
    if (softbody::breastMotion() && m_breastsReady && b.squashHeld > 0.0f && b.parent >= 0 &&
        static_cast<std::size_t>(b.parent) < m_poseGlobal.size()) {
        // (Of the PUSH alone: the displacement a limb has added to where the mass stands freely —
        // its rest in the pose between ticks, the jiggle's own place in a tick sequence.)
        const glm::vec3 free = breastFreeDisplacement(b);
        shape = breastSquashOf(b, breastShownOf(b, free + b.contact), breastShownOf(b, free));
    }
    b.squashShift = shape.shift;
    for (int k = 0; k < 6; ++k) {
        b.squash[k] = shape.strain[k];
    }
    // THE CARRY (a bone-carried breast): what the limb's push MOVES the breast by — the push less
    // the part that is shape — reaches the skin through the pectoral's transform by each vertex's
    // weight on it, and the carry fields add the rest for the breast's body (softBodyFieldsOf), by
    // how far the squash has come in.
    b.squashCarry = shape.any && b.bone >= 0 ? (shape.pushed - shape.shift) * std::min(softbody::breastSquish(), 1.0f) : glm::vec3(0.0f);
}

float Armature::breastCarryField(int side, int axis) const {
    const Breast* b = breastOfSide(side);
    return b != nullptr && b->bone >= 0 && axis >= 0 && axis < 3 ? b->squashCarry[axis] : 0.0f;
}

float Armature::breastSquashField(int side, int component) const {
    const Breast* b = breastOfSide(side);
    return b != nullptr && component >= 0 && component < 6 ? b->squash[component] : 0.0f;
}

float Armature::breastBodyShare(float skinWeight) {
    // HOW MUCH OF A LIMB'S PUSH THE SKIN TAKES, by its weight on the breast's bone: the breast's
    // body goes as one from kBreastMoveFull of weight, and none of the push reaches skin under
    // kBreastMoveFrom.
    return glm::smoothstep(kBreastMoveFrom, kBreastMoveFull, skinWeight);
}

glm::vec3 Armature::breastAcross(const Breast& b, const glm::vec3& bindPoint) const {
    // ... AND HOW MUCH OF THAT AGAIN, axis by axis of the chest's frame. The breast is ATTACHED:
    // pushed SIDEWAYS it shears from its base — the skin at the chest wall stays, its side walls
    // lean, and the body goes by how far it stands out of the wall, all the way from
    // kBreastBodyFull of the breast's depth. (Carried whole to its patch's edge, a full breast an
    // arm pushed toward the sternum left a stretched sheet of skin, dark with the fold's baked
    // shadow, between itself and the chest wall on the side the arm came from.) Up, down and into
    // the chest the body goes whole, by its weight: the fold under a breast goes up with it, and
    // the stretch behind it is hidden by the breast itself.
    if (kBreastBodyByWeight || b.squashRadii.z <= 0.0f) {
        return glm::vec3(1.0f);
    }
    return glm::vec3(glm::smoothstep(kBreastBodyFrom, kBreastBodyFull, breastOutOfWall(b, bindPoint)), 1.0f, 1.0f);
}

float Armature::breastOutOfWall(const Breast& b, const glm::vec3& bindPoint) {
    // How far a point stands out of the chest wall, as a share of how far the breast's apex does:
    // out of the plane through the trunk's skin round the breast where there is one (the rib cage
    // falls away toward the armpit: taken straight across the chest, the wall had the whole outer
    // half of a breast "behind" it), else out of a wall straight across behind the breast's body.
    if (b.wallDepth > 0.0f) {
        return (bindPoint.z - (b.wallPlane.x + b.wallPlane.y * bindPoint.x + b.wallPlane.z * bindPoint.y)) / b.wallDepth;
    }
    return (bindPoint.z - (b.squashCentre.z - b.squashRadii.z)) / (2.0f * b.squashRadii.z);
}

glm::vec3 Armature::breastFirmness(const Breast& b, const glm::vec3& bindPoint) const {
    // ... AND WHERE A LIMB HAS A SAY AT ALL, and is let in: the breast's BASE is firm. The skin by
    // the chest wall — beside the breast, above it — neither makes room for a limb (the posing's
    // firm core) nor sends the breast anywhere when a limb stands in it (an upper arm lying
    // against the outer base of a full breast threw the whole breast to its limits, for a touch no
    // move of it could answer), whichever way the push goes: by how far the skin stands out of the
    // wall, as the sideways shear. EXCEPT ITS UNDERSIDE: under the breast, within its width, the
    // fold lifts with it — held at the wall there too, a forearm coming up from below met the fold
    // and lifted the breast by half as far.
    if (kBreastBodyByWeight || b.squashRadii.z <= 0.0f) {
        return glm::vec3(1.0f);
    }
    const float out = glm::smoothstep(kBreastBodyFrom, kBreastBodyFull, breastOutOfWall(b, bindPoint));
    const float under = glm::smoothstep(kBreastUnderFrom, kBreastUnderFull, (b.squashCentre.y - bindPoint.y) / b.squashRadii.y) *
                        (1.0f - glm::smoothstep(kBreastUnderWide, kBreastUnderWideGone, std::abs(bindPoint.x - b.squashCentre.x) / b.squashRadii.x));
    const float lifted = std::max(out, under);
    return glm::vec3(out, lifted, lifted);
}

float Armature::breastSquashFieldAt(int side, const glm::vec3& bindPos, const glm::uvec4& joints, const glm::vec4& weights, int dominantBone,
                                    glm::vec3& lever, float& normalShare, float* carryShare, float* skinWeight, glm::vec3* across) const {
    lever = glm::vec3(0.0f);
    normalShare = 0.0f;
    if (carryShare != nullptr) {
        *carryShare = 0.0f;
    }
    if (across != nullptr) {
        *across = glm::vec3(1.0f);
    }
    if (skinWeight != nullptr) {
        *skinWeight = 0.0f;
    }
    if (!m_breastsReady) {
        return 0.0f;
    }
    for (const Breast& b : m_breasts) {
        if ((side == 0) != (b.side > 0.0f) || b.squashRadii.x <= 0.0f) {
            continue;
        }
        // The share of the breast's change of shape this skin takes is the share of a limb's push
        // it takes: a boneless breast's field there, or — for a breast a bone carries — its weight
        // on that bone made the BODY's (below): whole over the breast, gone at the chest wall.
        float share = 0.0f;
        if (b.bone >= 0) {
            for (int j = 0; j < 4; ++j) {
                if (static_cast<int>(joints[j]) == b.bone) {
                    share += weights[j];
                }
            }
        } else if (b.field >= 0 && b.field < 2) {
            float both[2] = {0.0f, 0.0f};
            breastFieldWeights(bindPos, dominantBone, both);
            share = both[b.field];
        }
        if (share <= 0.0f) {
            return 0.0f;
        }
        share = std::min(share, 1.0f);
        if (skinWeight != nullptr) {
            *skinWeight = share;
        }
        if (b.bone >= 0) {
            // A BONE-CARRIED breast's body goes as one under a limb (kBreastMoveFrom .. kBreastMoveFull
            // of skin weight): the squash by that share, and the CARRY — what the pectoral's
            // transform, which moves this vertex by its weight alone, leaves of the push's move.
            const float body = breastBodyShare(share);
            if (carryShare != nullptr) {
                *carryShare = body - share;
            }
            if (across != nullptr) {
                *across = breastAcross(b, bindPos);
            }
            share = body;
            if (share <= 0.0f) {
                return 0.0f;
            }
        }
        float beyond = 1.0f;
        lever = breastSquashLever(b, bindPos, &beyond);
        normalShare = 1.0f / beyond; // (beyond the body the skin goes as the body's surface does: less and less of a turn)
        return share;
    }
    return 0.0f;
}

float Armature::breastSquashPct(int side) const {
    const Breast* b = breastOfSide(side);
    if (b == nullptr || b->squashHeld <= 0.0f) {
        return 0.0f;
    }
    const glm::vec3 free = breastFreeDisplacement(*b);
    return 100.0f * breastSquashOf(*b, breastShownOf(*b, free + b->contact), breastShownOf(*b, free)).compress;
}

float Armature::breastBulgeMm(int side) const {
    const Breast* b = breastOfSide(side);
    if (b == nullptr || b->squashHeld <= 0.0f) {
        return 0.0f;
    }
    // (At its widest: the apex's lever out of the wall, or the body's half width or half height.)
    const glm::vec3 free = breastFreeDisplacement(*b);
    return 1000.0f * breastSquashOf(*b, breastShownOf(*b, free + b->contact), breastShownOf(*b, free)).bulge *
           std::max({b->squashRadii.x, b->squashRadii.y, 2.0f * b->squashRadii.z});
}

} // namespace pose
