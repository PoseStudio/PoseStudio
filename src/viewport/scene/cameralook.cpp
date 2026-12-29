// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file cameralook.cpp
 * @brief Implements the picture's look (see cameralook.h): the white balance's gains, the lens's
 *        map from a pixel to where it is read, the grain, the bloom and halation of a finished
 *        picture, the image enhancement, the grade, and the processor's applier.
 *
 * THE SHADER'S TWIN. shaders/composite.frag does the same to the viewport's picture; the two are
 * kept alike constant for constant (the ghosts' table, the taps' offsets, the thresholds), with
 * ONE difference by design: the softness's blurred copy is a true Gaussian here (two passes over
 * the whole picture, which a final render can afford) and a ring of taps there.
 */

#include "cameralook.h"

#include "bloompasses.h"
#include "colorcurves.h"
#include "colorlut.h"
#include "parallelfor.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <new>
#include <vector>

namespace pose {

namespace {

/// The chromaticity of a black body at @p kelvin (Kim et al.'s cubic fit of the Planckian locus,
/// 1667 K .. 25000 K), as linear sRGB at a luminance of 1.
glm::vec3 blackBodyRgb(float kelvin) {
    const double t = std::clamp(static_cast<double>(kelvin), 1667.0, 25000.0);
    const double t2 = t * t;
    const double t3 = t2 * t;
    double       x = 0.0;
    if (t <= 4000.0) {
        x = -0.2661239e9 / t3 - 0.2343589e6 / t2 + 0.8776956e3 / t + 0.179910;
    } else {
        x = -3.0258469e9 / t3 + 2.1070379e6 / t2 + 0.2226347e3 / t + 0.240390;
    }
    const double x2 = x * x;
    const double x3 = x2 * x;
    double       y = 0.0;
    if (t <= 2222.0) {
        y = -1.1063814 * x3 - 1.34811020 * x2 + 2.18555832 * x - 0.20219683;
    } else if (t <= 4000.0) {
        y = -0.9549476 * x3 - 1.37418593 * x2 + 2.09137015 * x - 0.16748867;
    } else {
        y = 3.0817580 * x3 - 5.87338670 * x2 + 3.75112997 * x - 0.37001483;
    }
    // xyY (Y = 1) to XYZ to linear sRGB (D65 primaries).
    const double bigX = x / y;
    const double bigZ = (1.0 - x - y) / y;
    const double r = 3.2404542 * bigX - 1.5371385 - 0.4985314 * bigZ;
    const double g = -0.9692660 * bigX + 1.8760108 + 0.0415560 * bigZ;
    const double b = 0.0556434 * bigX - 0.2040259 + 1.0572252 * bigZ;
    // (A very warm light has no blue inside sRGB at all: held to a little, so its gain is finite.)
    return glm::vec3(static_cast<float>(std::max(r, 0.02)), static_cast<float>(std::max(g, 0.02)),
                     static_cast<float>(std::max(b, 0.02)));
}

float smooth(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / std::max(edge1 - edge0, 1.0e-6f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// The picture's half sides in lens units (the larger one is 1).
glm::vec2 halfSides(float width, float height) {
    const float larger = std::max(std::max(width, height), 1.0f);
    return glm::vec2(width / larger, height / larger);
}

/// Where the point @p p (lens units) is read from; false outside what a fisheye draws.
bool sourcePoint(const CameraLook& look, const glm::vec2& half, glm::vec2 p, glm::vec2& q) {
    const float diagonal2 = glm::dot(half, half);
    if (look.distortion != 0.0f) {
        const float shorter = std::min(half.x, half.y);
        const float kept = look.distortion > 0.0f ? 1.0f : shorter * shorter / diagonal2;
        p *= (1.0f + look.distortion * glm::dot(p, p) / diagonal2) / (1.0f + look.distortion * kept);
    }
    q = p;
    if (look.fisheyeShare > 0.0f) {
        const float r = glm::length(p);
        const float s = r * look.fisheyeShare;
        if (s >= kFisheyeShareMost) {
            return false;
        }
        const float theta = 2.0f * std::asin(s);
        const float sourceTan = std::max(look.fisheyeSourceTan, 1.0e-4f);
        // THE IMAGE CIRCLE (composite.frag's lensSource has the same lines): where the source is
        // too narrow for the lens the picture ends in a circle — at the widest angle the source
        // holds every way round, or where the lens stops outrunning it, whichever is further out.
        const float reach = std::tan(theta) / sourceTan;
        if (reach > std::max(r, std::min(half.x, half.y))) {
            return false;
        }
        const float scale = r > 1.0e-5f ? reach / r : 2.0f * look.fisheyeShare / sourceTan;
        q = p * scale;
        if (std::abs(q.x) > half.x || std::abs(q.y) > half.y) {
            return false;
        }
    }
    return true;
}

/// One pixel of a float RGBA picture, clamped to its edges.
inline const float* texel(const float* rgba, int width, int height, int x, int y) {
    x = std::clamp(x, 0, width - 1);
    y = std::clamp(y, 0, height - 1);
    return rgba + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4u;
}

/// The picture at @p uv, between its pixels (a sampler's linear filter, clamped to the edge).
glm::vec4 sampleAt(const float* rgba, int width, int height, const glm::vec2& uv) {
    const float fx = uv.x * static_cast<float>(width) - 0.5f;
    const float fy = uv.y * static_cast<float>(height) - 0.5f;
    const float x0 = std::floor(fx);
    const float y0 = std::floor(fy);
    const float tx = fx - x0;
    const float ty = fy - y0;
    const int   ix = static_cast<int>(x0);
    const int   iy = static_cast<int>(y0);
    const float* a = texel(rgba, width, height, ix, iy);
    const float* b = texel(rgba, width, height, ix + 1, iy);
    const float* c = texel(rgba, width, height, ix, iy + 1);
    const float* d = texel(rgba, width, height, ix + 1, iy + 1);
    glm::vec4    out;
    for (int k = 0; k < 4; ++k) {
        out[k] = (a[k] * (1.0f - tx) + b[k] * tx) * (1.0f - ty) + (c[k] * (1.0f - tx) + d[k] * tx) * ty;
    }
    return out;
}

/// A light's share of the flare: nothing under kFlareFrom, all of it from kFlareFull.
glm::vec3 flaring(const glm::vec4& light) {
    const glm::vec3 c = glm::clamp(glm::vec3(light), glm::vec3(0.0f), glm::vec3(8.0f));
    const float     luminance = 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
    return c * smooth(kFlareFrom, kFlareFull, luminance);
}

/// The flare's ghosts: each a copy of the picture scaled about its middle (a negative scale is
/// mirrored through it), in a tint, at a weight. composite.frag's kGhost* are these.
constexpr int   kGhosts = 4;
constexpr float kGhostScale[kGhosts] = {-0.35f, -0.7f, -1.3f, 0.5f};
constexpr float kGhostWeight[kGhosts] = {0.5f, 0.35f, 0.25f, 0.3f};
const glm::vec3 kGhostTint[kGhosts] = {glm::vec3(1.0f, 0.6f, 0.4f), glm::vec3(0.5f, 0.8f, 1.0f), glm::vec3(0.7f, 1.0f, 0.6f),
                                       glm::vec3(0.9f, 0.7f, 1.0f)};
constexpr float kGhostSpread = 0.006f; ///< lens units: each ghost is five taps this far apart
constexpr float kHaloRadius = 0.45f;   ///< lens units
constexpr float kHaloWeight = 0.3f;
const glm::vec3 kHaloTint(0.8f, 0.9f, 1.0f);

/// The flare's light at the source place @p uv (the file comment's step 5).
glm::vec3 flareAt(const float* rgba, int width, int height, const glm::vec2& half, const glm::vec2& uv) {
    const glm::vec2 spread = kGhostSpread / (2.0f * half);
    const auto      five = [&](const glm::vec2& at) {
        if (at.x < 0.0f || at.x > 1.0f || at.y < 0.0f || at.y > 1.0f) {
            return glm::vec3(0.0f);
        }
        glm::vec3 sum = flaring(sampleAt(rgba, width, height, at));
        sum += flaring(sampleAt(rgba, width, height, at + glm::vec2(spread.x, 0.0f)));
        sum += flaring(sampleAt(rgba, width, height, at - glm::vec2(spread.x, 0.0f)));
        sum += flaring(sampleAt(rgba, width, height, at + glm::vec2(0.0f, spread.y)));
        sum += flaring(sampleAt(rgba, width, height, at - glm::vec2(0.0f, spread.y)));
        return sum * 0.2f;
    };
    const glm::vec2 c = uv - glm::vec2(0.5f);
    glm::vec3       flare(0.0f);
    for (int i = 0; i < kGhosts; ++i) {
        flare += five(glm::vec2(0.5f) + c * kGhostScale[i]) * kGhostTint[i] * kGhostWeight[i];
    }
    const glm::vec2 p = c * 2.0f * half; // lens units
    const float     r = glm::length(p);
    if (r > 1.0e-4f) {
        flare += five(uv - (p / r) * kHaloRadius / (2.0f * half)) * kHaloTint * kHaloWeight;
    }
    return flare;
}

/// A Gaussian blur of @p rgba (sigma in pixels, cut at two sigma), edges clamped: the softness's
/// blurred copy.
std::vector<float> blurred(const float* rgba, int width, int height, float sigma) {
    const int          reach = std::max(1, static_cast<int>(std::ceil(2.0f * sigma)));
    std::vector<float> kernel(static_cast<std::size_t>(reach) + 1u);
    float              sum = 0.0f;
    for (int i = 0; i <= reach; ++i) {
        kernel[static_cast<std::size_t>(i)] = std::exp(-0.5f * static_cast<float>(i * i) / (sigma * sigma));
        sum += (i == 0 ? 1.0f : 2.0f) * kernel[static_cast<std::size_t>(i)];
    }
    for (float& k : kernel) {
        k /= sum;
    }
    const std::size_t  count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    std::vector<float> across(count);
    std::vector<float> out(count);
    parallelFor(height, [&](int y) {
        for (int x = 0; x < width; ++x) {
            float acc[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            for (int i = -reach; i <= reach; ++i) {
                const float* t = texel(rgba, width, height, x + i, y);
                const float  k = kernel[static_cast<std::size_t>(std::abs(i))];
                acc[0] += t[0] * k;
                acc[1] += t[1] * k;
                acc[2] += t[2] * k;
                acc[3] += t[3] * k;
            }
            float* o = across.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4u;
            std::copy(acc, acc + 4, o);
        }
    });
    parallelFor(height, [&](int y) {
        for (int x = 0; x < width; ++x) {
            float acc[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            for (int i = -reach; i <= reach; ++i) {
                const float* t = texel(across.data(), width, height, x, y + i);
                const float  k = kernel[static_cast<std::size_t>(std::abs(i))];
                acc[0] += t[0] * k;
                acc[1] += t[1] * k;
                acc[2] += t[2] * k;
                acc[3] += t[3] * k;
            }
            float* o = out.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4u;
            std::copy(acc, acc + 4, o);
        }
    });
    return out;
}

/// One grain: a noise in -1..1 fixed on the cell (@p x, @p y) — the two halves of one integer
/// hash, summed (a triangular spread: most grains are slight). Integers only, so the shader's
/// copy gives the same grain for the same cell.
float grainOfCell(std::uint32_t x, std::uint32_t y) {
    std::uint32_t h = (x * 0x9E3779B1u) ^ (y * 0x85EBCA77u + 0xC2B2AE3Du);
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return (static_cast<float>(h & 0xFFFFu) + static_cast<float>(h >> 16)) / 65535.0f - 1.0f;
}

/// The grain's noise shaped by the look's roughness: the sign kept, the size raised to the
/// grain's power (1 = as it is).
inline float grainShaped(const CameraLook& look, float n) {
    return look.grainPower == 1.0f ? n : std::copysign(std::pow(std::abs(n), look.grainPower), n);
}

/// The grain's factor on a pixel's light under @p look (1 with none), for the pixel (@p x,
/// @p y) of a picture whose grains are @p cell pixels across: one for the three channels, or —
/// colored grain — one each (the green's and the blue's the grain some cells away).
glm::vec3 grainFactor(const CameraLook& look, int x, int y, float cell) {
    if (look.grain <= 0.0f) {
        return glm::vec3(1.0f);
    }
    const float px = static_cast<float>(x) + 0.5f;
    const float py = static_cast<float>(y) + 0.5f;
    const float amount = kGrainMost * look.grain;
    const float n = grainShaped(look, grainAt(px, py, cell));
    if (!look.grainColored) {
        return glm::vec3(std::max(1.0f + amount * n, 0.0f));
    }
    const float g = grainShaped(look, grainAt(px + kGrainGreenX * cell, py + kGrainGreenY * cell, cell));
    const float b = grainShaped(look, grainAt(px + kGrainBlueX * cell, py + kGrainBlueY * cell, cell));
    return glm::max(glm::vec3(1.0f) + amount * glm::vec3(n, g, b), glm::vec3(0.0f));
}

/// The bloom's blur kernel (bloomblur.frag's): the middle tap and four either side, a tap and a
/// half apart at a pass scale of 1.
constexpr float kBloomWeights[5] = {0.227027f, 0.194594f, 0.121621f, 0.054054f, 0.016216f};
constexpr float kBloomTapSpacing = 1.5f;

/// One pixel of a three-float picture, clamped to its edges.
inline const float* texel3(const float* rgb, int width, int height, int x, int y) {
    x = std::clamp(x, 0, width - 1);
    y = std::clamp(y, 0, height - 1);
    return rgb + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 3u;
}

/// A three-float picture between its pixels at the pixel place (@p fx, @p fy) (a pixel's centre
/// is its index plus a half): a sampler's linear filter, clamped to the edge.
glm::vec3 sample3(const float* rgb, int width, int height, float fx, float fy) {
    fx -= 0.5f;
    fy -= 0.5f;
    const float x0 = std::floor(fx);
    const float y0 = std::floor(fy);
    const float tx = fx - x0;
    const float ty = fy - y0;
    const int   ix = static_cast<int>(x0);
    const int   iy = static_cast<int>(y0);
    const float* a = texel3(rgb, width, height, ix, iy);
    const float* b = texel3(rgb, width, height, ix + 1, iy);
    const float* c = texel3(rgb, width, height, ix, iy + 1);
    const float* d = texel3(rgb, width, height, ix + 1, iy + 1);
    glm::vec3    out;
    for (int k = 0; k < 3; ++k) {
        out[k] = (a[k] * (1.0f - tx) + b[k] * tx) * (1.0f - ty) + (c[k] * (1.0f - tx) + d[k] * tx) * ty;
    }
    return out;
}

/// One pass of the bloom's blur over @p from into @p into, the taps @p stepX, @p stepY pixels
/// apart (one of the two is zero): bloomblur.frag.
void bloomBlurPass(const std::vector<float>& from, std::vector<float>& into, int width, int height, float stepX, float stepY) {
    const float* src = from.data();
    parallelFor(height, [&](int y) {
        float* row = into.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 3u;
        for (int x = 0; x < width; ++x) {
            const float cx = static_cast<float>(x) + 0.5f;
            const float cy = static_cast<float>(y) + 0.5f;
            glm::vec3   sum = sample3(src, width, height, cx, cy) * kBloomWeights[0];
            for (int i = 1; i < 5; ++i) {
                const float reach = static_cast<float>(i) * kBloomTapSpacing;
                sum += sample3(src, width, height, cx + stepX * reach, cy + stepY * reach) * kBloomWeights[i];
                sum += sample3(src, width, height, cx - stepX * reach, cy - stepY * reach) * kBloomWeights[i];
            }
            row[3 * x + 0] = sum.r;
            row[3 * x + 1] = sum.g;
            row[3 * x + 2] = sum.b;
        }
    });
}

/// The same pass over a four-float picture (the image enhancement's blurred copies carry the
/// picture's coverage with its light).
void blurPass4(const std::vector<float>& from, std::vector<float>& into, int width, int height, float stepX, float stepY) {
    const float* src = from.data();
    parallelFor(height, [&](int y) {
        float* row = into.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4u;
        for (int x = 0; x < width; ++x) {
            const glm::vec2 centre((static_cast<float>(x) + 0.5f) / static_cast<float>(width),
                                   (static_cast<float>(y) + 0.5f) / static_cast<float>(height));
            const glm::vec2 step(stepX / static_cast<float>(width), stepY / static_cast<float>(height));
            glm::vec4       sum = sampleAt(src, width, height, centre) * kBloomWeights[0];
            for (int i = 1; i < 5; ++i) {
                const float reach = static_cast<float>(i) * kBloomTapSpacing;
                sum += sampleAt(src, width, height, centre + step * reach) * kBloomWeights[i];
                sum += sampleAt(src, width, height, centre - step * reach) * kBloomWeights[i];
            }
            row[4 * x + 0] = sum.r;
            row[4 * x + 1] = sum.g;
            row[4 * x + 2] = sum.b;
            row[4 * x + 3] = sum.a;
        }
    });
}

/// THE PICTURE'S TWO BLURRED COPIES the image enhancement reads (step 6): at the bloom's own
/// size (half the picture's, the height rule of util/bloompasses.h), four floats a pixel — the
/// light (never negative) and the coverage. The SMALL one is one pass of the bloom's blur, the
/// LARGE one that blurred on by the rest of a bloom of kDetailLargeRadius: what the viewport's
/// detail passes make (rendering/postprocess.h: recordDetail).
struct DetailPictures {
    std::vector<float> small;
    std::vector<float> large;
    int                width = 0;
    int                height = 0;
    bool               empty() const { return small.empty() || large.empty(); }
};

DetailPictures makeDetailPictures(const float* rgba, int width, int height) {
    DetailPictures detail;
    const float    shrink = 2.0f * bloomHeightScale(static_cast<float>(height));
    detail.width = std::max(static_cast<int>(static_cast<float>(width) / shrink), 1);
    detail.height = std::max(static_cast<int>(static_cast<float>(height) / shrink), 1);
    const std::size_t  count = static_cast<std::size_t>(detail.width) * static_cast<std::size_t>(detail.height) * 4u;
    std::vector<float> across;
    try {
        detail.small.assign(count, 0.0f);
        detail.large.resize(count);
        across.resize(count);
    } catch (const std::bad_alloc&) {
        return DetailPictures(); // (no room: the picture goes without clarity, texture and dehaze)
    }
    const float spanX = static_cast<float>(width) / static_cast<float>(detail.width);
    const float spanY = static_cast<float>(height) / static_cast<float>(detail.height);
    parallelFor(detail.height, [&](int y) {
        const int y0 = std::clamp(static_cast<int>(std::floor(static_cast<float>(y) * spanY)), 0, height - 1);
        const int y1 = std::clamp(static_cast<int>(std::ceil(static_cast<float>(y + 1) * spanY)), y0 + 1, height);
        float*    row = detail.small.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(detail.width) * 4u;
        for (int x = 0; x < detail.width; ++x) {
            const int x0 = std::clamp(static_cast<int>(std::floor(static_cast<float>(x) * spanX)), 0, width - 1);
            const int x1 = std::clamp(static_cast<int>(std::ceil(static_cast<float>(x + 1) * spanX)), x0 + 1, width);
            glm::vec4 sum(0.0f);
            for (int sy = y0; sy < y1; ++sy) {
                const float* in = rgba + (static_cast<std::size_t>(sy) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x0)) * 4u;
                for (int sx = x0; sx < x1; ++sx, in += 4) {
                    if (std::isfinite(in[0]) && std::isfinite(in[1]) && std::isfinite(in[2]) && std::isfinite(in[3])) {
                        sum += glm::vec4(glm::max(glm::vec3(in[0], in[1], in[2]), glm::vec3(0.0f)), in[3]);
                    }
                }
            }
            sum /= static_cast<float>((x1 - x0) * (y1 - y0));
            row[4 * x + 0] = sum.r;
            row[4 * x + 1] = sum.g;
            row[4 * x + 2] = sum.b;
            row[4 * x + 3] = sum.a;
        }
    });
    float     scales[kBloomMostPasses];
    const int passes = bloomPassScales(kDetailLargeRadius, scales);
    blurPass4(detail.small, across, detail.width, detail.height, scales[0], 0.0f);
    blurPass4(across, detail.small, detail.width, detail.height, 0.0f, scales[0]);
    detail.large = detail.small;
    for (int i = 1; i < passes; ++i) {
        blurPass4(detail.large, across, detail.width, detail.height, scales[i], 0.0f);
        blurPass4(across, detail.large, detail.width, detail.height, 0.0f, scales[i]);
    }
    return detail;
}

inline float luminanceOf(const glm::vec3& c) {
    return std::max(0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b, 0.0f);
}

/// A light's luminance over its coverage (a transparent picture's color is premultiplied: the
/// ratios of step 6 compare what is THERE, not how much of the pixel it covers).
inline float luminanceOver(const glm::vec4& light) {
    return light.a > 1.0e-4f ? luminanceOf(glm::vec3(light)) / light.a : 0.0f;
}

/// How much brighter `over` is than `under`, EDGE-AWARE (cameralook.h: a large difference
/// counts for little). composite.frag's detailRatio is the same arithmetic.
inline float detailRatio(float over, float under, float soft) {
    const float d = std::log((over + kDetailFloor) / (under + kDetailFloor));
    return std::exp(d / (1.0f + (d / soft) * (d / soft)));
}

/// The sharpening ring: eight taps a radius out (composite.frag's kRing).
const glm::vec2 kSharpenRing[8] = {glm::vec2(1.0f, 0.0f),
                                   glm::vec2(-1.0f, 0.0f),
                                   glm::vec2(0.0f, 1.0f),
                                   glm::vec2(0.0f, -1.0f),
                                   glm::vec2(0.70710678f, 0.70710678f),
                                   glm::vec2(-0.70710678f, 0.70710678f),
                                   glm::vec2(0.70710678f, -0.70710678f),
                                   glm::vec2(-0.70710678f, -0.70710678f)};

/// The display value a linear light is shown as, and back (step 9's two crossings).
inline float shownOf(float linear, bool tonemapped) {
    return colorcurves::linearToSrgb(tonemapped ? colorcurves::tonemapAces(std::max(linear, 0.0f)) : colorcurves::clamp01(linear));
}
inline float lightOfShown(float shown, bool tonemapped) {
    const float linear = colorcurves::srgbToLinear(colorcurves::clamp01(shown));
    return tonemapped ? colorcurves::tonemapAcesInverse(linear) : linear;
}

} // namespace

float grainCell(float grainSize, float height) {
    return std::max(grainSize * height / kBloomReferenceHeight, 1.0f);
}

float grainAt(float px, float py, float cell) {
    if (cell <= 1.0f) {
        return grainOfCell(static_cast<std::uint32_t>(std::max(std::floor(px), 0.0f)),
                           static_cast<std::uint32_t>(std::max(std::floor(py), 0.0f)));
    }
    // A larger grain: the four nearest cells' grains, blended smoothly. (The cells are counted
    // from one cell outside the picture, so the first is never a negative number.)
    const float gx = std::max(px / cell + 0.5f, 0.0f);
    const float gy = std::max(py / cell + 0.5f, 0.0f);
    const float x0 = std::floor(gx);
    const float y0 = std::floor(gy);
    float       tx = gx - x0;
    float       ty = gy - y0;
    tx = tx * tx * (3.0f - 2.0f * tx);
    ty = ty * ty * (3.0f - 2.0f * ty);
    const std::uint32_t ix = static_cast<std::uint32_t>(x0);
    const std::uint32_t iy = static_cast<std::uint32_t>(y0);
    const float         top = grainOfCell(ix, iy) * (1.0f - tx) + grainOfCell(ix + 1u, iy) * tx;
    const float         bottom = grainOfCell(ix, iy + 1u) * (1.0f - tx) + grainOfCell(ix + 1u, iy + 1u) * tx;
    return top * (1.0f - ty) + bottom * ty;
}

glm::vec3 PictureBloom::at(const glm::vec2& uv) const {
    if (rgb.empty() || width <= 0 || height <= 0) {
        return glm::vec3(0.0f);
    }
    return sample3(rgb.data(), width, height, uv.x * static_cast<float>(width), uv.y * static_cast<float>(height));
}

BloomSource makeBloomSource(const float* rgba, int width, int height) {
    BloomSource source;
    if (rgba == nullptr || width <= 0 || height <= 0) {
        return source;
    }
    // THE BLOOM'S OWN PICTURE: half the picture's size, as the viewport's bloom targets are — and
    // for a picture taller than 1080 pixels, half the size of that picture brought to 1080 (the
    // height rule of util/bloompasses.h: the bloom is as wide in a large render as in the
    // viewport, and costs the same). Each of its pixels is the mean of the picture's pixels it
    // covers.
    const float shrink = 2.0f * bloomHeightScale(static_cast<float>(height));
    source.width = std::max(static_cast<int>(static_cast<float>(width) / shrink), 1);
    source.height = std::max(static_cast<int>(static_cast<float>(height) / shrink), 1);
    try {
        source.rgb.assign(static_cast<std::size_t>(source.width) * static_cast<std::size_t>(source.height) * 3u, 0.0f);
    } catch (const std::bad_alloc&) {
        return BloomSource(); // (no room: the picture goes without a bloom)
    }
    const float spanX = static_cast<float>(width) / static_cast<float>(source.width);
    const float spanY = static_cast<float>(height) / static_cast<float>(source.height);
    parallelFor(source.height, [&](int y) {
        const int y0 = std::clamp(static_cast<int>(std::floor(static_cast<float>(y) * spanY)), 0, height - 1);
        const int y1 = std::clamp(static_cast<int>(std::ceil(static_cast<float>(y + 1) * spanY)), y0 + 1, height);
        float*    row = source.rgb.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(source.width) * 3u;
        for (int x = 0; x < source.width; ++x) {
            const int x0 = std::clamp(static_cast<int>(std::floor(static_cast<float>(x) * spanX)), 0, width - 1);
            const int x1 = std::clamp(static_cast<int>(std::ceil(static_cast<float>(x + 1) * spanX)), x0 + 1, width);
            glm::vec3 sum(0.0f);
            for (int sy = y0; sy < y1; ++sy) {
                const float* in = rgba + (static_cast<std::size_t>(sy) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x0)) * 4u;
                for (int sx = x0; sx < x1; ++sx, in += 4) {
                    // (A pixel that is no number — a render's first passes can hold one — is no light.)
                    if (std::isfinite(in[0]) && std::isfinite(in[1]) && std::isfinite(in[2])) {
                        sum += glm::max(glm::vec3(in[0], in[1], in[2]), glm::vec3(0.0f));
                    }
                }
            }
            sum /= static_cast<float>((x1 - x0) * (y1 - y0));
            row[3 * x + 0] = sum.r;
            row[3 * x + 1] = sum.g;
            row[3 * x + 2] = sum.b;
        }
    });
    return source;
}

PictureBloom bloomOfSource(const BloomSource& source, const CameraLook& look) {
    PictureBloom bloom;
    if (source.empty() || !look.glows()) {
        return bloom;
    }
    const std::size_t  count = source.rgb.size();
    std::vector<float> across;
    try {
        bloom.rgb.assign(count, 0.0f);
        across.resize(count);
    } catch (const std::bad_alloc&) {
        return PictureBloom();
    }
    bloom.width = source.width;
    bloom.height = source.height;
    // 1. THE BRIGHT LIGHT (bloombright.frag), kept by a soft knee — nothing under the threshold,
    // all of it a knee's width of luminance above.
    const float threshold = look.bloomThreshold;
    const float knee = std::max(look.bloomKnee, 0.01f);
    parallelFor(bloom.height, [&](int y) {
        const float* in = source.rgb.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(bloom.width) * 3u;
        float*       row = bloom.rgb.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(bloom.width) * 3u;
        for (int x = 0; x < bloom.width; ++x) {
            const float luminance = 0.2126f * in[3 * x] + 0.7152f * in[3 * x + 1] + 0.0722f * in[3 * x + 2];
            const float kept = smooth(threshold, threshold + knee, luminance);
            row[3 * x + 0] = in[3 * x + 0] * kept;
            row[3 * x + 1] = in[3 * x + 1] * kept;
            row[3 * x + 2] = in[3 * x + 2] * kept;
        }
    });
    // 2. THE BLUR: across, then down, once a pass (util/bloompasses.h).
    const auto blurBy = [&](std::vector<float>& picture, float radius) {
        float     scales[kBloomMostPasses];
        const int passes = bloomPassScales(radius, scales);
        for (int i = 0; i < passes; ++i) {
            bloomBlurPass(picture, across, bloom.width, bloom.height, scales[i], 0.0f);
            bloomBlurPass(across, picture, bloom.width, bloom.height, 0.0f, scales[i]);
        }
    };
    if (!look.halates() && look.bloomTint == glm::vec3(1.0f)) {
        // The bloom alone, in the light's own color: the blurred light, added by its strength.
        blurBy(bloom.rgb, look.bloomRadius);
        bloom.strength = look.bloom;
        return bloom;
    }
    // 3. THE BLOOM IN ITS TINT AND THE HALATION IN ITS OWN, each blurred to its own radius off
    // the same bright light, summed into one picture (added as it is: strength 1).
    std::vector<float> bright;
    std::vector<float> glow;
    try {
        bright = bloom.rgb;
        glow.assign(count, 0.0f);
    } catch (const std::bad_alloc&) {
        return PictureBloom();
    }
    const auto addInto = [&](const std::vector<float>& picture, const glm::vec3& gain) {
        parallelFor(bloom.height, [&](int y) {
            const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(bloom.width) * 3u;
            for (int x = 0; x < bloom.width; ++x) {
                const std::size_t i = at + static_cast<std::size_t>(x) * 3u;
                glow[i + 0] += picture[i + 0] * gain.r;
                glow[i + 1] += picture[i + 1] * gain.g;
                glow[i + 2] += picture[i + 2] * gain.b;
            }
        });
    };
    if (look.blooms()) {
        blurBy(bloom.rgb, look.bloomRadius);
        addInto(bloom.rgb, look.bloomTint * look.bloom);
    }
    if (look.halates()) {
        blurBy(bright, look.halationRadius);
        addInto(bright, look.halationTint * look.halation);
    }
    bloom.rgb = std::move(glow);
    bloom.strength = 1.0f;
    return bloom;
}

PictureBloom makePictureBloom(const float* rgba, int width, int height, const CameraLook& look) {
    return look.glows() ? bloomOfSource(makeBloomSource(rgba, width, height), look) : PictureBloom();
}

glm::vec3 whiteBalanceGains(float kelvin, float tint) {
    if (kelvin == kCameraDaylightK && tint == 0.0f) {
        return glm::vec3(1.0f); // exactly: a camera as it is made changes no colour
    }
    // What is white under the light the camera is set to, against what is white in the scene's
    // own: the gains take the first to the second.
    glm::vec3 gains = blackBodyRgb(kCameraDaylightK) / blackBodyRgb(kelvin);
    // TINT: magenta is less green (and the other way), a third of a stop at the dial's end.
    const float t = std::clamp(tint, -1.0f, 1.0f);
    gains.g *= std::pow(2.0f, -0.35f * t);
    const float luminance = 0.2126f * gains.r + 0.7152f * gains.g + 0.0722f * gains.b;
    gains /= std::max(luminance, 1.0e-4f);
    return glm::clamp(gains, glm::vec3(0.05f), glm::vec3(8.0f));
}

float fisheyeSourceTan(const SceneCamera& camera) {
    if (camera.projection != CameraProjection::Fisheye) {
        return 0.0f;
    }
    // The widest direction a square picture's corner asks for (its radius is sqrt 2 lens units).
    const float share = 0.25f * camera.sensorWidthMm / std::max(camera.focalLengthMm, 0.1f);
    const float atCorner = std::min(1.41421356f * share, kFisheyeShareMost);
    const float tangent = std::tan(2.0f * std::asin(atCorner)) / 1.41421356f;
    return std::clamp(tangent, 0.02f, kFisheyeSourceTanMost);
}

CameraLook cameraLookOf(const SceneCamera* camera, const PostSettings& given) {
    const PostSettings post = clampedPostSettings(given);
    CameraLook         look;
    if (camera != nullptr) {
        look.whiteBalance = whiteBalanceGains(camera->temperatureK, camera->tint);
        if (camera->projection == CameraProjection::Fisheye) {
            look.fisheyeShare = 0.25f * camera->sensorWidthMm / std::max(camera->focalLengthMm, 0.1f);
            look.fisheyeSourceTan = fisheyeSourceTan(*camera);
        }
    }
    look.distortion = post.distortion >= 0.0f ? kDistortionBarrel * post.distortion : kDistortionPincushion * post.distortion;
    look.chromatic = kChromaticMost * post.chromaticAberration;
    look.softness = post.lensSoftness;
    look.flare = post.lensFlare;
    look.vignette = post.vignetteStrength;
    look.vignetteRadius = post.vignetteRadius;
    look.vignetteSoftness = post.vignetteSoftness;
    look.grain = post.filmGrain;
    look.grainSize = post.grainSize;
    look.grainPower = std::exp2(1.0f - 2.0f * post.grainRoughness); // (0.5: exactly 1, the noise as it is)
    look.grainColored = post.coloredGrain;
    look.bloom = post.bloomStrength;
    look.bloomRadius = post.bloomRadius;
    look.bloomThreshold = post.bloomThreshold;
    look.bloomKnee = std::max(2.0f * post.bloomSoftness, 0.01f); // (0.5: one unit of luminance, as it always was)
    look.bloomTint = post.bloomTint;
    look.halation = post.halationStrength;
    look.halationRadius = post.halationRadius;
    look.halationTint = post.halationTint;
    look.exposure = std::exp2(post.exposure);
    look.brightness = post.brightness;
    look.contrast = post.contrast;
    look.highlights = post.highlights;
    look.shadows = post.shadows;
    look.whites = post.whites;
    look.blacks = post.blacks;
    look.saturation = post.saturation;
    look.vibrance = post.vibrance;
    look.hue = post.hue;
    look.shadowTint = tintOffset(post.shadowTint);
    look.midtoneTint = tintOffset(post.midtoneTint);
    look.highlightTint = tintOffset(post.highlightTint);
    if (!post.lutPath.empty()) {
        look.lut = colorLutFor(post.lutPath);
        look.lutStrength = look.lut != nullptr ? post.lutStrength : 0.0f;
    }
    look.sharpness = post.sharpness;
    look.sharpenRadius = post.sharpenRadius;
    look.clarity = post.clarity;
    look.texture = post.texture;
    look.dehaze = post.dehaze;
    return look;
}

glm::vec3 tintOffset(const glm::vec3& linearTint) {
    if (linearTint.r == linearTint.g && linearTint.g == linearTint.b) {
        return glm::vec3(0.0f); // white and every grey: no tint, exactly
    }
    const glm::vec3 shown(colorcurves::linearToSrgb(linearTint.r), colorcurves::linearToSrgb(linearTint.g),
                          colorcurves::linearToSrgb(linearTint.b));
    return (shown - glm::vec3(colorcurves::luminance709(shown.r, shown.g, shown.b))) * kGradeTintMost;
}

GradeTerms gradeTermsOf(const CameraLook& look) {
    GradeTerms terms;
    terms.gamma = std::exp2(-look.brightness);
    terms.power = std::exp2(look.contrast);
    terms.highlights = look.highlights * kGradeToneShift;
    terms.shadows = look.shadows * kGradeToneShift;
    terms.whites = look.whites * kGradeRangeShift;
    terms.blacks = look.blacks * kGradeRangeShift;
    terms.saturation = look.saturation;
    terms.vibrance = look.vibrance;
    terms.turnsHue = look.hue != 0.0f;
    if (terms.turnsHue) {
        // A turn about the grey axis that keeps a color's brightness (the hue-rotate matrix of
        // the web's filter effects): every row sums to one, so a grey stays the grey it is.
        const float a = look.hue * 3.14159265358979f / 180.0f;
        const float c = std::cos(a);
        const float s = std::sin(a);
        const float lr = 0.213f;
        const float lg = 0.715f;
        const float lb = 0.072f;
        terms.hue[0] = glm::vec3(lr + c * (1.0f - lr) - s * lr, lg - c * lg - s * lg, lb - c * lb + s * (1.0f - lb));
        terms.hue[1] = glm::vec3(lr - c * lr + s * 0.143f, lg + c * (1.0f - lg) + s * 0.140f, lb - c * lb - s * 0.283f);
        terms.hue[2] = glm::vec3(lr - c * lr - s * (1.0f - lr), lg - c * lg + s * lg, lb + c * (1.0f - lb) + s * lb);
    }
    terms.shadowTint = look.shadowTint;
    terms.midtoneTint = look.midtoneTint;
    terms.highlightTint = look.highlightTint;
    return terms;
}

glm::vec3 gradeDisplay(const GradeTerms& t, glm::vec3 e) {
    // (composite.frag's gradeOf is this function, line for line.)
    const glm::vec3 zero(0.0f);
    const glm::vec3 one(1.0f);
    e = glm::clamp(e, zero, one);
    if (t.gamma != 1.0f) {
        e = glm::pow(e, glm::vec3(t.gamma));
    }
    if (t.power != 1.0f) {
        for (int k = 0; k < 3; ++k) {
            e[k] = e[k] < 0.5f ? 0.5f * std::pow(2.0f * e[k], t.power) : 1.0f - 0.5f * std::pow(2.0f * (1.0f - e[k]), t.power);
        }
    }
    if (t.highlights != 0.0f || t.shadows != 0.0f || t.whites != 0.0f || t.blacks != 0.0f) {
        const float y = colorcurves::luminance709(e.r, e.g, e.b);
        const float d = 1.0f - y;
        const float shift = t.shadows * kGradeBumpPeak * y * d * d * d + t.highlights * kGradeBumpPeak * y * y * y * d +
                            t.whites * y * y * y + t.blacks * d * d * d;
        e = glm::clamp(e + glm::vec3(shift), zero, one);
    }
    if (t.saturation != 1.0f || t.vibrance != 0.0f) {
        const float y = colorcurves::luminance709(e.r, e.g, e.b);
        const float spread = std::max(e.r, std::max(e.g, e.b)) - std::min(e.r, std::min(e.g, e.b));
        e = glm::clamp(glm::vec3(y) + (e - glm::vec3(y)) * (t.saturation * (1.0f + t.vibrance * (1.0f - spread))), zero, one);
    }
    if (t.turnsHue) {
        e = glm::clamp(glm::vec3(glm::dot(t.hue[0], e), glm::dot(t.hue[1], e), glm::dot(t.hue[2], e)), zero, one);
    }
    if (t.shadowTint != zero || t.midtoneTint != zero || t.highlightTint != zero) {
        const float y = colorcurves::luminance709(e.r, e.g, e.b);
        const float d = 1.0f - y;
        e = glm::clamp(e + t.shadowTint * (d * d) + t.midtoneTint * (4.0f * y * d) + t.highlightTint * (y * y), zero, one);
    }
    return e;
}

glm::vec3 gradedDisplay(const CameraLook& look, const glm::vec3& given) {
    glm::vec3 e = gradeDisplay(gradeTermsOf(look), given);
    if (look.lut != nullptr && look.lutStrength > 0.0f) {
        e = glm::mix(e, look.lut->at(e), look.lutStrength);
    }
    return e;
}

CameraLook lookWithPost(const CameraLook& look, const PostSettings& post) {
    CameraLook made = cameraLookOf(nullptr, post);
    made.whiteBalance = look.whiteBalance;
    made.fisheyeShare = look.fisheyeShare;
    made.fisheyeSourceTan = look.fisheyeSourceTan;
    return made;
}

bool lensSourceUv(const CameraLook& look, float width, float height, const glm::vec2& uv, glm::vec2& source) {
    source = uv;
    if (!look.warps()) {
        return true;
    }
    const glm::vec2 half = halfSides(width, height);
    glm::vec2       q;
    if (!sourcePoint(look, half, (uv - glm::vec2(0.5f)) * 2.0f * half, q)) {
        return false;
    }
    source = glm::vec2(0.5f) + q / (2.0f * half);
    return true;
}

bool lensOutputUv(const CameraLook& look, float width, float height, const glm::vec2& source, glm::vec2& uv) {
    uv = source;
    if (!look.warps()) {
        return true;
    }
    // Both steps are RADIAL about the picture's middle, so each is undone along the radius.
    const glm::vec2 half = halfSides(width, height);
    const glm::vec2 q = (source - glm::vec2(0.5f)) * 2.0f * half;
    float           radius = glm::length(q);
    if (radius < 1.0e-7f) {
        return true;
    }
    const glm::vec2 direction = q / radius;
    if (look.fisheyeShare > 0.0f) {
        // tan(theta) = radius x sourceTan, and the fisheye draws theta at sin(theta / 2) / share.
        const float theta = std::atan(radius * std::max(look.fisheyeSourceTan, 1.0e-4f));
        radius = std::sin(0.5f * theta) / look.fisheyeShare;
        if (radius * look.fisheyeShare >= kFisheyeShareMost) {
            return false;
        }
    }
    if (look.distortion != 0.0f) {
        // r (1 + k r^2 / D^2) = radius (1 + k kept), increasing in r for the k in use: Newton.
        const float diagonal2 = glm::dot(half, half);
        const float shorter = std::min(half.x, half.y);
        const float kept = look.distortion > 0.0f ? 1.0f : shorter * shorter / diagonal2;
        const float wanted = radius * (1.0f + look.distortion * kept);
        const float k = look.distortion / diagonal2;
        float       r = radius;
        for (int i = 0; i < 24; ++i) {
            const float slope = 1.0f + 3.0f * k * r * r;
            if (slope < 1.0e-4f) {
                break;
            }
            r -= (r * (1.0f + k * r * r) - wanted) / slope;
        }
        radius = r;
    }
    uv = glm::vec2(0.5f) + direction * radius / (2.0f * half);
    // (A point the bent picture has outside its frame, or outside a fisheye's image circle, is
    // seen nowhere: asked the forward way, the one rule.)
    // (A point ON the frame's edge comes back a rounding error either side of it: it is on it.)
    const float slack = 1.0e-4f;
    if (uv.x < -slack || uv.x > 1.0f + slack || uv.y < -slack || uv.y > 1.0f + slack) {
        return false;
    }
    uv = glm::clamp(uv, glm::vec2(0.0f), glm::vec2(1.0f));
    glm::vec2 back;
    return sourcePoint(look, half, (uv - glm::vec2(0.5f)) * 2.0f * half, back);
}

namespace {

/// Copies the grade (step 9, its LUT included) from @p from into @p to.
void copyGrade(const CameraLook& from, CameraLook& to) {
    to.brightness = from.brightness;
    to.contrast = from.contrast;
    to.highlights = from.highlights;
    to.shadows = from.shadows;
    to.whites = from.whites;
    to.blacks = from.blacks;
    to.saturation = from.saturation;
    to.vibrance = from.vibrance;
    to.hue = from.hue;
    to.shadowTint = from.shadowTint;
    to.midtoneTint = from.midtoneTint;
    to.highlightTint = from.highlightTint;
    to.lut = from.lut;
    to.lutStrength = from.lutStrength;
}

/// Copies what acts on the finished picture's own pixels — exposure, the image enhancement, the
/// grade — from @p from into @p to.
void copyFinish(const CameraLook& from, CameraLook& to) {
    copyGrade(from, to);
    to.exposure = from.exposure;
    to.sharpness = from.sharpness;
    to.sharpenRadius = from.sharpenRadius;
    to.clarity = from.clarity;
    to.texture = from.texture;
    to.dehaze = from.dehaze;
}

void copyGrain(const CameraLook& from, CameraLook& to) {
    to.grain = from.grain;
    to.grainSize = from.grainSize;
    to.grainPower = from.grainPower;
    to.grainColored = from.grainColored;
}

} // namespace

CameraLook lookBeforeMatte(const CameraLook& look) {
    CameraLook before = look;
    before.whiteBalance = glm::vec3(1.0f);
    before.flare = 0.0f;
    before.vignette = 0.0f;
    before.grain = 0.0f;
    copyFinish(CameraLook(), before);
    return before;
}

CameraLook lookAfterMatte(const CameraLook& look) {
    CameraLook after;
    after.whiteBalance = look.whiteBalance;
    after.flare = look.flare;
    after.vignette = look.vignette;
    after.vignetteRadius = look.vignetteRadius;
    after.vignetteSoftness = look.vignetteSoftness;
    copyGrain(look, after);
    copyFinish(look, after);
    return after;
}

CameraLook lookWithoutGrain(const CameraLook& look) {
    CameraLook without = look;
    if (look.grainy()) {
        // The grade comes AFTER the grain (step 9 after step 8), so it waits for the grain.
        without.grain = 0.0f;
        copyGrade(CameraLook(), without);
    }
    return without;
}

CameraLook lookGrainAlone(const CameraLook& look) {
    CameraLook alone;
    if (look.grainy()) {
        copyGrain(look, alone);
        copyGrade(look, alone);
    }
    return alone;
}

void clearLensSurround(float* rgba, int width, int height, const CameraLook& look, int samples) {
    if (rgba == nullptr || width <= 0 || height <= 0 || look.fisheyeShare <= 0.0f) {
        return;
    }
    const int       n = std::max(samples, 1);
    const float     each = 1.0f / static_cast<float>(n * n);
    const glm::vec2 half = halfSides(static_cast<float>(width), static_cast<float>(height));
    parallelFor(height, [&](int y) {
        float* row = rgba + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4u;
        for (int x = 0; x < width; ++x) {
            // The share of the pixel's samples the lens left with no picture. Each of them went
            // into the matte as solid black (the same in both of its draws), so it added its
            // share to the coverage and nothing to the color: its share comes back off.
            int surround = 0;
            for (int sy = 0; sy < n; ++sy) {
                for (int sx = 0; sx < n; ++sx) {
                    const glm::vec2 uv((static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) / static_cast<float>(n)) / static_cast<float>(width),
                                       (static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) / static_cast<float>(n)) / static_cast<float>(height));
                    glm::vec2 q;
                    if (!sourcePoint(look, half, (uv - glm::vec2(0.5f)) * 2.0f * half, q)) {
                        ++surround;
                    }
                }
            }
            if (surround == n * n) {
                row[4 * x + 0] = row[4 * x + 1] = row[4 * x + 2] = row[4 * x + 3] = 0.0f;
            } else if (surround > 0) {
                row[4 * x + 3] = std::max(row[4 * x + 3] - static_cast<float>(surround) * each, 0.0f);
            }
        }
    });
}

void applyCameraLook(float* rgba, int width, int height, const CameraLook& given, bool bendFisheye,
                     const PictureBloom* givenBloom, bool tonemapped) {
    if (rgba == nullptr || width <= 0 || height <= 0) {
        return;
    }
    CameraLook look = given;
    if (!bendFisheye) {
        look.fisheyeShare = 0.0f;
        look.fisheyeSourceTan = 0.0f;
    }
    const PictureBloom* bloom = (givenBloom != nullptr && !givenBloom->empty()) ? givenBloom : nullptr;
    if (!look.any() && bloom == nullptr) {
        return;
    }
    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    const glm::vec2   half = halfSides(static_cast<float>(width), static_cast<float>(height));
    const float       diagonal = std::sqrt(glm::dot(half, half));
    const float       cell = grainCell(look.grainSize, static_cast<float>(height));
    // What every pixel's own light is multiplied by (step 8): the exposure, the white balance,
    // the vignette, the grain.
    const auto lightOf = [&](int x, int y, const glm::vec2& p) {
        glm::vec3 shade = grainFactor(look, x, y, cell);
        if (look.vignette > 0.0f) {
            const float v = glm::length(p) / diagonal;
            shade *= 1.0f - look.vignette * smooth(look.vignetteRadius * (1.0f - look.vignetteSoftness),
                                                   look.vignetteRadius * (1.0f + look.vignetteSoftness), v);
        }
        if (look.exposure != 1.0f) {
            shade *= look.exposure;
        }
        return look.whiteBalance * shade;
    };
    // The bloom's light at a place of the picture, and what of it counts as coverage.
    const auto bloomInto = [&](const glm::vec2& at, glm::vec3& color, float& coverage) {
        if (bloom == nullptr) {
            return;
        }
        const glm::vec3 light = bloom->at(at) * bloom->strength;
        color += light;
        if (bloom->asCoverage) {
            coverage = std::max(coverage, std::min(std::max(light.r, std::max(light.g, light.b)), 1.0f));
        }
    };
    // THE GRADE (step 9): the light taken to the display values it is shown as, graded there, and
    // taken back. A transparent picture's color is premultiplied: graded as what is there.
    const bool       graded = look.grades();
    const GradeTerms terms = gradeTermsOf(look);
    const ColorLut*  lut = (look.lut != nullptr && look.lutStrength > 0.0f) ? look.lut.get() : nullptr;
    const auto       grade = [&](glm::vec3& color, float coverage) {
        if (!graded || coverage <= 1.0e-4f) {
            return;
        }
        const float     over = std::min(coverage, 1.0f);
        const glm::vec3 there = color / over;
        glm::vec3       e(shownOf(there.r, tonemapped), shownOf(there.g, tonemapped), shownOf(there.b, tonemapped));
        e = gradeDisplay(terms, e);
        if (lut != nullptr) {
            e = glm::mix(e, lut->at(e), look.lutStrength);
        }
        color = glm::vec3(lightOfShown(e.r, tonemapped), lightOfShown(e.g, tonemapped), lightOfShown(e.b, tonemapped)) * over;
    };
    const bool resampled = look.warps() || look.chromatic != 0.0f || look.softness > 0.0f || look.flare > 0.0f || look.enhances();
    if (!resampled) {
        // Nothing reads the picture anywhere but where it stands: in place.
        parallelFor(height, [&](int y) {
            float* row = rgba + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4u;
            for (int x = 0; x < width; ++x) {
                const glm::vec2 uv((static_cast<float>(x) + 0.5f) / static_cast<float>(width),
                                   (static_cast<float>(y) + 0.5f) / static_cast<float>(height));
                float*    out = row + 4 * x;
                glm::vec3 color(out[0], out[1], out[2]);
                bloomInto(uv, color, out[3]);
                color *= lightOf(x, y, (uv - glm::vec2(0.5f)) * 2.0f * half);
                grade(color, out[3]);
                out[0] = color.r;
                out[1] = color.g;
                out[2] = color.b;
            }
        });
        return;
    }

    const std::vector<float> source(rgba, rgba + count); // the picture as it came: every tap reads this
    std::vector<float>       soft;
    if (look.softness > 0.0f) {
        // The glow's radius is two sigma (the shader's ring of taps reaches as far).
        const float radius = kSoftnessRadius + kSoftnessRadiusMore * look.softness;
        const float sigma = 0.5f * radius * 0.5f * static_cast<float>(std::max(width, height));
        soft = blurred(source.data(), width, height, std::max(sigma, 0.5f));
    }
    const float* src = source.data();
    // IMAGE ENHANCEMENT (step 6): the picture's two blurred copies, and the sharpening ring's
    // reach in the picture's own pixels.
    DetailPictures detail;
    if (look.details()) {
        detail = makeDetailPictures(src, width, height);
    }
    const bool      detailed = !detail.empty();
    const glm::vec2 ring = glm::vec2(look.sharpenRadius * static_cast<float>(height) / kBloomReferenceHeight) /
                           glm::vec2(static_cast<float>(width), static_cast<float>(height));
    const auto enhance = [&](const glm::vec2& at, glm::vec3& color, float coverage) {
        const glm::vec4 here = sampleAt(src, width, height, at);
        const float     l0 = luminanceOver(here);
        float           gain = 1.0f;
        if (look.sharpness > 0.0f) {
            glm::vec4 round = here;
            for (const glm::vec2& tap : kSharpenRing) {
                round += 0.5f * sampleAt(src, width, height, at + tap * ring);
            }
            gain *= std::pow(detailRatio(l0, luminanceOver(round), kSharpenSoft), kSharpenGain * look.sharpness);
        }
        if (!detailed) {
            color *= gain;
            return;
        }
        const glm::vec4 small = sampleAt(detail.small.data(), detail.width, detail.height, at);
        const glm::vec4 large = sampleAt(detail.large.data(), detail.width, detail.height, at);
        const float     ls = luminanceOver(small);
        const float     ll = luminanceOver(large);
        if (look.texture != 0.0f) {
            gain *= std::pow(detailRatio(l0, ls, kTextureSoft), kTextureGain * look.texture);
        }
        if (look.clarity != 0.0f) {
            // (The midtones: where the small blur's own display brightness is about a half.)
            const float shown = std::sqrt(ls / (1.0f + ls));
            const float mid = 1.0f - (2.0f * shown - 1.0f) * (2.0f * shown - 1.0f);
            gain *= std::pow(detailRatio(ls, ll, kClaritySoft), kClarityGain * look.clarity * mid);
        }
        color *= gain;
        if (look.dehaze > 0.0f) {
            const float least = large.a > 1.0e-4f ? std::min(large.r, std::min(large.g, large.b)) / large.a : 0.0f;
            const float veil = kDehazeMost * look.dehaze * std::clamp(least, 0.0f, 1.0f);
            color = glm::max(color - glm::vec3(veil * coverage), glm::vec3(0.0f)) / (1.0f - veil);
        } else if (look.dehaze < 0.0f) {
            color = glm::mix(color, glm::vec3(coverage), kHazeMost * -look.dehaze);
        }
    };
    const bool enhanced = look.enhances();
    parallelFor(height, [&](int y) {
        float* row = rgba + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4u;
        for (int x = 0; x < width; ++x) {
            const glm::vec2 uv((static_cast<float>(x) + 0.5f) / static_cast<float>(width),
                               (static_cast<float>(y) + 0.5f) / static_cast<float>(height));
            const glm::vec2 p = (uv - glm::vec2(0.5f)) * 2.0f * half;
            glm::vec2       q;
            float*          out = row + 4 * x;
            if (!sourcePoint(look, half, p, q)) {
                out[0] = out[1] = out[2] = out[3] = 0.0f; // a fisheye's dark surround: nothing
                continue;
            }
            const glm::vec2 at = glm::vec2(0.5f) + q / (2.0f * half);
            glm::vec4       light = look.warps() ? sampleAt(src, width, height, at) : glm::vec4(out[0], out[1], out[2], out[3]);
            if (look.chromatic != 0.0f) {
                const glm::vec2 c = at - glm::vec2(0.5f);
                light.r = sampleAt(src, width, height, glm::vec2(0.5f) + c * (1.0f + look.chromatic)).r;
                light.b = sampleAt(src, width, height, glm::vec2(0.5f) + c * (1.0f - look.chromatic)).b;
            }
            if (!soft.empty()) {
                light = glm::mix(light, sampleAt(soft.data(), width, height, at), kSoftnessMix * look.softness);
            }
            glm::vec3 color(light);
            if (enhanced) {
                enhance(at, color, light.a);
            }
            if (look.flare > 0.0f) {
                color += flareAt(src, width, height, half, at) * (kFlareGain * look.flare);
            }
            bloomInto(at, color, light.a);
            color *= lightOf(x, y, p);
            grade(color, light.a);
            out[0] = color.r;
            out[1] = color.g;
            out[2] = color.b;
            out[3] = light.a;
        }
    });
}

} // namespace pose
