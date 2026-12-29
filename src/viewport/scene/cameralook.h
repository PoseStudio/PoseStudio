// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file cameralook.h
 * @brief THE PICTURE'S LOOK: what the camera and the post processing do to a finished picture —
 *        as numbers a shader and a processor loop both read, and the processor's side of it.
 *
 * Two things change a picture after the scene is drawn, and no geometry or light in it. THE
 * CAMERA looked through (scenecamera.h): its WHITE BALANCE and — for a FISHEYE lens — the bend
 * of the picture itself. THE SCENE'S POST PROCESSING (postsettings.h, the Render window's Post
 * Processing tab): COLOR ADJUSTMENTS, COLOR GRADING, the LENS EFFECTS, BLOOM AND GLARE, IMAGE
 * ENHANCEMENT and the FILM GRAIN, the same for every view and every render. Together they are
 * one CameraLook (cameraLookOf). What a lens and a sensor do acts on the picture's LINEAR LIGHT
 * BEFORE THE TONE MAP (steps 1 to 8 below); what a colorist does acts on the picture AS IT IS
 * SHOWN, after it (step 9). It is applied in two places that must agree:
 *
 *   - THE VIEWPORT (every shading mode, the Rendered mode, a Cartoon render): the composite
 *     shader, as it reads the scene's picture (shaders/composite.frag — its lens block is this
 *     file's arithmetic, constant for constant);
 *   - A CYCLES RENDER: applyCameraLook(), on the engine's finished linear picture, with the
 *     bloom made of that picture by makePictureBloom() (the viewport's bloom chain on the
 *     processor: rendering/postprocess.h).
 *
 * THE UNITS are "lens units": the picture's middle is (0, 0) and its LARGER half side is 1, so a
 * landscape picture reaches (±1, ±height / width) and the same lens draws the same circle in a
 * picture of any shape. In order, for each pixel of the picture:
 *
 *   1. DISTORTION moves the place the pixel is read from along its radius: barrel (k > 0) reads
 *      further in toward the middle than the pixel stands — the middle swells — pincushion
 *      (k < 0) the other way; normalised so that the frame stays filled (the corners keep their
 *      place under barrel, the middles of the shorter sides under pincushion).
 *   2. A FISHEYE bends it: the pixel at radius r sees the direction theta off the lens's axis
 *      with sin(theta / 2) = r x share (an equisolid lens; share = sensor / 4 focal), and is read
 *      from the SOURCE picture — a wide perspective picture, which is what the renderers draw —
 *      where that direction lies in it (tan(theta) / sourceTan). A direction the source does not
 *      hold is black: the dark surround of a fisheye, and everything further than the widest
 *      perspective picture there is (fisheyeSourceTan).
 *   3. CHROMATIC ABERRATION reads red a little further out and blue a little further in.
 *   4. SOFTNESS mixes in a blurred copy (a soft-focus lens's glow over a sharp picture).
 *   5. FLARE adds ghosts of the picture's bright lights, mirrored through its middle, and a halo.
 *   6. IMAGE ENHANCEMENT multiplies the light by a gain read off the picture's own LUMINANCE at
 *      the place it is read from: SHARPNESS by how the pixel stands to the mean of a ring round
 *      it, TEXTURE by how it stands to a small blur of the picture, CLARITY by how that small
 *      blur stands to a large one (in the midtones) — ratios, so a color keeps its hue and no
 *      light goes negative — and DEHAZE takes out (or adds) a veil as bright as the large blur's
 *      least channel.
 *   7. BLOOM adds the blurred light of what is brighter than its threshold (read at the same
 *      bent place, so it bends with the picture), in its tint, and HALATION a second glow of the
 *      same bright light at a radius and in a tint of its own.
 *   8. EXPOSURE and WHITE BALANCE multiply by their gains, the VIGNETTE darkens toward the
 *      corners, and the FILM GRAIN multiplies by a noise fixed on the picture's pixels (grainAt).
 *   9. THE GRADE, on the display values (0..1) the tone map and the display curve make of that
 *      light (gradeDisplay): brightness (a gamma), contrast (an S-curve about a half),
 *      highlights / shadows / whites / blacks (a shift of each tonal range), saturation and
 *      vibrance, hue (a turn about the grey axis), the three tints, and last the COLOR LUT
 *      (colorlut.h), mixed in by its strength. The processor's applier takes the light to
 *      display values and back to do it (so light above what the tone map shows as white is
 *      held to that white once a grade is on).
 *
 * Qt-free (std + GLM).
 */

#ifndef CAMERALOOK_H
#define CAMERALOOK_H

#include "postsettings.h"
#include "scenecamera.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace pose {

struct ColorLut;

/// Everything of a picture's look, as the numbers the two appliers read (the file comment).
/// A default one is NO look: a picture goes through it unchanged (and has no bloom).
struct CameraLook {
    glm::vec3 whiteBalance{1.0f};      ///< gains on the picture's linear light
    float     distortion = 0.0f;       ///< k: > 0 barrel, < 0 pincushion (kDistortion* below)
    float     chromatic = 0.0f;        ///< the red and blue pictures' scale apart from green's
    float     fisheyeShare = 0.0f;     ///< sensor / (4 focal); 0 = no fisheye
    float     fisheyeSourceTan = 0.0f; ///< tan of half the SOURCE picture's field of view (its larger side)
    float     softness = 0.0f;         ///< 0..1
    float     flare = 0.0f;            ///< 0..1
    float     vignette = 0.0f;         ///< 0..1: how dark the corners go
    float     vignetteRadius = 0.75f;  ///< where it is half way, as a share of the half diagonal
    float     vignetteSoftness = 0.5f; ///< 0.01 a hard edge .. 1 from the middle on
    float     grain = 0.0f;            ///< 0..1: the film grain's strength
    float     grainSize = 1.0f;        ///< a grain's size in pixels of a picture 1080 high
    float     bloom = 0.0f;            ///< how much of the bloom is added (0 = none)
    float     bloomRadius = 1.0f;      ///< its width, as a multiple of the blur kernel's own (util/bloompasses.h)
    float     bloomThreshold = 1.0f;   ///< the luminance it starts at
    float     bloomKnee = 1.0f;        ///< how far above the threshold all of the light is kept
    glm::vec3 bloomTint{1.0f};         ///< the bloom's color (white = the light's own)
    float     halation = 0.0f;         ///< how much of the halation is added (0 = none)
    float     halationRadius = 1.0f;   ///< its width, as bloomRadius
    glm::vec3 halationTint{1.0f};      ///< its color
    float     exposure = 1.0f;         ///< a gain on the picture's linear light (2 ^ stops)
    // THE GRADE (step 9), in the tab's own units; gradeTermsOf makes the numbers both appliers use.
    float     brightness = 0.0f;       ///< -1..1
    float     contrast = 0.0f;         ///< -1..1
    float     highlights = 0.0f;       ///< -1..1
    float     shadows = 0.0f;          ///< -1..1
    float     whites = 0.0f;           ///< -1..1
    float     blacks = 0.0f;           ///< -1..1
    float     saturation = 1.0f;       ///< 0..2
    float     vibrance = 0.0f;         ///< -1..1
    float     hue = 0.0f;              ///< degrees
    glm::vec3 shadowTint{0.0f};        ///< what is added to the shadows' display color (zero = no tint)
    glm::vec3 midtoneTint{0.0f};
    glm::vec3 highlightTint{0.0f};
    std::shared_ptr<const ColorLut> lut; ///< the color LUT (null = none)
    float     lutStrength = 0.0f;      ///< 0..1: how much of the LUT's picture is mixed in
    // IMAGE ENHANCEMENT (step 6)
    float     sharpness = 0.0f;        ///< 0..1
    float     sharpenRadius = 1.0f;    ///< pixels of a picture 1080 high
    float     clarity = 0.0f;          ///< -1..1
    float     texture = 0.0f;          ///< -1..1
    float     dehaze = 0.0f;           ///< -1..1
    // THE GRAIN's character
    float     grainPower = 1.0f;       ///< the grain's noise is raised to this (1 = as it is; under 1 harsher)
    bool      grainColored = false;    ///< a noise of its own per color channel

    /// Whether the picture is read anywhere but where it stands (a pick or a mask made on the
    /// unbent picture is then somewhere else).
    bool warps() const { return distortion != 0.0f || fisheyeShare > 0.0f; }
    /// Whether the lens does anything (white balance aside).
    bool lens() const {
        return warps() || chromatic != 0.0f || softness > 0.0f || flare > 0.0f || vignette > 0.0f;
    }
    bool balanced() const { return whiteBalance != glm::vec3(1.0f); }
    bool grainy() const { return grain > 0.0f; }
    bool exposed() const { return exposure != 1.0f; }
    /// Whether step 9 does anything.
    bool grades() const {
        return brightness != 0.0f || contrast != 0.0f || highlights != 0.0f || shadows != 0.0f || whites != 0.0f ||
               blacks != 0.0f || saturation != 1.0f || vibrance != 0.0f || hue != 0.0f || shadowTint != glm::vec3(0.0f) ||
               midtoneTint != glm::vec3(0.0f) || highlightTint != glm::vec3(0.0f) || (lut != nullptr && lutStrength > 0.0f);
    }
    /// Whether step 6 does anything, and whether it needs the picture's two blurred copies.
    bool enhances() const { return sharpness > 0.0f || details(); }
    bool details() const { return clarity != 0.0f || texture != 0.0f || dehaze != 0.0f; }
    /// Whether applyCameraLook changes a picture handed to it with no bloom.
    bool any() const { return lens() || balanced() || grainy() || exposed() || grades() || enhances(); }
    /// Whether the picture has a bloom (the viewport's bloom chain runs; a render's is made).
    bool blooms() const { return bloom > 0.0f; }
    /// Whether it has a halation (a second chain off the same bright light).
    bool halates() const { return halation > 0.0f; }
    /// Whether anything glows: the bright light is taken out of the picture and blurred.
    bool glows() const { return blooms() || halates(); }

    bool operator==(const CameraLook& o) const {
        return whiteBalance == o.whiteBalance && distortion == o.distortion && chromatic == o.chromatic &&
               fisheyeShare == o.fisheyeShare && fisheyeSourceTan == o.fisheyeSourceTan && softness == o.softness &&
               flare == o.flare && vignette == o.vignette && vignetteRadius == o.vignetteRadius &&
               vignetteSoftness == o.vignetteSoftness && grain == o.grain && grainSize == o.grainSize && bloom == o.bloom &&
               bloomRadius == o.bloomRadius && bloomThreshold == o.bloomThreshold && bloomKnee == o.bloomKnee &&
               bloomTint == o.bloomTint && halation == o.halation && halationRadius == o.halationRadius &&
               halationTint == o.halationTint && exposure == o.exposure && brightness == o.brightness &&
               contrast == o.contrast && highlights == o.highlights && shadows == o.shadows && whites == o.whites &&
               blacks == o.blacks && saturation == o.saturation && vibrance == o.vibrance && hue == o.hue &&
               shadowTint == o.shadowTint && midtoneTint == o.midtoneTint && highlightTint == o.highlightTint &&
               lut == o.lut && lutStrength == o.lutStrength && sharpness == o.sharpness &&
               sharpenRadius == o.sharpenRadius && clarity == o.clarity && texture == o.texture && dehaze == o.dehaze &&
               grainPower == o.grainPower && grainColored == o.grainColored;
    }
    bool operator!=(const CameraLook& o) const { return !(*this == o); }
};

// --- The constants both appliers use (composite.frag carries the same numbers) ---

inline constexpr float kDistortionBarrel = 0.30f;     ///< k at Lens Distortion +100 %
inline constexpr float kDistortionPincushion = 0.15f; ///< -k at -100 % (the map stays one-to-one: k > -1/3)
inline constexpr float kChromaticMost = 0.008f;       ///< the scale difference at Chromatic Aberration 100 %
inline constexpr float kSoftnessRadius = 0.010f;      ///< the glow's radius in lens units at softness 0 …
inline constexpr float kSoftnessRadiusMore = 0.030f;  ///< … and how much softness 1 adds
inline constexpr float kSoftnessMix = 0.7f;           ///< how much of the blurred copy softness 1 mixes in
inline constexpr float kFlareGain = 0.35f;            ///< the flare's light at Lens Flare 100 %
/// The luminance (linear light, as exposed) a light begins to flare at, and flares in full from.
/// Lit skin stays under the first at an ordinary exposure (a figure must not ghost herself); a
/// panorama's lamp or sun, a highlight and a glowing material are over it.
inline constexpr float kFlareFrom = 0.6f;
inline constexpr float kFlareFull = 1.2f;
/// How far the grain moves a pixel's light at Film Grain 100 %: the light is multiplied by
/// 1 + this x a noise in -1..1 (a triangular one: most grains are slight).
inline constexpr float kGrainMost = 0.5f;
/// THE GRADE's constants. Whites and Blacks at a slider's end shift the display value by this
/// much at white and at black (they set where the picture clips: +Whites and -Blacks do clip).
inline constexpr float kGradeRangeShift = 0.2f;
/// Shadows and Highlights at a slider's end shift it by this much where their range is strongest
/// (a quarter of the way up; three quarters). Just under 27 / 256, so that the tone curve never
/// turns back on itself: Shadows at -100 darkens the dark tones and crushes none of them to black.
inline constexpr float kGradeToneShift = 0.105f;
/// 256 / 27: what makes Y (1 - Y)^3 one at its peak (the shadows' and highlights' bump).
inline constexpr float kGradeBumpPeak = 9.481481f;
/// How far a fully saturated tint moves its range's color (a share of the tint's distance from grey).
inline constexpr float kGradeTintMost = 0.5f;
/// IMAGE ENHANCEMENT's constants: the powers the luminance ratios are raised to at a slider's
/// end, and the luminance added to both sides of a ratio (so that black over black is one).
///
/// EACH RATIO IS EDGE-AWARE: its logarithm d is taken as d / (1 + (d / soft)^2), so a small
/// difference — skin's pores, a fabric's weave, a soft shadow — counts in full and a LARGE one,
/// a silhouette against its backdrop, counts for little (the most a ratio comes to is
/// exp(soft / 2)). Without it every slider drew a halo round the figure: a black line outside
/// her outline under Sharpness, a glow under Clarity, a blurred outline under a negative
/// Texture (looked at, 2026-12-28). `soft` is per slider: Texture works on the finest
/// differences, Clarity on broader ones, Sharpness keeps most of an edge.
inline constexpr float kSharpenGain = 1.2f;
inline constexpr float kTextureGain = 0.8f;
inline constexpr float kClarityGain = 1.0f;
inline constexpr float kSharpenSoft = 0.7f;
inline constexpr float kTextureSoft = 0.35f;
inline constexpr float kClaritySoft = 0.6f;
inline constexpr float kDetailFloor = 1.0e-3f;
/// The picture's two blurred copies: the small one is the first pass of a bloom of the large
/// one's radius (util/bloompasses.h), at half the picture's size like the bloom's own.
inline constexpr float kDetailLargeRadius = 8.0f;
/// How much of the veil Dehaze 100 % takes out, and how far Dehaze -100 % goes toward white.
inline constexpr float kDehazeMost = 0.6f;
inline constexpr float kHazeMost = 0.4f;
/// Colored grain: the green and the blue channel's noise is the grain this many cells away.
inline constexpr float kGrainGreenX = 113.0f;
inline constexpr float kGrainGreenY = 71.0f;
inline constexpr float kGrainBlueX = 229.0f;
inline constexpr float kGrainBlueY = 157.0f;
/// The widest perspective picture a fisheye is bent from: tan of half its larger side's field of
/// view (71.6 degrees — 143 across). Past it a rasterized perspective picture is all stretch.
inline constexpr float kFisheyeSourceTanMost = 3.0f;
/// sin(theta / 2) a fisheye pixel may ask for at most: theta under a right angle, whose tangent
/// a perspective source can still hold.
inline constexpr float kFisheyeShareMost = 0.7f;

/// The gains that make light of @p kelvin (and @p tint, -1 green .. +1 magenta) neutral in a
/// scene whose own light is neutral at kCameraDaylightK: (1, 1, 1) — exactly — at that
/// temperature and no tint; set lower (a tungsten lamp's) the picture turns blue, higher warm.
/// The gains keep the picture's luminance (0.2126, 0.7152, 0.0722 of them sum to 1).
glm::vec3 whiteBalanceGains(float kelvin, float tint);

/// tan of half the field of view (the picture's larger side) of the perspective SOURCE picture a
/// fisheye camera's picture is bent from: wide enough for the corner of a square picture, and no
/// wider than kFisheyeSourceTanMost. (0 for a camera that is no fisheye.)
float fisheyeSourceTan(const SceneCamera& camera);

/// THE LOOK of a picture seen through @p camera (null: one of the viewport's own views, which
/// has no white balance and no fisheye) under the scene's post processing @p post.
CameraLook cameraLookOf(const SceneCamera* camera, const PostSettings& post);
/// @p look with the post processing replaced by @p post: the camera's share of it — the white
/// balance and a fisheye's bend — kept. (What a picture made through a camera looks like under
/// other post processing settings; with a default PostSettings, the camera's share alone.)
CameraLook lookWithPost(const CameraLook& look, const PostSettings& post);

/// THE GRADE AS NUMBERS (the file comment's step 9), made of a look once and read by both
/// appliers — the processor's loop and, through the renderer, composite.frag's grade block.
struct GradeTerms {
    float     gamma = 1.0f;      ///< brightness: the display value is raised to this
    float     power = 1.0f;      ///< contrast: the S-curve's power (1 = a straight line)
    float     highlights = 0.0f; ///< the shift at each range's peak, in display units
    float     shadows = 0.0f;
    float     whites = 0.0f;
    float     blacks = 0.0f;
    float     saturation = 1.0f;
    float     vibrance = 0.0f;
    bool      turnsHue = false;
    glm::vec3 hue[3] = {glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f)}; ///< rows
    glm::vec3 shadowTint{0.0f};
    glm::vec3 midtoneTint{0.0f};
    glm::vec3 highlightTint{0.0f};
};
GradeTerms gradeTermsOf(const CameraLook& look);
/// The display color @p e (0..1) graded by @p terms: everything of step 9 but the LUT.
glm::vec3 gradeDisplay(const GradeTerms& terms, glm::vec3 e);
/// All of step 9 for one display color under @p look (the LUT included).
glm::vec3 gradedDisplay(const CameraLook& look, const glm::vec3& e);
/// What a tint color (linear, as the settings keep it) adds to its range's display color: its
/// display color's distance from the grey of its own brightness, by kGradeTintMost. Zero —
/// exactly — for white and every grey.
glm::vec3 tintOffset(const glm::vec3& linearTint);

/// THE FILM GRAIN's noise, -1..1, at the pixel whose centre is (@p px, @p py) (pixels from the
/// picture's top left) for grains @p cell pixels across: fixed on the pixels (the same picture
/// has the same grain every time), one value a pixel for a cell of 1, a smooth blend of the
/// four nearest grains for a larger one. composite.frag's grainAt is this function, integer for
/// integer.
float grainAt(float px, float py, float cell);
/// A grain's size in pixels of a picture @p height pixels high (grainSize is in pixels of one
/// 1080 high), never under a pixel.
float grainCell(float grainSize, float height);

/// THE BLOOM OF A FINISHED PICTURE: the blurred light of what is brighter than the threshold, as
/// a small picture of its own (three floats a pixel, top row first) that applyCameraLook reads
/// between its pixels and adds. Made by makePictureBloom, the processor's twin of the viewport's
/// bloom chain (shaders/bloombright.frag and bloomblur.frag: the same soft knee, the same nine
/// taps, the same passes — util/bloompasses.h).
struct PictureBloom {
    std::vector<float> rgb;
    int                width = 0;
    int                height = 0;
    float              strength = 0.0f;    ///< how much of it is added (1 where the tints and strengths are in rgb already)
    bool               asCoverage = false; ///< a picture with coverage: the light added counts as covered (it would not be seen otherwise)

    bool      empty() const { return rgb.empty() || strength <= 0.0f; }
    glm::vec3 at(const glm::vec2& uv) const;
};
/// The bloom of the picture @p rgba (@p width x @p height, four floats a pixel, linear light as
/// exposed, a transparent picture's color premultiplied) under @p look's bloom settings. Empty
/// where the look has no bloom. Rows in parallel.
PictureBloom makePictureBloom(const float* rgba, int width, int height, const CameraLook& look);

/// THE SAME IN TWO STEPS, for a picture whose bloom is made again when the settings change (a
/// finished render: RenderSession::relook): the picture reduced to the bloom's own size ONCE
/// (makeBloomSource — a small picture, three floats a pixel), and the bloom made of that for a
/// look (bloomOfSource: the threshold and the blur). makePictureBloom is the two together.
struct BloomSource {
    std::vector<float> rgb;
    int                width = 0;
    int                height = 0;
    bool               empty() const { return rgb.empty(); }
};
BloomSource  makeBloomSource(const float* rgba, int width, int height);
PictureBloom bloomOfSource(const BloomSource& source, const CameraLook& look);

/// Where the picture's pixel at @p uv (0..1 across, 0..1 down) is READ FROM under @p look, for a
/// picture @p width by @p height: its place in the source picture. False where it reads nothing
/// (a fisheye's dark surround; @p source is then @p uv). With no warp, @p uv itself.
bool lensSourceUv(const CameraLook& look, float width, float height, const glm::vec2& uv, glm::vec2& source);

/// The inverse: where the source picture's point @p source is SEEN in the bent picture (a point
/// of the scene projected to the screen). False where it is seen nowhere (outside what a fisheye
/// draws). Newton's method on lensSourceUv; exact to a hundredth of a pixel.
bool lensOutputUv(const CameraLook& look, float width, float height, const glm::vec2& source, glm::vec2& uv);

/// Applies @p look to a finished picture in place: @p rgba is @p width x @p height pixels of four
/// floats, LINEAR light before the tone map, top row first; the fourth is coverage (an opaque
/// picture's 1) and is bent with the picture, never tinted or darkened. Rows in parallel.
/// With @p bendFisheye false the fisheye's bend is left out (the picture came from a lens that
/// drew it bent already). @p bloom (makePictureBloom's, of this picture or of the scene's share
/// of it) is added where the file comment's step 7 says; null or empty adds none.
/// @p tonemapped says how the picture will be SHOWN — through the ACES fit (true) or clamped
/// (false) — which is what the grade's display values are made by (step 9); it matters only to a
/// look that grades.
void applyCameraLook(float* rgba, int width, int height, const CameraLook& look, bool bendFisheye = true,
                     const PictureBloom* bloom = nullptr, bool tonemapped = false);

/// THE TWO HALVES OF A LOOK, for a picture whose COVERAGE is made as the difference of two draws
/// over two backdrops (a transparent Cartoon render: rendering/vulkanrenderer_offscreen.cpp).
/// What is LINEAR in the backdrop may be in both draws — the bend, the chromatic aberration, the
/// softness: lookBeforeMatte(). The exposure, the white balance, the vignette, the grain, the
/// image enhancement and the grade would change the backdrop's share and be read as coverage,
/// and the flare takes a white backdrop for a light: those go on the finished picture —
/// lookAfterMatte(), through applyCameraLook.
/// (Neither carries the bloom: such a picture's draws have their own.)
CameraLook lookBeforeMatte(const CameraLook& look);
CameraLook lookAfterMatte(const CameraLook& look);
/// THE GRAIN OF A SUPERSAMPLED PICTURE goes on the picture once it is averaged down — drawn into
/// the larger picture its grains would be averaged away with the samples: lookWithoutGrain() for
/// the draw, lookGrainAlone() for the finished picture. The GRADE acts after the grain (step 9
/// after step 8), so with a grain it waits and goes on with it; without one the draw has it all.
CameraLook lookWithoutGrain(const CameraLook& look);
CameraLook lookGrainAlone(const CameraLook& look);

/// Clears (colour and coverage) the pixels a fisheye's picture reads nothing for — its dark
/// surround — in a picture laid out as applyCameraLook's: in a picture with coverage the surround
/// is nothing, not black. @p samples is the supersampling the picture was averaged down from
/// (per side): a pixel on the circle's edge, some of whose samples were surround, gives back
/// those samples' share of its coverage — a difference matte counts them as solid black — so
/// the circle has no dark rim.
void clearLensSurround(float* rgba, int width, int height, const CameraLook& look, int samples = 1);

} // namespace pose

#endif // CAMERALOOK_H
