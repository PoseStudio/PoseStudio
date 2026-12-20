// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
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
    float diffuseIntensity      = 0.5f;  ///< The environment's strength: its soft (SH) diffuse light and, under the Specular dial, its reflection (a render's environment strength).
    float specularIntensity     = 1.0f;  ///< The environment's reflection on top of its strength (the Diffuse dial): 1 = as a render reflects it (cameraubo.cpp).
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
                                         ///< instead of a horizon at infinity), 3 = IMAGE: a
                                         ///< picture behind the scene, in EVERY shade mode
                                         ///< (scene/backdropimage.h; the picture itself is the
                                         ///< window's, not a dial: VulkanWindow::setBackdropImage),
                                         ///< 4 = COLOR: one color, or two in a gradient, behind
                                         ///< the scene in every shade mode, as a picture is.
    int   backdropImageFit      = 0;     ///< Image mode: 0 = Fill (covers the picture, cropped),
                                         ///< 1 = Fit (all of it, the rest the flat backdrop),
                                         ///< 2 = Stretch (to the picture's shape).
    int   backdropColorFill     = 0;     ///< Color mode: 0 = Solid (color 1 alone), 1 = a Linear
                                         ///< gradient, 2 = a Radial one (backdropimage.h: colorFillOf).
    float backdropBlur          = 1.0f;  ///< Defocus in prefiltered-mip steps (0 = sharp).
    float backdropBrightness    = 1.0f;  ///< Backdrop-only exposure multiplier (the photographer's
                                         ///< "background a stop down" — subject lighting unchanged).
    float domeRadius            = 12.0f; ///< Dome mode: dome radius in world units (~metres).
    // Image mode (backdropMode 3), in the tab's own units (scene/backdropimage.h applies them).
    float backdropImageZoom       = 100.0f; ///< Percent of the fitted size, about the middle.
    float backdropImageOffsetX    = 0.0f;   ///< Percent of the frame's width, + to the right.
    float backdropImageOffsetY    = 0.0f;   ///< Percent of the frame's height, + up.
    float backdropImageBrightness = 100.0f; ///< Percent: a multiplier on the picture's LIGHT.
    float backdropImageContrast   = 100.0f; ///< Percent, about mid grey (display values).
    float backdropImageSaturation = 100.0f; ///< Percent: 0 = grey, 200 = twice the color.
    float backdropImageBlur       = 0.0f;   ///< Percent: 100 = a soft focus (backdropimage.h's kBlurFull).
    // Color mode (backdropMode 4). The colors are LINEAR, as every color of the application (the
    // tab shows them through the sRGB curve); the defaults are #A7AAAE and #303236 on screen. A
    // gradient is blended in DISPLAY values, as an image editor blends one (backdropimage.h).
    float backdropColorR          = 0.3864f; ///< Color 1: the solid color, and a gradient's start.
    float backdropColorG          = 0.4020f;
    float backdropColorB          = 0.4233f;
    float backdropColor2R         = 0.0296f; ///< Color 2: a gradient's end.
    float backdropColor2G         = 0.0319f;
    float backdropColor2B         = 0.0369f;
    float backdropGradientAngle   = 180.0f; ///< Linear: the way the gradient runs from color 1 to color 2,
                                            ///< in degrees as CSS gives it — 0 = up, 90 = to the right,
                                            ///< 180 = down (color 1 at the top: the default).
    float backdropGradientCenterX = 50.0f;  ///< Percent of the frame's width from the LEFT: a linear
                                            ///< gradient's middle, a radial one's centre.
    float backdropGradientCenterY = 50.0f;  ///< Percent of the frame's height from the BOTTOM (+ up).
    float backdropGradientStart   = 0.0f;   ///< Percent along the gradient where color 1 stands.
    float backdropGradientEnd     = 100.0f; ///< Percent along the gradient where color 2 stands. (A
                                            ///< linear gradient runs 0-100 corner to corner through its
                                            ///< middle; a radial one from its centre to the farthest corner.)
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
    {"backdropImageZoom", &LightingSettings::backdropImageZoom},
    {"backdropImageOffsetX", &LightingSettings::backdropImageOffsetX},
    {"backdropImageOffsetY", &LightingSettings::backdropImageOffsetY},
    {"backdropImageBrightness", &LightingSettings::backdropImageBrightness},
    {"backdropImageContrast", &LightingSettings::backdropImageContrast},
    {"backdropImageSaturation", &LightingSettings::backdropImageSaturation},
    {"backdropImageBlur", &LightingSettings::backdropImageBlur},
    {"backdropColorR", &LightingSettings::backdropColorR},
    {"backdropColorG", &LightingSettings::backdropColorG},
    {"backdropColorB", &LightingSettings::backdropColorB},
    {"backdropColor2R", &LightingSettings::backdropColor2R},
    {"backdropColor2G", &LightingSettings::backdropColor2G},
    {"backdropColor2B", &LightingSettings::backdropColor2B},
    {"backdropGradientAngle", &LightingSettings::backdropGradientAngle},
    {"backdropGradientCenterX", &LightingSettings::backdropGradientCenterX},
    {"backdropGradientCenterY", &LightingSettings::backdropGradientCenterY},
    {"backdropGradientStart", &LightingSettings::backdropGradientStart},
    {"backdropGradientEnd", &LightingSettings::backdropGradientEnd},
    {"shadowIntensity", &LightingSettings::shadowIntensity},
    {"shadowSoftness", &LightingSettings::shadowSoftness},
    {"shadowReach", &LightingSettings::shadowReach},
};
inline constexpr LightingSwitch kLightingSwitches[] = {
    {"tonemap", &LightingSettings::tonemap},
    {"shadowsEnabled", &LightingSettings::shadowsEnabled},
};
/// The backdrop modes (LightingSettings::backdropMode), the image's fits and the color's fills, by name.
inline constexpr int kBackdropOff = 0;
inline constexpr int kBackdropEnvironment = 1;
inline constexpr int kBackdropDome = 2;
inline constexpr int kBackdropImage = 3;
inline constexpr int kBackdropColor = 4;
inline constexpr int kBackdropModeCount = 5;
inline constexpr int kBackdropFitFill = 0;
inline constexpr int kBackdropFitFit = 1;
inline constexpr int kBackdropFitStretch = 2;
inline constexpr int kBackdropFitCount = 3;
inline constexpr int kBackdropFillSolid = 0;
inline constexpr int kBackdropFillLinear = 1;
inline constexpr int kBackdropFillRadial = 2;
inline constexpr int kBackdropFillCount = 3;
/// ... and the dials that are WHOLE NUMBERS, choices of a few (the backdrop's mode, the image's
/// fit, the color's fill), with how many there are of each.
struct LightingChoice {
    const char* key;
    int LightingSettings::*member;
    int count; ///< the choices are 0 .. count - 1
};
inline constexpr const char* kLightingBackdropModeKey = "backdropMode";
inline constexpr const char* kLightingBackdropFitKey = "backdropImageFit";
inline constexpr const char* kLightingBackdropFillKey = "backdropColorFill";
inline constexpr LightingChoice kLightingChoices[] = {
    {kLightingBackdropModeKey, &LightingSettings::backdropMode, kBackdropModeCount},
    {kLightingBackdropFitKey, &LightingSettings::backdropImageFit, kBackdropFitCount},
    {kLightingBackdropFillKey, &LightingSettings::backdropColorFill, kBackdropFillCount},
};

// A dial declared in the struct and left out of the tables would be compared by no equality and
// saved by no project. Every field occupies one four-byte slot (a float, a choice, or a switch
// padded to the next field's alignment), so the struct's size counts them: this fails to compile
// for a field the tables do not list. (Two switches declared side by side would share a slot and
// break the count the other way — then say so here, with the arithmetic.)
static_assert(sizeof(LightingSettings) ==
                  (sizeof(kLightingFloats) / sizeof(kLightingFloats[0]) + sizeof(kLightingSwitches) / sizeof(kLightingSwitches[0]) +
                   sizeof(kLightingChoices) / sizeof(kLightingChoices[0])) *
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
    for (const LightingChoice& dial : kLightingChoices) {
        if (a.*dial.member != b.*dial.member) {
            return false;
        }
    }
    return true;
}
inline bool operator!=(const LightingSettings& a, const LightingSettings& b) { return !(a == b); }

/// The key light's color (linear RGB, a warm white): what keyIntensity scales, wherever the key
/// light is drawn — the camera block's lightColor, a render's sun, the material ball's shader.
inline constexpr float kKeyLightColor[3] = {1.0f, 0.96f, 0.9f};

} // namespace pose

#endif // LIGHTINGSETTINGS_H
