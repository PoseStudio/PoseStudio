// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file backdropimage.h
 * @brief THE IMAGE BACKDROP (2026-12-11): a picture behind the scene — the Environment tab's
 *        Backdrop group with Mode = Image — placed, adjusted and blurred the ONE way, for the
 *        viewport's shader and a render's plate alike; and THE COLOR BACKDROP (2026-12-14, Mode =
 *        Color): one color, or two in a linear or radial gradient, worked out the same one way.
 *
 * A backdrop picture is a PHOTOGRAPH: display-referred colors, shown as they are. Where it is
 * drawn it comes out of the frame as its file holds it (after the tab's adjustments), whatever
 * the lighting dials do — the viewport draws it into the scene's LINEAR picture taken through the
 * inverse of the frame's display transform (the composite's ACES and sRGB), and a render lays
 * the path-traced picture over it in linear light (render/splatcomposite.h's plate). Either way
 * the figure's edges are antialiased against the picture and her floor shadow darkens it as
 * light does.
 *
 * WHAT IS HERE (std only, no Qt, no Vulkan):
 *   - placementOf(): where the picture lies in a frame — Fill / Fit / Stretch, Zoom about the
 *     middle, an Offset in shares of the frame — as a map from the frame's UV to the picture's
 *     (backdropimage.frag applies the same map, pushed by the renderer);
 *   - adjustDisplay(): Brightness (a multiplier on the picture's LIGHT), Contrast (about mid
 *     grey) and Saturation, on a display color — the shader's adjust() is its line-for-line twin;
 *   - workingImage(): the picture as the frame samples it — the decoded source, or, with a Blur,
 *     the source reduced by whole blocks and blurred by a Gaussian in linear light (a soft focus,
 *     cheap at any size: the reduction does the wide part, the Gaussian the smooth part, and the
 *     sampler's filtering enlarges it back);
 *   - composeBackdropPlate(): the picture placed, adjusted and sampled at a render's size, as
 *     display colors — what a Cycles render is laid over;
 *   - colorFillOf() / colorFillAt(): the COLOR backdrop — Solid, or a Linear or Radial gradient
 *     from color 1 to color 2 — as a few numbers for a frame of a given size, and its display
 *     color at a point of that frame (backdropimage.frag's colorFill() is the twin of the
 *     second); composeColorPlate(): the same over a render's whole picture.
 *
 * The working image is display-referred RGBA8 (an sRGB-encoded picture, as its file was): the
 * viewport uploads it as an sRGB texture, so its filtering is in linear light, and the CPU
 * sampler here filters in linear light too.
 */

#ifndef BACKDROPIMAGE_H
#define BACKDROPIMAGE_H

#include "decodedimage.h"
#include "lightingsettings.h"

#include <vector>

namespace pose::backdrop {

/// The longest side a backdrop picture is decoded at (the window's decode): a frame of the
/// viewport or a 4K render needs no more, and an 8K photograph decoded whole is 128 MB.
inline constexpr int kMaxSourceSize = 4096;

/// The Blur dial at 100 %: a Gaussian whose sigma is this share of the picture's longer side
/// (two percent: a background well out of focus behind a portrait).
inline constexpr float kBlurFull = 0.02f;

/// Where a picture lies in a frame: picture UV = frame UV · scale + offset (both UVs from the top
/// left, 0..1 across). A frame UV mapped outside 0..1 lies beside the picture (Fit's bars, a
/// zoom out, an offset): the frame's flat backdrop shows there.
struct Placement {
    float scale[2] = {1.0f, 1.0f};
    float offset[2] = {0.0f, 0.0f};
};

/// The placement of a @p imageWidth × @p imageHeight picture in a @p frameWidth × @p frameHeight
/// frame under the settings' Fit, Zoom and Offset (LightingSettings::backdropImage*).
Placement placementOf(const LightingSettings& settings, float imageWidth, float imageHeight, float frameWidth,
                      float frameHeight);

/// The three color adjustments as factors (Brightness, Contrast and Saturation in shares: 1 =
/// the picture as it is), with the frame's own saturation folded in (the cartoon renderer's
/// Saturation dial greys the whole picture, the backdrop with it).
struct Adjust {
    float brightness = 1.0f;
    float contrast = 1.0f;
    float saturation = 1.0f;
};
Adjust adjustOf(const LightingSettings& settings, float frameSaturation = 1.0f);

/// One display color (sRGB-encoded, 0..1) through the adjustments, in place: Brightness on its
/// LIGHT (decoded, multiplied, encoded back — a background "a stop down" at 50 %), then Contrast
/// about 0.5 and Saturation about its Rec.709 luma, in display values as an image editor makes
/// them. Clamped to 0..1.
void adjustDisplay(float rgb[3], const Adjust& adjust);

/// The picture as the frame samples it: @p source itself where the blur is under half a texel,
/// else the source reduced by a whole factor and blurred (see the file comment). Never null for a
/// non-empty source.
DecodedImagePtr workingImage(const DecodedImagePtr& source, float blurPercent);

/// The image backdrop of a @p width × @p height picture: @p working placed by @p settings,
/// sampled (in linear light, box-prefiltered where it is reduced), adjusted, as DISPLAY colors —
/// RGB, top row first — with @p flatDisplay (a display color) beside the picture.
std::vector<float> composeBackdropPlate(const DecodedImage& working, const LightingSettings& settings, int width,
                                        int height, const float flatDisplay[3], float frameSaturation = 1.0f);

/// THE COLOR BACKDROP in a frame of a given size: what backdropimage.frag is pushed and what
/// colorFillAt reads. A gradient is blended in DISPLAY values (sRGB-encoded), as an image editor
/// and CSS blend one — the colors as the tab shows them, midway between them half way — and both
/// colors have the frame's saturation (the cartoon renderer's) already applied.
///
/// THE GEOMETRY, as CSS draws a gradient: LINEAR — a line through the centre at the Angle (0 =
/// up, 90 = to the right), as long as the frame's extent along it (|w sin a| + |h cos a|), so
/// that with the centre in the middle 0 % and 100 % fall on two opposite corners; a point's place
/// along the gradient is t = dot(uv - centre, axis) + 0.5. RADIAL — a circle about the centre
/// (round in PIXELS, whatever the frame's shape), 100 % at the farthest corner: t = |(uv -
/// centre) · axis|. The stops then give color 1 up to Start, color 2 from End, a blend between
/// (stops that cross blend the other way; stops that meet make a hard edge).
struct ColorFill {
    int   kind = kBackdropFillSolid; ///< kBackdropFill*: Solid (color 1 alone), Linear, Radial
    float a[3] = {0.0f, 0.0f, 0.0f}; ///< color 1, display
    float b[3] = {0.0f, 0.0f, 0.0f}; ///< color 2, display
    float centre[2] = {0.5f, 0.5f};  ///< frame UV, from the top left
    float axis[2] = {0.0f, 1.0f};    ///< see above, in frame UV
    float start = 0.0f;              ///< t where color 1 stands
    float end = 1.0f;                ///< t where color 2 stands
};
/// The color backdrop of @p settings in a @p frameWidth × @p frameHeight frame (the settings'
/// Color mode dials: backdropColor*, backdropGradient*), its colors greyed by @p frameSaturation
/// below 1.
ColorFill colorFillOf(const LightingSettings& settings, float frameWidth, float frameHeight, float frameSaturation = 1.0f);
/// How far from color 1 toward color 2 the point at frame UV (@p u, @p v) lies: 0 .. 1.
float colorFillShare(const ColorFill& fill, float u, float v);
/// The display color at frame UV (@p u, @p v), into @p rgb.
void colorFillAt(const ColorFill& fill, float u, float v, float rgb[3]);
/// The DITHER a gradient is drawn with, in display values (a fraction of one 8-bit level either
/// way, by the pixel): two colors a few levels apart across a whole frame would show their steps
/// as bands. The shader's twin is backdropimage.frag's dither(); interleaved gradient noise.
float colorFillDither(int x, int y);
/// The color backdrop of a @p width × @p height picture as DISPLAY colors — RGB, top row first,
/// dithered as the viewport draws it — what a Cycles render is laid over.
std::vector<float> composeColorPlate(const LightingSettings& settings, int width, int height, float frameSaturation = 1.0f);

} // namespace pose::backdrop

#endif // BACKDROPIMAGE_H
