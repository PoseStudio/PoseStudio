// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file enhancetiles.cpp
 * @brief The full-resolution pass's tiles: their layout, their weights, the canvas they are laid
 *        on (enhancetiles.h).
 */

#include "enhancetiles.h"

#include "parallelfor.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace pose::enhance {

namespace {

/// THE OVERLAP's share of the model's native side (enhancetiles.h): 320 pixels at a megapixel.
constexpr double kTileOverlapShare = 0.3125;
/// A picture is run in tiles from this many times the model's own pixels (enhanceWantsTiles).
constexpr double kTilesFromShare = 1.5;
/// Tiles longer than this many times their width (or wider than tall) are chosen only when no
/// layout of squarer tiles exists: a long narrow tile sees little of the picture across it.
constexpr double kMostTileAspect = 2.0;
/// The most tiles along one axis a layout is looked for with (a 16K render needs about 22).
constexpr int kMostTilesAlong = 256;

int roundUpTo16(int value) {
    return (value + 15) / 16 * 16;
}

/// @p n tiles of @p size along @p total pixels, spread evenly: the first at 0, the last ending at
/// the picture's edge.
std::vector<int> spreadOrigins(int n, int total, int size) {
    std::vector<int> origins(static_cast<std::size_t>(n), 0);
    for (int i = 1; i < n; ++i) {
        origins[static_cast<std::size_t>(i)] =
            static_cast<int>(std::lround(static_cast<double>(i) * static_cast<double>(total - size) / static_cast<double>(n - 1)));
    }
    return origins;
}

/// The tile size along one axis for @p n tiles over @p total pixels sharing at least @p overlap
/// between neighbours (a multiple of 16 but for a single tile, which is the whole side), or 0 where
/// @p n tiles cannot lie so — where a tile would reach its second neighbour, or take the whole side.
int tileSideFor(int n, int total, int overlap) {
    if (n == 1) {
        return total;
    }
    const int side = roundUpTo16((total + (n - 1) * overlap + n - 1) / n);
    if (side >= total) {
        return 0;
    }
    // (Only neighbours may overlap: every tile ends before the one after its neighbour begins.)
    const std::vector<int> origins = spreadOrigins(n, total, side);
    for (int i = 0; i + 2 < n; ++i) {
        if (origins[static_cast<std::size_t>(i + 2)] < origins[static_cast<std::size_t>(i)] + side) {
            return 0;
        }
    }
    return side;
}

/// The raised cosine: 0 at t = 0, 1 at t = 1; rise(t) + rise(1 − t) = 1.
float rise(double t) {
    constexpr double kPi = 3.14159265358979323846;
    return static_cast<float>(0.5 - 0.5 * std::cos(kPi * std::clamp(t, 0.0, 1.0)));
}

} // namespace

int enhanceTileOverlap(std::int64_t maxPixels) {
    const double side = std::sqrt(static_cast<double>(std::max<std::int64_t>(maxPixels, 4096)));
    return std::max(16, static_cast<int>(std::lround(kTileOverlapShare * side)));
}

bool enhanceWantsTiles(int width, int height, std::int64_t maxPixels) {
    return maxPixels > 0 && width > 0 && height > 0
           && static_cast<double>(width) * static_cast<double>(height) > kTilesFromShare * static_cast<double>(maxPixels);
}

EnhanceTileGrid planEnhanceTiles(int width, int height, std::int64_t maxPixels, int overlap) {
    EnhanceTileGrid grid;
    grid.tileWidth = std::max(1, width);
    grid.tileHeight = std::max(1, height);
    grid.xs = {0};
    grid.ys = {0};
    if (width <= 0 || height <= 0 || maxPixels <= 0
        || static_cast<std::int64_t>(width) * static_cast<std::int64_t>(height) <= maxPixels) {
        return grid;
    }
    overlap = std::max(0, overlap);
    // Each axis's tile side for each count (0: that many cannot lie there), worked out once.
    std::vector<int> sideX(static_cast<std::size_t>(kMostTilesAlong) + 1, 0);
    std::vector<int> sideY(static_cast<std::size_t>(kMostTilesAlong) + 1, 0);
    for (int n = 1; n <= kMostTilesAlong; ++n) {
        sideX[static_cast<std::size_t>(n)] = tileSideFor(n, width, overlap);
        sideY[static_cast<std::size_t>(n)] = tileSideFor(n, height, overlap);
    }
    // The best layout found so far, by (a tile too long for its width, the count, how far from square).
    bool found = false;
    std::tuple<int, int, double> best;
    for (int nx = 1; nx <= kMostTilesAlong; ++nx) {
        const int tw = sideX[static_cast<std::size_t>(nx)];
        if (tw == 0) {
            continue;
        }
        for (int ny = 1; ny <= kMostTilesAlong; ++ny) {
            const int th = sideY[static_cast<std::size_t>(ny)];
            if (th == 0 || static_cast<std::int64_t>(tw) * static_cast<std::int64_t>(th) > maxPixels) {
                continue;
            }
            const double ratio = static_cast<double>(std::max(tw, th)) / static_cast<double>(std::min(tw, th));
            const std::tuple<int, int, double> key{ratio > kMostTileAspect ? 1 : 0, nx * ny,
                                                   std::fabs(std::log(static_cast<double>(tw) / static_cast<double>(th)))};
            if (!found || key < best) {
                found = true;
                best = key;
                grid.columns = nx;
                grid.rows = ny;
                grid.tileWidth = tw;
                grid.tileHeight = th;
            }
        }
    }
    if (!found) {
        // (No layout within the limits — a picture of hundreds of megapixels: one tile, the pass
        // enlarged as before.)
        grid.tileWidth = width;
        grid.tileHeight = height;
        return grid;
    }
    grid.xs = spreadOrigins(grid.columns, width, grid.tileWidth);
    grid.ys = spreadOrigins(grid.rows, height, grid.tileHeight);
    return grid;
}

std::vector<float> tileAxisWeights(const std::vector<int>& origins, int size, int index) {
    std::vector<float> weights(static_cast<std::size_t>(std::max(0, size)), 1.0f);
    const int n = static_cast<int>(origins.size());
    if (index < 0 || index >= n || size <= 0) {
        return weights;
    }
    const int at = origins[static_cast<std::size_t>(index)];
    if (index > 0) {
        // The overlap with the tile before: [at, its end), rising.
        const int overlap = origins[static_cast<std::size_t>(index - 1)] + size - at;
        for (int p = 0; p < std::min(overlap, size); ++p) {
            weights[static_cast<std::size_t>(p)] =
                std::min(weights[static_cast<std::size_t>(p)], rise((p + 0.5) / static_cast<double>(overlap)));
        }
    }
    if (index + 1 < n) {
        // The overlap with the tile after: [its start, this tile's end), falling — the complement
        // of its rise, pixel for pixel.
        const int overlap = at + size - origins[static_cast<std::size_t>(index + 1)];
        for (int p = std::max(0, size - overlap); p < size; ++p) {
            weights[static_cast<std::size_t>(p)] =
                std::min(weights[static_cast<std::size_t>(p)], rise((size - p - 0.5) / static_cast<double>(overlap)));
        }
    }
    return weights;
}

EnhanceTileCanvas::EnhanceTileCanvas(int width, int height)
    : m_width(std::max(0, width)), m_height(std::max(0, height)),
      m_sum(static_cast<std::size_t>(m_width) * static_cast<std::size_t>(m_height) * 3, 0) {}

void EnhanceTileCanvas::lay(const std::uint8_t* rgba, std::size_t stride, int x0, int y0, const std::vector<float>& wx,
                            const std::vector<float>& wy) {
    const int w = static_cast<int>(wx.size());
    const int h = static_cast<int>(wy.size());
    if (rgba == nullptr || x0 < 0 || y0 < 0 || x0 + w > m_width || y0 + h > m_height) {
        return;
    }
    parallelFor(h, [&](int y) {
        const std::uint8_t* src = rgba + stride * static_cast<std::size_t>(y);
        std::uint16_t* dst = m_sum.data() + (static_cast<std::size_t>(y0 + y) * static_cast<std::size_t>(m_width) + x0) * 3;
        const float rowWeight = wy[static_cast<std::size_t>(y)] * 256.0f;
        for (int x = 0; x < w; ++x, src += 4, dst += 3) {
            const float weight = rowWeight * wx[static_cast<std::size_t>(x)];
            if (weight <= 0.0f) {
                continue;
            }
            for (int c = 0; c < 3; ++c) {
                const long added = std::lround(static_cast<float>(src[c]) * weight);
                dst[c] = static_cast<std::uint16_t>(std::min(65535L, static_cast<long>(dst[c]) + added));
            }
        }
    });
}

void EnhanceTileCanvas::write(std::uint8_t* rgba, std::size_t stride) const {
    if (rgba == nullptr) {
        return;
    }
    parallelFor(m_height, [&](int y) {
        const std::uint16_t* src = m_sum.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(m_width) * 3;
        std::uint8_t* dst = rgba + stride * static_cast<std::size_t>(y);
        for (int x = 0; x < m_width; ++x, src += 3, dst += 4) {
            for (int c = 0; c < 3; ++c) {
                dst[c] = static_cast<std::uint8_t>(std::min(255, (static_cast<int>(src[c]) + 128) / 256));
            }
            dst[3] = 255;
        }
    });
}

} // namespace pose::enhance
