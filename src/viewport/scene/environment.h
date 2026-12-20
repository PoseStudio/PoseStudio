// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file environment.h
 * @brief The lighting environment: an equirectangular HDR radiance image plus the baked
 *        image-based-lighting (IBL) data derived from it.
 *
 * PoseStudio lights the viewport with IBL rather than a hand-tuned analytic rig: a whole
 * environment illuminates the subject, giving soft wrap light, a natural rim, and (with the
 * prefiltered maps) real glossy reflections that stay consistent as the camera orbits. The
 * default environment is generated procedurally (a neutral studio) so no HDR asset needs to
 * ship; a real `.hdr`/`.exr` panorama can replace it. This file owns the *CPU* side — the source
 * radiance image and the bakes computed from it: spherical-harmonic diffuse irradiance, the
 * GGX-prefiltered specular cubemap, and the BRDF LUT. Pure std + GLM: no Qt, no Vulkan.
 */

#ifndef ENVIRONMENT_H
#define ENVIRONMENT_H

#include "ibldata.h" // PrefilteredSpecular + BrdfLut: the bake products the GPU layer uploads

#include <glm/glm.hpp>

#include <array>
#include <memory>
#include <vector>

namespace pose {

/// Equirectangular HDR radiance image (linear RGB; values may exceed 1 for lights). Row 0 is the
/// +Y pole, u wraps around the azimuth. All IBL bakes are computed from one of these.
struct EnvironmentImage {
    int                    width  = 0;
    int                    height = 0;
    std::vector<glm::vec3> pixels; ///< width*height, row-major.

    const glm::vec3& texel(int x, int y) const { return pixels[static_cast<std::size_t>(y) * width + x]; }
    /// Bilinear lookup along a world-space direction (need not be normalized). Wraps in u, clamps in v.
    glm::vec3 sample(const glm::vec3& dir) const;
};

/// Builds a neutral studio environment procedurally (soft overhead softbox + graded surround + a
/// dim warm floor bounce), so the default lighting needs no shipped HDR. Values are HDR (the
/// softbox and key exceed 1) so the environment actually drives the exposure, not just tints ambient.
EnvironmentImage generateStudioEnvironment(int width = 512, int height = 256);

/// Scales @p env so its solid-angle-weighted average luminance equals @p targetAverageLuminance.
/// Different HDRIs (a bright outdoor sky vs. a dim interior) otherwise light the subject at wildly
/// different exposures; normalizing here makes the *diffuse* result predictable and HDRI-independent,
/// so a single exposure control then dials the final brightness. No-op for an empty/black image.
/// Returns the factor the pixels were multiplied by (1 for the no-op cases): a renderer that
/// reads the panorama's FILE itself lights by the same amount with it.
float normalizeEnvironmentLuminance(EnvironmentImage& env, float targetAverageLuminance);

/// Makes every texel of @p env that holds no light BLACK — a NaN or an infinity in any channel
/// (an .exr written by a renderer carries them: a clipped sun, a division by nothing) — and
/// brings a negative channel up to 0; returns how many texels it changed. One such texel
/// otherwise turns the whole bake to NaN (see bakeEnvironment, which calls this first). A clean
/// image is left bit for bit as it is.
int sanitizeEnvironment(EnvironmentImage& env);

/// The average luminance every environment is normalized to before it lights the viewport.
constexpr float kEnvironmentAverageLuminance = 0.5f;

/// Nine RGB spherical-harmonic coefficients (the L_lm projections of the environment radiance,
/// solid-angle weighted). Evaluated in the shader to reconstruct per-normal diffuse irradiance —
/// exact for a Lambertian response and cheaper than sampling an irradiance cubemap.
struct EnvironmentSH {
    std::array<glm::vec3, 9> c{};
};

/// Projects @p env's radiance onto the first 9 real SH basis functions. The returned coefficients
/// are the raw L_lm; the shader folds in the cosine-lobe convolution constants when it reconstructs
/// irradiance E(n), so the CPU side stays a plain projection.
EnvironmentSH projectIrradianceSH(const EnvironmentImage& env);

/// Prefilters @p env into a specular cubemap (PrefilteredSpecular — see rendering/ibldata.h, the
/// GPU layer's upload contract). @p baseSize is the mip-0 face resolution; @p mipCount the
/// roughness levels. @p samples is the GGX importance-sample count for the rough mips. Mip 0 is
/// the panorama itself (a mirror); each rough mip is the panorama averaged over a GGX lobe: its
/// bright lights (a sun, a window: what is over twice the average) summed exactly, the rest by
/// filtered importance sampling from a cube map of the panorama with its mip chain — within a
/// few percent of the exact average, where point samples of the full-resolution panorama made a
/// sun a scatter of hot dots (tools/environment holds it so). POSESTUDIO_ENV_PREFILTER_POINT=1
/// is the old point-sampled bake.
PrefilteredSpecular prefilterSpecular(const EnvironmentImage& env, int baseSize = 128, int mipCount = 5,
                                      int samples = 128);

/// Numerically integrates the environment BRDF (the other half of split-sum) into a @p size × @p size
/// LUT (BrdfLut, ibldata.h) with @p samples per texel — the GGX scale and bias, and beside them the
/// sheen lobe's directional albedo. Environment-independent, so it's baked once.
BrdfLut integrateBrdfLut(int size = 128, int samples = 512);

/// The CPU-baked, view-independent IBL products for one environment — SH diffuse irradiance and the
/// prefiltered specular cubemap — ready for GPU upload. Produced off the render thread by
/// bakeEnvironment() and consumed on the render thread by Scene::applyBakedEnvironment(); the
/// environment-independent BRDF LUT is baked (and cached) separately, so it isn't carried here.
struct BakedEnvironment {
    EnvironmentSH       sh;
    PrefilteredSpecular specular;
    // The environment's dominant light direction (unit vector TO the light, in unrotated
    // environment space), from the luminance-weighted linear SH band — the direction a single
    // directional light best approximating the environment would shine from. `dominantStrength`
    // is |L1|/L0 (0 = perfectly uniform sky, higher = more directional); consumers should ignore
    // the direction below ~0.1 (an overcast/indoor environment has no meaningful "sun").
    glm::vec3           dominantDir{0.0f, 1.0f, 0.0f};
    float               dominantStrength = 0.0f;
    /// The factor the source image was normalized by (normalizeEnvironmentLuminance).
    float               luminanceScale = 1.0f;
    /// How many texels of the source held no light and were made black before the bake
    /// (sanitizeEnvironment): 0 for a clean panorama. For the caller's log — the picture is lit
    /// by the rest of the image either way.
    int                 sanitizedTexels = 0;
    /// THE CLEANED PANORAMA, kept only when there was something to clean (sanitizedTexels > 0):
    /// its pixels as sanitized, before the normalization, `cleanedWidth` × `cleanedHeight`. A
    /// render engine reads a panorama's FILE itself — and would read the texels that are no light
    /// with it (a NaN in a path tracer's light table is a black or blotched render): for such a
    /// file the caller hands the engine these pixels instead. Null for a clean panorama, whose
    /// file is as good.
    std::shared_ptr<const std::vector<glm::vec3>> cleanedPixels;
    int                 cleanedWidth = 0;
    int                 cleanedHeight = 0;
};

/// Cleans @p env of texels that hold no light (sanitizeEnvironment), normalizes its brightness
/// (so any HDRI lights at a consistent exposure) and bakes its SH irradiance + prefiltered
/// specular. Pure CPU (no Vulkan, no Qt) — safe to run on a worker thread,
/// which is how interactive HDRI switches stay off the UI thread. Takes @p env by value: it normalizes
/// its own copy, so the caller's image (and other threads) are untouched.
BakedEnvironment bakeEnvironment(EnvironmentImage env);

} // namespace pose

#endif // ENVIRONMENT_H
