// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureikhang_detail.h
 * @brief IDLE ARMS HANG's tuning constants — every number of the hang, shared by its two
 *        translation units: armatureikhang.cpp (the shoulder: which arms hang, where each
 *        points, the turn and its stop) and armatureikhangrelax.cpp (what hangs below it: the
 *        elbow's soften, a lifted wrist's relax, the idle fingers' curl). Nobody else includes
 *        it. The numbers are the model: each carries its reasoning, as in
 *        armatureiksolvetuning.h — where the two the solve's stages also read live
 *        (kArmLandSoften*, and the trace switch kArmHangTrace).
 *
 * The section comment that says what the hang IS and why it is a post-step is at the top of
 * armatureikhang.cpp. Qt-free (no includes: plain constants).
 */

#ifndef ARMATURE_IK_HANG_DETAIL_H
#define ARMATURE_IK_HANG_DETAIL_H

namespace pose {

constexpr float kArmHangCone = 0.5f;      // cos 60 deg: an A-pose arm stands 46 degrees off the vertical
// ... and an arm within this many degrees of the elevation it was BOUND at is unposed too, while that
// bind stands under kArmHangBindMaxDeg from straight down (2026-11-03: an imported rig's A-pose may
// stand 63 degrees off the vertical, three outside the cone, and every idle arm then rode as posed;
// a T-pose, 90 degrees, stays posed — the manual says to lower the arms first). The reference rigs
// bind at 46 degrees, inside the cone, so nothing changes there.
constexpr float kArmHangBindSlackDeg = 12.0f;
constexpr float kArmHangBindMaxDeg = 75.0f;
constexpr float kArmHangElbowDeg = 35.0f; // more bend than this at the press is a POSED arm
constexpr float kArmHangStepDeg = 4.0f;   // per tick, the largest channel (a fingertip 4cm: the jump gates)
constexpr float kArmHangMinLength = 0.12f; // socket to fold joint: an upper arm, not a finger's first bone
constexpr float kArmHangDamping = 3.0e-5f;   // on the hang step's normal matrix (per-degree columns)
// While the seat rolls (or the hips go down) an idle arm keeps this far over its floor clearances.
// A CENTIMETRE CLEAR OF THE RIG'S SEED BAND (2026-10-28; IkRig's kSeedContactBand is 2cm): the rig
// seeds a joint within that band of its clearance as a live contact at the next press, and with
// the floor-avoid turn made continuous (the bisection below) the arm rests EXACTLY at this margin
// — at 2cm it sat on the seed band's edge, and a hand a millimetre lower was planted at the next
// press: stood up out of a sit by the hips, the floor gallery's hands were seeded, the trunk's
// home froze on the planted hands and no step came — she stood up folded in half with her hands
// on the floor, 30cm short. (The quantized turn had rested the arm up to 4.7 degrees above the
// margin, so nothing hangs higher than it did.) Two measures of one fact must not meet at the edge.
constexpr float kArmHangFloorMargin = 0.03f;
constexpr float kWristRelaxStepDeg = 4.0f;   // a lifted hand's wrist eases toward neutral this fast (per channel, per tick)
constexpr float kFingerRelaxShare = 0.25f;    // an idle hand's fingers curl to this share of each joint's flexion range ...
constexpr float kFingerRelaxStepDeg = 3.0f;   // ... this fast (per channel, per tick) ...
constexpr float kFingerRelaxMinRangeDeg = 30.0f; // ... on the joints that span at least this (the carpals do not)
constexpr float kFingerUnposedDeg = 0.5f;     // a hand whose finger channels all lie within this of the bind at the press is UNPOSED
constexpr float kFingerOpenHeight = 0.15f;    // a hand this close to the floor (its lowest part, figure-scaled) OPENS before it lands
// IDLE ELBOWS SOFTEN (2026-11-02): a hanging arm whose elbow the hang OWNS bends this much at the
// elbow -- a relaxed arm hangs with a soft elbow, never ramrod straight -- at this pace (a fingertip
// 4mm a tick: under every jump gate); an elbow within kArmIdleElbowUnposedDeg of the bind at the
// press, or of where the hang itself left it last (m_hangElbowDeg), is OURS. A posed elbow is not.
constexpr float kArmIdleElbowDeg = 12.0f;
constexpr float kArmIdleElbowStepDeg = 0.5f;
constexpr float kArmIdleElbowUnposedDeg = 0.5f;
constexpr float kArmIdleElbowClear = 0.01f;    // the bend stops this far SHORT of touching anything (the other forearm, the hip): a cosmetic bend makes no contact
constexpr float kArmHangSettle = 0.0015f;    // the stop lets a hanging arm settle this much deeper into a volume than the press had it
// THE STRIDE SWING (2026-10-27): a hanging arm swings AGAINST the stance — forward on the side of
// the trailing foot, back on the side of the leading one, as a walker's do — by the standing feet's
// fore-aft split (the same-side foot ahead of the other, metres), saturating toward kArmSwingMaxDeg,
// faded as the hips come down (a lunge is a stride with the hips low, and no walk). In every walking
// frame the arms hung straight down like a mannequin's.
constexpr float kArmSwingPerMetre = 1.0f;  // radians of swing per metre of split beyond the dead zone: a 50cm stride swings an arm ~24 degrees
constexpr float kArmSwingDeadZone = 0.04f; // of split (figure-scaled): a stance from here. Without it a hair of heading yaw across a
                                           // 12cm-wide stance read as a split of a fifth of a millimetre, the forward arm's elbow took a
                                           // hundredth of a degree of it, and a chaotic reach to the floor flipped into its other basin.
constexpr float kArmSwingMaxDeg = 32.0f;   // ... saturating toward this
constexpr float kArmSwingElbowDeg = 18.0f; // the forward-swung arm's elbow flexes up to this, at the full swing
constexpr float kArmSwingLowFrom = 0.08f;  // the swing fades as the hips drop below standing: from this far (figure-scaled) ...
constexpr float kArmSwingLowGone = 0.25f;  // ... gone by this
constexpr float kArmHangOutMost = 0.21f;     // a blocked hang asks for the same hang turned OUT, up to this (radians: 12 degrees) ...
constexpr int   kArmHangOutBisections = 8;   // ... found by bisection to this many halvings (0.05 degrees) ...
constexpr float kArmHangOutThrough = 0.9f;   // ... the least angle whose turn goes this far through

} // namespace pose

#endif // ARMATURE_IK_HANG_DETAIL_H
