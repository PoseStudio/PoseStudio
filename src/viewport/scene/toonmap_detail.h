// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonmap_detail.h
 * @brief PRIVATE to the cartoon map's translation units: the working image, the grid a map is
 *        seen small on, the row loop, and the declarations of the passes each file holds. Not
 *        part of the cartoon map's interface — include toonmap.h for that.
 *
 * THE FILES, in the order a map goes through them (toonmap.h has what the map is for):
 *   toonmap.cpp        the public half: the key, the working image (a source reduced by whole
 *                      blocks), and makeToonMap — THE ORDER OF THE PASSES and the RGBA8 result.
 *   toonmapfilter.cpp  THE FILTER: the edge-avoiding smoothing, the border sharpening, the last
 *                      softening of the steps.
 *   toonmaptone.cpp    THE LOCAL TONE (a map's upper envelope at a wide scale) and BOLD FEATURES.
 *   toonmapeye.cpp     AN EYE'S MAP: its paper made white, the reduction to a few flat colors,
 *                      the irises with their pupil, rim and catchlight, and the mask of what the
 *                      model says is where (ToonEyeParts).
 *
 * Everything is in pose::toonmapdetail; each of the four files opens the namespace for itself
 * (`using namespace toonmapdetail;`). Pure std, as toonmap.h is.
 *
 * THE BAKE IS COMPARED BYTE FOR BYTE between builds (PoseStudioToonMapCheck --bake on real maps):
 * when a pass is moved or split, its arithmetic stays in its order — a sum regrouped or a product
 * re-associated changes the last bit of a float, and with it a texel somewhere.
 */

#ifndef TOONMAP_DETAIL_H
#define TOONMAP_DETAIL_H

#include "toonmap.h"

#include "parallelfor.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pose {

namespace toonmapdetail {

// ---------------------------------------------------------------------------------------------
// The working image and the tools every pass uses.
// ---------------------------------------------------------------------------------------------

// The working image: three floats a texel, display units.
struct Plane {
    int                w = 0;
    int                h = 0;
    std::vector<float> rgb;
};

/// Index @p i wrapped into [0, n): the image WRAPS (a tiling map's two edges are neighbours, and
/// an atlas's edges are background), and so does every grid laid over it.
inline int wrapIndex(int i, int n) {
    i %= n;
    return i < 0 ? i + n : i;
}

// For each x (or y) of a row of @p size texels, where the tap @p offset texels along lies — the
// image WRAPS: a tiling map's two edges are neighbours, and an atlas's edges are background.
inline std::vector<int> wrappedTaps(int size, int offset) {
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

inline float luma(const float* c) {
    return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
}

/// The image seen small: one color a CELL of block x block texels (the local tone's grid, an
/// eye's cells, the out-of-focus look), read back between the cells.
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
        const int x0 = wrapIndex(static_cast<int>(fx), w);
        const int x1 = wrapIndex(static_cast<int>(fx) + 1, w);
        const int y0 = wrapIndex(static_cast<int>(fy), h);
        const int y1 = wrapIndex(static_cast<int>(fy) + 1, h);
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

/// @p plane's mean over blocks of @p block texels each way (the last row and column of cells may
/// be partial): the plane seen small. (toonmap.cpp, beside the working image itself.)
ToneGrid blockMeans(const Plane& plane, int block);

// ---------------------------------------------------------------------------------------------
// THE FILTER (toonmapfilter.cpp).
// ---------------------------------------------------------------------------------------------

/// smoothPass's @p invRange for the merge distance @p merge (display units): the index scale of
/// the color weight's table.
float colorWeightScale(float merge);

/// One pass of the edge-avoiding smoothing, its nine taps @p step texels apart.
void smoothPass(const Plane& in, Plane& out, int step, float invRange);

/// One pass of border sharpening over a 3 x 3 lattice @p step texels apart; @p merge is the
/// merge distance (display units).
void snapPass(const Plane& in, Plane& out, int step, float merge);

/// The last pass: a 3 x 3 Gaussian that takes the stair out of the finished borders.
void softenSteps(const Plane& in, Plane& out);

/// The widest step of the passes for a working image @p size texels on its longer side.
int widestStep(int size);

/// The smoothing's steps: up to @p most and back down.
std::vector<int> smoothSteps(int most);

// THE SHARPENING's rounds: each from a lattice 9 texels wide down to one 3 wide (a border that
// fades over a dozen texels has its two sides in view of the first; the last makes the step a
// texel wide), with a light smoothing after each round — the snapped slope is a little ragged,
// and what the next round sharpens should be the border, not its own raggedness.
constexpr int kSharpenRounds = 2;

// ---------------------------------------------------------------------------------------------
// THE LOCAL TONE AND BOLD FEATURES (toonmaptone.cpp).
// ---------------------------------------------------------------------------------------------

// The envelope's reach, as a share of the image's longer side (the average's sigma): a skin map's
// features are a brow's size; an eye map is an eye or two, and its iris is a fifth of it across.
constexpr float kSkinToneShare = 0.094f;
constexpr float kEyeToneShare = 0.156f;

/// The local tone of @p plane: its upper envelope at a reach of @p share of its longer side.
ToneGrid localTone(const Plane& plane, float share);

/// BOLD FEATURES: what is clearly darker than @p tone, and of some size, darkened by @p gain.
void emboldenFeatures(Plane& plane, const ToneGrid& tone, float gain);

constexpr float kBoldGainMost = 3.0f; ///< The gain at Bold Features 1 (1 = none at 0).

// ---------------------------------------------------------------------------------------------
// AN EYE'S MAP (toonmapeye.cpp).
// ---------------------------------------------------------------------------------------------

// An eye's map is merged this much harder than a skin's: an iris's fibres and a sclera's veins
// are strong detail, and a drawn eye has neither.
constexpr float kEyeMergeBoost = 4.5f;

/// A catchlight: its middle and its radius, in the map's texels.
struct EyeDot {
    float x = 0.0f;
    float y = 0.0f;
    float radius = 0.0f;
};

/// The plane seen small: its mean over cells, kToonEyePartCells of them on its longer side.
ToneGrid eyeCells(const Plane& plane);

/// AN EYE'S PAPER IS WHITE: @p plane divided by its local tone's brightness and balanced neutral.
void whitenPaper(Plane& plane, const ToneGrid& tone);

/// A DRAWN EYE IS A FEW FLAT COLORS: @p cells — the map seen small (eyeCells of it), its paper
/// made white and its colors merged — reduced to them, its irises given their pupil and rim, and
/// every texel of @p plane PAINTED from the result (what the plane held is not read: its size is).
/// @p original: the map's cells as they were, before the paper was made white. @p parts: what the
/// model says is where, or null. @p options: the iris's set color. @p catchlights gets one dot an
/// iris, in the plane's texels.
void flattenToFewColors(Plane& plane, ToneGrid cells, const ToneGrid& original, const ToonEyeParts* parts, const ToonMapOptions& options,
                        std::vector<EyeDot>& catchlights);

} // namespace toonmapdetail

} // namespace pose

#endif // TOONMAP_DETAIL_H
