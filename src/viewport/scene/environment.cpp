// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file environment.cpp
 * @brief The procedural studio environment and the CPU IBL bakes: luminance normalization, the
 *        SH irradiance projection, the GGX-prefiltered specular cubemap, the BRDF LUT, and
 *        bakeEnvironment() with its dominant-light extraction. See environment.h.
 *
 * Every bake is a parallelFor over independent rows/slabs with the per-row partials reduced in
 * a fixed order afterwards, so the result doesn't depend on the thread count (bit-for-bit
 * reproducible from run to run) while a 4K panorama's ~72M SH multiply-adds no longer stall
 * the thread that asked for it.
 */

#include "environment.h"

#include "colorcurves.h" // luminance709
#include "envlever.h"    // envSet: the prefilter's A/B
#include "parallelfor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace pose {

namespace {

constexpr float kPi = 3.14159265358979323846f;

// Maps a pixel's (theta, phi) to a world-space direction. theta in [0,pi] measured from +Y (the top
// row), phi in [0,2pi) the azimuth. Kept identical to sample()'s inverse mapping so the procedurally
// generated pixels and the SH projection agree on which direction each texel represents.
glm::vec3 dirFromAngles(float theta, float phi) {
    const float sinT = std::sin(theta);
    return glm::vec3(sinT * std::sin(phi), std::cos(theta), -sinT * std::cos(phi));
}

// The 9 real spherical-harmonic basis values (bands 0..2) along a unit direction, in the order the
// shader's irradiance reconstruction expects: [Y00, Y1-1, Y10, Y11, Y2-2, Y2-1, Y20, Y21, Y22].
void shBasis(const glm::vec3& d, float b[9]) {
    b[0] = 0.282095f;
    b[1] = 0.488603f * d.y;
    b[2] = 0.488603f * d.z;
    b[3] = 0.488603f * d.x;
    b[4] = 1.092548f * d.x * d.y;
    b[5] = 1.092548f * d.y * d.z;
    b[6] = 0.315392f * (3.0f * d.z * d.z - 1.0f);
    b[7] = 1.092548f * d.x * d.z;
    b[8] = 0.546274f * (d.x * d.x - d.y * d.y);
}

} // namespace

glm::vec3 EnvironmentImage::sample(const glm::vec3& d) const {
    if (pixels.empty()) {
        return glm::vec3(0.0f);
    }
    const glm::vec3 dir = glm::normalize(d);
    const float theta = std::acos(std::clamp(dir.y, -1.0f, 1.0f)); // 0 = up (+Y)
    float phi = std::atan2(dir.x, -dir.z);
    if (phi < 0.0f) {
        phi += 2.0f * kPi;
    }
    const float fx = (phi / (2.0f * kPi)) * width - 0.5f;
    const float fy = (theta / kPi) * height - 0.5f;
    const int x0 = static_cast<int>(std::floor(fx));
    const int y0 = static_cast<int>(std::floor(fy));
    const float tx = fx - x0;
    const float ty = fy - y0;
    const auto wrapX = [&](int x) { x %= width; return x < 0 ? x + width : x; };
    const auto clampY = [&](int y) { return std::clamp(y, 0, height - 1); };
    const glm::vec3 c00 = texel(wrapX(x0), clampY(y0));
    const glm::vec3 c10 = texel(wrapX(x0 + 1), clampY(y0));
    const glm::vec3 c01 = texel(wrapX(x0), clampY(y0 + 1));
    const glm::vec3 c11 = texel(wrapX(x0 + 1), clampY(y0 + 1));
    return glm::mix(glm::mix(c00, c10, tx), glm::mix(c01, c11, tx), ty);
}

EnvironmentImage generateStudioEnvironment(int width, int height) {
    EnvironmentImage env;
    env.width = width;
    env.height = height;
    env.pixels.resize(static_cast<std::size_t>(width) * height);

    // A neutral photographic studio: a cool, softly graded surround (brighter overhead, mid at the
    // horizon), a broad bright overhead softbox that is the dominant source, a gentle warm key from
    // the front, and a dim warm floor bounce. Tuned so the *diffuse* result reads clean and slightly
    // cool with soft shadowing, like a product/portrait studio — not a flat grey ambient.
    const glm::vec3 zenith(0.55f, 0.60f, 0.70f);   // cool sky overhead
    const glm::vec3 horizon(0.40f, 0.42f, 0.46f);  // neutral mid at the horizon
    const glm::vec3 floorCol(0.14f, 0.12f, 0.10f); // dim warm floor
    const glm::vec3 softbox(1.00f, 0.99f, 0.96f);  // broad overhead source (slightly warm-white)
    const glm::vec3 keyCol(1.00f, 0.95f, 0.88f);   // warm key
    const float softboxIntensity = 2.6f;
    const float keyIntensity = 1.8f;
    const glm::vec3 keyDir = glm::normalize(glm::vec3(0.45f, 0.55f, 0.70f)); // front-upper-right

    for (int y = 0; y < height; ++y) {
        const float theta = (y + 0.5f) / height * kPi;
        for (int x = 0; x < width; ++x) {
            const float phi = (x + 0.5f) / width * 2.0f * kPi;
            const glm::vec3 dir = dirFromAngles(theta, phi);
            const float up = dir.y;

            glm::vec3 col = (up >= 0.0f)
                                ? glm::mix(horizon, zenith, std::pow(std::clamp(up, 0.0f, 1.0f), 0.6f))
                                : glm::mix(horizon, floorCol, std::pow(std::clamp(-up, 0.0f, 1.0f), 0.5f));

            // Broad overhead softbox: a smooth bright cap near the top, the dominant light.
            const float box = glm::smoothstep(0.30f, 0.95f, up);
            col += softbox * (box * softboxIntensity);

            // Soft warm key from the front-upper-right for a little directionality.
            const float k = std::max(glm::dot(dir, keyDir), 0.0f);
            col += keyCol * (std::pow(k, 6.0f) * keyIntensity);

            env.pixels[static_cast<std::size_t>(y) * width + x] = col;
        }
    }
    return env;
}

float normalizeEnvironmentLuminance(EnvironmentImage& env, float targetAverageLuminance) {
    if (env.pixels.empty() || targetAverageLuminance <= 0.0f) {
        return 1.0f;
    }
    // Solid-angle weighted average (equirect over-samples the poles, so weight rows by sin(theta)).
    // Rows are independent: each sums its own texels in parallel, and the row partials are
    // reduced in row order afterwards (a deterministic sum whatever the thread count).
    std::vector<double> rowWeighted(static_cast<std::size_t>(env.height), 0.0);
    std::vector<double> rowWeight(static_cast<std::size_t>(env.height), 0.0);
    parallelFor(env.height, [&](int y) {
        const double sinT = std::sin((y + 0.5) / env.height * kPi);
        double weighted = 0.0;
        double weight = 0.0;
        for (int x = 0; x < env.width; ++x) {
            const glm::vec3& c = env.texel(x, y);
            const double lum = 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b;
            weighted += lum * sinT;
            weight += sinT;
        }
        rowWeighted[static_cast<std::size_t>(y)] = weighted;
        rowWeight[static_cast<std::size_t>(y)] = weight;
    });
    double weighted = 0.0;
    double weight = 0.0;
    for (int y = 0; y < env.height; ++y) {
        weighted += rowWeighted[static_cast<std::size_t>(y)];
        weight += rowWeight[static_cast<std::size_t>(y)];
    }
    const double avg = (weight > 0.0) ? weighted / weight : 0.0;
    if (avg <= 1e-6) {
        return 1.0f;
    }
    const float scale = static_cast<float>(targetAverageLuminance / avg);
    parallelFor(env.height, [&](int y) {
        glm::vec3* row = &env.pixels[static_cast<std::size_t>(y) * env.width];
        for (int x = 0; x < env.width; ++x) {
            row[x] *= scale;
        }
    });
    return scale;
}

EnvironmentSH projectIrradianceSH(const EnvironmentImage& env) {
    EnvironmentSH sh;
    if (env.pixels.empty()) {
        return sh;
    }
    // Solid-angle-weighted projection: each texel covers dφ·dθ·sinθ steradians. Accumulate in double
    // to keep precision over the ~130k-texel (up to ~8M for a 4K panorama) sum, then store as
    // float coefficients. Rows project in parallel into their own accumulators, reduced in row
    // order afterwards — deterministic, and the dominant cost of a bake after the prefilter.
    const double dPhi = 2.0 * kPi / env.width;
    const double dTheta = kPi / env.height;
    std::vector<std::array<glm::dvec3, 9>> rowAcc(static_cast<std::size_t>(env.height));
    parallelFor(env.height, [&](int y) {
        std::array<glm::dvec3, 9> acc;
        acc.fill(glm::dvec3(0.0));
        const float theta = (y + 0.5f) / env.height * kPi;
        const double dOmega = dPhi * dTheta * std::sin(theta);
        for (int x = 0; x < env.width; ++x) {
            const float phi = (x + 0.5f) / env.width * 2.0f * kPi;
            const glm::vec3 dir = dirFromAngles(theta, phi);
            const glm::vec3 radiance = env.texel(x, y);
            float b[9];
            shBasis(dir, b);
            for (int i = 0; i < 9; ++i) {
                acc[i] += glm::dvec3(radiance) * (static_cast<double>(b[i]) * dOmega);
            }
        }
        rowAcc[static_cast<std::size_t>(y)] = acc;
    });
    std::array<glm::dvec3, 9> acc;
    acc.fill(glm::dvec3(0.0));
    for (int y = 0; y < env.height; ++y) {
        for (int i = 0; i < 9; ++i) {
            acc[i] += rowAcc[static_cast<std::size_t>(y)][i];
        }
    }
    for (int i = 0; i < 9; ++i) {
        sh.c[i] = glm::vec3(acc[i]);
    }
    return sh;
}

namespace {

// Low-discrepancy Hammersley point i of N (van der Corput radical inverse in y).
glm::vec2 hammersley(uint32_t i, uint32_t n) {
    uint32_t bits = i;
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return glm::vec2(static_cast<float>(i) / n, static_cast<float>(bits) * 2.3283064365386963e-10f);
}

// GGX importance-sampled half-vector around normal @p n for the given roughness.
glm::vec3 importanceSampleGGX(const glm::vec2& xi, const glm::vec3& n, float roughness) {
    const float a = roughness * roughness;
    const float phi = 2.0f * kPi * xi.x;
    const float cosT = std::sqrt((1.0f - xi.y) / (1.0f + (a * a - 1.0f) * xi.y));
    const float sinT = std::sqrt(std::max(0.0f, 1.0f - cosT * cosT));
    const glm::vec3 h(sinT * std::cos(phi), sinT * std::sin(phi), cosT); // tangent space
    const glm::vec3 up = std::abs(n.z) < 0.999f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
    const glm::vec3 t = glm::normalize(glm::cross(up, n));
    const glm::vec3 b = glm::cross(n, t);
    return glm::normalize(t * h.x + b * h.y + n * h.z);
}

// World-space direction for cube face @p face at texel (@p u,@p v) in [-1,1] (standard cube layout).
glm::vec3 cubeDir(int face, float u, float v) {
    switch (face) {
        case 0: return glm::normalize(glm::vec3(1.0f, -v, -u));  // +X
        case 1: return glm::normalize(glm::vec3(-1.0f, -v, u));  // -X
        case 2: return glm::normalize(glm::vec3(u, 1.0f, v));    // +Y
        case 3: return glm::normalize(glm::vec3(u, -1.0f, -v));  // -Y
        case 4: return glm::normalize(glm::vec3(u, -v, 1.0f));   // +Z
        default: return glm::normalize(glm::vec3(-u, -v, -1.0f)); // -Z
    }
}

// The cube face a direction falls on, and the face's (u, v) in [-1, 1] there: cubeDir's inverse.
int cubeFaceUv(const glm::vec3& d, float& u, float& v) {
    const glm::vec3 a = glm::abs(d);
    if (a.x >= a.y && a.x >= a.z) {
        u = (d.x > 0.0f ? -d.z : d.z) / a.x;
        v = -d.y / a.x;
        return d.x > 0.0f ? 0 : 1;
    }
    if (a.y >= a.z) {
        u = d.x / a.y;
        v = (d.y > 0.0f ? d.z : -d.z) / a.y;
        return d.y > 0.0f ? 2 : 3;
    }
    u = (d.z > 0.0f ? d.x : -d.x) / a.z;
    v = -d.y / a.z;
    return d.z > 0.0f ? 4 : 5;
}

// THE PANORAMA HALVED (both ways): each texel the mean of the 2 x 2 it covers, the two rows
// weighted by the solid angle their texels span (sin theta — an equirectangular row near a pole
// is all but a point). Energy is kept: a sun four texels wide is one texel a quarter as bright
// a level up, never lost between texels. An odd size takes its last column or row twice.
EnvironmentImage halvedPanorama(const EnvironmentImage& e) {
    EnvironmentImage out;
    out.width = std::max(1, (e.width + 1) / 2);
    out.height = std::max(1, (e.height + 1) / 2);
    out.pixels.resize(static_cast<std::size_t>(out.width) * out.height);
    parallelFor(out.height, [&](int y) {
        const int   y0 = std::min(2 * y, e.height - 1);
        const int   y1 = std::min(2 * y + 1, e.height - 1);
        const float s0 = std::sin((y0 + 0.5f) / e.height * kPi);
        const float s1 = std::sin((y1 + 0.5f) / e.height * kPi);
        const float norm = 0.5f / std::max(s0 + s1, 1e-12f);
        for (int x = 0; x < out.width; ++x) {
            const int x0 = (2 * x) % e.width;
            const int x1 = (2 * x + 1) % e.width;
            out.pixels[static_cast<std::size_t>(y) * out.width + x] =
                ((e.texel(x0, y0) + e.texel(x1, y0)) * s0 + (e.texel(x0, y1) + e.texel(x1, y1)) * s1) * norm;
        }
    });
    return out;
}

// One resolution of a cube map: six square faces, laid out as cubeDir has them (row-major, the
// texel centre at u = 2 (x + 0.5) / size - 1).
struct CubeLevel {
    int                                   size = 0;
    std::array<std::vector<glm::vec3>, 6> faces;

    // Bilinear within the face the direction falls on, clamped at its edges (the prefilter's
    // many samples a texel hide the faint seam a clamped edge leaves).
    glm::vec3 sample(const glm::vec3& d) const {
        float     u = 0.0f;
        float     v = 0.0f;
        const int face = cubeFaceUv(d, u, v);
        const float fx = std::clamp((u + 1.0f) * 0.5f * size - 0.5f, 0.0f, static_cast<float>(size - 1));
        const float fy = std::clamp((v + 1.0f) * 0.5f * size - 0.5f, 0.0f, static_cast<float>(size - 1));
        const int   x0 = static_cast<int>(fx);
        const int   y0 = static_cast<int>(fy);
        const int   x1 = std::min(x0 + 1, size - 1);
        const int   y1 = std::min(y0 + 1, size - 1);
        const float tx = fx - x0;
        const float ty = fy - y0;
        const std::vector<glm::vec3>& p = faces[static_cast<std::size_t>(face)];
        const auto at = [&](int x, int y) { return p[static_cast<std::size_t>(y) * size + x]; };
        return glm::mix(glm::mix(at(x0, y0), at(x1, y0), tx), glm::mix(at(x0, y1), at(x1, y1), tx), ty);
    }
};

// THE PANORAMA AS A CUBE MAP WITH ITS MIP CHAIN, the source the rough reflections are filtered
// from. Each texel of the finest level is the solid-angle mean of the panorama over the texel —
// gathered from the panorama halved until its texels are no taller than half a cube texel, at
// n x n points of the texel (each weighted by the solid angle its patch of the face spans),
// n growing toward the panorama's poles, where a row's texels narrow with sin theta — so a sun
// lands in the cube with its whole energy, however small it is in the panorama. The coarser
// levels are 2 x 2 means. A cube rather than the panorama's own halvings because a cube texel
// spans about the same solid angle everywhere, which the filtered sampling's footprint assumes.
std::vector<CubeLevel> sourceCube(const EnvironmentImage& env, int size) {
    const float texelAngle = 2.0f / size; // a texel at a face's middle, in radians
    EnvironmentImage level;
    const EnvironmentImage* pano = &env;
    while (pano->height > 1 && kPi / ((pano->height + 1) / 2) <= 0.5f * texelAngle) {
        level = halvedPanorama(*pano);
        pano = &level;
    }
    const float azimuthStep = 2.0f * kPi / pano->width; // a panorama texel's width, at the equator

    std::vector<CubeLevel> levels(1);
    levels[0].size = size;
    for (std::vector<glm::vec3>& f : levels[0].faces) {
        f.resize(static_cast<std::size_t>(size) * size);
    }
    parallelFor(6 * size, [&](int job) {
        const int   face = job / size;
        const int   y = job % size;
        const float step = 2.0f / size;
        for (int x = 0; x < size; ++x) {
            const float     u = -1.0f + (x + 0.5f) * step;
            const float     v = -1.0f + (y + 0.5f) * step;
            const glm::vec3 centre = cubeDir(face, u, v);
            const float     sinT = std::sqrt(std::max(0.0f, 1.0f - centre.y * centre.y));
            const int       n = std::clamp(
                static_cast<int>(std::ceil(texelAngle / (std::max(sinT, 1.0f / 16.0f) * azimuthStep))), 2, 16);
            glm::vec3 sum(0.0f);
            float     weight = 0.0f;
            for (int j = 0; j < n; ++j) {
                for (int i = 0; i < n; ++i) {
                    const float uu = u + ((i + 0.5f) / n - 0.5f) * step;
                    const float vv = v + ((j + 0.5f) / n - 0.5f) * step;
                    const float r2 = 1.0f + uu * uu + vv * vv;
                    const float w = 1.0f / (r2 * std::sqrt(r2)); // the face's solid angle per unit of (u, v)
                    sum += pano->sample(cubeDir(face, uu, vv)) * w;
                    weight += w;
                }
            }
            levels[0].faces[static_cast<std::size_t>(face)][static_cast<std::size_t>(y) * size + x] = sum / weight;
        }
    });
    while (levels.back().size > 1) {
        const CubeLevel& fine = levels.back();
        CubeLevel        coarse;
        coarse.size = fine.size / 2;
        for (int face = 0; face < 6; ++face) {
            const std::vector<glm::vec3>& src = fine.faces[static_cast<std::size_t>(face)];
            std::vector<glm::vec3>&       dst = coarse.faces[static_cast<std::size_t>(face)];
            dst.resize(static_cast<std::size_t>(coarse.size) * coarse.size);
            for (int y = 0; y < coarse.size; ++y) {
                for (int x = 0; x < coarse.size; ++x) {
                    const auto at = [&](int xx, int yy) { return src[static_cast<std::size_t>(yy) * fine.size + xx]; };
                    dst[static_cast<std::size_t>(y) * coarse.size + x] =
                        (at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1)) * 0.25f;
                }
            }
        }
        levels.push_back(std::move(coarse));
    }
    return levels;
}

// The cube map at a fractional level of its chain: the two levels about it, each bilinear,
// blended (a trilinear lookup).
glm::vec3 sampleCubeLod(const std::vector<CubeLevel>& levels, const glm::vec3& d, float lod) {
    const float top = static_cast<float>(levels.size() - 1);
    lod = std::clamp(lod, 0.0f, top);
    const int   l0 = static_cast<int>(lod);
    const int   l1 = std::min(l0 + 1, static_cast<int>(top));
    const float t = lod - l0;
    const glm::vec3 a = levels[static_cast<std::size_t>(l0)].sample(d);
    return t > 0.0f ? glm::mix(a, levels[static_cast<std::size_t>(l1)].sample(d), t) : a;
}

// A LIGHT taken out of the panorama before it is filtered (see extractLights): a direction and
// the light that comes from about it — radiance times the solid angle it spans.
struct ExtractedLight {
    glm::vec3 dir;
    glm::vec3 energy;
};

// THE PANORAMA'S BRIGHT LIGHTS TAKEN APART. Filtered sampling spreads a few samples over a lobe
// and is exact for what varies smoothly; a sun tens of thousands of times the sky's radiance is
// not that — 30 degrees out in a lobe's tail, where the samples are sparse, it still outshines
// everything nearer, and the samples placed it a half to a third too dim or too bright (a sum
// over every texel is the measure: tools/environment). So every texel brighter than `ceiling`
// keeps `ceiling`'s worth of light in the RESIDUAL (its color kept), which the samples filter
// — a residual that varies by no more than the ceiling over the darkest, which they filter to a
// few percent — and gives the rest to the LIGHTS: gathered into a grid of directions 256 x 128
// at most (an energy-weighted direction and the summed energy a cell: a sun is one or a few
// cells, a studio's softboxes some thousands), whose reflection each texel then adds up
// exactly. The time that takes is the light list's length times the rough texels' count.
void extractLights(const EnvironmentImage& env, float ceiling, EnvironmentImage& residual, std::vector<ExtractedLight>& lights) {
    residual = env;
    const int gridW = std::min(env.width, 256);
    const int gridH = std::min(env.height, 128);
    struct Cell {
        glm::vec3 energy{0.0f};
        glm::vec3 towards{0.0f}; // luminance x solid angle x direction, summed
    };
    std::vector<Cell> cells(static_cast<std::size_t>(gridW) * gridH);
    parallelFor(gridH, [&](int gy) {
        // The panorama rows whose texels fall in this grid row (y * gridH / height == gy).
        const int yBegin = (gy * env.height + gridH - 1) / gridH;
        const int yEnd = ((gy + 1) * env.height + gridH - 1) / gridH;
        for (int y = yBegin; y < yEnd; ++y) {
            const float theta = (y + 0.5f) / env.height * kPi;
            const float solidAngle = (2.0f * kPi / env.width) * (kPi / env.height) * std::sin(theta);
            for (int x = 0; x < env.width; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * env.width + x;
                const glm::vec3   c = env.pixels[i];
                const float       lum = colorcurves::luminance709(c);
                if (lum <= ceiling) {
                    continue;
                }
                const glm::vec3 kept = c * (ceiling / lum);
                residual.pixels[i] = kept;
                Cell& cell = cells[static_cast<std::size_t>(gy) * gridW + static_cast<std::size_t>(x) * gridW / env.width];
                cell.energy += (c - kept) * solidAngle;
                cell.towards += dirFromAngles(theta, (x + 0.5f) / env.width * 2.0f * kPi) * ((lum - ceiling) * solidAngle);
            }
        }
    });
    for (const Cell& cell : cells) {
        const float length = glm::length(cell.towards);
        if (length > 0.0f) {
            lights.push_back(ExtractedLight{cell.towards / length, cell.energy});
        }
    }
}

// The panorama's solid-angle-weighted average luminance (rows summed in parallel, reduced in
// order: the same at any thread count).
float averageLuminance(const EnvironmentImage& env) {
    if (env.pixels.empty()) {
        return 0.0f;
    }
    std::vector<double> rows(static_cast<std::size_t>(env.height), 0.0);
    std::vector<double> weights(static_cast<std::size_t>(env.height), 0.0);
    parallelFor(env.height, [&](int y) {
        const double s = std::sin((y + 0.5) / env.height * kPi);
        double       sum = 0.0;
        for (int x = 0; x < env.width; ++x) {
            sum += colorcurves::luminance709(env.texel(x, y));
        }
        rows[static_cast<std::size_t>(y)] = sum * s;
        weights[static_cast<std::size_t>(y)] = s * env.width;
    });
    double sum = 0.0;
    double weight = 0.0;
    for (int y = 0; y < env.height; ++y) {
        sum += rows[static_cast<std::size_t>(y)];
        weight += weights[static_cast<std::size_t>(y)];
    }
    return weight > 0.0 ? static_cast<float>(sum / weight) : 0.0f;
}

// GGX's D(h) at the half vector's cosine, for alpha squared.
float ggxD(float ndh, float alpha2) {
    const float denom = ndh * ndh * (alpha2 - 1.0f) + 1.0f;
    return alpha2 / (kPi * denom * denom);
}

// What the prefilter's lobe weighs in all: the integral of D(h) n.l over the hemisphere, the view
// along the normal (so h halves the angle from n to l). The lights' sum is divided by it as the
// samples' sum is divided by their n.l.
float lobeWeight(float alpha2) {
    constexpr int steps = 8192;
    double        sum = 0.0;
    const double  step = 0.5 * kPi / steps;
    for (int i = 0; i < steps; ++i) {
        const double thetaL = (i + 0.5) * step;
        sum += ggxD(static_cast<float>(std::cos(0.5 * thetaL)), alpha2) * std::cos(thetaL) * 2.0 * kPi * std::sin(thetaL) * step;
    }
    return static_cast<float>(sum);
}

// The panorama's luminance above which a texel's light is taken out as a light (a multiple of its
// average: see extractLights). Chosen on the 35 panoramas of the built-in library
// (PoseStudioEnvironmentCheck --report): at 16 a studio's mid-bright walls stayed in the residual
// and its rough mips read up to a third off exact; at 2 every rough texel along a row through the
// brightest light is within 11 % of exact (13 % on one city panorama at roughness 0.25), at
// 65-250 ms a bake; at 1, within 10 % at up to twice the time.
constexpr float kLightCeilingShare = 2.0f;

} // namespace

PrefilteredSpecular prefilterSpecular(const EnvironmentImage& env, int baseSize, int mipCount, int samples) {
    PrefilteredSpecular out;
    out.baseSize = baseSize;
    out.mipCount = mipCount;
    out.faces.assign(6, {});
    for (int face = 0; face < 6; ++face) {
        out.faces[face].resize(mipCount);
        for (int mip = 0; mip < mipCount; ++mip) {
            const int size = std::max(1, baseSize >> mip);
            out.faces[face][mip].resize(static_cast<std::size_t>(size) * size);
        }
    }
    // Every texel is independent (env.sample is const; each writes its own element), so the
    // prefilter runs in parallel — this bake is the dominant cost of an environment switch (and
    // of the synchronous startup bake). ONE JOB A ROW of a (face, mip) slab, not one a slab: the
    // slabs are very uneven — mip 0 is a single lookup a texel, mip 1 a quarter of mip 0's texels
    // at `samples` lookups each: three quarters of all the work lies in its six slabs — and with
    // a job a slab the bake could not be faster than one of those six however many cores there
    // are. Rows are claimed one at a time (parallelfor.h), so they balance. The result does not
    // depend on the split or the thread count: a texel's value is a function of its own
    // (face, mip, x, y) alone.
    struct Row {
        int face;
        int mip;
        int y;
    };
    // FILTERED IMPORTANCE SAMPLING (Křivánek & Colbert, the form Karis's split sum is prefiltered
    // with): a rough mip's `samples` directions stand for a whole lobe between them, so each is
    // read from the source cube at the level whose texel spans the solid angle the sample stands
    // for — 1 / (samples x its probability) — not as a point of the full-resolution panorama.
    // Read as points, a sun a few texels wide was hit by one sample in a hundred: the map held
    // it as a scatter of separate hot dots a few hundred times too bright, with nothing between
    // them, and every rough surface reflected each dot as a sharp highlight — skin under a
    // sunlit panorama looked wet, where a path tracer shows one soft glow. (Measured on such a
    // panorama: at the sun's direction the old map read 590-1200 where the lobe's exact value
    // is 3-115, a few degrees off it 0.1-3.8 where it is 3-85.) And what the samples cannot place
    // — the sun's and any small bright light's long tail — is taken out first and summed exactly
    // (extractLights): every rough texel is then within a few percent of the exact lobe average
    // (tools/environment). POSESTUDIO_ENV_PREFILTER_POINT=1 is the old reading, the A/B.
    static const bool pointSamples = envSet("POSESTUDIO_ENV_PREFILTER_POINT");
    const int sourceSize = 2 * baseSize;
    std::vector<CubeLevel> source;
    std::vector<ExtractedLight> lights;
    std::vector<float> lightNorms(static_cast<std::size_t>(std::max(mipCount, 1)), 1.0f);
    if (!pointSamples && mipCount > 1) {
        EnvironmentImage residual;
        extractLights(env, kLightCeilingShare * averageLuminance(env), residual, lights);
        source = sourceCube(residual, sourceSize);
        for (int mip = 1; mip < mipCount; ++mip) {
            const float r = static_cast<float>(mip) / (mipCount - 1);
            lightNorms[static_cast<std::size_t>(mip)] = lobeWeight(r * r * r * r);
        }
    }
    const float sourceTexelSolidAngle = 4.0f * kPi / (6.0f * sourceSize * sourceSize);

    std::vector<Row> rows;
    for (int face = 0; face < 6; ++face) {
        for (int mip = 0; mip < mipCount; ++mip) {
            const int size = std::max(1, baseSize >> mip);
            for (int y = 0; y < size; ++y) {
                rows.push_back(Row{face, mip, y});
            }
        }
    }
    parallelFor(static_cast<int>(rows.size()), [&](int job) {
        const int face = rows[static_cast<std::size_t>(job)].face;
        const int mip = rows[static_cast<std::size_t>(job)].mip;
        const int y = rows[static_cast<std::size_t>(job)].y;
        const int size = std::max(1, baseSize >> mip);
        const float roughness = (mipCount > 1) ? static_cast<float>(mip) / (mipCount - 1) : 0.0f;
        std::vector<glm::vec4>& dst = out.faces[face][mip];
        const float v = 2.0f * (y + 0.5f) / size - 1.0f;
        for (int x = 0; x < size; ++x) {
            const float u = 2.0f * (x + 0.5f) / size - 1.0f;
            const glm::vec3 n = cubeDir(face, u, v);
            glm::vec3 color(0.0f);
            if (roughness <= 0.0f) {
                color = env.sample(n); // mirror reflection: sample the environment directly
            } else {
                // Split-sum prefilter: importance-sample GGX around N (== V == R), accumulate
                // env radiance weighted by N·L (Karis 2013).
                const glm::vec3 vv = n;
                const float alpha2 = roughness * roughness * roughness * roughness;
                float weight = 0.0f;
                for (int s = 0; s < samples; ++s) {
                    const glm::vec3 h = importanceSampleGGX(hammersley(s, samples), n, roughness);
                    const glm::vec3 l = glm::normalize(2.0f * glm::dot(vv, h) * h - vv);
                    const float ndl = glm::dot(n, l);
                    if (ndl > 0.0f) {
                        if (source.empty()) {
                            color += env.sample(l) * ndl;
                        } else {
                            // The sample's probability over directions: D(h) n.h / (4 v.h),
                            // D / 4 with the view along the normal. Its solid angle against a
                            // source texel's sets the level (+1: Karis's bias toward the
                            // smoother level, which keeps the lobe free of the texels' grid).
                            const float ndh = std::max(glm::dot(n, h), 0.0f);
                            const float denom = ndh * ndh * (alpha2 - 1.0f) + 1.0f;
                            const float pdf = alpha2 / (kPi * denom * denom) * 0.25f;
                            const float sampleSolidAngle = 1.0f / (static_cast<float>(samples) * pdf + 1e-12f);
                            const float lod = 0.5f * std::log2(sampleSolidAngle / sourceTexelSolidAngle) + 1.0f;
                            color += sampleCubeLod(source, l, lod) * ndl;
                        }
                        weight += ndl;
                    }
                }
                color = (weight > 0.0f) ? color / weight : env.sample(n);
                // The extracted lights, each where it is: its light x the lobe's weight there.
                if (!lights.empty()) {
                    glm::vec3 fromLights(0.0f);
                    for (const ExtractedLight& light : lights) {
                        const float ndl = glm::dot(n, light.dir);
                        if (ndl > 0.0f) {
                            const float ndh = glm::dot(n, glm::normalize(n + light.dir));
                            fromLights += light.energy * (ggxD(ndh, alpha2) * ndl);
                        }
                    }
                    color += fromLights / lightNorms[static_cast<std::size_t>(mip)];
                }
            }
            dst[static_cast<std::size_t>(y) * size + x] = glm::vec4(color, 1.0f);
        }
    });
    return out;
}

BrdfLut integrateBrdfLut(int size, int samples) {
    BrdfLut lut;
    lut.size = size;
    lut.data.resize(static_cast<std::size_t>(size) * size);
    const glm::vec3 n(0.0f, 0.0f, 1.0f);
    // Rows are independent — integrate them in parallel (size×size×samples ≈ 8M GGX samples; this
    // runs once, but on the GUI thread during the first synchronous startup bake).
    parallelFor(size, [&](int y) {
        const float roughness = (y + 0.5f) / size;
        for (int x = 0; x < size; ++x) {
            const float ndv = std::max((x + 0.5f) / size, 1e-3f);
            const glm::vec3 vv(std::sqrt(1.0f - ndv * ndv), 0.0f, ndv);
            float a = 0.0f, b = 0.0f;
            // Smith geometry, IBL variant: k = roughness^2 / 2.
            const float k = (roughness * roughness) * 0.5f;
            for (int s = 0; s < samples; ++s) {
                const glm::vec3 h = importanceSampleGGX(hammersley(s, samples), n, roughness);
                const glm::vec3 l = glm::normalize(2.0f * glm::dot(vv, h) * h - vv);
                const float ndl = std::max(l.z, 0.0f);
                const float ndh = std::max(h.z, 0.0f);
                const float vdh = std::max(glm::dot(vv, h), 0.0f);
                if (ndl > 0.0f) {
                    const float gv = ndv / (ndv * (1.0f - k) + k);
                    const float gl = ndl / (ndl * (1.0f - k) + k);
                    const float gVis = (gv * gl) * vdh / std::max(ndh * ndv, 1e-4f);
                    const float fc = std::pow(1.0f - vdh, 5.0f);
                    a += (1.0f - fc) * gVis;
                    b += fc * gVis;
                }
            }
            // The SHEEN lobe's directional albedo (the LUT's .z): Estevez & Kulla's "Charlie"
            // distribution with Neubelt's visibility, integrated over the hemisphere with uniform
            // samples (the lobe is broad; half the GGX count keeps the startup bake short). The
            // shader clamps the sheen roughness at 0.07 before its lookup, so the rows below it
            // hold that roughness's value.
            const int   sheenSamples = std::max(samples / 2, 64);
            const float sheenRough = std::max(roughness, 0.07f);
            const float invA = 1.0f / (sheenRough * sheenRough);
            float e = 0.0f;
            for (int s = 0; s < sheenSamples; ++s) {
                const glm::vec2 xi = hammersley(static_cast<uint32_t>(s), static_cast<uint32_t>(sheenSamples));
                const float cosT = xi.x; // uniform over the hemisphere
                const float sinT = std::sqrt(std::max(0.0f, 1.0f - cosT * cosT));
                const float phi = 2.0f * kPi * xi.y;
                const glm::vec3 l(sinT * std::cos(phi), sinT * std::sin(phi), cosT);
                const glm::vec3 h = glm::normalize(l + vv);
                const float ndl = std::max(l.z, 0.0f);
                const float ndh = std::max(h.z, 0.0f);
                const float sin2h = std::max(1.0f - ndh * ndh, 0.0078125f);
                const float d = (2.0f + invA) * std::pow(sin2h, invA * 0.5f) / (2.0f * kPi);
                const float vis = 1.0f / std::max(4.0f * (ndl + ndv - ndl * ndv), 1e-5f);
                e += d * vis * ndl;
            }
            e *= 2.0f * kPi / static_cast<float>(sheenSamples);
            lut.data[static_cast<std::size_t>(y) * size + x] =
                glm::vec4(glm::vec2(a, b) / static_cast<float>(samples), e, 0.0f);
        }
    });
    return lut;
}

int sanitizeEnvironment(EnvironmentImage& env) {
    if (env.pixels.empty() || env.width <= 0 || env.height <= 0) {
        return 0;
    }
    // Rows in parallel, each counting its own; the counts are summed afterwards.
    std::vector<int> rowBad(static_cast<std::size_t>(env.height), 0);
    parallelFor(env.height, [&](int y) {
        glm::vec3* row = &env.pixels[static_cast<std::size_t>(y) * env.width];
        int        bad = 0;
        for (int x = 0; x < env.width; ++x) {
            glm::vec3& c = row[x];
            if (!(std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b))) {
                c = glm::vec3(0.0f);
                ++bad;
            } else if (c.r < 0.0f || c.g < 0.0f || c.b < 0.0f) {
                c = glm::max(c, glm::vec3(0.0f));
                ++bad;
            }
        }
        rowBad[static_cast<std::size_t>(y)] = bad;
    });
    int total = 0;
    for (const int bad : rowBad) {
        total += bad;
    }
    return total;
}

BakedEnvironment bakeEnvironment(EnvironmentImage env) {
    // A texel that holds no light is made black FIRST (sanitizeEnvironment): one NaN — or one
    // infinity, which an .exr written by a renderer does carry (a clipped sun) — made the average
    // luminance below NaN (or the scale 0, and that texel 0 x inf = NaN), and from there every
    // SH coefficient and every prefiltered lobe that reached the texel: black or garbage shading
    // from that file, and a NaN handed to the render engine as the environment's scale. A clean
    // image is untouched, bit for bit.
    BakedEnvironment baked;
    baked.sanitizedTexels = sanitizeEnvironment(env);
    if (baked.sanitizedTexels > 0) {
        // (Kept for a render engine, which would otherwise read the file's own texels: see the struct.)
        baked.cleanedPixels = std::make_shared<const std::vector<glm::vec3>>(env.pixels);
        baked.cleanedWidth = env.width;
        baked.cleanedHeight = env.height;
    }
    // Normalize to a fixed average luminance so a bright outdoor HDRI and a dim interior light the
    // subject at the same exposure (the shader's exposure dial then sets the final level).
    const float luminanceScale = normalizeEnvironmentLuminance(env, kEnvironmentAverageLuminance);
    baked.luminanceScale = luminanceScale;
    baked.sh = projectIrradianceSH(env);
    baked.specular = prefilterSpecular(env);

    // Dominant light direction from the linear SH band: the basis order is [.., Y1-1 ∝ y,
    // Y10 ∝ z, Y11 ∝ x, ..] (see shBasis), so the luminance-weighted (c[3], c[1], c[2]) vector
    // points at the radiance-weighted mean light direction — the environment's "sun". Its length
    // relative to the DC term says how directional the environment is (≈0 for overcast).
    using colorcurves::luminance709;
    const glm::vec3 linear(luminance709(baked.sh.c[3]), luminance709(baked.sh.c[1]), luminance709(baked.sh.c[2]));
    const float dc = luminance709(baked.sh.c[0]);
    const float len = glm::length(linear);
    if (len > 1e-6f && dc > 1e-6f) {
        baked.dominantDir = linear / len;
        baked.dominantStrength = len / dc;
    }
    return baked;
}

} // namespace pose
