// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonsettings.h
 * @brief THE CARTOON RENDERER'S SETTINGS — the plain-data contract between the Cartoon tab (Qt)
 *        and the renderer (Qt-free): how the "Cartoon Shaded" viewport mode and a Cartoon render
 *        draw the scene.
 *
 * One set of values drives both — the viewport mode IS the preview of the render — and it is the
 * scene's (saved in a project, undoable), like the lighting dials. Most of it is shader-side: a
 * change is a uniform write, and nothing is rebuilt. FOUR VALUES ARE BAKED INTO THE CARTOON MAPS
 * (toonmap.h: a base color map repainted on the CPU) and re-make them when they change — a third
 * of a second a map, one at a time off the GUI thread, the largest first: colorMerge (every
 * map), boldFeatures (every map but an eye's), irisCustom and irisColor (the eyes' maps alone).
 *
 * WHAT THE PICTURE IS MADE OF (mesh.frag's mode 5 and the four line passes: toonedge.frag and
 * toonline.frag for the outlines, creases and texture lines; toonfeature.frag and toonthin.frag
 * for the feature lines, which have a width of their own):
 *
 *   THE SHADING. The key light's half-Lambert, cut by its cast shadows, is QUANTIZED into `steps`
 *   tones: the lit tone is the surface's own color, the shadow tone that color through
 *   `shadowTint` (shadows shift hue, they do not go grey), further steps subdivide the shadow.
 *   `cartoon` — the Cartoon Level — is how far the picture goes from the realistic one: at 0 the
 *   texture keeps its detail and the light falls off smoothly; rising, the texture gives way to
 *   its CARTOON MAP (scene/toonmap.h: the map repainted once, on the CPU — colors that are
 *   nearly alike melted into flat areas, the border between colors that really differ drawn
 *   sharp; `colorMerge` says how different that is), the fine relief of the normal and bump maps
 *   fades, and the light hardens into its steps. `saturation` is the picture's vividness — and
 *   below 1 the WHOLE picture's: the ink and the paper lose their color with the surfaces
 *   (toonInk, toonPaper), down to a grey picture at 0.
 *
 *   THE SHADOW'S DRAWING. Solid, or as a printed pattern on the screen: halftone dots or
 *   hatching, sized by how deep in shadow the surface is.
 *
 *   THE LINES. Drawn after the scene, from what the scene pass recorded per pixel (depth, normal,
 *   cartooned color): OUTLINES where one surface stands in front of another or of the backdrop,
 *   CREASES where a surface folds, TEXTURE lines where its painted color changes (brows, lips, a
 *   garment's print). Their width is in pixels OF A 1080-PIXEL-HIGH PICTURE and scales with the
 *   picture, so a render at any size has the viewport's proportions.
 *
 *   THE FILL. 1 = the colors; toward 0 they give way to `paper` — at 0 the picture is a line
 *   drawing, its shadows (if any) in the line color.
 *
 * Colors are LINEAR RGB (the tab's swatches convert). Qt-free, std + GLM.
 */

#ifndef TOONSETTINGS_H
#define TOONSETTINGS_H

#include <glm/glm.hpp>

#include <string>

namespace pose {

/// How the shadow tone is drawn (ToonSettings::pattern).
enum class ToonPattern {
    Solid = 0,    ///< a flat tone
    Halftone = 1, ///< printed dots, larger the deeper the shadow
    Hatching = 2, ///< pen strokes, crossed in the deepest shadow
    Pencil = 3,   ///< the WHOLE picture in pencil: every tone as graphite strokes on the paper, not the shadow alone
    Count
};

struct ToonSettings {
    // --- The shading ---
    float cartoon = 0.85f;        ///< THE CARTOON LEVEL, 0..1: 0 = textured and smoothly lit, 1 = flat color in hard steps.
    float colorMerge = 0.35f;     ///< 0..1: how different two colors of a texture must be to stay apart (low: fainter features keep their edge).
    float saturation = 1.1f;      ///< 0..2: the colors' vividness (1 = as painted, 0 = a grey picture: toonInk / toonPaper follow it down).
    float boldFeatures = 0.5f;    ///< 0..1: how far what a texture paints clearly darker than its surroundings — brows, a lash line, a tattoo — is drawn in darker still (0 = as painted).
    float steps = 2.0f;           ///< Tones the light is cut into, 1..5 (1 = no shading at all).
    float shadowSize = 0.56f;     ///< 0..1: how much of the form is in shadow (0.5 = the terminator where the surface turns from the light).
    float softness = 0.04f;       ///< 0..1: the width of the border between two tones (0 = a hard edge).
    float shadowStrength = 0.8f;  ///< 0..1: how far the shadow tone goes toward the tint (0 = no shadow).
    glm::vec3 shadowTint{0.36f, 0.30f, 0.50f}; ///< What the surface's color is multiplied by in full shadow (linear).
    float castShadows = 1.0f;     ///< 0..1: the key light's cast shadows (a chin on the neck, an arm on the body).
    float highlights = 0.4f;      ///< 0..1: the stepped highlight on glossy surfaces.
    float rim = 0.2f;             ///< 0..1: a light edge on the lit side's contour.
    int   pattern = 0;            ///< A ToonPattern.
    float patternScale = 1.0f;    ///< 0.25..4: the pattern's size (1 = a 7-pixel cell on a 1080-pixel-high picture).
    float patternAngle = 45.0f;   ///< Degrees, 0..180: the way the pattern's strokes run (a dot screen's rows), up from the horizontal.

    // --- The lines ---
    bool  lines = true;
    float lineWidth = 1.8f;       ///< Pixels on a 1080-pixel-high picture, 0.25..12.
    glm::vec3 lineColor{0.012f, 0.010f, 0.016f}; ///< linear
    float lineTint = 0.5f;        ///< 0..1: how far a line takes the (darkened) color of the surface it outlines.
    float outline = 0.6f;         ///< 0..1 sensitivity: lines where a surface stands in front of another (0 = none).
    float crease = 0.45f;         ///< 0..1 sensitivity: lines where a surface folds (0 = none).
    float textureLines = 0.35f;   ///< 0..1 sensitivity: lines where the painted color changes (0 = none).
    float featureLines = 0.5f;    ///< 0..1 sensitivity: the FEATURE LINES — round the eyes, along the folds of a form (an ear, the wing of a nose, under a breast, a navel), round fainter painted features (lips, an areola); 0 = none.
    float featureWidth = 0.85f;   ///< The feature lines' own width: pixels on a 1080-pixel-high picture, 0.25..12. (0.85 at the user's word: at 1.2, the first default, the features read "a bit too thick" beside the contour.)

    // --- The fill, the paper, the glow ---
    float fill = 1.0f;            ///< 1 = the colors, 0 = the paper (a line drawing).
    bool  paperBackground = false; ///< The backdrop is the paper color (off = the viewport's own).
    glm::vec3 paper{1.0f, 1.0f, 1.0f}; ///< linear
    float glow = 0.0f;            ///< 0..1: a soft bloom of the brightest areas.

    // --- The eyes ---
    /// The irises are drawn in irisColor (linear) in place of the color their texture gives
    /// them. The CHARACTER's, not a style's: a style leaves both as they are (toonStyle).
    bool      irisCustom = false;
    glm::vec3 irisColor{0.0513f, 0.2140f, 0.6038f}; ///< linear (display 0.25, 0.50, 0.80: a clear blue)

    bool operator==(const ToonSettings& o) const;
    bool operator!=(const ToonSettings& o) const { return !(*this == o); }
};

/// The switch a setting DOES NOTHING WITHOUT: the tab greys such a setting's row while the
/// switch is off (its value kept, no edit taken), so which rows go with which switch is said in
/// the tables below and not in the tab's code.
enum class ToonGate {
    None,       ///< always live
    Lines,      ///< live while ToonSettings::lines is on: the lines' widths and sensitivities, the line color
    Pattern,    ///< live while the shadow has a pattern (ToonSettings::pattern is not Solid): its size and angle
    IrisCustom, ///< live while ToonSettings::irisCustom is on: the iris color
};
/// Whether a setting gated by @p gate does anything under @p settings.
bool toonGateOpen(const ToonSettings& settings, ToonGate gate);

/// One scalar setting, for everything that goes over them by name: the tab's rows, a project
/// file's keys, the scripts' `toon <key> <value>`.
struct ToonField {
    const char* key;                 ///< the project file's key and the scripts' name
    float ToonSettings::*member;
    float min;                       ///< in the member's own units
    float max;
    float display;                   ///< the tab shows member × this (100 = a percentage)
    float step;                      ///< the tab's scrub step, in display units
    int   decimals;
    bool  wholeCount = false;        ///< a count of whole things (the tones): the tab's scrub has no fine step
    ToonGate gate = ToonGate::None;  ///< the switch the tab greys the row with
};
inline constexpr int kToonFieldCount = 22;
extern const ToonField kToonFields[kToonFieldCount];
/// The field named @p key (case-sensitive), or nullptr.
const ToonField* toonField(const std::string& key);

/// One color setting.
struct ToonColor {
    const char* key;
    glm::vec3 ToonSettings::*member;
    ToonGate gate = ToonGate::None; ///< the switch the tab greys the row with
};
inline constexpr int kToonColorCount = 4;
extern const ToonColor kToonColors[kToonColorCount];
const ToonColor* toonColor(const std::string& key);

/// THE STYLES: named starting points that set every value at once (the tab's Style picker).
/// Index 0 is ToonSettings' own defaults.
inline constexpr int kToonPresetCount = 11;
extern const char* const kToonPresetNames[kToonPresetCount];
ToonSettings toonPreset(int index);
/// The style @p index over @p current: every value the style's, the EYES' settings current's
/// own — an iris's color is the character's, and picking another style must not undo it.
ToonSettings toonStyle(int index, const ToonSettings& current);
/// The preset @p settings equals, or -1 (the picker then says "Custom").
int toonPresetOf(const ToonSettings& settings);

/// Every value brought into its range (a file's, a script's).
ToonSettings clampedToonSettings(ToonSettings settings);

/// THE INK AND THE PAPER AS DRAWN: the line color and the paper color, taken toward grey with
/// the Saturation where that is under 1 — so at Saturation 0 the WHOLE picture is grey, a low
/// one a low-color picture: the surfaces are greyed by the shader, and a blue ink or a cream
/// paper over grey surfaces is no greyscale drawing. Above 1 they are as chosen (a swatch is the
/// color it shows). Every reader of the two colors goes through these.
glm::vec3 toonInk(const ToonSettings& settings);
glm::vec3 toonPaper(const ToonSettings& settings);

/// How a picture @p heightPx pixels high scales what is sized in "pixels of a 1080-pixel-high
/// picture" — the lines' width and taps, the pattern's cell: the picture's height over 1080
/// (never under 0.6: a small viewport's lines stay visible).
float toonPixelScale(float heightPx);

} // namespace pose

#endif // TOONSETTINGS_H
