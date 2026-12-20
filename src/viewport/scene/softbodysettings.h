// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file softbodysettings.h
 * @brief The process-wide soft-body switches the posing engine reads (Qt-free): whether the
 *        breasts follow the pose (armaturebreasts.cpp), whether the buttocks and the thighs jiggle
 *        with movement (armaturebuttocks.cpp, armaturethighs.cpp), whether a folded limb's skins
 *        press (armaturefoldcontact.cpp), whether the hair hangs and swings (armaturehair.cpp), and
 *        how strongly. Set by the Soft Body Physics tab
 *        (SoftBodyPanel) from the stored preferences; the parts are OFF by default, so the IK
 *        harness and every tool that never sets them run the engine as it was.
 */

#ifndef SOFTBODYSETTINGS_H
#define SOFTBODYSETTINGS_H

namespace pose::softbody {

/// The master switch (the tab's "Enable soft body physics"): off, no part moves — the breasts,
/// the buttocks, the thighs, the fold contact.
inline bool  g_enabled = true;
/// The breasts hang and swing with the chest's orientation against gravity, by their size.
inline bool  g_breastMotion = false;
/// The tab's Softness as a share (0-2: 0-200 %; 1 = its 100 %): a multiplier on everything the
/// breasts do — the hang and the bounce alike. Read it through breastStrength(), which applies
/// the dial's unit (kBreastSoftnessUnit, below).
inline float g_breastStrength = 1.0f;
/// The tab's Bounce as a share: a multiplier on the breasts' DYNAMIC response alone — a jolt's
/// and a landing's — on top of the strength. Read through breastBounce().
inline float g_breastBounce = 1.0f;
/// The tab's Squish as a share: how far a breast GIVES AND CHANGES SHAPE under a limb that
/// presses on it (armaturebreastsquash.cpp): 0 = it moves out of the limb's way as one piece and
/// no further than its jiggle goes, 1 = the dial's 100 % — by its size — and above 1 more of it.
/// Read through breastSquish().
inline float g_breastSquish = 1.0f;
/// The tab's Weight as a share (2026-12-13): how far the breasts SETTLE under gravity beyond the
/// sculpt, in every pose (armaturebreasts.cpp's kBreastSettle) — 0 = as sculpted. Read through
/// breastSettle().
inline float g_breastSettle = 1.0f;
/// The buttocks jiggle with the hips' movement (never a hang).
inline bool  g_buttockMotion = false;
/// A multiplier on the buttocks' jiggle (the tab's Softness of their own).
inline float g_buttockStrength = 1.0f;
/// The thighs' flesh jiggles with the legs' movement (never a hang).
inline bool  g_thighMotion = false;
/// A multiplier on the thighs' jiggle (the tab's Softness of their own).
inline float g_thighStrength = 1.0f;
/// Where a limb folds onto itself (a knee, an elbow) the two skins press flat against each other
/// and spread at the sides (armaturefoldcontact.cpp).
inline bool  g_foldContact = false;
/// A multiplier on how far the two skins press and spread there (the tab's Amount, 0-200 %:
/// 1 = the amount baked at import; a figure with more or less flesh wants more or less).
inline float g_foldStrength = 1.0f;
/// THE HAIR (hair.h, armaturehair.cpp): a figure's hair hangs from her head, swings and lies on
/// her body, where off it rides the head rigidly.
inline bool  g_hairMotion = false;
/// The tab's Style Hold as a share (0-2: 0 = the hair hangs limp, 1 = its 100 %).
inline float g_hairHold = 1.0f;
/// The tab's Weight as a share (0-2: 0 = weightless, the styled shape in every pose; 1 = its
/// 100 %, the style answering the hair's weight exactly; 2 = heavy, drooping below its style).
inline float g_hairWeight = 1.0f;
/// The tab's Sway as a share (0-2: 0 = moves with the head, no swing; 1 = its 100 %; 2 = half the
/// damping, longer swings).
inline float g_hairSway = 1.0f;

inline float clampShare(float v) { return v < 0.0f ? 0.0f : v > 2.0f ? 2.0f : v; }

/// WHAT THE BREASTS' THREE DIALS' 100 % IS, in the calibration the engine was tuned in
/// (2026-12-08; the user, of the dials as they were: Softness 120, Bounce 50 and Squish 90 were
/// the sweet spot — "lets make those values the default 100% for each"). The engine reads the
/// dial's share times its unit (breastStrength() and its two siblings), so every amount a dial
/// scales — the hang, the jolt's share, the landing's kick, the give under a limb, the dent, the
/// squash — is at its 100 % what it was at those settings, clamps included. The stored dials were
/// moved to new preference keys with it (constants.h): a value stored in the old unit is not read.
//
// AND AGAIN (2026-12-09; the user, of the dials as they were then: Softness 140 and Bounce 90 —
// "lets once again change the 100% to match the current values … This produces a more realistic
// experience"). So the units are those settings in the first calibration's terms: 1.2 x 1.4 and
// 0.5 x 0.9. (A pose's hang is answered with a share of the Softness alone — armaturebreasts.cpp's
// kBreastPoseShare — so the breasts hang in a bow as the old Softness 90 had them: the user's
// other word of the same day.) The keys moved again (constants.h).
inline constexpr float kBreastSoftnessUnit = 1.2f * 1.4f;
inline constexpr float kBreastBounceUnit = 0.5f * 0.9f;
inline constexpr float kBreastSquishUnit = 0.9f;

inline bool  breastMotion() { return g_enabled && g_breastMotion; }
inline bool  buttockMotion() { return g_enabled && g_buttockMotion; }
inline bool  thighMotion() { return g_enabled && g_thighMotion; }
inline bool  hairMotion() { return g_enabled && g_hairMotion; }
inline float hairHold() { return g_hairHold; }
inline float hairWeight() { return g_hairWeight; }
inline float hairSway() { return g_hairSway; }
inline void  setHairMotion(bool on, float hold = 1.0f, float weight = 1.0f, float sway = 1.0f) {
    g_hairMotion = on;
    g_hairHold = clampShare(hold);
    g_hairWeight = clampShare(weight);
    g_hairSway = clampShare(sway);
}
/// Any part that MOVES is on (the breasts, the buttocks, the thighs, the hair): the soft body is ticked.
inline bool  anyMotion() { return g_enabled && (g_breastMotion || g_buttockMotion || g_thighMotion || g_hairMotion); }
inline bool  foldContact() { return g_enabled && g_foldContact; }
inline float foldStrength() { return g_foldStrength; }
inline void  setFoldContact(bool on, float strength = 1.0f) {
    g_foldContact = on;
    g_foldStrength = clampShare(strength);
}
inline float breastStrength() { return g_breastStrength * kBreastSoftnessUnit; }
inline float breastBounce() { return g_breastBounce * kBreastBounceUnit; }
inline float breastSquish() { return g_breastSquish * kBreastSquishUnit; }
inline void  setBreastSquish(float squish) { g_breastSquish = clampShare(squish); }
inline float breastSettle() { return g_breastSettle; }
inline void  setBreastSettle(float settle) { g_breastSettle = clampShare(settle); }
inline float buttockStrength() { return g_buttockStrength; }
inline float thighStrength() { return g_thighStrength; }
inline void  setEnabled(bool on) { g_enabled = on; }
inline void  setBreastMotion(bool on, float strength, float bounce = 1.0f) {
    g_breastMotion = on;
    g_breastStrength = clampShare(strength);
    g_breastBounce = clampShare(bounce);
}
inline void  setButtockMotion(bool on, float strength = 1.0f) {
    g_buttockMotion = on;
    g_buttockStrength = clampShare(strength);
}
inline void  setThighMotion(bool on, float strength = 1.0f) {
    g_thighMotion = on;
    g_thighStrength = clampShare(strength);
}

} // namespace pose::softbody

#endif // SOFTBODYSETTINGS_H
