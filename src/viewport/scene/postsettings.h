// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file postsettings.h
 * @brief POST PROCESSING: what is done to a finished picture after the scene is drawn — color
 *        adjustments, color grading, lens effects, bloom and glare, image enhancement and film
 *        grain — as plain values, with the tables everything that goes over them by name reads
 *        (the Render window's Post Processing tab, a project file's `postProcessing` object, the
 *        scripts' `post <key> <value>`).
 *
 * THE SETTINGS ARE THE SCENE'S, not a camera's: one set for every view and every render, kept by
 * the window like the lighting dials and the cartoon settings (remembered until the renderer
 * exists, undoable, saved in a project, back at these defaults with File → New). A scene camera
 * (scenecamera.h) keeps what belongs to the camera itself — its lens's projection and its white
 * balance; the two together are the picture's LOOK (cameralook.h: cameraLookOf), which the
 * viewport's composite and a render's finishing step apply alike, so the viewport is the preview
 * of what a render will be.
 *
 * SIX GROUPS, in the tab's order (cameralook.h has the arithmetic and the order they act in):
 *
 *   COLOR ADJUSTMENTS — exposure (in stops, on the picture's light), then, on the picture as it
 *     is SHOWN: brightness (a gamma), contrast (an S-curve about middle grey), highlights /
 *     shadows / whites / blacks (each lifts or lowers its own tonal range), saturation, vibrance
 *     (saturation that spares what is saturated already) and hue (a turn of every color).
 *   COLOR GRADING — a color LUT (a `.cube` file: lutPath, mixed in by lutStrength) and a tint for
 *     the shadows, the midtones and the highlights (white, or any grey, is no tint).
 *   LENS EFFECTS — distortion: barrel (+) or pincushion (-); chromaticAberration: color fringes
 *     toward the edges; the VIGNETTE: how dark the corners go, where the darkening is half way
 *     (a share of the half diagonal) and how soft its edge is; lensSoftness: a soft-focus lens's
 *     glow; lensFlare: ghosts and a halo from the picture's bright lights.
 *   BLOOM & GLARE — the BLOOM: light spilling round what is brighter than the threshold —
 *     bloomStrength is how much of it is added (0.35 is what the photoreal viewport has always
 *     drawn, and the default), bloomRadius how far it spreads (1 = as it always did),
 *     bloomThreshold the luminance it starts at (1 = white), bloomSoftness how gradually light
 *     above the threshold joins in (0.5 = as it always did: all of it one unit of luminance
 *     above), bloomTint its color. HALATION: a second, usually tighter and red glow round the
 *     same bright light — film's light bouncing back through the emulsion — with a strength, a
 *     radius and a tint of its own.
 *   IMAGE ENHANCEMENT — sharpness (and the radius, in pixels of a picture 1080 high, of the
 *     detail it sharpens), clarity (local contrast in the midtones), texture (fine detail made
 *     crisper, or smoothed away below 0) and dehaze (haze taken out, or added below 0).
 *   FILM GRAIN — filmGrain: a grain on the picture's light; grainSize how coarse it is (in
 *     pixels of a picture 1080 high); grainRoughness how harsh (0.5 = as it always was);
 *     coloredGrain: a grain of its own for each of red, green and blue.
 *
 * The bloom and the halation belong to the PHOTOREAL pictures (the PBR modes, the Rendered mode,
 * a Cycles render): the stylized modes author the colors they show and have no light above white
 * to bloom, and the cartoon renderer has a Glow of its own (toonsettings.h). Everything else is
 * every picture's.
 *
 * COLORS ARE STORED LINEAR, as every color of the scene is (the tab's swatch shows the display
 * color: properties/colorswatch.h).
 *
 * Qt-free, header only (std + GLM's vec3): a check tool that reads projects needs no object file
 * for it.
 */

#ifndef POSTSETTINGS_H
#define POSTSETTINGS_H

#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace pose {

struct PostSettings {
    // --- Color adjustments ---
    float exposure = 0.0f;   ///< -5..5 stops
    float brightness = 0.0f; ///< -1..1
    float contrast = 0.0f;   ///< -1..1
    float highlights = 0.0f; ///< -1..1
    float shadows = 0.0f;    ///< -1..1
    float whites = 0.0f;     ///< -1..1
    float blacks = 0.0f;     ///< -1..1
    float saturation = 1.0f; ///< 0 = grey .. 1 = as it is .. 2
    float vibrance = 0.0f;   ///< -1..1
    float hue = 0.0f;        ///< -180..180 degrees

    // --- Color grading ---
    std::string lutPath;            ///< a `.cube` file (UTF-8); empty = none
    float       lutStrength = 1.0f; ///< 0..1: how much of the LUT's picture is mixed in
    glm::vec3   shadowTint{1.0f};   ///< linear; white (or any grey) = no tint
    glm::vec3   midtoneTint{1.0f};
    glm::vec3   highlightTint{1.0f};

    // --- Lens effects ---
    float distortion = 0.0f;          ///< -1 = pincushion .. +1 = barrel
    float chromaticAberration = 0.0f; ///< 0..1
    float vignetteStrength = 0.0f;    ///< 0..1: how dark the corners go
    float vignetteRadius = 0.75f;     ///< where the darkening is half way, as a share of the half diagonal
    float vignetteSoftness = 0.5f;    ///< 0.01 = a hard edge .. 1 = a falloff from the middle on
    float lensSoftness = 0.0f;        ///< 0..1
    float lensFlare = 0.0f;           ///< 0..1

    // --- Bloom & glare ---
    float     bloomStrength = 0.35f;   ///< 0..2: how much of the bloom is added (0 = none)
    float     bloomRadius = 1.0f;      ///< 0.25..8: how far it spreads (1 = the kernel's own width)
    float     bloomThreshold = 1.0f;   ///< 0..4: the luminance the bloom starts at (1 = white)
    float     bloomSoftness = 0.5f;    ///< 0..1: the threshold's knee (0.5 = one unit of luminance wide)
    glm::vec3 bloomTint{1.0f};         ///< linear; white = the light's own color
    float     halationStrength = 0.0f; ///< 0..2
    float     halationRadius = 1.0f;   ///< 0.25..8, as bloomRadius
    glm::vec3 halationTint{1.0f, 0.1f, 0.027f}; ///< linear: film's orange-red

    // --- Image enhancement ---
    float sharpness = 0.0f;     ///< 0..1
    float sharpenRadius = 1.0f; ///< 0.5..3 pixels of a picture 1080 high
    float clarity = 0.0f;       ///< -1..1
    float texture = 0.0f;       ///< -1..1
    float dehaze = 0.0f;        ///< -1..1

    // --- Film grain ---
    float filmGrain = 0.0f;      ///< 0..1
    float grainSize = 1.0f;      ///< 1..4: a grain's size in pixels of a picture 1080 high
    float grainRoughness = 0.5f; ///< 0 = fine, mostly slight grains .. 1 = harsh
    bool  coloredGrain = false;  ///< a grain of its own per color channel

    bool operator==(const PostSettings& o) const {
        return exposure == o.exposure && brightness == o.brightness && contrast == o.contrast &&
               highlights == o.highlights && shadows == o.shadows && whites == o.whites && blacks == o.blacks &&
               saturation == o.saturation && vibrance == o.vibrance && hue == o.hue && lutPath == o.lutPath &&
               lutStrength == o.lutStrength && shadowTint == o.shadowTint && midtoneTint == o.midtoneTint &&
               highlightTint == o.highlightTint && distortion == o.distortion &&
               chromaticAberration == o.chromaticAberration && vignetteStrength == o.vignetteStrength &&
               vignetteRadius == o.vignetteRadius && vignetteSoftness == o.vignetteSoftness &&
               lensSoftness == o.lensSoftness && lensFlare == o.lensFlare && bloomStrength == o.bloomStrength &&
               bloomRadius == o.bloomRadius && bloomThreshold == o.bloomThreshold && bloomSoftness == o.bloomSoftness &&
               bloomTint == o.bloomTint && halationStrength == o.halationStrength &&
               halationRadius == o.halationRadius && halationTint == o.halationTint && sharpness == o.sharpness &&
               sharpenRadius == o.sharpenRadius && clarity == o.clarity && texture == o.texture && dehaze == o.dehaze &&
               filmGrain == o.filmGrain && grainSize == o.grainSize && grainRoughness == o.grainRoughness &&
               coloredGrain == o.coloredGrain;
    }
    bool operator!=(const PostSettings& o) const { return !(*this == o); }
};

/// One number of the settings, for everything that goes over them by name.
struct PostField {
    const char* key;                 ///< the project file's key and the scripts' name
    float PostSettings::*member;
    float min;                       ///< in the member's own units
    float max;
    float display;                   ///< the tab shows member × this (100 = a percentage)
    float step;                      ///< the tab's scrub step, in display units
    int   decimals;
};

/// The numbers in the Post Processing tab's order (which is the order its scrub rows are built
/// in, and so the scripts' `ui set post.field <n>`).
inline constexpr int       kPostFieldCount = 32;
inline constexpr PostField kPostFields[kPostFieldCount] = {
    // Color adjustments (0-9)
    {"exposure", &PostSettings::exposure, -5.0f, 5.0f, 1.0f, 0.05f, 2},
    {"brightness", &PostSettings::brightness, -1.0f, 1.0f, 100.0f, 1.0f, 0},
    {"contrast", &PostSettings::contrast, -1.0f, 1.0f, 100.0f, 1.0f, 0},
    {"highlights", &PostSettings::highlights, -1.0f, 1.0f, 100.0f, 1.0f, 0},
    {"shadows", &PostSettings::shadows, -1.0f, 1.0f, 100.0f, 1.0f, 0},
    {"whites", &PostSettings::whites, -1.0f, 1.0f, 100.0f, 1.0f, 0},
    {"blacks", &PostSettings::blacks, -1.0f, 1.0f, 100.0f, 1.0f, 0},
    {"saturation", &PostSettings::saturation, 0.0f, 2.0f, 100.0f, 1.0f, 0},
    {"vibrance", &PostSettings::vibrance, -1.0f, 1.0f, 100.0f, 1.0f, 0},
    {"hue", &PostSettings::hue, -180.0f, 180.0f, 1.0f, 1.0f, 0},
    // Color grading (10)
    {"lutStrength", &PostSettings::lutStrength, 0.0f, 1.0f, 100.0f, 1.0f, 0},
    // Lens effects (11-17)
    {"distortion", &PostSettings::distortion, -1.0f, 1.0f, 100.0f, 1.0f, 0},
    {"chromaticAberration", &PostSettings::chromaticAberration, 0.0f, 1.0f, 100.0f, 1.0f, 0},
    {"vignetteStrength", &PostSettings::vignetteStrength, 0.0f, 1.0f, 100.0f, 1.0f, 0},
    {"vignetteRadius", &PostSettings::vignetteRadius, 0.1f, 1.5f, 100.0f, 1.0f, 0},
    {"vignetteSoftness", &PostSettings::vignetteSoftness, 0.01f, 1.0f, 100.0f, 1.0f, 0},
    {"lensSoftness", &PostSettings::lensSoftness, 0.0f, 1.0f, 100.0f, 1.0f, 0},
    {"lensFlare", &PostSettings::lensFlare, 0.0f, 1.0f, 100.0f, 1.0f, 0},
    // Bloom & glare (18-23)
    {"bloomStrength", &PostSettings::bloomStrength, 0.0f, 2.0f, 100.0f, 1.0f, 0},
    {"bloomRadius", &PostSettings::bloomRadius, 0.25f, 8.0f, 100.0f, 5.0f, 0},
    {"bloomThreshold", &PostSettings::bloomThreshold, 0.0f, 4.0f, 100.0f, 5.0f, 0},
    {"bloomSoftness", &PostSettings::bloomSoftness, 0.0f, 1.0f, 100.0f, 1.0f, 0},
    {"halationStrength", &PostSettings::halationStrength, 0.0f, 2.0f, 100.0f, 1.0f, 0},
    {"halationRadius", &PostSettings::halationRadius, 0.25f, 8.0f, 100.0f, 5.0f, 0},
    // Image enhancement (24-28)
    {"sharpness", &PostSettings::sharpness, 0.0f, 1.0f, 100.0f, 1.0f, 0},
    {"sharpenRadius", &PostSettings::sharpenRadius, 0.5f, 3.0f, 1.0f, 0.1f, 1},
    {"clarity", &PostSettings::clarity, -1.0f, 1.0f, 100.0f, 1.0f, 0},
    {"texture", &PostSettings::texture, -1.0f, 1.0f, 100.0f, 1.0f, 0},
    {"dehaze", &PostSettings::dehaze, -1.0f, 1.0f, 100.0f, 1.0f, 0},
    // Film grain (29-31)
    {"filmGrain", &PostSettings::filmGrain, 0.0f, 1.0f, 100.0f, 1.0f, 0},
    {"grainSize", &PostSettings::grainSize, 1.0f, 4.0f, 1.0f, 0.1f, 1},
    {"grainRoughness", &PostSettings::grainRoughness, 0.0f, 1.0f, 100.0f, 1.0f, 0},
};

/// One color of the settings.
struct PostColor {
    const char* key;
    glm::vec3 PostSettings::*member;
};

/// The colors in the tab's order (the order its swatches are built in: `ui click post.color <n>`).
inline constexpr int       kPostColorCount = 5;
inline constexpr PostColor kPostColors[kPostColorCount] = {
    {"shadowTint", &PostSettings::shadowTint},       {"midtoneTint", &PostSettings::midtoneTint},
    {"highlightTint", &PostSettings::highlightTint}, {"bloomTint", &PostSettings::bloomTint},
    {"halationTint", &PostSettings::halationTint},
};

/// The keys of the two settings that are neither a number nor a color (a project file's, the
/// scripts').
inline constexpr const char* kPostLutKey = "lut";
inline constexpr const char* kPostColoredGrainKey = "coloredGrain";

/// The field named @p key (case-sensitive), or nullptr.
inline const PostField* postField(const char* key) {
    for (const PostField& field : kPostFields) {
        if (std::strcmp(key, field.key) == 0) {
            return &field;
        }
    }
    return nullptr;
}

/// The color named @p key (case-sensitive), or nullptr.
inline const PostColor* postColor(const char* key) {
    for (const PostColor& color : kPostColors) {
        if (std::strcmp(key, color.key) == 0) {
            return &color;
        }
    }
    return nullptr;
}

/// Every value brought into its range (a file's, a script's); one that is no number is the
/// default. A color's channels are held to 0..1.
inline PostSettings clampedPostSettings(PostSettings s) {
    const PostSettings fresh;
    for (const PostField& field : kPostFields) {
        const float value = s.*field.member;
        s.*field.member = std::clamp(std::isfinite(value) ? value : fresh.*field.member, field.min, field.max);
    }
    for (const PostColor& color : kPostColors) {
        glm::vec3&       c = s.*color.member;
        const glm::vec3& d = fresh.*color.member;
        c.x = std::clamp(std::isfinite(c.x) ? c.x : d.x, 0.0f, 1.0f);
        c.y = std::clamp(std::isfinite(c.y) ? c.y : d.y, 0.0f, 1.0f);
        c.z = std::clamp(std::isfinite(c.z) ? c.z : d.z, 0.0f, 1.0f);
    }
    return s;
}

/// THE POST PROCESSING SWITCHED OFF: every setting doing nothing — the defaults with the bloom's
/// strength at 0 (the default bloom is the one setting that acts by itself). A picture under it
/// is the picture as rendered: what the Render window's Compare shows on the Post Processing tab
/// ("before post processing").
inline PostSettings postSettingsOff() {
    PostSettings off;
    off.bloomStrength = 0.0f;
    return off;
}

} // namespace pose

#endif // POSTSETTINGS_H
