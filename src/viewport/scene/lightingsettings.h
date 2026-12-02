// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file lightingsettings.h
 * @brief The live, user-tunable lighting/environment parameters — the plain-data contract between
 *        the Environment properties panel (Qt UI) and the renderer (Qt-free core).
 *
 * These are all *shader-side* dials (fed through the per-frame camera UBO), so changing them is a
 * cheap UBO write with no IBL re-bake — the panel can drive them live. The one setting that does
 * require a re-bake, the HDRI environment itself, is handled separately (setEnvironmentFile). The
 * defaults reproduce the tuned default look, so constructing one and applying it changes nothing.
 * Pure POD (float/bool) so it crosses the Qt↔core boundary without dragging either side's types.
 */

#ifndef LIGHTINGSETTINGS_H
#define LIGHTINGSETTINGS_H

#include <cstddef>

namespace pose {

struct LightingSettings {
    float exposure              = 0.65f; ///< Overall brightness multiplier applied before tonemapping.
    float diffuseIntensity      = 0.5f;  ///< Scales the environment (SH) diffuse contribution.
    float specularIntensity     = 1.0f;  ///< Scales the prefiltered-environment specular reflection.
    float ambientFill           = 0.15f; ///< Flat diffuse lift so a directional HDRI's shadow side isn't black.
    float keyIntensity          = 1.25f; ///< Intensity of the single analytic key light layered over the IBL.
    float environmentRotationDeg = 0.0f; ///< Spins the environment about the vertical axis (degrees).
    // Key-light direction (the environment already lights the form; this is the movable accent).
    // Defaults: front-right, low — a raking key with a long legible shadow. Note these two are
    // AUTO-AIMED at the environment's dominant light whenever an HDRI bake lands (see
    // VulkanWindow::beginEnvironmentBake), so for a directional HDRI the startup values come from
    // the environment; these defaults hold until then, for non-directional environments, and as
    // the panel rows' restore-button targets.
    float keyAzimuthDeg         = 45.0f; ///< Around the vertical axis: 0 = +Z (camera home side).
    float keyElevationDeg       = 20.0f; ///< Above the horizon.
    // PBR-mode accents. Subsurface drives the per-channel wrapped diffuse (the warm terminator of
    // translucent skin); rim is the photographic back light lifting the dark side off the background.
    float subsurface            = 0.5f;  ///< 0 = opaque Lambert skin, 1 = strong translucent wrap.
    float rimIntensity          = 0.25f; ///< 0 = off.
    bool  tonemap               = true;  ///< ACES filmic tonemap on/off (off = clamp).
    // Backdrop (the visible environment behind the figure; PBR mode only — all shader-side dials).
    int   backdropMode          = 0;     ///< 0 = off (flat viewport grey — the default: the HDRI
                                         ///< lights the figure without being drawn behind it),
                                         ///< 1 = environment (infinite sphere), 2 = ground-projected
                                         ///< dome (the figure stands on the environment's floor
                                         ///< instead of a horizon at infinity).
    float backdropBlur          = 1.0f;  ///< Defocus in prefiltered-mip steps (0 = sharp).
    float backdropBrightness    = 1.0f;  ///< Backdrop-only exposure multiplier (the photographer's
                                         ///< "background a stop down" — subject lighting unchanged).
    float domeRadius            = 12.0f; ///< Dome mode: dome radius in world units (~metres).
    // Key-light shadows (the figure's self-shadowing + the PCSS ground shadow on the grid).
    bool  shadowsEnabled        = true;  ///< Off skips the shadow pass entirely (figure + ground).
    float shadowIntensity       = 0.75f; ///< 0..1: scales both the ground shadow's opacity and how
                                         ///< dark the figure's self-shadowing gets (0 ≈ off).
    float shadowSoftness        = 0.25f; ///< 0 = crisp edges, 1 = very soft — scales the ground
                                         ///< shadow's penumbra growth (the key light's area size).
    float shadowReach           = 4.0f;  ///< World distance (caster→floor along the light) over
                                         ///< which the ground shadow dissolves; bigger = longer trail.
};

/// THE DIALS BY NAME — the ONE list of LightingSettings' fields that code walks. A project file
/// reads and writes every dial by its key from these tables (scene/projectfile.cpp), and the
/// equality below compares by them, so a NEW DIAL is added in two places that stand together:
/// its declaration in the struct above and its row here. (Until 2026-12-01 every field was
/// named in three hand-kept lists — the equality's, the project reader's and the writer's — and
/// a dial forgotten in one of the codec's was saved by no project, silently.) The keys are the
/// project file's own: a key renamed here is a dial older projects no longer restore.
struct LightingFloat {
    const char* key;                      ///< The dial's name in a project's `environment.settings`.
    float LightingSettings::*member;
};
struct LightingSwitch {
    const char* key;
    bool LightingSettings::*member;
};
inline constexpr LightingFloat kLightingFloats[] = {
    {"exposure", &LightingSettings::exposure},
    {"diffuseIntensity", &LightingSettings::diffuseIntensity},
    {"specularIntensity", &LightingSettings::specularIntensity},
    {"ambientFill", &LightingSettings::ambientFill},
    {"keyIntensity", &LightingSettings::keyIntensity},
    {"environmentRotationDeg", &LightingSettings::environmentRotationDeg},
    {"keyAzimuthDeg", &LightingSettings::keyAzimuthDeg},
    {"keyElevationDeg", &LightingSettings::keyElevationDeg},
    {"subsurface", &LightingSettings::subsurface},
    {"rimIntensity", &LightingSettings::rimIntensity},
    {"backdropBlur", &LightingSettings::backdropBlur},
    {"backdropBrightness", &LightingSettings::backdropBrightness},
    {"domeRadius", &LightingSettings::domeRadius},
    {"shadowIntensity", &LightingSettings::shadowIntensity},
    {"shadowSoftness", &LightingSettings::shadowSoftness},
    {"shadowReach", &LightingSettings::shadowReach},
};
inline constexpr LightingSwitch kLightingSwitches[] = {
    {"tonemap", &LightingSettings::tonemap},
    {"shadowsEnabled", &LightingSettings::shadowsEnabled},
};
/// ... and the one dial that is a whole number, the backdrop's mode (LightingSettings::backdropMode).
inline constexpr const char* kLightingBackdropModeKey = "backdropMode";

// A dial declared in the struct and left out of the tables would be compared by no equality and
// saved by no project. Every field occupies one four-byte slot (a float, the int, or a switch
// padded to the next field's alignment), so the struct's size counts them: this fails to compile
// for a field the tables do not list. (Two switches declared side by side would share a slot and
// break the count the other way — then say so here, with the arithmetic.)
static_assert(sizeof(LightingSettings) ==
                  (sizeof(kLightingFloats) / sizeof(kLightingFloats[0]) + sizeof(kLightingSwitches) / sizeof(kLightingSwitches[0]) + 1) *
                      sizeof(float),
              "a LightingSettings field is missing from kLightingFloats / kLightingSwitches (lightingsettings.h)");

/// Field-wise equality, so callers can tell whether an edit actually changed anything (the
/// Environment panel skips the undo entry for a no-op gesture). Exact float compares are right
/// here: both sides come from the same widget values, never from computation.
inline bool operator==(const LightingSettings& a, const LightingSettings& b) {
    for (const LightingFloat& dial : kLightingFloats) {
        if (!(a.*dial.member == b.*dial.member)) {
            return false;
        }
    }
    for (const LightingSwitch& dial : kLightingSwitches) {
        if (a.*dial.member != b.*dial.member) {
            return false;
        }
    }
    return a.backdropMode == b.backdropMode;
}
inline bool operator!=(const LightingSettings& a, const LightingSettings& b) { return !(a == b); }

/// The key light's color (linear RGB, a warm white): what keyIntensity scales, wherever the key
/// light is drawn — the camera block's lightColor, a render's sun, the material ball's shader.
inline constexpr float kKeyLightColor[3] = {1.0f, 0.96f, 0.9f};

} // namespace pose

#endif // LIGHTINGSETTINGS_H
