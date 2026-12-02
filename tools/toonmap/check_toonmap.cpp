// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_toonmap.cpp
 * @brief The guard of the cartoon map (src/viewport/scene/toonmap.h): a base color map repainted
 *        in flat areas with sharp borders.
 *
 * On images made here, each one thing a cartoon map must do: a skin's grain is gone, a feature
 * that fades into the skin (an areola) becomes one color with a border a texel or two wide and
 * keeps its size, what was inside it is gone, a thin dark line (a tattoo's) is still a line, a
 * faint blotch fades away, a slow gradient stays a gradient with no step in it, a tiling map
 * stays seamless, a large map is reduced and a small one is not enlarged, and the Color Merge
 * setting decides what counts as one color. The gates are guards set from measured behaviour.
 * No Qt, no device (the Vulkan HEADERS only: modeldata.h's vertex layout names them).
 * CTest: toon-map-check.
 *
 *   PoseStudioToonMapCheck                                  the checks
 *   PoseStudioToonMapCheck --bake in.rgba w h out.rgba [m]  cartoonizes a raw RGBA8 file (Color
 *                                                           Merge m, 0..1; 0.35 unless given),
 *                                                           prints the result's size and the time
 */

#include "modeldata.h"
#include "toonmap.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using pose::DecodedImage;

namespace {

int failures = 0;

void check(bool ok, const char* name) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) {
        ++failures;
    }
}

constexpr float kDefaultMerge = 0.35f;

struct Rgb {
    float r, g, b;
};

constexpr Rgb kSkin = {0.80f, 0.62f, 0.54f};

/// A small repeatable noise source (the checks must give the same numbers on every machine).
struct Noise {
    uint32_t state = 0x9E3779B9u;
    float    next() { // -1 .. 1
        state = state * 1664525u + 1013904223u;
        return static_cast<float>((state >> 8) & 0xFFFF) / 32767.5f - 1.0f;
    }
};

/// An image painted by a function of the texel: color(x, y) in display units.
template <typename Fn>
DecodedImage paint(int w, int h, Fn&& color) {
    DecodedImage image;
    image.width = static_cast<uint32_t>(w);
    image.height = static_cast<uint32_t>(h);
    image.pixels.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const Rgb c = color(x, y);
            uint8_t*  p = image.pixels.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4;
            p[0] = static_cast<uint8_t>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f + 0.5f);
            p[1] = static_cast<uint8_t>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f + 0.5f);
            p[2] = static_cast<uint8_t>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f + 0.5f);
            p[3] = 200; // (not opaque: the map's own alpha is not the cartoon map's)
        }
    }
    return image;
}

/// The red channel of texel (x, y), 0..1.
float red(const DecodedImage& image, int x, int y) {
    return static_cast<float>(image.pixels[(static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) * 4]) / 255.0f;
}

float smooth01(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

Rgb darker(const Rgb& c, float by) {
    return {c.r - by, c.g - by * 0.9f, c.b - by * 0.8f};
}

/// The standard deviation of the red channel over a rectangle.
float deviation(const DecodedImage& image, int x0, int y0, int x1, int y1) {
    double sum = 0.0;
    double sumSq = 0.0;
    int    n = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const double v = red(image, x, y);
            sum += v;
            sumSq += v * v;
            ++n;
        }
    }
    const double mean = sum / n;
    return static_cast<float>(std::sqrt(std::max(sumSq / n - mean * mean, 0.0)));
}

// --- the checks ----------------------------------------------------------------------------------

void checkGrain() {
    // Skin with a grain of +-0.03 in every texel: the grain goes, the color stays.
    Noise              noise;
    const DecodedImage source = paint(512, 512, [&](int, int) {
        const float n = noise.next() * 0.03f;
        return Rgb{kSkin.r + n, kSkin.g + n, kSkin.b + n};
    });
    const auto map = pose::makeToonMap(source, kDefaultMerge);
    check(map != nullptr && map->width == 512 && map->height == 512, "a small map keeps its size");
    const float before = deviation(source, 0, 0, 512, 512);
    const float after = deviation(*map, 0, 0, 512, 512);
    std::printf("     grain: deviation %.4f -> %.4f\n", before, after);
    check(after < before * 0.1f, "a skin's grain is gone");
    check(std::abs(red(*map, 256, 256) - kSkin.r) < 0.006f, "... and its color is the skin's");
    bool opaque = true;
    for (std::size_t i = 3; i < map->pixels.size(); i += 4) {
        opaque = opaque && map->pixels[i] == 255;
    }
    check(opaque, "a cartoon map is opaque");
}

void checkSoftFeature() {
    // An areola: a disc 0.25 darker than the skin that FADES into it over 16 texels, a grain over
    // everything, and a small, slightly darker spot in its middle. (Sizes are for a 512 map: the
    // filter's reach is a share of the image.)
    constexpr int   size = 512;
    constexpr float radius = 60.0f;
    Noise           noise;
    const auto      paintIt = [&](bool withSpot) {
        return paint(size, size, [&](int x, int y) {
            const float d = std::hypot(static_cast<float>(x) - 256.0f, static_cast<float>(y) - 256.0f);
            float       dark = 0.25f * (1.0f - smooth01(radius - 8.0f, radius + 8.0f, d));
            if (withSpot) {
                dark += 0.035f * (1.0f - smooth01(3.0f, 6.0f, d));
            }
            const float n = noise.next() * 0.02f;
            const Rgb   c = darker(kSkin, dark);
            return Rgb{c.r + n, c.g + n, c.b + n};
        });
    };
    const DecodedImage source = paintIt(true);
    const auto         map = pose::makeToonMap(source, kDefaultMerge);

    // The border, along the row through the middle: how many texels lie between a tenth and nine
    // tenths of the way from the skin's color to the feature's.
    const float inside = red(*map, 256 + 30, 256);
    const float outside = red(*map, 256 + 120, 256);
    const auto  borderWidth = [&](const DecodedImage& image) {
        const float lo = inside + (outside - inside) * 0.1f;
        const float hi = inside + (outside - inside) * 0.9f;
        int         count = 0;
        for (int x = 256; x < 256 + 120; ++x) {
            const float v = red(image, x, 256);
            count += (v > lo && v < hi) ? 1 : 0;
        }
        return count;
    };
    const int widthBefore = borderWidth(source);
    const int widthAfter = borderWidth(*map);
    std::printf("     soft feature: border %d -> %d texels; inside %.3f, outside %.3f\n", widthBefore, widthAfter, inside, outside);
    check(outside - inside > 0.2f, "a feature that fades into the skin is still there");
    check(widthAfter <= 3, "... with a border a texel or two wide");

    // Its size: the texels nearer the feature's color than the skin's, against the disc's area.
    int         count = 0;
    const float middle = (inside + outside) * 0.5f;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            count += red(*map, x, y) < middle ? 1 : 0;
        }
    }
    const float area = 3.14159265f * radius * radius;
    std::printf("     soft feature: area %d texels against %.0f\n", count, area);
    check(std::abs(static_cast<float>(count) - area) < area * 0.06f, "... of the size it was");

    // One color from its rim to its middle: the spot inside it is gone.
    const float interior = deviation(*map, 256 - 30, 256 - 30, 256 + 30, 256 + 30);
    const float interiorBefore = deviation(source, 256 - 30, 256 - 30, 256 + 30, 256 + 30);
    std::printf("     soft feature: interior deviation %.4f -> %.4f\n", interiorBefore, interior);
    check(interior < interiorBefore * 0.25f, "... and one color inside: what was in it is gone");
}

void checkThinLine() {
    // A tattoo's line: 3 texels wide, 0.35 darker than the skin, crossing the image at a slant.
    constexpr int size = 256;
    Noise         noise;
    const DecodedImage source = paint(size, size, [&](int x, int y) {
        const float d = std::abs(static_cast<float>(x) * 0.6f + static_cast<float>(y) * 0.8f - 180.0f);
        const float dark = 0.35f * (1.0f - smooth01(1.0f, 2.0f, d));
        const float n = noise.next() * 0.02f;
        const Rgb   c = darker(kSkin, dark);
        return Rgb{c.r + n, c.g + n, c.b + n};
    });
    const auto map = pose::makeToonMap(source, kDefaultMerge);
    // Along the line's middle (x * 0.6 + y * 0.8 = 180), away from the image's edges.
    float lightest = 0.0f;
    for (int y = 60; y < 200; y += 4) {
        const int x = static_cast<int>(std::lround((180.0f - static_cast<float>(y) * 0.8f) / 0.6f));
        if (x < 8 || x >= size - 8) {
            continue;
        }
        float darkest = 1.0f;
        for (int dx = -1; dx <= 1; ++dx) {
            darkest = std::min(darkest, red(*map, x + dx, y));
        }
        lightest = std::max(lightest, darkest);
    }
    const float skin = red(*map, 40, 40);
    std::printf("     thin line: the line's lightest point %.3f against the skin's %.3f\n", lightest, skin);
    check(skin - lightest > 0.2f, "a thin dark line is still a line, along all of its length");
}

void checkFaintBlotch() {
    // A blotch 0.02 darker than the skin, a dozen texels across, soft: within the merge distance.
    constexpr int      size = 512;
    const DecodedImage source = paint(size, size, [&](int x, int y) {
        const float d = std::hypot(static_cast<float>(x) - 256.0f, static_cast<float>(y) - 256.0f);
        return darker(kSkin, 0.02f * (1.0f - smooth01(3.0f, 7.0f, d)));
    });
    const auto  map = pose::makeToonMap(source, kDefaultMerge);
    const float left = red(*map, 256, 256) - red(*map, 60, 60);
    std::printf("     faint blotch: %.4f of its 0.0200 left\n", -left);
    check(std::abs(left) < 0.010f, "a faint blotch fades into the skin: under half of it is left");
}

void checkGradient() {
    // The skin's tone changing by 0.15 across 400 texels: a gradient, not a border.
    constexpr int      size = 512;
    const DecodedImage source = paint(size, size, [&](int x, int) {
        const float t = smooth01(56.0f, 456.0f, static_cast<float>(x));
        return darker(kSkin, 0.15f * t);
    });
    const auto map = pose::makeToonMap(source, kDefaultMerge);
    float      steepest = 0.0f;
    bool       monotone = true;
    for (int x = 60; x < 452; ++x) {
        const float step = red(*map, x, 256) - red(*map, x + 1, 256);
        steepest = std::max(steepest, step);
        monotone = monotone && step > -0.003f;
    }
    const float whole = red(*map, 40, 256) - red(*map, 470, 256);
    std::printf("     gradient: the whole %.3f, the steepest texel step %.4f\n", whole, steepest);
    check(whole > 0.12f, "a slow gradient is kept");
    check(monotone && steepest < 0.012f, "... with no step in it");
}

void checkWrap() {
    // A dark disc centred ON the left edge, its other half at the right edge: a tiling map.
    constexpr int      size = 256;
    const DecodedImage source = paint(size, size, [&](int x, int y) {
        const float dx = static_cast<float>(x <= size / 2 ? x : x - size);
        const float d = std::hypot(dx, static_cast<float>(y) - 128.0f);
        return darker(kSkin, 0.3f * (1.0f - smooth01(34.0f, 46.0f, d)));
    });
    const auto map = pose::makeToonMap(source, kDefaultMerge);
    float      worst = 0.0f;
    for (int y = 0; y < size; ++y) {
        // Texel x and texel (size - x) mod size are mirror twins about the seam.
        for (int x = 1; x < 60; ++x) {
            worst = std::max(worst, std::abs(red(*map, x, y) - red(*map, size - x, y)));
        }
    }
    const float seam = std::abs(red(*map, 0, 128) - red(*map, size - 1, 128));
    std::printf("     wrap: the two sides of the seam differ by %.4f at most, across it by %.4f\n", worst, seam);
    check(worst < 0.01f && seam < 0.01f, "a tiling map stays seamless");
}

void checkSizes() {
    const DecodedImage wide = paint(4096, 1024, [](int x, int) { return x < 2048 ? kSkin : darker(kSkin, 0.3f); });
    const auto         map = pose::makeToonMap(wide, kDefaultMerge);
    check(map != nullptr && map->width == 2048 && map->height == 512, "a large map is reduced to the working size");
    check(map != nullptr && red(*map, 512, 256) - red(*map, 1536, 256) > 0.25f, "... with its halves where they were");
    const DecodedImage odd = paint(301, 199, [](int, int) { return kSkin; });
    const auto         small = pose::makeToonMap(odd, kDefaultMerge);
    check(small != nullptr && small->width == 301 && small->height == 199, "an odd-sized map keeps its size");
    DecodedImage empty;
    check(pose::makeToonMap(empty, kDefaultMerge) == nullptr, "an empty image gives no map");
    DecodedImage shortOfPixels;
    shortOfPixels.width = 8;
    shortOfPixels.height = 8;
    shortOfPixels.pixels.resize(16);
    check(pose::makeToonMap(shortOfPixels, kDefaultMerge) == nullptr, "... nor one with too few pixels");
}

void checkMerge() {
    // A feature 0.07 darker than the skin with a soft rim: a pale lip. One area with the skin at
    // a high Color Merge, a shape of its own at a low one.
    constexpr int size = 512;
    Noise         noise;
    const DecodedImage source = paint(size, size, [&](int x, int y) {
        const float d = std::hypot(static_cast<float>(x) - 256.0f, static_cast<float>(y) - 256.0f);
        const float n = noise.next() * 0.008f;
        const Rgb   c = darker(kSkin, 0.07f * (1.0f - smooth01(55.0f, 65.0f, d)));
        return Rgb{c.r + n, c.g + n, c.b + n};
    });
    const auto contrast = [&](float merge, int* border) {
        const auto  map = pose::makeToonMap(source, merge);
        const float inside = red(*map, 256, 256);
        const float outside = red(*map, 256 + 120, 256);
        const float lo = inside + (outside - inside) * 0.1f;
        const float hi = inside + (outside - inside) * 0.9f;
        *border = 0;
        for (int x = 256; x < 256 + 120; ++x) {
            const float v = red(*map, x, 256);
            *border += (v > lo && v < hi) ? 1 : 0;
        }
        return outside - inside;
    };
    int         borderLow = 0;
    int         borderHigh = 0;
    const float low = contrast(0.0f, &borderLow);
    const float high = contrast(1.0f, &borderHigh);
    std::printf("     merge: a 0.070 feature is %.4f (border %d) at Color Merge 0 and %.4f (border %d) at 100\n", low, borderLow, high,
                borderHigh);
    check(low > 0.055f && borderLow <= 3, "at a low Color Merge a pale feature is a shape of its own, sharply bordered");
    check(borderHigh >= borderLow * 3, "at a high one its border is left soft: it is one area with the skin");

    check(pose::toonMapKey(0.35f) == pose::toonMapKey(0.35f) && pose::toonMapKey(0.35f) != pose::toonMapKey(0.36f),
          "the key tells two settings apart");
    check(pose::toonMergeDistance(0.0f) > 0.0f && pose::toonMergeDistance(1.0f) > pose::toonMergeDistance(0.0f) &&
              pose::toonMergeDistance(2.0f) == pose::toonMergeDistance(1.0f),
          "the merge distance grows with the setting, within its range");

    const auto again = pose::makeToonMap(source, kDefaultMerge);
    const auto once = pose::makeToonMap(source, kDefaultMerge);
    check(again->pixels == once->pixels, "the same image and setting give the same map, byte for byte");
}

Rgb texel(const DecodedImage& image, int x, int y) {
    const uint8_t* p = image.pixels.data() + (static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) * 4;
    return {static_cast<float>(p[0]) / 255.0f, static_cast<float>(p[1]) / 255.0f, static_cast<float>(p[2]) / 255.0f};
}

int alphaOf(const DecodedImage& image, int x, int y) {
    return image.pixels[(static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) * 4 + 3];
}

float apart(const Rgb& a, const Rgb& b) {
    return std::max(std::abs(a.r - b.r), std::max(std::abs(a.g - b.g), std::abs(a.b - b.b)));
}

void checkBoldFeatures() {
    // A brow — a dark stroke 300 texels long and 32 tall, 0.36 darker than the skin — a SPECK as
    // dark, a texel in radius, and a soft SHADE 0.15 darker than the skin (the tone round an eye),
    // under a light that falls off across the map (the local tone is not one number). Bold
    // Features darkens the stroke; the shade — not dark enough to be a feature — and the skin it
    // leaves as they are, and the speck — nothing out of focus — it darkens far less.
    constexpr int size = 1024;
    Noise         noise;
    const DecodedImage source = paint(size, size, [&](int x, int y) {
        const float light = 1.0f - 0.12f * static_cast<float>(x) / static_cast<float>(size);
        const float n = noise.next() * 0.01f;
        float       dark = 0.0f;
        if (x >= 360 && x < 660 && y >= 300 && y < 332) {
            dark = 0.36f;
        }
        if (std::hypot(static_cast<float>(x) - 512.5f, static_cast<float>(y) - 720.5f) <= 1.0f) {
            dark = 0.36f;
        }
        dark = std::max(dark, 0.15f * (1.0f - smooth01(30.0f, 60.0f, std::hypot(static_cast<float>(x) - 800.0f, static_cast<float>(y) - 800.0f))));
        const Rgb c = darker(kSkin, dark);
        return Rgb{c.r * light + n, c.g * light + n, c.b * light + n};
    });
    pose::ToonMapOptions plain;
    pose::ToonMapOptions bold;
    bold.boldFeatures = 1.0f;
    const auto  mapPlain = pose::makeToonMap(source, plain);
    const auto  mapBold = pose::makeToonMap(source, bold);
    const float browPlain = red(*mapPlain, 512, 316);
    const float browBold = red(*mapBold, 512, 316);
    const float skinPlain = red(*mapPlain, 512, 520);
    const float skinBold = red(*mapBold, 512, 520);
    const float shadePlain = red(*mapPlain, 800, 800);
    const float shadeBold = red(*mapBold, 800, 800);
    float       speckPlain = 1.0f;
    float       speckBold = 1.0f;
    for (int y = 714; y <= 727; ++y) {
        for (int x = 506; x <= 519; ++x) {
            speckPlain = std::min(speckPlain, red(*mapPlain, x, y));
            speckBold = std::min(speckBold, red(*mapBold, x, y));
        }
    }
    std::printf("     bold: brow %.3f -> %.3f, skin %.3f -> %.3f, a soft shade %.3f -> %.3f, a speck %.3f -> %.3f\n", browPlain, browBold,
                skinPlain, skinBold, shadePlain, shadeBold, speckPlain, speckBold);
    check(browBold < browPlain - 0.12f, "Bold Features darkens a brow");
    check(std::abs(skinBold - skinPlain) < 0.01f, "... leaves the skin as it is");
    check(std::abs(shadeBold - shadePlain) < 0.01f, "... and a soft shade: what is a little darker is no feature");
    check(speckPlain - speckBold < 0.5f * (browPlain - browBold), "... and darkens a speck far less: a spot is nothing to draw in");
    float left = 1.0f;
    float right = 1.0f;
    for (int y = 304; y < 328; ++y) {
        left = std::min(left, red(*mapBold, 400, y));
        right = std::min(right, red(*mapBold, 620, y));
    }
    check(std::abs(left - right) < 0.08f, "... evenly along the stroke");
    check(pose::toonMapKey(plain) != pose::toonMapKey(bold), "the key tells a bold map from a plain one");
}

void checkEyeMap() {
    // A photographed eye, as an atlas has it: a warm, shaded white with veins; an iris 70 texels in
    // radius — a grey blue body, an amber ring round the pupil, a darker edge, fibres all through
    // it — and a pupil painted as a DARK SHADE OF THE IRIS, not as black.
    constexpr int   size = 512;
    constexpr float cx = 256.0f;
    constexpr float cy = 256.0f;
    Noise           noise;
    const DecodedImage source = paint(size, size, [&](int x, int y) {
        const float dx = static_cast<float>(x) - cx;
        const float dy = static_cast<float>(y) - cy;
        const float d = std::hypot(dx, dy);
        const float n = noise.next();
        if (d > 72.0f) {
            // The white: darker toward the corners (the lids' shadow, baked in), a vein here and there.
            const float shade = 1.0f - 0.22f * smooth01(80.0f, 330.0f, d);
            const float vein = (std::abs(std::sin(static_cast<float>(x) * 0.11f + static_cast<float>(y) * 0.07f)) > 0.995f) ? 0.10f : 0.0f;
            return Rgb{(0.80f + n * 0.01f) * shade, (0.72f - vein + n * 0.01f) * shade, (0.68f - vein + n * 0.01f) * shade};
        }
        if (d < 22.0f) {
            return Rgb{0.07f + n * 0.01f, 0.14f + n * 0.01f, 0.17f + n * 0.01f}; // the pupil
        }
        const float fibre = 0.05f * std::sin(std::atan2(dy, dx) * 40.0f) + n * 0.02f;
        const float amber = 1.0f - smooth01(26.0f, 40.0f, d);
        const float edge = smooth01(60.0f, 70.0f, d);
        Rgb         c = {0.30f + fibre, 0.42f + fibre, 0.50f + fibre};
        c = {c.r + (0.56f - c.r) * amber, c.g + (0.47f - c.g) * amber, c.b + (0.36f - c.b) * amber};
        c = {c.r * (1.0f - 0.35f * edge), c.g * (1.0f - 0.35f * edge), c.b * (1.0f - 0.35f * edge)};
        return c;
    });
    pose::ToonMapOptions options;
    options.eye = true;
    const auto map = pose::makeToonMap(source, options);
    check(map != nullptr && map->width == 512, "an eye's map is made");
    if (!map) {
        return;
    }

    const Rgb paperNear = texel(*map, 256 + 110, 256);
    const Rgb paperFar = texel(*map, 40, 60);
    std::printf("     eye: the white %.3f %.3f %.3f by the iris, %.3f %.3f %.3f in a corner\n", paperNear.r, paperNear.g, paperNear.b,
                paperFar.r, paperFar.g, paperFar.b);
    check(paperNear.r > 0.9f && apart(paperNear, {paperNear.r, paperNear.r, paperNear.r}) < 0.02f, "an eye's white is white, with no color");
    check(apart(paperNear, paperFar) < 0.02f, "... the same white in the lids' shadow");

    const Rgb body = texel(*map, 256 + 50, 256);
    const Rgb ring = texel(*map, 256, 256 - 32);
    const Rgb fibreA = texel(*map, 256 - 34, 256 + 34);
    const Rgb pupil = texel(*map, 256, 256);
    const Rgb rim = texel(*map, 256 + 66, 256);
    std::printf("     eye: iris %.3f %.3f %.3f, where its amber ring was %.3f %.3f %.3f, rim %.3f %.3f %.3f, pupil %.3f %.3f %.3f\n", body.r,
                body.g, body.b, ring.r, ring.g, ring.b, rim.r, rim.g, rim.b, pupil.r, pupil.g, pupil.b);
    check(apart(body, ring) < 0.02f && apart(body, fibreA) < 0.02f, "an iris is ONE flat color: its ring and its fibres are gone");
    check(body.b > body.r + 0.05f, "... a color of the iris's own hue");
    check(pupil.r < 0.04f && pupil.g < 0.04f && pupil.b < 0.04f, "a pupil painted as a dark shade is found, and drawn black");
    check(apart(texel(*map, 256 + 14, 256), pupil) < 0.04f && apart(texel(*map, 256 + 30, 256), body) < 0.04f,
          "... a disc of the pupil's own size");
    check(rim.b < body.b * 0.6f && rim.b > 0.03f, "the iris has a rim: a darker shade of its color, along the white");

    // The catchlight: in the alpha, one dot up and to the left of the pupil.
    int    dot = 0;
    double dotX = 0.0;
    double dotY = 0.0;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            if (alphaOf(*map, x, y) < 128) {
                ++dot;
                dotX += x;
                dotY += y;
            }
        }
    }
    if (dot > 0) {
        dotX /= dot;
        dotY /= dot;
    }
    std::printf("     eye: the catchlight is %d texels about (%.1f, %.1f)\n", dot, dotX, dotY);
    check(dot > 250 && dot < 700, "an eye's map carries ONE catchlight in its alpha, a sixth of the iris across");
    check(dotX < cx - 10.0 && dotX > cx - 35.0 && dotY < cy - 10.0 && dotY > cy - 35.0, "... up and to the left of the pupil");
    check(alphaOf(*map, 256 + 60, 256 + 60) == 255 && alphaOf(*map, 30, 30) == 255, "... and nothing else");

    pose::ToonMapOptions skin;
    check(pose::toonMapKey(options) != pose::toonMapKey(skin), "the key tells an eye's map from a skin's");
    pose::ToonMapOptions boldEye = options;
    boldEye.boldFeatures = 1.0f;
    check(pose::toonMapKey(options) == pose::toonMapKey(boldEye), "... and Bold Features is no setting of an eye's");
    const auto again = pose::makeToonMap(source, options);
    check(again && again->pixels == map->pixels, "the same eye gives the same map, byte for byte");
}

void checkEyeParts() {
    // AN ATLAS THAT KEEPS THE IRIS APART FROM THE WHITE, as many figures' do: in its upper half
    // the white's island — a pink, veined disc on a dark red ground — and in its lower half the
    // iris's: a hazel iris with fibres round a dark grey pupil, on a dark olive ground. Nothing
    // white stands round the iris, so read by its picture it is the lightest thing in sight and
    // comes out as the paper; the MODEL says which texels its iris zone draws from.
    constexpr int   size = 512;
    constexpr float ix = 256.0f;
    constexpr float iy = 384.0f;
    Noise           noise;
    const DecodedImage source = paint(size, size, [&](int x, int y) {
        const float n = noise.next();
        if (y < 256) {
            const float d = std::hypot(static_cast<float>(x) - 256.0f, static_cast<float>(y) - 128.0f);
            if (d > 110.0f) {
                return Rgb{0.36f + n * 0.01f, 0.02f, 0.02f};
            }
            const float vein = (std::abs(std::sin(static_cast<float>(x) * 0.13f + static_cast<float>(y) * 0.09f)) > 0.99f) ? 0.2f : 0.0f;
            return Rgb{0.86f + n * 0.01f, 0.70f - vein, 0.68f - vein};
        }
        const float dx = static_cast<float>(x) - ix;
        const float dy = static_cast<float>(y) - iy;
        const float d = std::hypot(dx, dy);
        if (d > 64.0f) {
            return Rgb{0.26f + n * 0.01f, 0.26f + n * 0.01f, 0.20f};
        }
        if (d < 20.0f) {
            return Rgb{0.20f, 0.22f, 0.21f};
        }
        const float fibre = 0.06f * std::sin(std::atan2(dy, dx) * 36.0f) + n * 0.02f;
        return Rgb{0.60f + fibre, 0.50f + fibre, 0.30f + fibre};
    });
    // The model's word: the white's island, and the iris zone — a ring: its pupil is another
    // zone's, with no texture of its own.
    pose::ToonEyeParts parts;
    parts.size = pose::kToonEyePartCells;
    parts.cells.assign(static_cast<std::size_t>(parts.size) * static_cast<std::size_t>(parts.size), pose::ToonEyeParts::kUnknown);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            uint8_t& cell = parts.cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x)];
            if (std::hypot(static_cast<float>(x) - 256.0f, static_cast<float>(y) - 128.0f) <= 108.0f) {
                cell = pose::ToonEyeParts::kWhite;
            }
            const float d = std::hypot(static_cast<float>(x) - ix, static_cast<float>(y) - iy);
            if (d >= 20.0f && d <= 62.0f) {
                cell = pose::ToonEyeParts::kIris;
            }
        }
    }
    pose::ToonMapOptions options;
    options.eye = true;

    const auto byPicture = pose::makeToonMap(source, options);
    const auto named = pose::makeToonMap(source, options, &parts);
    check(byPicture != nullptr && named != nullptr, "an eye's map is made with the model's parts");
    if (!byPicture || !named) {
        return;
    }
    const Rgb lost = texel(*byPicture, 256 + 40, 384);
    const Rgb iris = texel(*named, 256 + 40, 384);
    const Rgb iris2 = texel(*named, 256 - 28, 384 + 28);
    const Rgb rim = texel(*named, 256 + 59, 384);
    const Rgb hole = texel(*named, 256, 384);
    const Rgb white = texel(*named, 256 + 60, 128);
    std::printf("     parts: the iris by its picture %.3f %.3f %.3f; by the model's word %.3f %.3f %.3f, rim %.3f %.3f %.3f\n", lost.r, lost.g,
                lost.b, iris.r, iris.g, iris.b, rim.r, rim.g, rim.b);
    check(lost.r > 0.9f && lost.g > 0.9f, "(read by its picture, an iris with no white round it is washed out: all but the paper)");
    check(iris.r > iris.b + 0.15f && iris.r < 0.85f, "by the model's word the iris has its own color");
    check(apart(iris, iris2) < 0.02f, "... one flat color");
    check(rim.r < iris.r * 0.6f && rim.r > 0.05f, "... with a rim");
    check(hole.r < 0.04f && hole.g < 0.04f && hole.b < 0.04f, "what the iris encloses is the pupil, black");
    check(white.r > 0.9f && apart(white, {white.r, white.r, white.r}) < 0.02f, "the white's texels are white, whatever is painted there");
    int dot = 0;
    for (int y = 256; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            dot += alphaOf(*named, x, y) < 128 ? 1 : 0;
        }
    }
    check(dot > 150 && dot < 600 && alphaOf(*named, 256 - 19, 384 - 19) < 128, "... and the iris has its catchlight");

    // THE IRIS'S COLOR, SET.
    pose::ToonMapOptions set = options;
    set.irisCustom = true;
    set.irisColor[0] = 0.10f;
    set.irisColor[1] = 0.70f;
    set.irisColor[2] = 0.30f;
    const auto green = pose::makeToonMap(source, set, &parts);
    const Rgb  body = texel(*green, 256 + 40, 384);
    const Rgb  greenRim = texel(*green, 256 + 59, 384);
    std::printf("     parts: set to 0.10 0.70 0.30 the iris is %.3f %.3f %.3f, its rim %.3f %.3f %.3f\n", body.r, body.g, body.b, greenRim.r,
                greenRim.g, greenRim.b);
    check(apart(body, {0.10f, 0.70f, 0.30f}) < 0.02f, "a set iris color is the iris's color");
    check(greenRim.g < body.g * 0.6f && greenRim.g > greenRim.r, "... and its rim a darker shade of it");
    check(texel(*green, 256, 384).g < 0.04f && apart(texel(*green, 256 + 60, 128), white) < 0.01f, "... the pupil and the white as they were");
    check(pose::toonMapKey(set) != pose::toonMapKey(options), "the key tells a set iris color from none");
    pose::ToonMapOptions other = set;
    other.irisColor[2] = 0.31f;
    check(pose::toonMapKey(set) != pose::toonMapKey(other), "... and one color from another, a level apart");
    pose::ToonMapOptions skin = set;
    skin.eye = false;
    pose::ToonMapOptions plainSkin;
    check(pose::toonMapKey(skin) == pose::toonMapKey(plainSkin), "... and is no setting of a skin's map");
    check(pose::toonMapKey(set) >= 0, "a key is never negative");
}

void checkDarkEye() {
    // ONE ZONE FOR THE WHOLE EYEBALL (read by its picture), and an iris so dark that it merges
    // with its pupil: a brown-black disc on the white. It is the iris all the same — it takes
    // its own (dark) color, a pupil is drawn in it, it has a rim and a catchlight — and a set
    // color takes there too.
    constexpr int size = 512;
    Noise         noise;
    const DecodedImage source = paint(size, size, [&](int x, int y) {
        const float d = std::hypot(static_cast<float>(x) - 256.0f, static_cast<float>(y) - 256.0f);
        const float n = noise.next();
        if (d > 70.0f) {
            return Rgb{0.80f + n * 0.01f, 0.76f + n * 0.01f, 0.74f + n * 0.01f};
        }
        if (d < 24.0f) {
            return Rgb{0.02f, 0.02f, 0.02f};
        }
        return Rgb{0.115f + n * 0.01f, 0.075f + n * 0.005f, 0.05f};
    });
    pose::ToonMapOptions options;
    options.eye = true;
    const auto map = pose::makeToonMap(source, options);
    check(map != nullptr, "a dark eye's map is made");
    if (!map) {
        return;
    }
    const Rgb iris = texel(*map, 256 + 45, 256);
    const Rgb pupil = texel(*map, 256, 256);
    std::printf("     dark eye: iris %.3f %.3f %.3f, pupil %.3f %.3f %.3f\n", iris.r, iris.g, iris.b, pupil.r, pupil.g, pupil.b);
    check(iris.r > iris.b + 0.03f && iris.r > 0.06f, "an iris that merged with its pupil keeps a color of its own");
    check(pupil.r < 0.04f && pupil.g < 0.04f, "... and has a pupil");
    int dot = 0;
    for (std::size_t i = 3; i < map->pixels.size(); i += 4) {
        dot += map->pixels[i] < 128 ? 1 : 0;
    }
    check(dot > 250 && dot < 800, "... and a catchlight");
    pose::ToonMapOptions set = options;
    set.irisCustom = true;
    set.irisColor[0] = 0.85f;
    set.irisColor[1] = 0.45f;
    set.irisColor[2] = 0.10f;
    const auto amber = pose::makeToonMap(source, set);
    check(amber && apart(texel(*amber, 256 + 45, 256), {0.85f, 0.45f, 0.10f}) < 0.02f && texel(*amber, 256, 256).r < 0.04f,
          "a set color takes on a dark eye too, round its pupil");
}

int bake(int argc, char** argv) {
    if (argc < 6) {
        std::fprintf(stderr, "usage: --bake in.rgba width height out.rgba [colorMerge 0..1] [boldFeatures 0..1] [eye 0|1]\n"
                             "              [iris r g b | -] [parts.raw: 512 x 512 bytes, 0 none / 1 white / 2 iris / 3 pupil]\n");
        return 2;
    }
    DecodedImage source;
    source.width = static_cast<uint32_t>(std::atoi(argv[3]));
    source.height = static_cast<uint32_t>(std::atoi(argv[4]));
    source.pixels.resize(static_cast<std::size_t>(source.width) * source.height * 4);
    std::ifstream in(argv[2], std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(source.pixels.data()), static_cast<std::streamsize>(source.pixels.size()))) {
        std::fprintf(stderr, "cannot read %zu bytes from %s\n", source.pixels.size(), argv[2]);
        return 2;
    }
    const float           merge = argc > 6 ? static_cast<float>(std::atof(argv[6])) : kDefaultMerge;
    pose::ToonMapOptions options;
    options.colorMerge = merge;
    options.boldFeatures = argc > 7 ? static_cast<float>(std::atof(argv[7])) : 0.0f;
    options.eye = argc > 8 && std::atoi(argv[8]) != 0;
    int next = 9;
    if (argc > next && std::strcmp(argv[next], "-") == 0) {
        ++next;
    } else if (argc > next + 2) {
        options.irisCustom = true;
        for (int c = 0; c < 3; ++c) {
            options.irisColor[c] = static_cast<float>(std::atof(argv[next + c]));
        }
        next += 3;
    }
    pose::ToonEyeParts parts;
    if (argc > next) {
        parts.size = pose::kToonEyePartCells;
        parts.cells.resize(static_cast<std::size_t>(parts.size) * static_cast<std::size_t>(parts.size));
        std::ifstream mask(argv[next], std::ios::binary);
        if (!mask.read(reinterpret_cast<char*>(parts.cells.data()), static_cast<std::streamsize>(parts.cells.size()))) {
            std::fprintf(stderr, "cannot read the parts mask %s\n", argv[next]);
            return 2;
        }
    }
    const auto start = std::chrono::steady_clock::now();
    const auto map = pose::makeToonMap(source, options, parts.empty() ? nullptr : &parts);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (!map) {
        std::fprintf(stderr, "no map\n");
        return 1;
    }
    std::ofstream out(argv[5], std::ios::binary);
    out.write(reinterpret_cast<const char*>(map->pixels.data()), static_cast<std::streamsize>(map->pixels.size()));
    std::printf("%u x %u -> %u x %u in %.3f s (Color Merge %.2f)\n", source.width, source.height, map->width, map->height, seconds, merge);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--bake") == 0) {
        return bake(argc, argv);
    }
    checkGrain();
    checkSoftFeature();
    checkThinLine();
    checkFaintBlotch();
    checkGradient();
    checkWrap();
    checkSizes();
    checkMerge();
    checkBoldFeatures();
    checkEyeMap();
    checkEyeParts();
    checkDarkEye();
    std::printf("%s\n", failures == 0 ? "all cartoon map checks passed" : "CARTOON MAP CHECKS FAILED");
    return failures == 0 ? 0 : 1;
}
