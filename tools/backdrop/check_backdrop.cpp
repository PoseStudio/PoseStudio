// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_backdrop.cpp
 * @brief Checks of the COLOR BACKDROP's fill (scene/backdropimage.h: colorFillOf, colorFillAt,
 *        colorFillDither, composeColorPlate) and of the image backdrop's placement and
 *        adjustments — no Qt, no device.
 *
 * What a gradient IS, as the tab's words promise it: color 1 alone with a Solid fill; a Linear
 * gradient running the way its Angle says (0 up, 90 to the right, 180 down — CSS's), corner to
 * corner through its centre, its 50 % at the centre whatever the frame's shape; a Radial one
 * round in PIXELS, 100 % at the farthest corner; the stops (color 1 up to Start, color 2 from
 * End, a blend between in DISPLAY values, a hard edge where they meet, a reversed blend where
 * they cross); the colors as the screen shows them (LINEAR settings, sRGB-encoded) and greyed by
 * the frame's saturation; the dither under one level either way; the render's plate the same
 * colors the viewport's shader is handed. And the image backdrop's placement (Fill / Fit /
 * Stretch, Zoom, Offset), which had no check of its own. Registered with CTest
 * (`ctest -R backdrop-check`).
 *
 * Exit code = number of failed checks (0 = green).
 */

#include "backdropimage.h"

#include "checktool.h"
#include "colorcurves.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using pose::LightingSettings;
namespace backdrop = pose::backdrop;

namespace {

using checktool::check;
using checktool::nearly;

std::string numbers(float a, float b) {
    char text[64];
    std::snprintf(text, sizeof(text), "%.4f / %.4f", static_cast<double>(a), static_cast<double>(b));
    return text;
}

/// The settings of a two-color gradient: color 1 a pure red on screen, color 2 a pure blue.
LightingSettings gradient(int fill) {
    LightingSettings s;
    s.backdropMode = pose::kBackdropColor;
    s.backdropColorFill = fill;
    s.backdropColorR = 1.0f;
    s.backdropColorG = 0.0f;
    s.backdropColorB = 0.0f;
    s.backdropColor2R = 0.0f;
    s.backdropColor2G = 0.0f;
    s.backdropColor2B = 1.0f;
    return s;
}

/// The share of color 2 at frame UV (@p u, @p v) of a @p w × @p h frame.
float share(const LightingSettings& s, float w, float h, float u, float v) {
    return backdrop::colorFillShare(backdrop::colorFillOf(s, w, h), u, v);
}

void checkSolid() {
    checktool::section("solid");
    LightingSettings s;
    s.backdropColorR = 0.5f;
    s.backdropColorG = 0.25f;
    s.backdropColorB = 0.0f;
    const backdrop::ColorFill fill = backdrop::colorFillOf(s, 800.0f, 600.0f);
    float                     rgb[3];
    backdrop::colorFillAt(fill, 0.9f, 0.1f, rgb);
    check(fill.kind == pose::kBackdropFillSolid && nearly(rgb[0], pose::colorcurves::linearToSrgb(0.5f), 1e-5f) &&
              nearly(rgb[1], pose::colorcurves::linearToSrgb(0.25f), 1e-5f) && rgb[2] == 0.0f,
          "a solid fill is color 1 everywhere, as the screen shows it (the setting is linear)",
          numbers(rgb[0], rgb[1]));
    // The defaults are the tab's #A7AAAE and #303236.
    const backdrop::ColorFill defaults = backdrop::colorFillOf(LightingSettings(), 10.0f, 10.0f);
    check(std::lround(defaults.a[0] * 255.0f) == 0xA7 && std::lround(defaults.a[2] * 255.0f) == 0xAE &&
              std::lround(defaults.b[0] * 255.0f) == 0x30 && std::lround(defaults.b[2] * 255.0f) == 0x36,
          "the default colors are #A7AAAE and #303236 on screen");
}

void checkLinear() {
    checktool::section("linear");
    LightingSettings s = gradient(pose::kBackdropFillLinear);
    // 180 (the default): down — color 1 at the top, color 2 at the bottom, the same across a row.
    s.backdropGradientAngle = 180.0f;
    check(nearly(share(s, 800, 600, 0.3f, 0.0f), 0.0f, 1e-5f) && nearly(share(s, 800, 600, 0.3f, 1.0f), 1.0f, 1e-5f) &&
              nearly(share(s, 800, 600, 0.1f, 0.25f), share(s, 800, 600, 0.9f, 0.25f), 1e-5f),
          "180 degrees: color 1 at the top, color 2 at the bottom, level across");
    // 90: to the right.
    s.backdropGradientAngle = 90.0f;
    check(nearly(share(s, 800, 600, 0.0f, 0.4f), 0.0f, 1e-5f) && nearly(share(s, 800, 600, 1.0f, 0.4f), 1.0f, 1e-5f) &&
              nearly(share(s, 800, 600, 0.25f, 0.4f), 0.25f, 1e-5f),
          "90 degrees: left to right, evenly");
    // 0: up — color 1 at the bottom.
    s.backdropGradientAngle = 0.0f;
    check(nearly(share(s, 800, 600, 0.5f, 1.0f), 0.0f, 1e-5f) && nearly(share(s, 800, 600, 0.5f, 0.0f), 1.0f, 1e-5f),
          "0 degrees: up — color 1 at the bottom, color 2 at the top");
    // A diagonal runs CORNER TO CORNER whatever the frame's shape (CSS's length: |w sin| + |h cos|).
    s.backdropGradientAngle = 135.0f; // toward the bottom right
    const float firstCorner = share(s, 1600, 400, 0.0f, 0.0f);
    const float lastCorner = share(s, 1600, 400, 1.0f, 1.0f);
    check(nearly(share(s, 1600, 400, 0.5f, 0.5f), 0.5f, 1e-5f) && firstCorner >= 0.0f && firstCorner < 0.3f &&
              lastCorner > 0.7f,
          "a diagonal on a wide frame: half way at the centre, color 1 toward the first corner, color 2 toward the last",
          numbers(firstCorner, lastCorner));
    // At the corners the gradient's length puts 0 and 100: on the line through the centre at the
    // angle, a point of t = 0 is a corner (or beyond one) — the corners read exactly 0 and 1 for
    // the angle whose line passes through them.
    s.backdropGradientAngle = static_cast<float>(std::atan2(1600.0, 400.0) * 180.0 / 3.14159265358979323846);
    check(nearly(share(s, 1600, 400, 0.0f, 1.0f), 0.0f, 1e-4f) && nearly(share(s, 1600, 400, 1.0f, 0.0f), 1.0f, 1e-4f),
          "along the frame's diagonal, its two corners are 0 and 100");
    // The Center moves the gradient: at 90 degrees with the centre at a quarter, half way is there.
    s.backdropGradientAngle = 90.0f;
    s.backdropGradientCenterX = 25.0f;
    check(nearly(share(s, 800, 600, 0.25f, 0.5f), 0.5f, 1e-5f), "the Center moves where the gradient is half way");
    // Center Y runs UP the frame.
    s.backdropGradientAngle = 180.0f;
    s.backdropGradientCenterX = 50.0f;
    s.backdropGradientCenterY = 75.0f; // a quarter from the top
    check(nearly(share(s, 800, 600, 0.5f, 0.25f), 0.5f, 1e-5f), "Center Y counts up from the bottom edge");
}

void checkRadial() {
    checktool::section("radial");
    LightingSettings s = gradient(pose::kBackdropFillRadial);
    // About the centre: color 1 there, 100 % at the farthest corner (every corner of a centred one).
    check(nearly(share(s, 1000, 500, 0.5f, 0.5f), 0.0f, 1e-5f) && nearly(share(s, 1000, 500, 0.0f, 0.0f), 1.0f, 1e-5f) &&
              nearly(share(s, 1000, 500, 1.0f, 1.0f), 1.0f, 1e-5f),
          "centred: color 1 in the middle, color 2 at the corners");
    // ROUND IN PIXELS: on a frame twice as wide as it is tall, a point 100 px right of the centre
    // and one 100 px above it are at one share.
    const float right = share(s, 1000, 500, 0.5f + 100.0f / 1000.0f, 0.5f);
    const float up = share(s, 1000, 500, 0.5f, 0.5f - 100.0f / 500.0f);
    check(nearly(right, up, 1e-5f), "a circle in pixels, not an ellipse in the frame", numbers(right, up));
    // At a corner, 100 % is the FARTHEST corner.
    s.backdropGradientCenterX = 0.0f;
    s.backdropGradientCenterY = 100.0f; // the top-left corner
    check(nearly(share(s, 1000, 500, 0.0f, 0.0f), 0.0f, 1e-5f) && nearly(share(s, 1000, 500, 1.0f, 1.0f), 1.0f, 1e-5f) &&
              share(s, 1000, 500, 1.0f, 0.0f) < 1.0f,
          "centred on a corner: 100 at the corner across from it, short of it elsewhere");
}

void checkStops() {
    checktool::section("stops");
    LightingSettings s = gradient(pose::kBackdropFillLinear);
    s.backdropGradientAngle = 90.0f;
    s.backdropGradientStart = 20.0f;
    s.backdropGradientEnd = 60.0f;
    check(share(s, 100, 100, 0.1f, 0.5f) == 0.0f && share(s, 100, 100, 0.8f, 0.5f) == 1.0f &&
              nearly(share(s, 100, 100, 0.4f, 0.5f), 0.5f, 1e-5f),
          "color 1 up to Start, color 2 from End, half way between them");
    s.backdropGradientStart = 50.0f;
    s.backdropGradientEnd = 50.0f;
    check(share(s, 100, 100, 0.49f, 0.5f) == 0.0f && share(s, 100, 100, 0.51f, 0.5f) == 1.0f,
          "stops that meet: a hard edge");
    s.backdropGradientStart = 80.0f;
    s.backdropGradientEnd = 20.0f;
    check(share(s, 100, 100, 0.1f, 0.5f) == 1.0f && share(s, 100, 100, 0.9f, 0.5f) == 0.0f,
          "stops that cross: the blend the other way round");
    // The blend is in DISPLAY values: half way between black and white on screen is 0.5 there.
    LightingSettings bw = gradient(pose::kBackdropFillLinear);
    bw.backdropColorR = bw.backdropColorG = bw.backdropColorB = 0.0f;
    bw.backdropColor2R = bw.backdropColor2G = bw.backdropColor2B = 1.0f;
    bw.backdropGradientAngle = 90.0f;
    float rgb[3];
    backdrop::colorFillAt(backdrop::colorFillOf(bw, 100, 100), 0.5f, 0.5f, rgb);
    check(nearly(rgb[0], 0.5f, 1e-5f), "blended in display values: half way is mid grey on screen", numbers(rgb[0], 0.5f));
}

void checkSaturationAndDither() {
    checktool::section("saturation, dither, plate");
    const LightingSettings s = gradient(pose::kBackdropFillLinear);
    const backdrop::ColorFill grey = backdrop::colorFillOf(s, 10, 10, 0.0f);
    check(nearly(grey.a[0], grey.a[1], 1e-5f) && nearly(grey.a[1], grey.a[2], 1e-5f) && nearly(grey.b[0], grey.b[2], 1e-5f),
          "the frame's saturation at 0 greys both colors (a grey cartoon)");
    float most = 0.0f;
    float least = 0.0f;
    double sum = 0.0;
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const float d = backdrop::colorFillDither(x, y);
            most = std::fmax(most, d);
            least = std::fmin(least, d);
            sum += d;
        }
    }
    check(most <= 0.5f / 255.0f && least >= -0.5f / 255.0f && most > 0.4f / 255.0f && least < -0.4f / 255.0f &&
              std::fabs(sum / 4096.0) < 0.05 / 255.0,
          "the dither: half a level either way at most, centred on nothing");
    // The plate: what composeColorPlate gives a render, pixel for pixel the fill at the pixel's
    // centre plus the dither (a solid fill undithered); top row first.
    LightingSettings plateSettings = gradient(pose::kBackdropFillLinear);
    plateSettings.backdropGradientAngle = 180.0f;
    const std::vector<float> plate = backdrop::composeColorPlate(plateSettings, 8, 4);
    const backdrop::ColorFill fill = backdrop::colorFillOf(plateSettings, 8, 4);
    bool same = plate.size() == 8u * 4u * 3u;
    for (int y = 0; y < 4 && same; ++y) {
        for (int x = 0; x < 8 && same; ++x) {
            float rgb[3];
            backdrop::colorFillAt(fill, (x + 0.5f) / 8.0f, (y + 0.5f) / 4.0f, rgb);
            const float* p = &plate[(static_cast<std::size_t>(y) * 8u + static_cast<std::size_t>(x)) * 3u];
            for (int c = 0; c < 3; ++c) {
                same = same && nearly(p[c], pose::colorcurves::clamp01(rgb[c] + backdrop::colorFillDither(x, y)), 1e-6f);
            }
        }
    }
    check(same && plate[0] > plate[(3u * 8u) * 3u], "a render's plate is the fill at each pixel, top row first");
    LightingSettings solid;
    const std::vector<float> flat = backdrop::composeColorPlate(solid, 4, 4);
    bool even = !flat.empty();
    for (std::size_t i = 0; i < flat.size() && even; ++i) {
        even = flat[i] == flat[i % 3];
    }
    check(even, "a solid plate is undithered: every pixel the same");
    check(backdrop::composeColorPlate(solid, 0, 4).empty(), "a plate of no pixels is empty");
}

void checkPlacement() {
    checktool::section("the image backdrop's placement");
    LightingSettings s; // Fill
    // A square picture in a frame twice as wide: Fill crops it top and bottom (the frame spans
    // half its height), Fit shows it whole with bars beside it (the frame spans twice its width).
    backdrop::Placement p = backdrop::placementOf(s, 100, 100, 200, 100);
    check(nearly(p.scale[0], 1.0f, 1e-6f) && nearly(p.scale[1], 0.5f, 1e-6f) && nearly(p.offset[1], 0.25f, 1e-6f),
          "Fill: covers the frame, the longer way cropped about the middle");
    s.backdropImageFit = pose::kBackdropFitFit;
    p = backdrop::placementOf(s, 100, 100, 200, 100);
    check(nearly(p.scale[0], 2.0f, 1e-6f) && nearly(p.scale[1], 1.0f, 1e-6f) && nearly(p.offset[0], -0.5f, 1e-6f),
          "Fit: all of it, the frame's grey beside it");
    s.backdropImageFit = pose::kBackdropFitStretch;
    s.backdropImageZoom = 200.0f;
    s.backdropImageOffsetX = 10.0f;
    p = backdrop::placementOf(s, 100, 100, 200, 100);
    check(nearly(p.scale[0], 0.5f, 1e-6f) && nearly(p.offset[0], 0.5f - 0.5f * 0.6f, 1e-6f),
          "Stretch with a zoom and an offset: half the picture across, moved right");
    backdrop::Adjust a;
    a.saturation = 0.0f;
    float rgb[3] = {0.8f, 0.2f, 0.4f};
    backdrop::adjustDisplay(rgb, a);
    check(nearly(rgb[0], rgb[1], 1e-6f) && nearly(rgb[1], rgb[2], 1e-6f), "Saturation 0: grey");
}

const char* const kUsage =
    "usage: PoseStudioBackdropCheck    the checks of the color backdrop's fill and the image backdrop's placement\n"
    "                                  (CTest backdrop-check); it takes no arguments\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {}, kUsage); code >= 0) {
        return code;
    }
    checkSolid();
    checkLinear();
    checkRadial();
    checkStops();
    checkSaturationAndDither();
    checkPlacement();
    return checktool::finish();
}
