// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonmap.cpp
 * @brief The cartoon map's filter (toonmap.h has what it is for).
 */

#include "toonmap.h"

#include "modeldata.h"
#include "parallelfor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace pose {

namespace {

// The share of the merge distance the smoothing's color weight falls off over (its Gaussian's
// sigma): colors a merge distance apart weigh a quarter in each other's average — two areas —
// and colors half of it apart two thirds: one. Chosen by looking (0.4 left skin mottled, 0.8
// melted a pale lip into the face).
constexpr float kRangeShare = 0.6f;

// What the sharpening takes for a BORDER: the two most different readings of its lattice this
// many merge distances apart (nothing below the first, in full from the second). Chosen on four
// skin maps: at 0.75 .. 1.25 the soft shading round an eye came out as a hard-edged patch on one
// side and soft on the other; at 2.5 .. 3.5 a lip's border stayed soft.
constexpr float kBorderFrom = 1.5f;
constexpr float kBorderFull = 2.5f;

// The color weight as a table over the squared color distance: exp(-d2 / (2 sigma^2)), cut where
// it is under a thousandth (d = 4 sigma). Indexed by d2 * kLutSize / (16 sigma^2), so the table
// itself is the same for every sigma.
constexpr int kLutSize = 2048;

const std::array<float, kLutSize>& rangeLut() {
    static const std::array<float, kLutSize> lut = [] {
        std::array<float, kLutSize> t{};
        for (int i = 0; i < kLutSize; ++i) {
            t[static_cast<std::size_t>(i)] = std::exp(-8.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(kLutSize));
        }
        return t;
    }();
    return lut;
}

// The working image: three floats a texel, display units.
struct Plane {
    int                w = 0;
    int                h = 0;
    std::vector<float> rgb;
};

// @p source reduced to at most kToonMapMaxSize a side by whole blocks (each working texel the
// mean of an f x f block, f a power of two), as floats.
Plane workingPlane(const DecodedImage& source) {
    int factor = 1;
    while (std::max(source.width, source.height) / static_cast<uint32_t>(factor) > kToonMapMaxSize) {
        factor *= 2;
    }
    Plane plane;
    plane.w = static_cast<int>((source.width + static_cast<uint32_t>(factor) - 1) / static_cast<uint32_t>(factor));
    plane.h = static_cast<int>((source.height + static_cast<uint32_t>(factor) - 1) / static_cast<uint32_t>(factor));
    plane.rgb.resize(static_cast<std::size_t>(plane.w) * static_cast<std::size_t>(plane.h) * 3);
    const int      sw = static_cast<int>(source.width);
    const int      sh = static_cast<int>(source.height);
    const uint8_t* px = source.pixels.data();
    parallelFor(plane.h, [&](int y) {
        float* out = plane.rgb.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(plane.w) * 3;
        const int y0 = y * factor;
        const int y1 = std::min(y0 + factor, sh);
        for (int x = 0; x < plane.w; ++x) {
            const int x0 = x * factor;
            const int x1 = std::min(x0 + factor, sw);
            uint32_t  sum[3] = {0, 0, 0};
            for (int sy = y0; sy < y1; ++sy) {
                const uint8_t* p = px + (static_cast<std::size_t>(sy) * static_cast<std::size_t>(sw) + static_cast<std::size_t>(x0)) * 4;
                for (int sx = x0; sx < x1; ++sx, p += 4) {
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                }
            }
            const float scale = 1.0f / (255.0f * static_cast<float>((y1 - y0) * (x1 - x0)));
            out[x * 3 + 0] = static_cast<float>(sum[0]) * scale;
            out[x * 3 + 1] = static_cast<float>(sum[1]) * scale;
            out[x * 3 + 2] = static_cast<float>(sum[2]) * scale;
        }
    });
    return plane;
}

// For each x (or y) of a row of @p size texels, where the tap @p offset texels along lies — the
// image WRAPS: a tiling map's two edges are neighbours, and an atlas's edges are background.
std::vector<int> wrappedTaps(int size, int offset) {
    std::vector<int> taps(static_cast<std::size_t>(size));
    for (int i = 0; i < size; ++i) {
        int t = (i + offset) % size;
        taps[static_cast<std::size_t>(i)] = t < 0 ? t + size : t;
    }
    return taps;
}

// Rows are worked in bands of this many: enough bands to balance the cores, few enough that
// claiming one costs nothing.
constexpr int kBandRows = 16;

template <typename RowFn>
void forEachRow(int rows, RowFn&& fn) {
    const int bands = (rows + kBandRows - 1) / kBandRows;
    parallelFor(bands, [&](int band) {
        const int y1 = std::min((band + 1) * kBandRows, rows);
        for (int y = band * kBandRows; y < y1; ++y) {
            fn(y);
        }
    });
}

// ONE PASS of the edge-avoiding smoothing: every texel becomes the mean of nine readings — a
// 3 x 3 kernel (1 2 1 each way) whose taps stand @p step texels apart ("a trous": the passes with
// growing steps reach a long way with few readings, each working on what the finer ones already
// smoothed) — each reading weighed by the kernel AND by how near its color is to the texel's own
// (@p invRange = kLutSize / (16 sigma^2), the table's index scale).
//
// (A 5 x 5 kernel is the textbook's. Tried beside this one on four skin maps, it gave the same
// picture — a mean difference of half a level — at twice the time, and a character has a dozen
// maps to make.)
void smoothPass(const Plane& in, Plane& out, int step, float invRange) {
    static const float                    kernel[3] = {0.25f, 0.5f, 0.25f};
    const std::array<float, kLutSize>&    lut = rangeLut();
    const float                           lutEnd = static_cast<float>(kLutSize - 1);
    const std::array<std::vector<int>, 3> xTap = {wrappedTaps(in.w, -step), wrappedTaps(in.w, 0), wrappedTaps(in.w, step)};
    const std::array<std::vector<int>, 3> yTap = {wrappedTaps(in.h, -step), wrappedTaps(in.h, 0), wrappedTaps(in.h, step)};
    const std::size_t                     stride = static_cast<std::size_t>(in.w) * 3;
    forEachRow(in.h, [&](int y) {
        const float* rows[3];
        for (int t = 0; t < 3; ++t) {
            rows[t] = in.rgb.data() + static_cast<std::size_t>(yTap[static_cast<std::size_t>(t)][static_cast<std::size_t>(y)]) * stride;
        }
        float* dst = out.rgb.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < in.w; ++x) {
            const float* own = rows[1] + static_cast<std::size_t>(x) * 3;
            const float  r = own[0];
            const float  g = own[1];
            const float  b = own[2];
            float        sumR = 0.0f;
            float        sumG = 0.0f;
            float        sumB = 0.0f;
            float        sumW = 0.0f;
            for (int ty = 0; ty < 3; ++ty) {
                const float* row = rows[ty];
                const float  ky = kernel[ty];
                for (int tx = 0; tx < 3; ++tx) {
                    const float* p = row + static_cast<std::size_t>(xTap[static_cast<std::size_t>(tx)][static_cast<std::size_t>(x)]) * 3;
                    const float  dr = p[0] - r;
                    const float  dg = p[1] - g;
                    const float  db = p[2] - b;
                    const float  at = (dr * dr + dg * dg + db * db) * invRange;
                    if (at < lutEnd) {
                        const float w = ky * kernel[tx] * lut[static_cast<std::size_t>(at)];
                        sumR += p[0] * w;
                        sumG += p[1] * w;
                        sumB += p[2] * w;
                        sumW += w;
                    }
                }
            }
            // (The texel's own reading is always in: sumW is at least the kernel's middle.)
            const float inv = 1.0f / sumW;
            dst[x * 3 + 0] = sumR * inv;
            dst[x * 3 + 1] = sumG * inv;
            dst[x * 3 + 2] = sumB * inv;
        }
    });
}

// ONE PASS of border sharpening. The smoothing leaves a border that FADES — an areola's rim, a
// lip's — as a slope between two flat areas; a drawing has a line there. Each texel looks at the
// nine readings of a 3 x 3 lattice @p step texels apart, takes the two that differ most (the one
// farthest from their mean, and the one farthest from that): where those two are a border's two
// sides — more than about @p merge apart — and the texel's own color lies BETWEEN them, on the
// line from one to the other, it is moved toward the nearer. The slope steepens from both ends
// and the step ends up at its middle, so a feature keeps its size.
//
// Three things keep this from being a posterizer, each from a picture that was one:
//   - "between them": a color that is neither side's nor a mixture of the two — the blue of a
//     feather between its black outline and a yellow ribbon — is a third area's and is left;
//   - "on a slope toward it": the reading HALF WAY to the nearer side must already be part of
//     the way there in color. An area of its own that merely lies between a darker and a lighter
//     one — skin between a tattoo's stroke and a pale patch — has its own color half way too,
//     and stays (without this, such skin turned pale all along the stroke);
//   - "well over merge apart within the lattice" (kBorderFrom .. kBorderFull) tells a border
//     from a gradient: a tone that changes by less than that over the lattice's width (the
//     shading round an eye, skin tone across a chest) is left a gradient — no false contours.
void snapPass(const Plane& in, Plane& out, int step, float merge) {
    constexpr float kSnap = 0.6f; // the share of the way a texel goes in one pass
    const int       half = std::max(step / 2, 1);
    const std::array<std::vector<int>, 3> xTap = {wrappedTaps(in.w, -step), wrappedTaps(in.w, 0), wrappedTaps(in.w, step)};
    const std::array<std::vector<int>, 3> yTap = {wrappedTaps(in.h, -step), wrappedTaps(in.h, 0), wrappedTaps(in.h, step)};
    const std::array<std::vector<int>, 3> xHalf = {wrappedTaps(in.w, -half), wrappedTaps(in.w, 0), wrappedTaps(in.w, half)};
    const std::array<std::vector<int>, 3> yHalf = {wrappedTaps(in.h, -half), wrappedTaps(in.h, 0), wrappedTaps(in.h, half)};
    const std::size_t stride = static_cast<std::size_t>(in.w) * 3;
    const float       spanFrom = kBorderFrom * merge;
    const float       spanFull = kBorderFull * merge;
    forEachRow(in.h, [&](int y) {
        const float* rows[3];
        for (int t = 0; t < 3; ++t) {
            rows[t] = in.rgb.data() + static_cast<std::size_t>(yTap[static_cast<std::size_t>(t)][static_cast<std::size_t>(y)]) * stride;
        }
        float* dst = out.rgb.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < in.w; ++x) {
            const float* tap[9];
            float        mean[3] = {0.0f, 0.0f, 0.0f};
            for (int ty = 0; ty < 3; ++ty) {
                for (int tx = 0; tx < 3; ++tx) {
                    const float* p = rows[ty] + static_cast<std::size_t>(xTap[static_cast<std::size_t>(tx)][static_cast<std::size_t>(x)]) * 3;
                    tap[ty * 3 + tx] = p;
                    mean[0] += p[0];
                    mean[1] += p[1];
                    mean[2] += p[2];
                }
            }
            const float* own = tap[4];
            const auto   farthestFrom = [&](const float* from) {
                int   best = 0;
                float most = -1.0f;
                for (int i = 0; i < 9; ++i) {
                    const float dr = tap[i][0] - from[0];
                    const float dg = tap[i][1] - from[1];
                    const float db = tap[i][2] - from[2];
                    const float d2 = dr * dr + dg * dg + db * db;
                    if (d2 > most) {
                        most = d2;
                        best = i;
                    }
                }
                return best;
            };
            mean[0] *= 1.0f / 9.0f;
            mean[1] *= 1.0f / 9.0f;
            mean[2] *= 1.0f / 9.0f;
            const int    i1 = farthestFrom(mean);
            const int    i2 = farthestFrom(tap[i1]);
            const float* e1 = tap[i1];
            const float* e2 = tap[i2];
            const float  d[3] = {e2[0] - e1[0], e2[1] - e1[1], e2[2] - e1[2]};
            const float  span2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            float        move = 0.0f;
            const float* toward = own;
            if (span2 > spanFrom * spanFrom) {
                const float o[3] = {own[0] - e1[0], own[1] - e1[1], own[2] - e1[2]};
                const float along = std::clamp((o[0] * d[0] + o[1] * d[1] + o[2] * d[2]) / span2, 0.0f, 1.0f);
                const float off[3] = {o[0] - along * d[0], o[1] - along * d[1], o[2] - along * d[2]};
                const float span = std::sqrt(span2);
                const float aside = std::sqrt(off[0] * off[0] + off[1] * off[1] + off[2] * off[2]) / span;
                const float border = std::clamp((span - spanFrom) / (spanFull - spanFrom), 0.0f, 1.0f);
                const float between = 1.0f - std::clamp((aside - 0.15f) / 0.15f, 0.0f, 1.0f);
                // WHICH SIDE. A texel takes the side its own color is nearer to — except ON THE
                // SLOPE OF A FAINT BORDER (the two sides under kFaintBorder merge distances apart:
                // an areola's rim, a lip's), where it is asked what its SURROUNDINGS are, the
                // lattice's mean. Where two colors are that close a photograph's grain decides
                // where one ends, row by row, and each texel deciding for itself the step comes
                // out drawn with a shaking hand; by the mean a bump of the border goes back to
                // the side that surrounds it, and the border is as round as it is at a glance.
                // A STRONG border — a brow's hairs, a tattoo's stroke — is where the painting
                // put it, and keeps every turn: decided by the mean, a brow lost its tail.
                constexpr float kFaintBorder = 3.0f;
                const float alongMean = std::clamp(
                    ((mean[0] - e1[0]) * d[0] + (mean[1] - e1[1]) * d[1] + (mean[2] - e1[2]) * d[2]) / span2, 0.0f, 1.0f);
                const bool  byMean = along > 0.2f && along < 0.8f && span < kFaintBorder * merge;
                const int   side = (byMean ? alongMean : along) < 0.5f ? i1 : i2;
                toward = tap[side];
                // The reading half way to that side, and how far toward it its color already is.
                const float* mid = in.rgb.data() +
                                   static_cast<std::size_t>(yHalf[static_cast<std::size_t>(side / 3)][static_cast<std::size_t>(y)]) * stride +
                                   static_cast<std::size_t>(xHalf[static_cast<std::size_t>(side % 3)][static_cast<std::size_t>(x)]) * 3;
                const float  way[3] = {toward[0] - own[0], toward[1] - own[1], toward[2] - own[2]};
                const float  way2 = way[0] * way[0] + way[1] * way[1] + way[2] * way[2];
                float        slope = 0.0f;
                if (way2 > 1.0e-8f) {
                    const float gone = ((mid[0] - own[0]) * way[0] + (mid[1] - own[1]) * way[1] + (mid[2] - own[2]) * way[2]) / way2;
                    slope = std::clamp((gone - 0.1f) / 0.25f, 0.0f, 1.0f);
                }
                move = kSnap * border * border * (3.0f - 2.0f * border) * between * between * (3.0f - 2.0f * between) * slope * slope *
                       (3.0f - 2.0f * slope);
            }
            dst[x * 3 + 0] = own[0] + (toward[0] - own[0]) * move;
            dst[x * 3 + 1] = own[1] + (toward[1] - own[1]) * move;
            dst[x * 3 + 2] = own[2] + (toward[2] - own[2]) * move;
        }
    });
}

// The finished borders are steps along the texel grid: a 3 x 3 Gaussian (sigma 0.7) takes the
// stair out of them. A plain blur, of every texel alike — the areas are flat by now.
void softenSteps(const Plane& in, Plane& out) {
    static const float     kernel[3] = {0.2095f, 0.5810f, 0.2095f};
    const std::vector<int> left = wrappedTaps(in.w, -1);
    const std::vector<int> right = wrappedTaps(in.w, 1);
    const std::vector<int> up = wrappedTaps(in.h, -1);
    const std::vector<int> down = wrappedTaps(in.h, 1);
    const std::size_t      stride = static_cast<std::size_t>(in.w) * 3;
    forEachRow(in.h, [&](int y) {
        const float* rows[3] = {in.rgb.data() + static_cast<std::size_t>(up[static_cast<std::size_t>(y)]) * stride,
                                in.rgb.data() + static_cast<std::size_t>(y) * stride,
                                in.rgb.data() + static_cast<std::size_t>(down[static_cast<std::size_t>(y)]) * stride};
        float*       dst = out.rgb.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < in.w; ++x) {
            const std::size_t xs[3] = {static_cast<std::size_t>(left[static_cast<std::size_t>(x)]) * 3, static_cast<std::size_t>(x) * 3,
                                       static_cast<std::size_t>(right[static_cast<std::size_t>(x)]) * 3};
            for (int c = 0; c < 3; ++c) {
                float sum = 0.0f;
                for (int ty = 0; ty < 3; ++ty) {
                    const float* row = rows[ty];
                    sum += kernel[ty] * (kernel[0] * row[xs[0] + static_cast<std::size_t>(c)] + kernel[1] * row[xs[1] + static_cast<std::size_t>(c)] +
                                         kernel[2] * row[xs[2] + static_cast<std::size_t>(c)]);
                }
                dst[x * 3 + c] = sum;
            }
        }
    });
}

// The widest step of the passes for a working image @p size texels on its longer side: 1/64 of
// it, 32 texels at most. The reach is a share of the IMAGE, so a map means the same whatever
// size it was painted at.
int widestStep(int size) {
    int most = 1;
    while (most < 32 && most * 2 * 64 <= size) {
        most *= 2;
    }
    return most;
}

// THE SMOOTHING's steps: up to the widest (at 2048 the passes together then gather color from
// some sixty texels round — a cheek, a breast — which is what flattens a blotch and not only a
// pore) and back down (the coarse passes leave a faint lattice of their own that the finer ones
// take out).
std::vector<int> smoothSteps(int most) {
    std::vector<int> steps;
    for (int s = 1; s <= most; s *= 2) {
        steps.push_back(s);
    }
    for (int s = most / 2; s >= 1; s /= 2) {
        steps.push_back(s);
    }
    return steps;
}

// THE SHARPENING's rounds: each from a lattice 9 texels wide down to one 3 wide (a border that
// fades over a dozen texels has its two sides in view of the first; the last makes the step a
// texel wide), with a light smoothing after each round — the snapped slope is a little ragged,
// and what the next round sharpens should be the border, not its own raggedness.
constexpr int kSharpenRounds = 2;

// ---------------------------------------------------------------------------------------------
// THE LOCAL TONE: what a texel's surroundings are at a wide scale, with the features in them left
// out — the skin an eyebrow is drawn on, the white of an eye round its iris. A grid of
// kToneCells cells on the image's longer side, read between its cells.
//
// It is the map's UPPER ENVELOPE: a plain wide average is pulled down by the very feature one
// wants to measure against it (a brow darkens its own surroundings by a third), so the average
// is taken again and again with every cell that is darker than the tone so far filled up to it.
// What is left is the tone of the lighter majority: skin, sclera. (The other way round — a light
// feature on a dark ground, a scar — is not a thing this is asked about.)
// ---------------------------------------------------------------------------------------------
constexpr int kToneCells = 64;
constexpr int kToneRounds = 4;

// The envelope's reach, as a share of the image's longer side (the average's sigma): a skin map's
// features are a brow's size; an eye map is an eye or two, and its iris is a fifth of it across.
constexpr float kSkinToneShare = 0.094f;
constexpr float kEyeToneShare = 0.156f;

inline float luma(const float* c) {
    return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
}

struct ToneGrid {
    int                w = 0;
    int                h = 0;
    int                block = 1; ///< Texels a cell, each way.
    std::vector<float> rgb;

    /// The tone at texel (x, y): read between the four cells round it, the grid wrapping as the
    /// image does.
    void at(int x, int y, float out[3]) const {
        const float gx = (static_cast<float>(x) + 0.5f) / static_cast<float>(block) - 0.5f;
        const float gy = (static_cast<float>(y) + 0.5f) / static_cast<float>(block) - 0.5f;
        const float fx = std::floor(gx);
        const float fy = std::floor(gy);
        const float tx = gx - fx;
        const float ty = gy - fy;
        const auto  wrap = [](int i, int n) {
            i %= n;
            return i < 0 ? i + n : i;
        };
        const int x0 = wrap(static_cast<int>(fx), w);
        const int x1 = wrap(static_cast<int>(fx) + 1, w);
        const int y0 = wrap(static_cast<int>(fy), h);
        const int y1 = wrap(static_cast<int>(fy) + 1, h);
        const float* p00 = rgb.data() + (static_cast<std::size_t>(y0) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x0)) * 3;
        const float* p10 = rgb.data() + (static_cast<std::size_t>(y0) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x1)) * 3;
        const float* p01 = rgb.data() + (static_cast<std::size_t>(y1) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x0)) * 3;
        const float* p11 = rgb.data() + (static_cast<std::size_t>(y1) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x1)) * 3;
        for (int c = 0; c < 3; ++c) {
            const float top = p00[c] + (p10[c] - p00[c]) * tx;
            const float bottom = p01[c] + (p11[c] - p01[c]) * tx;
            out[c] = top + (bottom - top) * ty;
        }
    }
};

// A separable Gaussian over a grid of @p channels floats a cell, wrapping.
void blurGrid(std::vector<float>& cells, int w, int h, int channels, float sigma) {
    const int          radius = std::max(1, static_cast<int>(std::ceil(sigma * 3.0f)));
    std::vector<float> kernel(static_cast<std::size_t>(radius) * 2 + 1);
    float              sum = 0.0f;
    for (int i = -radius; i <= radius; ++i) {
        const float k = std::exp(-static_cast<float>(i * i) / (2.0f * sigma * sigma));
        kernel[static_cast<std::size_t>(i + radius)] = k;
        sum += k;
    }
    for (float& k : kernel) {
        k /= sum;
    }
    const auto wrap = [](int i, int n) {
        i %= n;
        return i < 0 ? i + n : i;
    };
    std::vector<float> scratch(cells.size());
    const auto         pass = [&](const std::vector<float>& in, std::vector<float>& out, bool alongX) {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float* dst = out.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * static_cast<std::size_t>(channels);
                for (int c = 0; c < channels; ++c) {
                    dst[c] = 0.0f;
                }
                for (int i = -radius; i <= radius; ++i) {
                    const int    sx = alongX ? wrap(x + i, w) : x;
                    const int    sy = alongX ? y : wrap(y + i, h);
                    const float* src = in.data() + (static_cast<std::size_t>(sy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(sx)) * static_cast<std::size_t>(channels);
                    const float  k = kernel[static_cast<std::size_t>(i + radius)];
                    for (int c = 0; c < channels; ++c) {
                        dst[c] += src[c] * k;
                    }
                }
            }
        }
    };
    pass(cells, scratch, true);
    pass(scratch, cells, false);
}

ToneGrid localTone(const Plane& plane, float share) {
    ToneGrid grid;
    grid.block = std::max(1, (std::max(plane.w, plane.h) + kToneCells - 1) / kToneCells);
    grid.w = (plane.w + grid.block - 1) / grid.block;
    grid.h = (plane.h + grid.block - 1) / grid.block;
    const std::size_t count = static_cast<std::size_t>(grid.w) * static_cast<std::size_t>(grid.h);

    // Each cell's mean color and how much of it is anything at all: a texel that is all but black
    // is an atlas's unfilled background, not a tone (weight 0 under a luma of 0.02, 1 from 0.06).
    std::vector<float> cell(count * 4, 0.0f);
    parallelFor(grid.h, [&](int gy) {
        for (int gx = 0; gx < grid.w; ++gx) {
            const int y1 = std::min((gy + 1) * grid.block, plane.h);
            const int x1 = std::min((gx + 1) * grid.block, plane.w);
            float     sum[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            int       texels = 0;
            for (int y = gy * grid.block; y < y1; ++y) {
                const float* p = plane.rgb.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(plane.w) + static_cast<std::size_t>(gx * grid.block)) * 3;
                for (int x = gx * grid.block; x < x1; ++x, p += 3, ++texels) {
                    const float weight = std::clamp((luma(p) - 0.02f) / 0.04f, 0.0f, 1.0f);
                    sum[0] += p[0] * weight;
                    sum[1] += p[1] * weight;
                    sum[2] += p[2] * weight;
                    sum[3] += weight;
                }
            }
            float* out = cell.data() + (static_cast<std::size_t>(gy) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(gx)) * 4;
            const float inv = sum[3] > 1.0e-4f ? 1.0f / sum[3] : 0.0f;
            out[0] = sum[0] * inv;
            out[1] = sum[1] * inv;
            out[2] = sum[2] * inv;
            out[3] = texels > 0 ? sum[3] / static_cast<float>(texels) : 0.0f;
        }
    });

    const float sigma = std::max(share * static_cast<float>(std::max(grid.w, grid.h)), 0.5f);
    // The first average: of what there is, each cell by its share of real texels.
    std::vector<float> tone(count * 4);
    for (std::size_t i = 0; i < count; ++i) {
        const float k = cell[i * 4 + 3];
        tone[i * 4 + 0] = cell[i * 4 + 0] * k;
        tone[i * 4 + 1] = cell[i * 4 + 1] * k;
        tone[i * 4 + 2] = cell[i * 4 + 2] * k;
        tone[i * 4 + 3] = k;
    }
    blurGrid(tone, grid.w, grid.h, 4, sigma);
    grid.rgb.resize(count * 3);
    for (std::size_t i = 0; i < count; ++i) {
        const float k = tone[i * 4 + 3];
        for (int c = 0; c < 3; ++c) {
            grid.rgb[i * 3 + static_cast<std::size_t>(c)] = k > 1.0e-4f ? tone[i * 4 + static_cast<std::size_t>(c)] / k : 0.5f;
        }
    }
    // The envelope: darker cells filled up to the tone so far, and the average taken again.
    for (int round = 0; round < kToneRounds; ++round) {
        std::vector<float> lifted(count * 3);
        for (std::size_t i = 0; i < count; ++i) {
            const float* own = cell.data() + i * 4;
            const float* around = grid.rgb.data() + i * 3;
            const bool   keep = own[3] > 0.5f && luma(own) >= luma(around);
            for (int c = 0; c < 3; ++c) {
                lifted[i * 3 + static_cast<std::size_t>(c)] = keep ? own[c] : around[c];
            }
        }
        blurGrid(lifted, grid.w, grid.h, 3, sigma);
        grid.rgb.swap(lifted);
    }
    return grid;
}

// AN EYE'S PAPER IS WHITE, in two steps. Its BRIGHTNESS: every texel divided by its local tone's
// — the white of the eye as it was photographed, grey toward the lids — and brought to this
// white. Its COLOR: the lightest of what that leaves IS the paper (the sclera: the pink toward
// the lids is darker), and the whole map is balanced so that it is neutral. What is drawn on the
// paper (the iris, the pupil, the dark ring between) keeps its darkness and its color RELATIVE
// to it. (Divided channel by channel by the local tone — the first cut — a grey sclera whose
// surroundings run pink came out cyan; by the brightness alone it stayed the cream it was.)
constexpr float kEyePaper = 0.94f;

void whitenPaper(Plane& plane, const ToneGrid& tone) {
    const std::size_t stride = static_cast<std::size_t>(plane.w) * 3;
    forEachRow(plane.h, [&](int y) {
        float* row = plane.rgb.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < plane.w; ++x) {
            float around[3];
            tone.at(x, y, around);
            const float scale = kEyePaper / std::max(luma(around), 0.02f);
            for (int c = 0; c < 3; ++c) {
                row[x * 3 + c] = row[x * 3 + c] * scale; // (clamped after the balance)
            }
        }
    });
    // The paper's own color: the mean of the lightest sixth of the texels (every third each way
    // is plenty, and one thread keeps the sum the same on every machine).
    static constexpr int        kBins = 256;
    std::array<uint32_t, kBins> histogram{};
    uint32_t                    counted = 0;
    const auto                  binOf = [](float l) { return std::clamp(static_cast<int>(l * 200.0f), 0, kBins - 1); };
    for (int y = 0; y < plane.h; y += 3) {
        const float* row = plane.rgb.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < plane.w; x += 3) {
            const float l = luma(row + static_cast<std::size_t>(x) * 3);
            if (l > 0.05f) { // (an atlas's unfilled background is no paper)
                ++histogram[static_cast<std::size_t>(binOf(l))];
                ++counted;
            }
        }
    }
    float balance[3] = {1.0f, 1.0f, 1.0f};
    if (counted > 0) {
        int      lightest = kBins - 1;
        uint32_t above = 0;
        while (lightest > 0 && above + histogram[static_cast<std::size_t>(lightest)] < counted / 6) {
            above += histogram[static_cast<std::size_t>(lightest)];
            --lightest;
        }
        double sum[3] = {0.0, 0.0, 0.0};
        for (int y = 0; y < plane.h; y += 3) {
            const float* row = plane.rgb.data() + static_cast<std::size_t>(y) * stride;
            for (int x = 0; x < plane.w; x += 3) {
                const float* p = row + static_cast<std::size_t>(x) * 3;
                if (binOf(luma(p)) >= lightest) {
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                }
            }
        }
        const double grey = 0.299 * sum[0] + 0.587 * sum[1] + 0.114 * sum[2];
        for (int c = 0; c < 3; ++c) {
            // (Within reason: a map that is one color all over has no paper to balance on.)
            balance[c] = sum[c] > 1.0e-6 ? std::clamp(static_cast<float>(grey / sum[c]), 0.7f, 1.4f) : 1.0f;
        }
    }
    forEachRow(plane.h, [&](int y) {
        float* row = plane.rgb.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < plane.w; ++x) {
            for (int c = 0; c < 3; ++c) {
                row[x * 3 + c] = std::clamp(row[x * 3 + c] * balance[c], 0.0f, 1.0f);
            }
        }
    });
}

// An eye's map is merged this much harder than a skin's: an iris's fibres and a sclera's veins
// are strong detail, and a drawn eye has neither.
constexpr float kEyeMergeBoost = 4.5f;

// A DRAWN EYE IS A FEW FLAT COLORS: its white, its iris, its pupil (and the pink toward the lids,
// which the lids mostly hide). However hard an eye's map is merged, an iris keeps a lighter
// middle and a darker rim — soft now, but two tones and a gradient: detail a drawing does not
// have (the user, of the first cartoon eyes: "very little detail in the iris ... iris color
// should appear flat"). So the merged map is reduced to its few COLORS outright:
//   - seen small (a grid kEyeCells on the longer side), its colors are first gathered round
//     MANY seeds (kEyeSeeds: the paper, black — an atlas's unfilled background, or a pupil
//     painted black — and then, each in turn, the color furthest from every seed so far), each
//     cell taking its nearest;
//   - the seeds' groups are then MERGED, the two nearest in color first, for as long as two
//     stand within kEyeApart of each other: an iris's light middle, its body and its dark rim
//     are nearer each other than that and end up ONE color — their mean, by how much of each
//     there is — while a pupil is far from its iris, and the pink from both. (Group MEANS are
//     what is compared: single seeds are extremes, and by them a rim and a middle are as far
//     apart as an iris and its pupil. Centres refined round by round, as k-means refines them,
//     were tried before this: the pupil's wandered off to the rim and the eye had no pupil.)
//   - a cell then takes the color MOST of its neighbourhood has (twice): what a fibre or a vein
//     left of another color is a few cells, and goes;
//   - A STRAY TAKES THE COLOR ROUND IT: an iris's lightest fibres are nearer the white of the
//     eye than the iris's own color, its amber middle nearer the pink of the lids — a white ring
//     and a pink one inside the iris, by color alone. Of each color, a connected piece under
//     half the size of that color's largest piece is a stray (two eyes of one atlas are two
//     pieces of a size: neither is one), and takes the color most of what stands round it has —
//     counted over the pieces that are no strays themselves, round after round, so a stray
//     inside a stray waits for the one round it to be settled;
//   - WHAT IS AN IRIS. Where the MODEL says (ToonEyeParts: it has a zone for the iris), the
//     cells that zone draws from are the iris, each connected piece of them one iris; the white's
//     cells are paper and the pupil's black, whatever is painted there. That is the only
//     reliable word on a map that keeps the iris on an island of its own — a hazel iris on a
//     dark ground, nothing white in sight: read by its picture the iris is the lightest thing
//     there and comes out as PAPER, a white eye with a pupil in it (the user: "sometimes the iris
//     have no color"), and the white's own island, round and veined on a white ground, comes out
//     as an "iris" with a rim. Where the model has ONE zone for the whole eyeball the picture
//     is read: an iris is a piece of one color that is round, stands clear of the map's edges
//     and lies in the paper — or a BLACK piece that does (a brown so dark it merged with its
//     pupil: without this a dark-eyed character has a black disc for an eye, and no color to
//     set).
//   - AN IRIS'S COLOR is the merge's where the picture was read (the map made white first: the
//     iris's color relative to its white). An iris the model named, and a black one, take the
//     mean of the map AS IT WAS over their cells — the usual ones, not the darkest and lightest
//     — a little more vivid (kIrisVivid: a mean of fibres is duller than any of them). Or the
//     color SET for it (ToonMapOptions::irisCustom), whatever was painted.
//   - AN IRIS HAS A PUPIL AND A RIM. Its PUPIL is black and round: what the iris ENCLOSES (a
//     pupil of another color, or of another zone) is the pupil; where it encloses nothing (a
//     pupil painted as a dark shade of the iris — not far enough from it in color to be a color
//     of its own, and no nearer black than a dark brown iris is), it is looked for in the map as
//     it was — the dark cells about the iris's middle, darker than kPupilDark of what is usual
//     in it, connected, compact, centred — and drawn as a DISC of their area about their middle;
//     and where none is found either, one is drawn (kPupilFallback of the iris's radius): a
//     drawn eye has a pupil. Its RIM is the band along its outer edge, kIrisRim of the iris's
//     radius wide, in a darker shade of its color (kIrisRimShade): the outline a drawn eye's iris
//     has, which is in the map and so turns, scales and hides under a lid with the eye;
//     and its CATCHLIGHT is one round dot of white up and to the left of the pupil, across its
//     edge (kCatch*): handed back as a place and a size, and written into the map's ALPHA by
//     makeToonMap — a mask the cartoon shading lays white over by its Highlights setting, so the
//     dot is the eye's own (it turns with the eye and is there from every side, where a
//     highlight computed from the light falls under the upper lid in most views) and goes with
//     the highlights;
//   - the paper itself is WHITE (kEyePaper, neutral: what merged into it — a sclera's warmth,
//     the palest of the pink — is no color of a drawn eye's white);
//   - every texel is given its cells' colors, read between the cells — a border a cell wide,
//     which the sharpening that follows turns into a step along its middle.
constexpr int   kEyeCells = 512;
constexpr int   kEyeSeeds = 10;       ///< Black and the paper among them.
constexpr float kEyeSeedApart = 0.14f; ///< Display units: a seed is at least this far from every other.
constexpr float kEyeApart = 0.45f;    ///< Two groups nearer than this are one color.
constexpr float kEyePaperApart = 0.24f; ///< A group this near the paper IS paper.
constexpr float kEyeBlackApart = 0.20f; ///< ... and one this near black is black: a pupil's soft edge.
constexpr int   kEyeStrayRounds = 6;
constexpr int   kIrisLeastCells = 120;   ///< A smaller piece is no iris.
constexpr float kIrisRim = 0.10f;        ///< The rim's width, of the iris's radius.
constexpr float kIrisRimShade = 0.42f;   ///< ... and its color, of the iris's.
constexpr float kPupilDark = 0.62f;      ///< A pupil's cells: under this share of the iris's usual lightness.
constexpr float kPupilLeast = 0.015f;    ///< A pupil's area, of its iris's: no less,
constexpr float kPupilMost = 0.45f;      ///< ... and no more.
constexpr float kCatchOffset = 0.30f;    ///< The catchlight's middle: this far left of and above the pupil's, of the iris's radius.
constexpr float kCatchRadius = 0.17f;    ///< ... and its radius, of the iris's.
constexpr int   kIrisLeastNamed = 24;    ///< A piece of an iris ZONE's cells smaller than this is no iris.
constexpr float kIrisVivid = 1.3f;       ///< A measured iris color: this much of its own hue.
constexpr float kPupilFallback = 0.36f;  ///< The pupil drawn where none is found, of the iris's radius.

/// A catchlight: its middle and its radius, in the map's texels.
struct EyeDot {
    float x = 0.0f;
    float y = 0.0f;
    float radius = 0.0f;
};

/// The plane seen small: its mean over cells, kEyeCells of them on its longer side.
ToneGrid eyeCells(const Plane& plane) {
    ToneGrid grid;
    grid.block = std::max(1, (std::max(plane.w, plane.h) + kEyeCells - 1) / kEyeCells);
    grid.w = (plane.w + grid.block - 1) / grid.block;
    grid.h = (plane.h + grid.block - 1) / grid.block;
    grid.rgb.assign(static_cast<std::size_t>(grid.w) * static_cast<std::size_t>(grid.h) * 3, 0.0f);
    parallelFor(grid.h, [&](int gy) {
        for (int gx = 0; gx < grid.w; ++gx) {
            const int y1 = std::min((gy + 1) * grid.block, plane.h);
            const int x1 = std::min((gx + 1) * grid.block, plane.w);
            float     sum[3] = {0.0f, 0.0f, 0.0f};
            int       texels = 0;
            for (int y = gy * grid.block; y < y1; ++y) {
                const float* p = plane.rgb.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(plane.w) + static_cast<std::size_t>(gx * grid.block)) * 3;
                for (int x = gx * grid.block; x < x1; ++x, p += 3, ++texels) {
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                }
            }
            float*      out = grid.rgb.data() + (static_cast<std::size_t>(gy) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(gx)) * 3;
            const float inv = texels > 0 ? 1.0f / static_cast<float>(texels) : 0.0f;
            out[0] = sum[0] * inv;
            out[1] = sum[1] * inv;
            out[2] = sum[2] * inv;
        }
    });
    return grid;
}

/// @p original: the map's cells as they were, before its paper was made white (eyeCells of it).
/// @p parts: what the model says is where, or null. @p options: the iris's set color.
void flattenToFewColors(Plane& plane, const ToneGrid& original, const ToonEyeParts* parts, const ToonMapOptions& options,
                        std::vector<EyeDot>& catchlights) {
    ToneGrid          grid = eyeCells(plane);
    const std::size_t count = static_cast<std::size_t>(grid.w) * static_cast<std::size_t>(grid.h);

    constexpr uint8_t kBlack = 0;
    constexpr uint8_t kPaper = 1;
    float             centre[kEyeSeeds][3] = {};
    const auto        cellAt = [&](std::size_t i) { return grid.rgb.data() + i * 3; };
    const auto        distance2 = [](const float* a, const float* b) {
        const float dr = a[0] - b[0];
        const float dg = a[1] - b[1];
        const float db = a[2] - b[2];
        return dr * dr + dg * dg + db * db;
    };
    // THE SEEDS. [0] black; [1] the paper: the mean of the lightest cells; then the color
    // furthest from all so far, among every sixth cell each way (one thread, a fixed order: the
    // same seeds on every machine).
    {
        double sum[3] = {0.0, 0.0, 0.0};
        double n = 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            const float* c = cellAt(i);
            if (luma(c) > 0.8f) {
                sum[0] += c[0];
                sum[1] += c[1];
                sum[2] += c[2];
                n += 1.0;
            }
        }
        for (int c = 0; c < 3; ++c) {
            centre[kPaper][c] = n > 0.0 ? static_cast<float>(sum[c] / n) : kEyePaper;
        }
    }
    int centres = 2;
    for (; centres < kEyeSeeds; ++centres) {
        float       furthest = -1.0f;
        std::size_t pick = 0;
        for (int gy = 0; gy < grid.h; gy += 6) {
            for (int gx = 0; gx < grid.w; gx += 6) {
                const std::size_t i = static_cast<std::size_t>(gy) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(gx);
                const float*      c = cellAt(i);
                if (luma(c) < 0.04f) {
                    continue; // (black has its seed)
                }
                float nearest = 1.0e9f;
                for (int k = 0; k < centres; ++k) {
                    nearest = std::min(nearest, distance2(c, centre[k]));
                }
                if (nearest > furthest) {
                    furthest = nearest;
                    pick = i;
                }
            }
        }
        if (furthest < kEyeSeedApart * kEyeSeedApart) {
            break; // (nothing left that is a color of its own)
        }
        const float* c = cellAt(pick);
        centre[centres][0] = c[0];
        centre[centres][1] = c[1];
        centre[centres][2] = c[2];
    }

    std::vector<uint8_t> label(count, 0);
    parallelFor(grid.h, [&](int gy) {
        for (int gx = 0; gx < grid.w; ++gx) {
            const std::size_t i = static_cast<std::size_t>(gy) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(gx);
            const float*      c = cellAt(i);
            int               best = 0;
            float             least = 1.0e9f;
            for (int k = 0; k < centres; ++k) {
                const float d2 = distance2(c, centre[k]);
                if (d2 < least) {
                    least = d2;
                    best = k;
                }
            }
            label[i] = static_cast<uint8_t>(best);
        }
    });

    // Each group's mean color and size (black stays black), as they stand.
    double members[kEyeSeeds] = {};
    const auto regroup = [&]() {
        double sum[kEyeSeeds][3] = {};
        for (int k = 0; k < kEyeSeeds; ++k) {
            members[k] = 0.0;
        }
        for (std::size_t i = 0; i < count; ++i) {
            const float* c = cellAt(i);
            const int    k = label[i];
            sum[k][0] += c[0];
            sum[k][1] += c[1];
            sum[k][2] += c[2];
            members[k] += 1.0;
        }
        for (int k = 1; k < centres; ++k) {
            if (members[k] > 0.0) {
                for (int c = 0; c < 3; ++c) {
                    centre[k][c] = static_cast<float>(sum[k][c] / members[k]);
                }
            }
        }
    };
    regroup();

    // THE MERGE: the paper takes every group near it; then the two nearest groups become one,
    // for as long as two stand within kEyeApart.
    uint8_t into[kEyeSeeds];
    for (int k = 0; k < kEyeSeeds; ++k) {
        into[k] = static_cast<uint8_t>(k);
    }
    const auto alive = [&](int k) { return members[k] > 0.0 && into[k] == k; };
    const auto mergeInto = [&](int from, int to, bool keepColor) {
        if (!keepColor) {
            const double total = members[from] + members[to];
            for (int c = 0; c < 3; ++c) {
                centre[to][c] = static_cast<float>((centre[to][c] * members[to] + centre[from][c] * members[from]) / total);
            }
        }
        members[to] += members[from];
        members[from] = 0.0;
        for (int k = 0; k < kEyeSeeds; ++k) {
            if (into[k] == from) {
                into[k] = static_cast<uint8_t>(to);
            }
        }
    };
    for (int k = 2; k < centres; ++k) {
        if (alive(k) && distance2(centre[k], centre[kPaper]) < kEyePaperApart * kEyePaperApart) {
            mergeInto(k, kPaper, /*keepColor=*/true);
        }
    }
    for (int k = 2; k < centres; ++k) {
        if (alive(k) && distance2(centre[k], centre[kBlack]) < kEyeBlackApart * kEyeBlackApart) {
            mergeInto(k, kBlack, /*keepColor=*/true);
        }
    }
    for (;;) {
        float nearest = kEyeApart * kEyeApart;
        int   a = -1;
        int   b = -1;
        for (int i = 2; i < centres; ++i) {
            for (int j = i + 1; j < centres; ++j) {
                if (alive(i) && alive(j)) {
                    const float d2 = distance2(centre[i], centre[j]);
                    if (d2 < nearest) {
                        nearest = d2;
                        a = i;
                        b = j;
                    }
                }
            }
        }
        if (a < 0) {
            break;
        }
        mergeInto(b, a, /*keepColor=*/false);
    }
    for (std::size_t i = 0; i < count; ++i) {
        label[i] = into[label[i]];
    }

    // What most of the neighbourhood has (5 x 5 cells), twice.
    for (int pass = 0; pass < 2; ++pass) {
        std::vector<uint8_t> voted(count);
        parallelFor(grid.h, [&](int gy) {
            for (int gx = 0; gx < grid.w; ++gx) {
                int votes[kEyeSeeds] = {};
                for (int dy = -2; dy <= 2; ++dy) {
                    const int y = std::clamp(gy + dy, 0, grid.h - 1);
                    for (int dx = -2; dx <= 2; ++dx) {
                        const int x = std::clamp(gx + dx, 0, grid.w - 1);
                        ++votes[label[static_cast<std::size_t>(y) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(x)]];
                    }
                }
                const std::size_t i = static_cast<std::size_t>(gy) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(gx);
                int               best = label[i];
                for (int k = 0; k < kEyeSeeds; ++k) {
                    if (votes[k] > votes[best]) {
                        best = k;
                    }
                }
                voted[i] = static_cast<uint8_t>(best);
            }
        });
        label.swap(voted);
    }

    // The strays (a flood fill over the grid's cells, four neighbours each; black is no piece
    // and has no say).
    {
        std::vector<int32_t> patch(count);
        std::vector<int32_t> stack;
        std::vector<int32_t> sizes;
        std::vector<uint8_t> colorOf;
        const auto           neighbours = [&](int32_t i, int32_t out[4]) {
            const int32_t x = i % grid.w;
            const int32_t y = i / grid.w;
            int           n = 0;
            if (x > 0) out[n++] = i - 1;
            if (x + 1 < grid.w) out[n++] = i + 1;
            if (y > 0) out[n++] = i - grid.w;
            if (y + 1 < grid.h) out[n++] = i + grid.w;
            return n;
        };
        for (int round = 0; round < kEyeStrayRounds; ++round) {
            std::fill(patch.begin(), patch.end(), -1);
            sizes.clear();
            colorOf.clear();
            for (int32_t first = 0; first < static_cast<int32_t>(count); ++first) {
                const uint8_t color = label[static_cast<std::size_t>(first)];
                if (color == kBlack || patch[static_cast<std::size_t>(first)] >= 0) {
                    continue;
                }
                const int32_t id = static_cast<int32_t>(sizes.size());
                int32_t       size = 0;
                stack.push_back(first);
                patch[static_cast<std::size_t>(first)] = id;
                while (!stack.empty()) {
                    const int32_t i = stack.back();
                    stack.pop_back();
                    ++size;
                    int32_t   next[4];
                    const int n = neighbours(i, next);
                    for (int k = 0; k < n; ++k) {
                        const std::size_t j = static_cast<std::size_t>(next[k]);
                        if (label[j] == color && patch[j] < 0) {
                            patch[j] = id;
                            stack.push_back(next[k]);
                        }
                    }
                }
                sizes.push_back(size);
                colorOf.push_back(color);
            }
            int32_t largest[kEyeSeeds] = {};
            for (std::size_t p = 0; p < sizes.size(); ++p) {
                largest[colorOf[p]] = std::max(largest[colorOf[p]], sizes[p]);
            }
            std::vector<uint8_t> stray(sizes.size(), 0);
            bool                 any = false;
            for (std::size_t p = 0; p < sizes.size(); ++p) {
                stray[p] = sizes[p] * 2 < largest[colorOf[p]] ? 1 : 0;
                any = any || stray[p] != 0;
            }
            if (!any) {
                break;
            }
            std::vector<std::array<int32_t, kEyeSeeds>> around(sizes.size());
            for (auto& votes : around) {
                votes.fill(0);
            }
            for (int32_t i = 0; i < static_cast<int32_t>(count); ++i) {
                const int32_t id = patch[static_cast<std::size_t>(i)];
                if (id < 0 || stray[static_cast<std::size_t>(id)] == 0) {
                    continue;
                }
                int32_t   next[4];
                const int n = neighbours(i, next);
                for (int k = 0; k < n; ++k) {
                    const int32_t other = patch[static_cast<std::size_t>(next[k])];
                    if (other >= 0 && other != id && stray[static_cast<std::size_t>(other)] == 0) {
                        ++around[static_cast<std::size_t>(id)][colorOf[static_cast<std::size_t>(other)]];
                    }
                }
            }
            bool changed = false;
            for (std::size_t i = 0; i < count; ++i) {
                const int32_t id = patch[i];
                if (id < 0 || stray[static_cast<std::size_t>(id)] == 0) {
                    continue;
                }
                const auto& votes = around[static_cast<std::size_t>(id)];
                const int   best = static_cast<int>(std::max_element(votes.begin(), votes.end()) - votes.begin());
                if (votes[static_cast<std::size_t>(best)] > 0) {
                    label[i] = static_cast<uint8_t>(best);
                    changed = true;
                }
            }
            if (!changed) {
                break;
            }
        }
    }
    // THE PALETTE: the merged colors, the paper WHITE (neutral: what merged into it — a sclera's
    // warmth, the palest of the pink — is no color of a drawn eye's white), and, added below,
    // each iris's own color and its rim's. (The merged colors are the merge's: a stray's cells
    // TAKE a color and do not change it — counted in, an iris's amber middle paled its blue.)
    std::vector<std::array<float, 3>> palette(static_cast<std::size_t>(kEyeSeeds));
    for (int k = 0; k < kEyeSeeds; ++k) {
        palette[static_cast<std::size_t>(k)] = {centre[k][0], centre[k][1], centre[k][2]};
    }
    palette[kPaper] = {kEyePaper, kEyePaper, kEyePaper};

    // WHAT THE MODEL SAYS IS WHERE: each cell's part (the mask is over the UV square).
    constexpr float      kPi = 3.14159265f;
    std::vector<uint8_t> partOf;
    bool                 named = false; // the model names its irises
    if (parts != nullptr && !parts->empty()) {
        partOf.assign(count, ToonEyeParts::kUnknown);
        for (int gy = 0; gy < grid.h; ++gy) {
            const float v = (static_cast<float>(gy) + 0.5f) * static_cast<float>(grid.block) / static_cast<float>(plane.h);
            const int   py = std::clamp(static_cast<int>(v * static_cast<float>(parts->size)), 0, parts->size - 1);
            for (int gx = 0; gx < grid.w; ++gx) {
                const float u = (static_cast<float>(gx) + 0.5f) * static_cast<float>(grid.block) / static_cast<float>(plane.w);
                const int   px = std::clamp(static_cast<int>(u * static_cast<float>(parts->size)), 0, parts->size - 1);
                const uint8_t     part = parts->cells[static_cast<std::size_t>(py) * static_cast<std::size_t>(parts->size) + static_cast<std::size_t>(px)];
                const std::size_t i = static_cast<std::size_t>(gy) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(gx);
                partOf[i] = part;
                named = named || part == ToonEyeParts::kIris;
                if (part == ToonEyeParts::kWhite) {
                    label[i] = kPaper;
                } else if (part == ToonEyeParts::kPupil) {
                    label[i] = kBlack;
                }
            }
        }
    }

    // THE IRISES: found, then drawn.
    struct Iris {
        std::vector<int32_t> cells;
        int                  minX = 0;
        int                  maxX = -1;
        int                  minY = 0;
        int                  maxY = -1;
        float                color[3] = {0.0f, 0.0f, 0.0f};
    };
    std::vector<Iris>    irises;
    std::vector<int32_t> stack;
    std::vector<float>   lumas;
    const auto           originalAt = [&](int32_t i) { return original.rgb.data() + static_cast<std::size_t>(i) * 3; };
    // The color of the map as it was over @p cells: the mean of the usual ones, a little more vivid.
    const auto measured = [&](const std::vector<int32_t>& cells, float out[3]) {
        lumas.clear();
        for (const int32_t i : cells) {
            lumas.push_back(luma(originalAt(i)));
        }
        const auto middle = lumas.begin() + static_cast<std::ptrdiff_t>(lumas.size() / 2);
        std::nth_element(lumas.begin(), middle, lumas.end());
        const float usual = *middle;
        double      sum[3] = {0.0, 0.0, 0.0};
        double      n = 0.0;
        for (int pass = 0; pass < 2 && n == 0.0; ++pass) {
            for (const int32_t i : cells) {
                const float* c = originalAt(i);
                const float  l = luma(c);
                if (pass == 1 || (l >= 0.6f * usual && l <= 1.6f * usual)) {
                    sum[0] += c[0];
                    sum[1] += c[1];
                    sum[2] += c[2];
                    n += 1.0;
                }
            }
        }
        const float mean[3] = {static_cast<float>(sum[0] / n), static_cast<float>(sum[1] / n), static_cast<float>(sum[2] / n)};
        const float grey = luma(mean);
        for (int c = 0; c < 3; ++c) {
            out[c] = std::clamp(grey + (mean[c] - grey) * kIrisVivid, 0.0f, 1.0f);
        }
    };
    {
        std::vector<uint8_t> taken(count, 0);
        for (int32_t first = 0; first < static_cast<int32_t>(count); ++first) {
            const std::size_t f = static_cast<std::size_t>(first);
            if (taken[f] != 0) {
                continue;
            }
            const uint8_t color = label[f];
            if (named ? partOf[f] != ToonEyeParts::kIris : (color == kPaper || color >= kEyeSeeds || (!partOf.empty() && partOf[f] != ToonEyeParts::kUnknown))) {
                continue;
            }
            // The piece: the iris zone's connected cells, or the connected cells of one color.
            Iris iris;
            iris.minX = grid.w;
            iris.minY = grid.h;
            int toPaper = 0;
            int toOther = 0;
            stack.push_back(first);
            taken[f] = 1;
            while (!stack.empty()) {
                const int32_t i = stack.back();
                stack.pop_back();
                iris.cells.push_back(i);
                const int x = i % grid.w;
                const int y = i / grid.w;
                iris.minX = std::min(iris.minX, x);
                iris.maxX = std::max(iris.maxX, x);
                iris.minY = std::min(iris.minY, y);
                iris.maxY = std::max(iris.maxY, y);
                const int32_t next[4] = {x > 0 ? i - 1 : -1, x + 1 < grid.w ? i + 1 : -1, y > 0 ? i - grid.w : -1,
                                         y + 1 < grid.h ? i + grid.w : -1};
                for (const int32_t j : next) {
                    if (j < 0) {
                        continue;
                    }
                    const std::size_t js = static_cast<std::size_t>(j);
                    const bool        same = named ? partOf[js] == ToonEyeParts::kIris : label[js] == color;
                    if (same) {
                        if (taken[js] == 0) {
                            taken[js] = 1;
                            stack.push_back(j);
                        }
                    } else if (label[js] == kPaper) {
                        ++toPaper;
                    } else if (label[js] != kBlack) {
                        ++toOther;
                    }
                }
            }
            const int    boxW = iris.maxX - iris.minX + 1;
            const int    boxH = iris.maxY - iris.minY + 1;
            const double area = static_cast<double>(iris.cells.size());
            if (named) {
                if (static_cast<int>(iris.cells.size()) < kIrisLeastNamed) {
                    continue;
                }
                measured(iris.cells, iris.color);
            } else {
                // Read by its picture: round, clear of the map's edges, in the paper — a black
                // piece a whole disc of it (the atlas's unfilled ground is black too).
                if (static_cast<int>(iris.cells.size()) < kIrisLeastCells || iris.minX == 0 || iris.minY == 0 || iris.maxX == grid.w - 1 ||
                    iris.maxY == grid.h - 1 || boxW * 5 > boxH * 8 || boxH * 5 > boxW * 8 || area < 0.5 * boxW * boxH ||
                    toPaper * 10 < (toPaper + toOther) * 7 || toPaper == 0) {
                    continue;
                }
                if (color == kBlack) {
                    if (area < 0.65 * boxW * boxH) {
                        continue;
                    }
                    measured(iris.cells, iris.color);
                } else {
                    iris.color[0] = centre[color][0];
                    iris.color[1] = centre[color][1];
                    iris.color[2] = centre[color][2];
                }
            }
            irises.push_back(std::move(iris));
        }
    }
    {
        std::vector<int32_t> member(count, -1); // which iris a cell is of
        for (std::size_t n = 0; n < irises.size(); ++n) {
            for (const int32_t i : irises[n].cells) {
                member[static_cast<std::size_t>(i)] = static_cast<int32_t>(n);
            }
        }
        std::vector<int32_t> blob;
        std::vector<float>   reach;
        std::vector<uint8_t> outside;
        std::vector<uint8_t> seen(count, 0);
        for (std::size_t n = 0; n < irises.size() && palette.size() + 2 <= 255; ++n) {
            const Iris&   iris = irises[n];
            const int32_t id = static_cast<int32_t>(n);
            const float   cx = 0.5f * static_cast<float>(iris.minX + iris.maxX);
            const float   cy = 0.5f * static_cast<float>(iris.minY + iris.maxY);
            const float   radius = 0.25f * static_cast<float>(iris.maxX - iris.minX + 1 + iris.maxY - iris.minY + 1);
            const auto    apart2 = [&](int32_t i, float px, float py) {
                const float dx = static_cast<float>(i % grid.w) - px;
                const float dy = static_cast<float>(i / grid.w) - py;
                return dx * dx + dy * dy;
            };

            // ITS COLOR — the one set for it, or its own — and its rim's.
            const float* own = options.irisCustom ? options.irisColor : iris.color;
            const std::array<float, 3> body = {std::clamp(own[0], 0.0f, 1.0f), std::clamp(own[1], 0.0f, 1.0f), std::clamp(own[2], 0.0f, 1.0f)};
            const uint8_t bodyLabel = static_cast<uint8_t>(palette.size());
            palette.push_back(body);
            const uint8_t rimLabel = static_cast<uint8_t>(palette.size());
            palette.push_back({body[0] * kIrisRimShade, body[1] * kIrisRimShade, body[2] * kIrisRimShade});
            for (const int32_t i : iris.cells) {
                label[static_cast<std::size_t>(i)] = bodyLabel;
            }

            // WHAT IS OUTSIDE IT, AND WHAT IT ENCLOSES: over its box and a little more, the cells
            // that are not its own and can be reached from the box's border are outside; those
            // that cannot are its HOLE — the pupil.
            const int x0 = std::max(iris.minX - 2, 0);
            const int y0 = std::max(iris.minY - 2, 0);
            const int x1 = std::min(iris.maxX + 2, grid.w - 1);
            const int y1 = std::min(iris.maxY + 2, grid.h - 1);
            const int spanW = x1 - x0 + 1;
            const int spanH = y1 - y0 + 1;
            const auto at = [&](int x, int y) { return static_cast<std::size_t>(y - y0) * static_cast<std::size_t>(spanW) + static_cast<std::size_t>(x - x0); };
            const auto cellOf = [&](int x, int y) { return y * grid.w + x; };
            outside.assign(static_cast<std::size_t>(spanW) * static_cast<std::size_t>(spanH), 0);
            const auto reachOut = [&](int x, int y) {
                if (x < x0 || x > x1 || y < y0 || y > y1 || outside[at(x, y)] != 0 || member[static_cast<std::size_t>(cellOf(x, y))] == id) {
                    return;
                }
                outside[at(x, y)] = 1;
                stack.push_back(cellOf(x, y));
            };
            for (int x = x0; x <= x1; ++x) {
                reachOut(x, y0);
                reachOut(x, y1);
            }
            for (int y = y0; y <= y1; ++y) {
                reachOut(x0, y);
                reachOut(x1, y);
            }
            while (!stack.empty()) {
                const int32_t i = stack.back();
                stack.pop_back();
                const int x = i % grid.w;
                const int y = i / grid.w;
                reachOut(x - 1, y);
                reachOut(x + 1, y);
                reachOut(x, y - 1);
                reachOut(x, y + 1);
            }
            int    hole = 0;
            double holeX = 0.0;
            double holeY = 0.0;
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    const int32_t i = cellOf(x, y);
                    if (outside[at(x, y)] == 0 && member[static_cast<std::size_t>(i)] != id) {
                        label[static_cast<std::size_t>(i)] = kBlack;
                        ++hole;
                        holeX += x;
                        holeY += y;
                    }
                }
            }

            // THE PUPIL: the hole; else looked for in the map as it was; else drawn.
            float pupilX = cx;
            float pupilY = cy;
            if (static_cast<float>(hole) >= 0.01f * kPi * radius * radius) {
                pupilX = static_cast<float>(holeX / hole);
                pupilY = static_cast<float>(holeY / hole);
            } else {
                lumas.clear();
                for (const int32_t i : iris.cells) {
                    lumas.push_back(luma(originalAt(i)));
                }
                const auto usual = lumas.begin() + static_cast<std::ptrdiff_t>(lumas.size() * 6 / 10);
                std::nth_element(lumas.begin(), usual, lumas.end());
                const float darkBelow = kPupilDark * *usual;
                int32_t     seed = -1;
                float       least = darkBelow;
                for (const int32_t i : iris.cells) {
                    if (apart2(i, cx, cy) < 0.09f * radius * radius) {
                        const float l = luma(originalAt(i));
                        if (l < least) {
                            least = l;
                            seed = i;
                        }
                    }
                }
                float pupil2 = 0.0f;
                if (seed >= 0) {
                    blob.clear();
                    stack.push_back(seed);
                    seen[static_cast<std::size_t>(seed)] = 1;
                    double blobX = 0.0;
                    double blobY = 0.0;
                    while (!stack.empty()) {
                        const int32_t i = stack.back();
                        stack.pop_back();
                        blob.push_back(i);
                        const int x = i % grid.w;
                        const int y = i / grid.w;
                        blobX += x;
                        blobY += y;
                        const int32_t next[4] = {x > 0 ? i - 1 : -1, x + 1 < grid.w ? i + 1 : -1, y > 0 ? i - grid.w : -1,
                                                 y + 1 < grid.h ? i + grid.w : -1};
                        for (const int32_t j : next) {
                            if (j < 0 || seen[static_cast<std::size_t>(j)] != 0 || member[static_cast<std::size_t>(j)] != id) {
                                continue;
                            }
                            if (luma(originalAt(j)) < darkBelow && apart2(j, cx, cy) < 0.5625f * radius * radius) {
                                seen[static_cast<std::size_t>(j)] = 1;
                                stack.push_back(j);
                            }
                        }
                    }
                    for (const int32_t i : blob) {
                        seen[static_cast<std::size_t>(i)] = 0;
                    }
                    const float share = static_cast<float>(blob.size()) / (kPi * radius * radius);
                    const float px = static_cast<float>(blobX / static_cast<double>(blob.size()));
                    const float py = static_cast<float>(blobY / static_cast<double>(blob.size()));
                    const float offX = px - cx;
                    const float offY = py - cy;
                    if (share >= kPupilLeast && share <= kPupilMost && offX * offX + offY * offY < 0.09f * radius * radius) {
                        pupil2 = static_cast<float>(blob.size()) / kPi;
                        pupilX = px;
                        pupilY = py;
                    }
                }
                if (pupil2 <= 0.0f) {
                    pupil2 = kPupilFallback * kPupilFallback * radius * radius; // (a drawn eye has a pupil)
                }
                for (const int32_t i : iris.cells) {
                    if (apart2(i, pupilX, pupilY) <= pupil2) {
                        label[static_cast<std::size_t>(i)] = kBlack;
                    }
                }
            }

            // THE CATCHLIGHT (the cells' middles, in texels).
            EyeDot dot;
            dot.x = (pupilX - kCatchOffset * radius + 0.5f) * static_cast<float>(grid.block);
            dot.y = (pupilY - kCatchOffset * radius + 0.5f) * static_cast<float>(grid.block);
            dot.radius = kCatchRadius * radius * static_cast<float>(grid.block);
            catchlights.push_back(dot);

            // THE RIM: the iris's cells within its width of what is outside it (a chamfer
            // distance over the box: 1 a cell along the grid, 1.414 across it).
            const float rim = std::max(1.5f, kIrisRim * radius);
            reach.assign(outside.size(), 1.0e9f);
            for (std::size_t k = 0; k < outside.size(); ++k) {
                if (outside[k] != 0) {
                    reach[k] = 0.0f;
                }
            }
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    float d = reach[at(x, y)];
                    if (x > x0) d = std::min(d, reach[at(x - 1, y)] + 1.0f);
                    if (y > y0) {
                        d = std::min(d, reach[at(x, y - 1)] + 1.0f);
                        if (x > x0) d = std::min(d, reach[at(x - 1, y - 1)] + 1.414f);
                        if (x < x1) d = std::min(d, reach[at(x + 1, y - 1)] + 1.414f);
                    }
                    reach[at(x, y)] = d;
                }
            }
            for (int y = y1; y >= y0; --y) {
                for (int x = x1; x >= x0; --x) {
                    float d = reach[at(x, y)];
                    if (x < x1) d = std::min(d, reach[at(x + 1, y)] + 1.0f);
                    if (y < y1) {
                        d = std::min(d, reach[at(x, y + 1)] + 1.0f);
                        if (x < x1) d = std::min(d, reach[at(x + 1, y + 1)] + 1.414f);
                        if (x > x0) d = std::min(d, reach[at(x - 1, y + 1)] + 1.414f);
                    }
                    reach[at(x, y)] = d;
                }
            }
            for (const int32_t i : iris.cells) {
                if (label[static_cast<std::size_t>(i)] == bodyLabel && reach[at(i % grid.w, i / grid.w)] <= rim) {
                    label[static_cast<std::size_t>(i)] = rimLabel;
                }
            }
        }
    }

    // Every texel its cells' colors, read between the cells.
    for (std::size_t i = 0; i < count; ++i) {
        const std::array<float, 3>& c = palette[label[i]];
        grid.rgb[i * 3 + 0] = c[0];
        grid.rgb[i * 3 + 1] = c[1];
        grid.rgb[i * 3 + 2] = c[2];
    }
    const std::size_t stride = static_cast<std::size_t>(plane.w) * 3;
    forEachRow(plane.h, [&](int y) {
        float* row = plane.rgb.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < plane.w; ++x) {
            grid.at(x, y, row + static_cast<std::size_t>(x) * 3);
        }
    });
}

// BOLD FEATURES: a texel of a FEATURE clearly darker than its local tone is darkened further,
// its ratio to the tone raised to the gain's power (its hue kept: every channel by the same
// factor). An eyebrow at 0.4 of the skin's luma goes to 0.16 at a gain of 2: drawn in.
//
// WHAT IS A FEATURE: a texel under kBoldFrom of the local tone's luma, in full under kBoldFull —
// the thresholds leave soft shading alone (the tone round an eye is 0.85-0.9 of the cheek's, a
// lip 0.8), or a face is given a panda's eyes — that is part of something of SOME SIZE: the map
// a little out of focus (the mean over kBoldBlock texels each way, smoothed) is darker there
// too, under kBoldSeenFrom of the tone, in full under kBoldSeenFull. A mole, a freckle, a pore's
// shadow all but vanish out of focus and are left alone: boldened texel by texel, every mole on
// a body became a black dot with an outline, which no drawing puts there. (Decided by the
// out-of-focus look ALONE — the cut before this one — a tattoo's stroke came out darker along
// its middle than at its edges.)
constexpr float kBoldFrom = 0.75f;
constexpr float kBoldFull = 0.50f;
constexpr float kBoldSeenFrom = 0.95f;
constexpr float kBoldSeenFull = 0.87f;
constexpr float kBoldGainMost = 3.0f; ///< The gain at Bold Features 1 (1 = none at 0).
constexpr int   kBoldBlock = 8;       ///< Texels, at a working image 2048 on its longer side.

// The plane's mean over blocks of @p block texels, lightly smoothed.
ToneGrid outOfFocus(const Plane& plane, int block) {
    ToneGrid grid;
    grid.block = std::max(1, block);
    grid.w = (plane.w + grid.block - 1) / grid.block;
    grid.h = (plane.h + grid.block - 1) / grid.block;
    grid.rgb.assign(static_cast<std::size_t>(grid.w) * static_cast<std::size_t>(grid.h) * 3, 0.0f);
    parallelFor(grid.h, [&](int gy) {
        for (int gx = 0; gx < grid.w; ++gx) {
            const int y1 = std::min((gy + 1) * grid.block, plane.h);
            const int x1 = std::min((gx + 1) * grid.block, plane.w);
            float     sum[3] = {0.0f, 0.0f, 0.0f};
            int       texels = 0;
            for (int y = gy * grid.block; y < y1; ++y) {
                const float* p = plane.rgb.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(plane.w) + static_cast<std::size_t>(gx * grid.block)) * 3;
                for (int x = gx * grid.block; x < x1; ++x, p += 3, ++texels) {
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                }
            }
            float* out = grid.rgb.data() + (static_cast<std::size_t>(gy) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(gx)) * 3;
            const float inv = texels > 0 ? 1.0f / static_cast<float>(texels) : 0.0f;
            out[0] = sum[0] * inv;
            out[1] = sum[1] * inv;
            out[2] = sum[2] * inv;
        }
    });
    blurGrid(grid.rgb, grid.w, grid.h, 3, 1.0f);
    return grid;
}

void emboldenFeatures(Plane& plane, const ToneGrid& tone, float gain) {
    // (The block is a share of the image: half as many texels on a map half the size.)
    const ToneGrid    blurred = outOfFocus(plane, std::max(2, kBoldBlock * std::max(plane.w, plane.h) / static_cast<int>(kToonMapMaxSize)));
    const std::size_t stride = static_cast<std::size_t>(plane.w) * 3;
    forEachRow(plane.h, [&](int y) {
        float* row = plane.rgb.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < plane.w; ++x) {
            float around[3];
            float feature[3];
            tone.at(x, y, around);
            blurred.at(x, y, feature);
            const float paper = std::max(luma(around), 1.0e-3f);
            float*      own = row + static_cast<std::size_t>(x) * 3;
            const float ratio = std::clamp(luma(own) / paper, 1.0e-3f, 1.0f);
            const float seen = luma(feature) / paper;
            if (ratio >= kBoldFrom || seen >= kBoldSeenFrom) {
                continue;
            }
            float t = std::clamp((kBoldFrom - ratio) / (kBoldFrom - kBoldFull), 0.0f, 1.0f);
            float sized = std::clamp((kBoldSeenFrom - seen) / (kBoldSeenFrom - kBoldSeenFull), 0.0f, 1.0f);
            t = t * t * (3.0f - 2.0f * t) * sized * sized * (3.0f - 2.0f * sized);
            const float scale = std::pow(ratio, (gain - 1.0f) * t);
            own[0] *= scale;
            own[1] *= scale;
            own[2] *= scale;
        }
    });
}

} // namespace

float toonMergeDistance(float colorMerge) {
    return 0.03f + 0.12f * std::clamp(colorMerge, 0.0f, 1.0f);
}

ToonMapKey toonMapKey(const ToonMapOptions& options) {
    // (The tab's dials move in whole percent: 200 steps tell every setting apart. An eye's map
    // takes no bold features, so that dial is no part of its key — and only an eye's map takes
    // the iris's set color: its 24 bits, above the rest.)
    const int  merge = static_cast<int>(std::lround(std::clamp(options.colorMerge, 0.0f, 1.0f) * 200.0f));
    const int  bold = options.eye ? 0 : static_cast<int>(std::lround(std::clamp(options.boldFeatures, 0.0f, 1.0f) * 200.0f));
    ToonMapKey key = merge + 256 * bold + (options.eye ? 65536 : 0);
    if (options.eye && options.irisCustom) {
        const auto channel = [](float c) { return static_cast<ToonMapKey>(std::lround(std::clamp(c, 0.0f, 1.0f) * 255.0f)); };
        key += (ToonMapKey(1) << 17) * (1 + channel(options.irisColor[0]) + 256 * channel(options.irisColor[1]) + 65536 * channel(options.irisColor[2]));
    }
    return key;
}

std::shared_ptr<DecodedImage> makeToonMap(const DecodedImage& source, const ToonMapOptions& options, const ToonEyeParts* parts) {
    if (source.width == 0 || source.height == 0 ||
        source.pixels.size() < static_cast<std::size_t>(source.width) * static_cast<std::size_t>(source.height) * 4) {
        return nullptr;
    }
    Plane a = workingPlane(source);
    Plane b;
    b.w = a.w;
    b.h = a.h;
    b.rgb.resize(a.rgb.size());

    ToneGrid original; // an eye's map as it was, seen small: what an iris's own color is read from
    if (options.eye) {
        original = eyeCells(a);
        whitenPaper(a, localTone(a, kEyeToneShare));
    }
    const float merge = toonMergeDistance(options.colorMerge) * (options.eye ? kEyeMergeBoost : 1.0f);
    const float sigma = merge * kRangeShare;
    const float invRange = static_cast<float>(kLutSize) / (16.0f * sigma * sigma);
    const int   most = widestStep(std::max(a.w, a.h));
    for (const int step : smoothSteps(most)) {
        smoothPass(a, b, step, invRange);
        std::swap(a, b);
    }
    std::vector<EyeDot> catchlights;
    if (options.eye) {
        flattenToFewColors(a, original, parts, options, catchlights);
    }
    for (int round = 0; round < kSharpenRounds; ++round) {
        for (int step = std::min(most, 4); step >= 1; step /= 2) {
            snapPass(a, b, step, merge);
            std::swap(a, b);
        }
        smoothPass(a, b, 1, invRange);
        std::swap(a, b);
    }
    const float bold = std::clamp(options.boldFeatures, 0.0f, 1.0f);
    if (!options.eye && bold > 0.0f) {
        emboldenFeatures(a, localTone(a, kSkinToneShare), 1.0f + (kBoldGainMost - 1.0f) * bold);
    }
    softenSteps(a, b);

    auto image = std::make_shared<DecodedImage>();
    image->width = static_cast<uint32_t>(b.w);
    image->height = static_cast<uint32_t>(b.h);
    image->pixels.resize(static_cast<std::size_t>(b.w) * static_cast<std::size_t>(b.h) * 4);
    const std::size_t stride = static_cast<std::size_t>(b.w);
    forEachRow(b.h, [&](int y) {
        const float* src = b.rgb.data() + static_cast<std::size_t>(y) * stride * 3;
        uint8_t*     dst = image->pixels.data() + static_cast<std::size_t>(y) * stride * 4;
        for (int x = 0; x < b.w; ++x) {
            for (int c = 0; c < 3; ++c) {
                dst[x * 4 + c] = static_cast<uint8_t>(std::clamp(src[x * 3 + c], 0.0f, 1.0f) * 255.0f + 0.5f);
            }
            dst[x * 4 + 3] = 255;
        }
    });
    // An eye's catchlights, in the alpha: 255 = none, 0 = the dot (its edge a texel soft).
    for (const EyeDot& dot : catchlights) {
        const int x0 = std::max(static_cast<int>(std::floor(dot.x - dot.radius - 1.0f)), 0);
        const int x1 = std::min(static_cast<int>(std::ceil(dot.x + dot.radius + 1.0f)), b.w - 1);
        const int y0 = std::max(static_cast<int>(std::floor(dot.y - dot.radius - 1.0f)), 0);
        const int y1 = std::min(static_cast<int>(std::ceil(dot.y + dot.radius + 1.0f)), b.h - 1);
        for (int y = y0; y <= y1; ++y) {
            uint8_t* dst = image->pixels.data() + static_cast<std::size_t>(y) * stride * 4;
            for (int x = x0; x <= x1; ++x) {
                const float dx = static_cast<float>(x) + 0.5f - dot.x;
                const float dy = static_cast<float>(y) + 0.5f - dot.y;
                const float cover = std::clamp(dot.radius - std::sqrt(dx * dx + dy * dy) + 0.5f, 0.0f, 1.0f);
                const uint8_t alpha = static_cast<uint8_t>((1.0f - cover) * 255.0f + 0.5f);
                dst[x * 4 + 3] = std::min(dst[x * 4 + 3], alpha);
            }
        }
    }
    return image;
}

} // namespace pose
