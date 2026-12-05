// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file softbodysettings.h
 * @brief The process-wide soft-body switches the posing engine reads (Qt-free): whether the
 *        breasts follow the pose (armaturebreasts.cpp), whether the buttocks and the thighs jiggle
 *        with movement (armaturebuttocks.cpp, armaturethighs.cpp), whether a folded limb's skins
 *        press (armaturefoldcontact.cpp), and how strongly. Set by the Soft Body Physics tab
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
/// A multiplier on everything the breasts do — the hang and the bounce alike (1 = the calibrated
/// amount; the tab's Softness, 0-200 %).
inline float g_breastStrength = 1.0f;
/// A multiplier on the breasts' DYNAMIC response alone — a jolt's and a landing's — on top of
/// the strength (the tab's Bounce, 0-200 %).
inline float g_breastBounce = 1.0f;
/// How far a breast GIVES AND CHANGES SHAPE under a limb that presses on it (the tab's Squish,
/// 0-200 %; armaturebreastsquash.cpp): 0 = it moves out of the limb's way as one piece and no
/// further than its jiggle goes, 1 = the calibrated squash — by its size — and above 1 more of it.
inline float g_breastSquish = 1.0f;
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

inline float clampShare(float v) { return v < 0.0f ? 0.0f : v > 2.0f ? 2.0f : v; }

inline bool  breastMotion() { return g_enabled && g_breastMotion; }
inline bool  buttockMotion() { return g_enabled && g_buttockMotion; }
inline bool  thighMotion() { return g_enabled && g_thighMotion; }
/// Any part that MOVES is on (the breasts, the buttocks, the thighs): the soft body is ticked.
inline bool  anyMotion() { return g_enabled && (g_breastMotion || g_buttockMotion || g_thighMotion); }
inline bool  foldContact() { return g_enabled && g_foldContact; }
inline float foldStrength() { return g_foldStrength; }
inline void  setFoldContact(bool on, float strength = 1.0f) {
    g_foldContact = on;
    g_foldStrength = clampShare(strength);
}
inline float breastStrength() { return g_breastStrength; }
inline float breastBounce() { return g_breastBounce; }
inline float breastSquish() { return g_breastSquish; }
inline void  setBreastSquish(float squish) { g_breastSquish = clampShare(squish); }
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
