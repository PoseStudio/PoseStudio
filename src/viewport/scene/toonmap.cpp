// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonmap.cpp
 * @brief The cartoon map's public half (toonmap.h has what the map is for): the key, the working
 *        image, and makeToonMap — THE ORDER OF THE PASSES and the RGBA8 result.
 *
 * The passes themselves are in toonmapfilter.cpp (the smoothing, the sharpening), toonmaptone.cpp
 * (the local tone, bold features) and toonmapeye.cpp (an eye's map); toonmap_detail.h has the
 * types they share and the map of the four files.
 */

#include "toonmap.h"

#include "decodedimage.h"
#include "toonmap_detail.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace pose {

using namespace toonmapdetail;

namespace {

// The longest side a map is made at for @p options: ToonMapOptions::maxSize within its bounds.
uint32_t workingSizeOf(const ToonMapOptions& options) {
    return std::clamp(options.maxSize, kToonMapMinSize, kToonMapMaxSize);
}

// @p source reduced to at most @p most texels a side by whole blocks (each working texel the
// mean of an f x f block, f a power of two; the last block of a row or a column the texels there
// are), as floats. The factor is tested with the rounding the plane is sized with — up: tested
// rounding down, a source one texel over a multiple of the working size (4097) came out 2049 wide.
Plane workingPlane(const DecodedImage& source, uint32_t most) {
    int factor = 1;
    while ((std::max(source.width, source.height) + static_cast<uint32_t>(factor) - 1) / static_cast<uint32_t>(factor) > most) {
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

} // namespace

namespace toonmapdetail {

ToneGrid blockMeans(const Plane& plane, int block) {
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
            float*      out = grid.rgb.data() + (static_cast<std::size_t>(gy) * static_cast<std::size_t>(grid.w) + static_cast<std::size_t>(gx)) * 3;
            const float inv = texels > 0 ? 1.0f / static_cast<float>(texels) : 0.0f;
            out[0] = sum[0] * inv;
            out[1] = sum[1] * inv;
            out[2] = sum[2] * inv;
        }
    });
    return grid;
}

} // namespace toonmapdetail

float toonMergeDistance(float colorMerge) {
    return 0.03f + 0.12f * std::clamp(colorMerge, 0.0f, 1.0f);
}

ToonMapKey toonMapKey(const ToonMapOptions& options) {
    // (The tab's dials move in whole percent: 200 steps tell every setting apart. An eye's map
    // takes no bold features, so that dial is no part of its key — and only an eye's map takes
    // the iris's set color: its 24 bits, above the dials'.)
    const int  merge = static_cast<int>(std::lround(std::clamp(options.colorMerge, 0.0f, 1.0f) * 200.0f));
    const int  bold = options.eye ? 0 : static_cast<int>(std::lround(std::clamp(options.boldFeatures, 0.0f, 1.0f) * 200.0f));
    ToonMapKey key = merge + 256 * bold + (options.eye ? 65536 : 0);
    if (options.eye && options.irisCustom) {
        const auto channel = [](float c) { return static_cast<ToonMapKey>(std::lround(std::clamp(c, 0.0f, 1.0f) * 255.0f)); };
        key += (ToonMapKey(1) << 17) * (1 + channel(options.irisColor[0]) + 256 * channel(options.irisColor[1]) + 65536 * channel(options.irisColor[2]));
    }
    // (A PREVIEW's size, above the iris's bits — which end at bit 41: how far under the full
    // working size the map is made, so the full map's key is what it was before there were
    // previews, and each preview size has its own.)
    key += (ToonMapKey(1) << 42) * static_cast<ToonMapKey>(kToonMapMaxSize - workingSizeOf(options));
    return key;
}

std::shared_ptr<DecodedImage> makeToonMap(const DecodedImage& source, const ToonMapOptions& options, const ToonEyeParts* parts) {
    if (source.width == 0 || source.height == 0 ||
        source.pixels.size() < static_cast<std::size_t>(source.width) * static_cast<std::size_t>(source.height) * 4) {
        return nullptr;
    }
    Plane a = workingPlane(source, workingSizeOf(options));
    Plane b;
    b.w = a.w;
    b.h = a.h;
    b.rgb.resize(a.rgb.size());

    const float merge = toonMergeDistance(options.colorMerge) * (options.eye ? kEyeMergeBoost : 1.0f);
    const float invRange = colorWeightScale(merge);
    const int   most = widestStep(std::max(a.w, a.h));
    std::vector<EyeDot> catchlights;
    if (options.eye) {
        // AN EYE'S MAP IS REDUCED FIRST. What a drawn eye is made of — its few flat colors — is
        // decided on the map SEEN SMALL (its cells, kToonEyePartCells of them on the longer side),
        // and every texel is then painted from the cells: so the paper is made white and the
        // colors are merged on the cells, not on the working image, whose every texel would be
        // whitened and smoothed (eleven passes at 2048) only to be averaged into its cell and
        // painted over. The passes' reach is a share of the image either way. A map no larger
        // than the grid IS its cells (a block of one texel), and is made exactly as before; a
        // larger one differs in the last digits of its cells' means. The sharpening below is the
        // working image's: it is what makes the painted cells' borders steps a texel wide.
        const ToneGrid original = eyeCells(a); // as it was: what an iris's own color is read from
        ToneGrid       cells = original;
        Plane          seen;
        seen.w = cells.w;
        seen.h = cells.h;
        seen.rgb = std::move(cells.rgb);
        Plane scratch;
        scratch.w = seen.w;
        scratch.h = seen.h;
        scratch.rgb.resize(seen.rgb.size());
        whitenPaper(seen, localTone(seen, kEyeToneShare));
        for (const int step : smoothSteps(widestStep(std::max(seen.w, seen.h)))) {
            smoothPass(seen, scratch, step, invRange);
            std::swap(seen, scratch);
        }
        cells.rgb = std::move(seen.rgb);
        flattenToFewColors(a, std::move(cells), original, parts, options, catchlights);
    } else {
        for (const int step : smoothSteps(most)) {
            smoothPass(a, b, step, invRange);
            std::swap(a, b);
        }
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
