// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file exposurekeep.cpp
 * @brief The exposure keep (exposurekeep.h): a weighted guided filter of the difference
 *        render − enhanced, guided by the enhanced picture, added to the enhanced picture.
 */

#include "exposurekeep.h"

#include "parallelfor.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace pose::enhance {

namespace {

using Plane = std::vector<float>;

/// The mean of @p in over a (2r+1)² window about each pixel, the window cut at the picture's
/// edges (the mean of what is inside). Separable: rows, then columns, each a running sum.
void boxMean(const Plane& in, Plane& out, Plane& scratch, int w, int h, int r)
{
    scratch.resize(in.size());
    out.resize(in.size());
    // Rows: the sum over [x-r, x+r] ∩ [0, w-1].
    parallelFor(h, [&](int y) {
        const float* row = in.data() + std::size_t(y) * std::size_t(w);
        float* sums = scratch.data() + std::size_t(y) * std::size_t(w);
        double running = 0.0;
        for (int x = 0; x < std::min(r, w); ++x)
            running += row[x];
        for (int x = 0; x < w; ++x) {
            if (x + r < w)
                running += row[x + r];
            if (x - r - 1 >= 0)
                running -= row[x - r - 1];
            sums[x] = float(running);
        }
    });
    // Columns, in blocks of columns (a row of running sums walked down the picture), then the
    // window's size divided out.
    constexpr int kBlock = 64;
    const int blocks = (w + kBlock - 1) / kBlock;
    parallelFor(blocks, [&](int block) {
        const int x0 = block * kBlock;
        const int x1 = std::min(w, x0 + kBlock);
        std::vector<double> running(std::size_t(x1 - x0), 0.0);
        auto at = [&](int y, int x) { return double(scratch[std::size_t(y) * std::size_t(w) + std::size_t(x)]); };
        for (int y = 0; y < std::min(r, h); ++y)
            for (int x = x0; x < x1; ++x)
                running[std::size_t(x - x0)] += at(y, x);
        for (int y = 0; y < h; ++y) {
            const int countY = std::min(h - 1, y + r) - std::max(0, y - r) + 1;
            for (int x = x0; x < x1; ++x) {
                double& sum = running[std::size_t(x - x0)];
                if (y + r < h)
                    sum += at(y + r, x);
                if (y - r - 1 >= 0)
                    sum -= at(y - r - 1, x);
                const int countX = std::min(w - 1, x + r) - std::max(0, x - r) + 1;
                out[std::size_t(y) * std::size_t(w) + std::size_t(x)] = float(sum / double(countX * countY));
            }
        }
    });
}

/// Display luminance of an 8-bit RGB pixel, 0-1.
inline float luminanceOf(const std::uint8_t* px)
{
    return (0.2126f * px[0] + 0.7152f * px[1] + 0.0722f * px[2]) / 255.0f;
}

} // namespace

void keepExposure(const std::uint8_t* render, std::size_t renderStride, const std::uint8_t* enhanced,
                  std::size_t enhancedStride, std::uint8_t* out, std::size_t outStride, int width, int height,
                  const ExposureKeepSettings& settings)
{
    if (width <= 0 || height <= 0)
        return;
    const int w = width;
    const int h = height;
    const std::size_t n = std::size_t(w) * std::size_t(h);
    const int r = std::max(2, int(std::lround(std::max(w, h) * settings.radiusShare)));
    const double eps = std::max(1e-8, settings.epsilon);
    const bool weighted = settings.moveTolerance > 0.0;
    auto rowOf = [](const std::uint8_t* base, std::size_t stride, int y) { return base + stride * std::size_t(y); };
    auto index = [w](int x, int y) { return std::size_t(y) * std::size_t(w) + std::size_t(x); };

    // The guide (the enhanced picture's luminance, or the render's), and the weights: how far
    // each pixel's difference departs from its window's (exposurekeep.h, THE GUIDE IS THE
    // ENHANCED PICTURE). Read before anything is written: @p out may be @p enhanced.
    Plane guide(n), scratch;
    Plane weight, meanWeight;
    parallelFor(h, [&](int y) {
        const std::uint8_t* px = settings.guideByRender ? rowOf(render, renderStride, y) : rowOf(enhanced, enhancedStride, y);
        for (int x = 0; x < w; ++x, px += 4)
            guide[index(x, y)] = luminanceOf(px);
    });
    if (weighted) {
        Plane difference(n), meanDifference;
        parallelFor(h, [&](int y) {
            const std::uint8_t* rp = rowOf(render, renderStride, y);
            const std::uint8_t* ep = rowOf(enhanced, enhancedStride, y);
            for (int x = 0; x < w; ++x)
                difference[index(x, y)] = luminanceOf(rp + 4 * x) - luminanceOf(ep + 4 * x);
        });
        boxMean(difference, meanDifference, scratch, w, h, r);
        weight.resize(n);
        const float tolerance = float(settings.moveTolerance);
        parallelFor(h, [&](int y) {
            for (int x = 0; x < w; ++x) {
                const std::size_t i = index(x, y);
                const float t = (difference[i] - meanDifference[i]) / tolerance;
                const float t2 = t * t;
                weight[i] = 1.0f / (1.0f + t2 * t2);
            }
        });
        boxMean(weight, meanWeight, scratch, w, h, r);
    }
    // The weighted window mean: box(weight · x) / box(weight); the plain box without weights.
    Plane weightedInput;
    auto windowMean = [&](const Plane& in, Plane& result) {
        if (!weighted) {
            boxMean(in, result, scratch, w, h, r);
            return;
        }
        weightedInput.resize(n);
        for (std::size_t i = 0; i < n; ++i)
            weightedInput[i] = weight[i] * in[i];
        boxMean(weightedInput, result, scratch, w, h, r);
        for (std::size_t i = 0; i < n; ++i)
            result[i] /= std::max(meanWeight[i], 1e-6f);
    };

    Plane guideSquared(n), meanGuide, varGuide;
    for (std::size_t i = 0; i < n; ++i)
        guideSquared[i] = guide[i] * guide[i];
    windowMean(guide, meanGuide);
    windowMean(guideSquared, varGuide);
    for (std::size_t i = 0; i < n; ++i)
        varGuide[i] = std::max(0.0f, varGuide[i] - meanGuide[i] * meanGuide[i]);

    // Per channel: the difference, filtered; the result written channel by channel.
    std::vector<Plane> correction(3);
    Plane diff(n), product(n), meanDiff, meanProduct, a(n), b(n), meanA, meanB;
    for (int c = 0; c < 3; ++c) {
        parallelFor(h, [&](int y) {
            const std::uint8_t* rp = rowOf(render, renderStride, y);
            const std::uint8_t* ep = rowOf(enhanced, enhancedStride, y);
            for (int x = 0; x < w; ++x) {
                const std::size_t i = index(x, y);
                const float d = (float(rp[4 * x + c]) - float(ep[4 * x + c])) / 255.0f;
                diff[i] = d;
                product[i] = d * guide[i];
            }
        });
        windowMean(diff, meanDiff);
        windowMean(product, meanProduct);
        parallelFor(h, [&](int y) {
            for (int x = 0; x < w; ++x) {
                const std::size_t i = index(x, y);
                const float cov = meanProduct[i] - meanGuide[i] * meanDiff[i];
                a[i] = float(cov / (double(varGuide[i]) + eps));
                b[i] = meanDiff[i] - a[i] * meanGuide[i];
            }
        });
        // (The local models are averaged with plain windows, as in the unweighted filter.)
        boxMean(a, meanA, scratch, w, h, r);
        boxMean(b, meanB, scratch, w, h, r);
        correction[std::size_t(c)].resize(n);
        Plane& q = correction[std::size_t(c)];
        for (std::size_t i = 0; i < n; ++i)
            q[i] = meanA[i] * guide[i] + meanB[i];
    }

    const float amount = float(settings.amount) * 255.0f;
    parallelFor(h, [&](int y) {
        const std::uint8_t* rp = rowOf(render, renderStride, y);
        const std::uint8_t* ep = rowOf(enhanced, enhancedStride, y);
        std::uint8_t* op = out + outStride * std::size_t(y);
        for (int x = 0; x < w; ++x) {
            const std::size_t i = index(x, y);
            for (int c = 0; c < 3; ++c) {
                const float v = float(ep[4 * x + c]) + amount * correction[std::size_t(c)][i];
                op[4 * x + c] = std::uint8_t(std::clamp(std::lround(v), 0l, 255l));
            }
            op[4 * x + 3] = rp[4 * x + 3];
        }
    });
}

} // namespace pose::enhance
