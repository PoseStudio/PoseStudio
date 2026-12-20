// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file colorcurves.h
 * @brief The display curves, once: the sRGB transfer function both ways and the ACES tonemap
 *        fit the viewport's PBR mode ends with, both ways too — and the two smallest helpers of
 *        color arithmetic, a value held to 0..1 and a linear color's luminance.
 *
 * Small pure functions that several places need and had each typed out — a color constant of a
 * MaterialX document made linear, a material ball's maps and its finished pixels, a render's
 * display picture. They are in a namespace of their own (pose::colorcurves) so that this
 * header can be included beside a file's older, local copy of one of them without a clash;
 * bring a name in with a using-declaration where it is used.
 *
 * std-only and Qt-free, like everything in util/.
 */

#ifndef COLORCURVES_H
#define COLORCURVES_H

#include <algorithm>
#include <cmath>

namespace pose {
namespace colorcurves {

/// @p v held to 0..1. (A value that is no number comes back as it is: test with std::isfinite
/// where that matters.)
inline float clamp01(float v) {
    return std::clamp(v, 0.0f, 1.0f);
}

/// The luminance of a LINEAR color: the Rec. 709 weights — the ones the shaders' `luminance`
/// uses (shaders/include/color.glsl); change them together. Summed red first, as glm::dot of the
/// color with the three weights sums them, so a caller that wrote that dot gets the same bits.
constexpr float kLuminance709R = 0.2126f;
constexpr float kLuminance709G = 0.7152f;
constexpr float kLuminance709B = 0.0722f;
inline float luminance709(float r, float g, float b) {
    return r * kLuminance709R + g * kLuminance709G + b * kLuminance709B;
}
/// The same of anything with x, y and z (a glm::vec3 — this header itself stays std-only).
template <typename Color> float luminance709(const Color& c) {
    return luminance709(c.x, c.y, c.z);
}

/// A display (sRGB-encoded) value as linear light. Not clamped: a value outside 0..1 goes
/// through the curve as it is.
inline float srgbToLinear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

/// Linear light as a display (sRGB-encoded) value, clamped to 0..1 first.
inline float linearToSrgb(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

/// The ACES fit's constants: y = x (a x + b) / (x (c x + d) + e) — shaders/include/color.glsl's
/// tonemapACES spells the same five; change them together.
constexpr float kAcesA = 2.51f;
constexpr float kAcesB = 0.03f;
constexpr float kAcesC = 2.43f;
constexpr float kAcesD = 0.59f;
constexpr float kAcesE = 0.14f;

/// The display transform the viewport's PBR mode ends with: the ACES fit of
/// shaders/include/color.glsl (tonemapACES), on one channel.
inline float tonemapAces(float x) {
    x = std::max(x, 0.0f);
    return std::clamp((x * (kAcesA * x + kAcesB)) / (x * (kAcesC * x + kAcesD) + kAcesE), 0.0f, 1.0f);
}

/// The fit's INVERSE: the linear value tonemapAces shows as @p y (0..1; the caller clamps).
/// y = x (a x + b) / (x (c x + d) + e)  ->  (a - c y) x² + (b - d y) x - e y = 0, the root that
/// is not negative. (a - c y is at least 0.08 on 0..1: the fit tops out a little over one.)
/// A render's composite takes a display picture back into linear light with it
/// (render/splatcomposite.cpp, displayDecode).
inline float tonemapAcesInverse(float y) {
    const float qa = kAcesA - kAcesC * y;
    const float qb = kAcesB - kAcesD * y;
    const float qc = -kAcesE * y;
    return (-qb + std::sqrt(std::max(qb * qb - 4.0f * qa * qc, 0.0f))) / (2.0f * qa);
}

} // namespace colorcurves
} // namespace pose

#endif // COLORCURVES_H
