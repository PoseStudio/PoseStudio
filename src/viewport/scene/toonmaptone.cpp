// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonmaptone.cpp
 * @brief THE CARTOON MAP'S LOCAL TONE AND BOLD FEATURES (toonmap.h has what they are for): what a
 *        texel's surroundings are at a wide scale with the features in them left out — the map's
 *        upper envelope — and, measured against it, the darkening of what is clearly a feature.
 *
 * The local tone is also what an eye's paper is made white by (toonmapeye.cpp: whitenPaper).
 */

#include "toonmap_detail.h"

namespace pose {

using namespace toonmapdetail;

namespace {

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
    std::vector<float> scratch(cells.size());
    const auto         pass = [&](const std::vector<float>& in, std::vector<float>& out, bool alongX) {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float* dst = out.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * static_cast<std::size_t>(channels);
                for (int c = 0; c < channels; ++c) {
                    dst[c] = 0.0f;
                }
                for (int i = -radius; i <= radius; ++i) {
                    const int    sx = alongX ? wrapIndex(x + i, w) : x;
                    const int    sy = alongX ? y : wrapIndex(y + i, h);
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
constexpr int   kBoldBlock = 8;       ///< Texels, at a working image 2048 on its longer side.

// The plane's mean over blocks of @p block texels, lightly smoothed.
ToneGrid outOfFocus(const Plane& plane, int block) {
    ToneGrid grid = blockMeans(plane, block);
    blurGrid(grid.rgb, grid.w, grid.h, 3, 1.0f);
    return grid;
}

} // namespace

namespace toonmapdetail {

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

} // namespace toonmapdetail

} // namespace pose
