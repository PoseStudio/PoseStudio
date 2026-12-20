// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file enhancetiles.h
 * @brief THE FULL-RESOLUTION PASS's geometry: a large render cut into overlapping tiles of the
 *        model's own size, and the tiles' pictures laid back together.
 *
 * WHY TILES. The model works at about a megapixel (its recipe's maxPixels). A render larger than
 * that was enhanced at a megapixel and enlarged, so a 4K render came back soft: measured on four
 * 4K renders, the enlarged pass had a quarter of the render's fine detail (a Laplacian of 1.0
 * against the render's 4-5), where tiles at the model's own size keep all of it (3.5-4.9). One
 * pass at a larger size is no answer: at 4 MP the standard model paints wet white smears on skin,
 * and at 8 MP it loses the picture altogether (docs/AI_ENHANCE_PLAN.md, "Full resolution").
 *
 * THE LAYOUT (planEnhanceTiles): the fewest tiles of at most maxPixels pixels, each side a whole
 * multiple of 16 (the helper's own rule: the tile is run at its own size, never scaled; a side
 * one tile spans whole is the picture's own length, and the stage pads that tile's crop to a
 * multiple of 16 and crops the result back), that
 * cover the picture with at least @c overlap pixels shared between neighbours — spread evenly, so
 * every overlap along an axis is the same width — preferring tiles no longer than twice their
 * width, and squarer tiles among layouts of the same count. Only NEIGHBOURS overlap (no pixel lies
 * in three tiles along an axis): what makes the blend below a partition of unity.
 *
 * THE OVERLAP IS WIDE (enhanceTileOverlap: 0.3125 of the model's native side, 320 pixels at a
 * megapixel). A tile sees only its own part of the picture, and near its edge it can misread what
 * the edge cuts — a tile whose top cut through an ear repainted the shadowed neck below it as lit
 * skin, 20 levels too light. At 128 pixels of overlap such places were 600-3,500 pixels of a 4K
 * render more than 12 levels off the render's tone; at 320, 0-1,400. (14 tiles a 4K render where
 * 128 needed 10: about 60 s against 42 on an RTX 4090.)
 *
 * THE BLEND (tileAxisWeights, EnhanceTileCanvas): across each overlap a tile's weight falls as a
 * raised cosine and its neighbour's rises as its complement, so the weights of every pixel sum to
 * one — the canvas needs no normalization — and a pixel no other tile covers is its tile's alone.
 * The canvas adds the weighted tiles into 16-bit fixed point (value × weight × 256), which a sum
 * of weights of one keeps under 65536, and rounds once at the end.
 *
 * Std only (and the worker pool, util/parallelfor.h). The pictures are 8-bit RGBA.
 */

#ifndef POSESTUDIO_ENHANCETILES_H
#define POSESTUDIO_ENHANCETILES_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace pose::enhance {

/// A picture cut into columns × rows tiles of one size: tile (i, j) is the rectangle
/// (xs[i], ys[j], tileWidth, tileHeight).
struct EnhanceTileGrid {
    int columns = 1;
    int rows = 1;
    int tileWidth = 0;
    int tileHeight = 0;
    std::vector<int> xs; ///< each column's left edge, the first 0 and the last width − tileWidth
    std::vector<int> ys; ///< each row's top edge, likewise
    int count() const { return columns * rows; }
};

/// The overlap between tiles for a model run at @p maxPixels (enhancetiles.h, THE OVERLAP).
int enhanceTileOverlap(std::int64_t maxPixels);

/// Whether a picture of @p width × @p height is run in tiles for a model run at @p maxPixels: more
/// than half as many pixels again as the model's own size (below that, the whole pass is enlarged
/// by under 1.22 times and its softness is slight).
bool enhanceWantsTiles(int width, int height, std::int64_t maxPixels);

/// THE LAYOUT (the file comment). A picture of at most @p maxPixels is one tile.
EnhanceTileGrid planEnhanceTiles(int width, int height, std::int64_t maxPixels, int overlap);

/// Tile @p index's weight at each of its @p size pixels along one axis whose tiles start at
/// @p origins (THE BLEND): 1, falling over the overlap with the next tile, rising over the overlap
/// with the one before.
std::vector<float> tileAxisWeights(const std::vector<int>& origins, int size, int index);

/// Where the tiles are laid together (THE BLEND).
class EnhanceTileCanvas {
public:
    EnhanceTileCanvas(int width, int height);

    int width() const { return m_width; }
    int height() const { return m_height; }
    /// Adds the tile at (@p x0, @p y0) — @p rgba, RGBA8 with @p stride bytes a row, of the weights'
    /// size (@p wx.size() × @p wy.size()) — weighted by wx[x] · wy[y]. The tile must lie in the canvas.
    void lay(const std::uint8_t* rgba, std::size_t stride, int x0, int y0, const std::vector<float>& wx,
             const std::vector<float>& wy);
    /// Writes the picture laid so far into @p rgba (RGBA8, the canvas's size), opaque.
    void write(std::uint8_t* rgba, std::size_t stride) const;

private:
    int m_width = 0;
    int m_height = 0;
    std::vector<std::uint16_t> m_sum; ///< value × weight × 256 a channel, RGB
};

} // namespace pose::enhance

#endif // POSESTUDIO_ENHANCETILES_H
