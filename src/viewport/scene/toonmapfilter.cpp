// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonmapfilter.cpp
 * @brief THE CARTOON MAP'S FILTER (toonmap.h has what it is for): the edge-avoiding smoothing in
 *        passes of growing reach, the border sharpening, and the last softening of the steps.
 *
 * Each pass reads one working image and writes another (toonmap_detail.h: Plane), a row band a
 * thread; makeToonMap (toonmap.cpp) says in which order they run. The numbers at the top of each
 * pass were chosen by LOOKING at real skin maps — each comment says what the neighbouring values
 * did — so change one with a strip of before / after bakes beside it (PoseStudioToonMapCheck
 * --bake), never by its sound.
 */

#include "toonmap_detail.h"

#include <array>

namespace pose {

using namespace toonmapdetail;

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

// THE SHARPENING's own numbers (snapPass has what each is for):
constexpr float kSnap = 0.6f;        ///< The share of the way to its side a texel goes in one pass.
constexpr float kFaintBorder = 3.0f; ///< A border whose two sides stand under this many merge distances apart is FAINT: its side is the surroundings' to say.
// "Between them": how far OFF the line from one side to the other a texel's color may stand, as a
// share of the two sides' distance — wholly between up to kAsideFrom, not at all from
// kAsideFrom + kAsideOver (a third area's color, left alone).
constexpr float kAsideFrom = 0.15f;
constexpr float kAsideOver = 0.15f;
// "On the slope of a faint border": the middle of the way from one side to the other, where the
// surroundings decide the side (nearer either end the texel's own color does).
constexpr float kSlopeFrom = 0.2f;
constexpr float kSlopeTo = 0.8f;
// "On a slope toward it": how far toward its side the reading HALF WAY there must already have
// gone, as a share of the way — nothing under kGoneFrom, in full from kGoneFrom + kGoneOver.
constexpr float kGoneFrom = 0.1f;
constexpr float kGoneOver = 0.25f;

} // namespace

namespace toonmapdetail {

float colorWeightScale(float merge) {
    const float sigma = merge * kRangeShare;
    return static_cast<float>(kLutSize) / (16.0f * sigma * sigma);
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
                const float between = 1.0f - std::clamp((aside - kAsideFrom) / kAsideOver, 0.0f, 1.0f);
                // WHICH SIDE. A texel takes the side its own color is nearer to — except ON THE
                // SLOPE OF A FAINT BORDER (the two sides under kFaintBorder merge distances apart:
                // an areola's rim, a lip's), where it is asked what its SURROUNDINGS are, the
                // lattice's mean. Where two colors are that close a photograph's grain decides
                // where one ends, row by row, and each texel deciding for itself the step comes
                // out drawn with a shaking hand; by the mean a bump of the border goes back to
                // the side that surrounds it, and the border is as round as it is at a glance.
                // A STRONG border — a brow's hairs, a tattoo's stroke — is where the painting
                // put it, and keeps every turn: decided by the mean, a brow lost its tail.
                const float alongMean = std::clamp(
                    ((mean[0] - e1[0]) * d[0] + (mean[1] - e1[1]) * d[1] + (mean[2] - e1[2]) * d[2]) / span2, 0.0f, 1.0f);
                const bool  byMean = along > kSlopeFrom && along < kSlopeTo && span < kFaintBorder * merge;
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
                    slope = std::clamp((gone - kGoneFrom) / kGoneOver, 0.0f, 1.0f);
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

} // namespace toonmapdetail

} // namespace pose
