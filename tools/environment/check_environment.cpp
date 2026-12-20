// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_environment.cpp
 * @brief The guard of the environment's reflection map (scene/environment.cpp's prefilterSpecular):
 *        the rough mips hold the GGX lobe's true average of the panorama, a small bright sun
 *        included — the case the map used to get wrong by two orders of magnitude.
 *
 * A rough mip's texel is the panorama averaged over a GGX lobe about its direction. The bake
 * estimates that average from 128 directions; read from the full-resolution panorama as points,
 * those directions all but missed a sun a few texels wide, and the few that hit it made it a
 * scatter of hot dots — skin under a sunlit panorama looked wet in the viewport. This tool makes
 * panoramas with such a sun (on the horizon's side and near the zenith) and with nothing but a
 * smooth sky, and holds texels of every rough mip — a row of each face the sun is on, through
 * the sun, and the brightest texel of the whole mip — to the EXACT lobe average, summed over
 * every texel of the panorama. The mirror mip (roughness 0) is the panorama itself, as ever.
 *
 * Seen to fail first: with POSESTUDIO_ENV_PREFILTER_POINT=1 (the old reading) the sun's checks
 * fail. Compiles scene/environment.cpp alone; no Qt, no Vulkan. CTest: environment-check. Exit
 * code = number of failed checks (never 0 when none ran).
 *
 * And a Radiance file is read as the render engine reads it (radiancefile.h): an RGBE texel is
 * m * 2^(e - 136), as OpenImageIO reads it, not stb_image's (m + 0.5) * 2^(e - 136) since its
 * 2.31 — the half step taken back off exactly, for every mantissa and exponent, and a file
 * written here read back texel for texel. Seen to fail first with the correction taken out.
 */

#include "environment.h"

#include "checktool.h"
#include "radiancefile.h"


#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

using pose::EnvironmentImage;
using pose::PrefilteredSpecular;

namespace {

using checktool::check;
using checktool::note;
using checktool::section;

constexpr float kPi = 3.14159265358979323846f;

// The panorama's direction at (theta from +Y, phi) — environment.cpp's mapping (EnvironmentImage::sample).
glm::vec3 dirFromAngles(float theta, float phi) {
    const float s = std::sin(theta);
    return glm::vec3(s * std::sin(phi), std::cos(theta), -s * std::cos(phi));
}

// The cube's layout (rendering/ibldata.h, environment.cpp's cubeDir): face, then u, v in [-1, 1].
glm::vec3 cubeDir(int face, float u, float v) {
    switch (face) {
        case 0: return glm::normalize(glm::vec3(1.0f, -v, -u));
        case 1: return glm::normalize(glm::vec3(-1.0f, -v, u));
        case 2: return glm::normalize(glm::vec3(u, 1.0f, v));
        case 3: return glm::normalize(glm::vec3(u, -1.0f, -v));
        case 4: return glm::normalize(glm::vec3(u, -v, 1.0f));
        default: return glm::normalize(glm::vec3(-u, -v, -1.0f));
    }
}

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

float luminance(const glm::vec3& c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }

// A panorama: a soft sky (brighter overhead, a dim ground), and where `sunRadiance` > 0 a sun of
// `sunRadiusDeg` at `sun` — a few texels of a 1024-wide panorama, carrying several times the
// sky's light, as a photographed sun does.
EnvironmentImage makePanorama(const glm::vec3& sun, float sunRadiusDeg, float sunRadiance) {
    EnvironmentImage env;
    env.width = 1024;
    env.height = 512;
    env.pixels.resize(static_cast<std::size_t>(env.width) * env.height);
    const float cosSun = std::cos(sunRadiusDeg * kPi / 180.0f);
    for (int y = 0; y < env.height; ++y) {
        for (int x = 0; x < env.width; ++x) {
            const glm::vec3 d = dirFromAngles((y + 0.5f) / env.height * kPi, (x + 0.5f) / env.width * 2.0f * kPi);
            glm::vec3 c = d.y > 0.0f ? glm::vec3(0.25f, 0.32f, 0.45f) * (0.6f + 0.8f * d.y) : glm::vec3(0.12f, 0.10f, 0.08f);
            if (sunRadiance > 0.0f && glm::dot(d, sun) >= cosSun) {
                c = glm::vec3(sunRadiance, sunRadiance * 0.95f, sunRadiance * 0.85f);
            }
            env.pixels[static_cast<std::size_t>(y) * env.width + x] = c;
        }
    }
    return env;
}

// The EXACT lobe average the bake estimates (split sum, view along the normal): every panorama
// texel weighted by GGX's D(h) n.l and the solid angle it spans.
struct Exact {
    std::vector<glm::vec3> dirs;
    std::vector<float>     solidAngles;
    std::vector<glm::vec3> radiance;

    explicit Exact(const EnvironmentImage& env) {
        const std::size_t count = static_cast<std::size_t>(env.width) * env.height;
        dirs.resize(count);
        solidAngles.resize(count);
        radiance = env.pixels;
        for (int y = 0; y < env.height; ++y) {
            const float theta = (y + 0.5f) / env.height * kPi;
            const float omega = (2.0f * kPi / env.width) * (kPi / env.height) * std::sin(theta);
            for (int x = 0; x < env.width; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * env.width + x;
                dirs[i] = dirFromAngles(theta, (x + 0.5f) / env.width * 2.0f * kPi);
                solidAngles[i] = omega;
            }
        }
    }

    glm::vec3 at(const glm::vec3& n, float roughness) const {
        const double alpha2 = std::pow(static_cast<double>(roughness), 4.0);
        glm::dvec3   sum(0.0);
        double       weight = 0.0;
        for (std::size_t i = 0; i < dirs.size(); ++i) {
            const double ndl = glm::dot(dirs[i], n);
            if (ndl <= 0.0) {
                continue;
            }
            const glm::vec3 h = glm::normalize(dirs[i] + n);
            const double    ndh = glm::dot(h, n);
            const double    denom = ndh * ndh * (alpha2 - 1.0) + 1.0;
            const double    w = alpha2 / (kPi * denom * denom) * ndl * solidAngles[i];
            sum += glm::dvec3(radiance[i]) * w;
            weight += w;
        }
        return glm::vec3(sum / weight);
    }
};

glm::vec3 texelOf(const PrefilteredSpecular& map, int face, int mip, int x, int y) {
    const int size = std::max(1, map.baseSize >> mip);
    return glm::vec3(map.faces[static_cast<std::size_t>(face)][static_cast<std::size_t>(mip)][static_cast<std::size_t>(y) * size + x]);
}

// Holds the rough mips of @p map to the exact average: along the row of the sun's face that runs
// through it (texels from on the sun to far off it), and the brightest texel of each mip against
// the exact value at the sun (the old map's hot dots were hundreds of times above it).
void checkAgainstExact(const char* what, const EnvironmentImage& env, const PrefilteredSpecular& map, const glm::vec3& sun,
                       bool hasSun, float tolerance = 0.10f) {
    char within[64];
    std::snprintf(within, sizeof within, "within %.0f %%", tolerance * 100.0f);
    const Exact exact(env);
    float       u = 0.0f;
    float       v = 0.0f;
    const int   face = cubeFaceUv(sun, u, v);
    for (int mip = 1; mip < map.mipCount; ++mip) {
        const float roughness = static_cast<float>(mip) / (map.mipCount - 1);
        const int   size = std::max(1, map.baseSize >> mip);
        const int   row = std::clamp(static_cast<int>((v + 1.0f) * 0.5f * size), 0, size - 1);
        float       worstRatio = 1.0f;
        float       worstAngle = 0.0f;
        float       worstExact = 0.0f;
        float       worstMap = 0.0f;
        for (int x = 0; x < size; ++x) {
            const glm::vec3 d = cubeDir(face, -1.0f + (x + 0.5f) * 2.0f / size, -1.0f + (row + 0.5f) * 2.0f / size);
            const float     want = luminance(exact.at(d, roughness));
            const float     got = luminance(texelOf(map, face, mip, x, row));
            const float     ratio = got / std::max(want, 1e-6f);
            if (std::abs(std::log(ratio)) > std::abs(std::log(worstRatio))) {
                worstRatio = ratio;
                worstAngle = std::acos(std::clamp(glm::dot(d, sun), -1.0f, 1.0f)) * 180.0f / kPi;
                worstExact = want;
                worstMap = got;
            }
        }
        char detail[160];
        std::snprintf(detail, sizeof detail, "worst %.2f x exact (%.3g against %.3g, %.1f deg from %s)", worstRatio, worstMap,
                      worstExact, worstAngle, hasSun ? "the sun" : "the reference direction");
        check(worstRatio > 1.0f - tolerance && worstRatio < 1.0f + tolerance,
              std::string(what) + ": roughness " + std::to_string(roughness).substr(0, 4) + ", a row through it: every texel " + within +
                  " of the exact lobe average",
              detail);

        // The BRIGHTEST texel of the whole mip, against the exact value at its own direction: the
        // old map's hot dots were each many times what their direction's lobe holds.
        float brightest = 0.0f;
        glm::vec3 brightestDir(0.0f, 1.0f, 0.0f);
        for (int f = 0; f < 6; ++f) {
            for (int y = 0; y < size; ++y) {
                for (int x = 0; x < size; ++x) {
                    const float lum = luminance(texelOf(map, f, mip, x, y));
                    if (lum > brightest) {
                        brightest = lum;
                        brightestDir = cubeDir(f, -1.0f + (x + 0.5f) * 2.0f / size, -1.0f + (y + 0.5f) * 2.0f / size);
                    }
                }
            }
        }
        const float there = luminance(exact.at(brightestDir, roughness));
        std::snprintf(detail, sizeof detail, "brightest texel %.3g, the exact value in its direction %.3g (%.2f x)", brightest, there,
                      brightest / there);
        check(brightest < (1.0f + tolerance) * there && brightest > (1.0f - tolerance) * there,
              std::string(what) + ": roughness " + std::to_string(roughness).substr(0, 4) + ", the mip's brightest texel " + within +
                  " of the exact value in its direction (no hot dots)",
              detail);
    }
}

void checkSun(const char* what, float thetaDeg, float phiDeg) {
    section(what);
    const glm::vec3        sun = dirFromAngles(thetaDeg * kPi / 180.0f, phiDeg * kPi / 180.0f);
    const EnvironmentImage env = makePanorama(sun, 0.6f, 40000.0f);
    const PrefilteredSpecular map = pose::prefilterSpecular(env);
    checkAgainstExact(what, env, map, sun, true);
}

void checkSmoothSky() {
    section("a smooth sky with no sun");
    const glm::vec3        reference = dirFromAngles(60.0f * kPi / 180.0f, 30.0f * kPi / 180.0f);
    const EnvironmentImage env = makePanorama(reference, 0.0f, 0.0f);
    const PrefilteredSpecular map = pose::prefilterSpecular(env);
    checkAgainstExact("a smooth sky", env, map, reference, false);
}

void checkMirrorMip() {
    section("the mirror mip");
    const glm::vec3        sun = dirFromAngles(60.0f * kPi / 180.0f, 30.0f * kPi / 180.0f);
    const EnvironmentImage env = makePanorama(sun, 0.6f, 40000.0f);
    const PrefilteredSpecular map = pose::prefilterSpecular(env);
    bool same = true;
    for (int face = 0; face < 6 && same; ++face) {
        for (int y = 0; y < map.baseSize && same; ++y) {
            for (int x = 0; x < map.baseSize && same; ++x) {
                const glm::vec3 d = cubeDir(face, -1.0f + (x + 0.5f) * 2.0f / map.baseSize, -1.0f + (y + 0.5f) * 2.0f / map.baseSize);
                same = texelOf(map, face, 0, x, y) == env.sample(d);
            }
        }
    }
    check(same, "roughness 0 (a mirror) is the panorama itself, texel for texel");
}

// A PANORAMA WITH TEXELS THAT ARE NO LIGHT (a NaN, an infinity, a negative value: a renderer's
// clipped sun) is baked from its CLEANED pixels — and hands those pixels back, for a render engine
// that would otherwise read the file and its bad texels with it. A clean one hands back none.
void checkCleanedPixels() {
    section("a panorama with texels that are no light");
    const glm::vec3  sun = dirFromAngles(60.0f * kPi / 180.0f, 30.0f * kPi / 180.0f);
    EnvironmentImage env = makePanorama(sun, 0.6f, 400.0f);
    const pose::BakedEnvironment clean = pose::bakeEnvironment(env);
    check(clean.sanitizedTexels == 0 && !clean.cleanedPixels, "a clean panorama is baked as it is, and keeps no second copy");
    const std::size_t nanAt = env.pixels.size() / 3;
    const std::size_t infAt = env.pixels.size() / 2 + 7;
    const std::size_t negativeAt = env.pixels.size() - 5;
    const glm::vec3   untouched = env.pixels[nanAt + 1];
    env.pixels[nanAt] = glm::vec3(std::nanf(""), 1.0f, 1.0f);
    env.pixels[infAt] = glm::vec3(1.0f, std::numeric_limits<float>::infinity(), 1.0f);
    env.pixels[negativeAt] = glm::vec3(1.0f, 1.0f, -3.0f);
    const pose::BakedEnvironment baked = pose::bakeEnvironment(env);
    check(baked.sanitizedTexels == 3, "three such texels are counted");
    const bool kept = baked.cleanedPixels && baked.cleanedWidth == env.width && baked.cleanedHeight == env.height &&
                      baked.cleanedPixels->size() == env.pixels.size();
    check(kept, "the cleaned panorama is handed back, at the panorama's size");
    if (kept) {
        bool finite = true;
        for (const glm::vec3& texel : *baked.cleanedPixels) {
            finite = finite && std::isfinite(texel.x) && std::isfinite(texel.y) && std::isfinite(texel.z) && texel.x >= 0.0f &&
                     texel.y >= 0.0f && texel.z >= 0.0f;
        }
        check(finite, "every texel of it is light: finite, and not negative");
        check((*baked.cleanedPixels)[nanAt + 1] == untouched, "a texel beside a bad one is as the file has it (not normalized, not blurred)");
    }
    check(std::isfinite(baked.luminanceScale) && baked.luminanceScale > 0.0f, "the factor a render engine lights by is a number");
}

// --report: a REAL panorama (.hdr), normalized as the application's bake normalizes it, baked
// (timed), and held to the exact average along a row through its brightest texel.
int reportPanorama(const char* path) {
    int    w = 0;
    int    h = 0;
    float* data = pose::loadRadianceRgb(path, &w, &h);
    if (data == nullptr) {
        std::fprintf(stderr, "cannot read %s (a Radiance .hdr is read)\n", path);
        return 2;
    }
    EnvironmentImage env;
    env.width = w;
    env.height = h;
    env.pixels.resize(static_cast<std::size_t>(w) * h);
    for (std::size_t i = 0; i < env.pixels.size(); ++i) {
        env.pixels[i] = glm::vec3(data[3 * i], data[3 * i + 1], data[3 * i + 2]);
    }
    pose::freeRadiance(data);
    pose::normalizeEnvironmentLuminance(env, pose::kEnvironmentAverageLuminance);
    std::size_t brightestAt = 0;
    int         bright = 0;
    for (std::size_t i = 0; i < env.pixels.size(); ++i) {
        const float lum = luminance(env.pixels[i]);
        bright += lum > 16.0f * pose::kEnvironmentAverageLuminance ? 1 : 0;
        if (lum > luminance(env.pixels[brightestAt])) {
            brightestAt = i;
        }
    }
    const int  bx = static_cast<int>(brightestAt % static_cast<std::size_t>(w));
    const int  by = static_cast<int>(brightestAt / static_cast<std::size_t>(w));
    const auto start = std::chrono::steady_clock::now();
    const PrefilteredSpecular map = pose::prefilterSpecular(env);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    section(path);
    note("%d x %d, the brightest texel %.0f x the average, %d texels over 16 x the average; prefiltered in %.0f ms", w, h,
         luminance(env.pixels[brightestAt]) / pose::kEnvironmentAverageLuminance, bright, ms);
    const glm::vec3 brightest = dirFromAngles((by + 0.5f) / h * kPi, (bx + 0.5f) / w * 2.0f * kPi);
    // (A real panorama is held to 15 %: on the built-in library's 35 the worst texel of such a row
    // is 11 % off exact at the roughness levels the viewport reads, 13 % on one; the old reading
    // was off by a factor of up to a few hundred.)
    checkAgainstExact("the panorama", env, map, brightest, true, 0.15f);
    return checktool::finish();
}

// A RADIANCE FILE READ AS THE RENDER ENGINE READS IT. The render engine is handed the panorama's
// FILE and decodes it with OpenImageIO, which reads an RGBE texel as m * 2^(e - 136); stb_image
// reads it as (m + 0.5) * 2^(e - 136) since its 2.31, and the viewport would then show, and
// normalize the render by, a panorama half a step brighter than the one rendered.
void checkRadianceFile() {
    section("a Radiance file read as the render engine reads it");
    note("the stb_image compiled in %s the half step", pose::radianceDecoderAddsHalfStep() ? "adds" : "does not add");

    // Every value of every texel, as stb computes it with the half step: back to m * 2^(e-136).
    int wrong = 0;
    for (int e = 1; e < 256; ++e) {
        const float scale = static_cast<float>(std::ldexp(1.0, e - 136));
        for (int m = 0; m < 256; ++m) {
            const float withHalf = (static_cast<float>(m) + 0.5f) * scale;
            if (pose::radianceWithoutHalfStep(withHalf) != static_cast<float>(m) * scale) {
                ++wrong;
            }
        }
    }
    check(wrong == 0, "(m + 0.5) * 2^(e - 136) back to m * 2^(e - 136) exactly, for every mantissa and exponent",
          std::to_string(wrong) + " of 65280 wrong");
    check(pose::radianceWithoutHalfStep(0.0f) == 0.0f, "zero stays zero");

    // A file of six texels: a scale of one, the largest mantissa, the smallest exponent (values
    // below a float's normal range), a texel of exponent 0 (black), and two more.
    const unsigned char texels[6][4] = {{128, 64, 1, 136}, {255, 0, 7, 140}, {1, 2, 3, 1},
                                        {0, 0, 0, 0},     {200, 100, 50, 129}, {17, 250, 0, 200}};
    checktool::TempDir folder("radiance");
    if (!folder.valid()) {
        return;
    }
    const std::filesystem::path file = folder.file("six texels.hdr");
    {
        std::ofstream out(file, std::ios::binary);
        out << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 3\n";
        out.write(reinterpret_cast<const char*>(texels), sizeof texels);
    }
    int    w = 0;
    int    h = 0;
    float* rgb = pose::loadRadianceRgb(file.u8string().c_str(), &w, &h);
    if (!check(rgb != nullptr && w == 3 && h == 2, "a 3 x 2 Radiance file written here reads back")) {
        pose::freeRadiance(rgb);
        return;
    }
    int         off = 0;
    std::string first;
    for (int t = 0; t < 6; ++t) {
        const int   e = texels[t][3];
        const float scale = e == 0 ? 0.0f : static_cast<float>(std::ldexp(1.0, e - 136));
        for (int c = 0; c < 3; ++c) {
            const float want = static_cast<float>(texels[t][c]) * scale;
            if (rgb[3 * t + c] != want) {
                if (off++ == 0) {
                    first = "texel " + std::to_string(t) + " channel " + std::to_string(c) + ": " + std::to_string(rgb[3 * t + c]) +
                            " for " + std::to_string(want);
                }
            }
        }
    }
    check(off == 0, "every texel is m * 2^(e - 136), as OpenImageIO reads it (no half step)", first);
    pose::freeRadiance(rgb);
}

const char* const kUsage =
    "usage: PoseStudioEnvironmentCheck                     the checks of the environment's reflection map (CTest environment-check)\n"
    "       PoseStudioEnvironmentCheck --report <file.hdr>  a real panorama baked (timed) and held to the exact lobe average\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {{"--report", 1}}, kUsage); code >= 0) {
        return code;
    }
    if (argc > 2 && std::string(argv[1]) == "--report") {
        return reportPanorama(argv[2]);
    }
    checkSun("a sun 30 degrees over the horizon", 60.0f, 30.0f);
    checkSun("a sun 6 degrees from the zenith", 6.0f, 200.0f);
    checkSmoothSky();
    checkMirrorMip();
    checkCleanedPixels();
    checkRadianceFile();
    return checktool::finish();
}
