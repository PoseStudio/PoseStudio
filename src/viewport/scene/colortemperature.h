// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file colortemperature.h
 * @brief A COLOR TEMPERATURE in kelvin as a color: the black body's, the one rule a light's
 *        Temperature, the headlamp's and a camera's white balance share.
 *
 * The scene is NEUTRAL at kNeutralTemperatureK (5500 K, daylight): a light set to it is white, a
 * camera set to it changes no colour. A light set lower is warmer — a tungsten lamp's 3200 K
 * orange, a candle's 1900 K deep amber — and higher, cooler — an overcast sky's 7500 K blue; a
 * camera set to a light's temperature takes that light for white (cameralook.h's
 * whiteBalanceGains is this colour's inverse). What a light gives is its GEL — the colour of the
 * filter over it, white by default — times the colour of its temperature.
 *
 * Qt-free (std + GLM).
 */

#ifndef COLORTEMPERATURE_H
#define COLORTEMPERATURE_H

#include <glm/glm.hpp>

#include <algorithm>

namespace pose {

/// The temperature the scene is neutral at: a light of it is white.
inline constexpr float kNeutralTemperatureK = 5500.0f;
/// The range every reader holds a temperature to (the black body fit below holds from 1667 K).
inline constexpr float kTemperatureMinK = 1700.0f;
inline constexpr float kTemperatureMaxK = 15000.0f;

/// The chromaticity of a black body at @p kelvin (Kim et al.'s cubic fit of the Planckian locus,
/// 1667 K .. 25000 K), as linear sRGB at a luminance of 1.
inline glm::vec3 blackBodyRgb(float kelvin) {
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

/// The colour a light of @p kelvin gives, against the scene's neutral: white — (1, 1, 1),
/// exactly — at kNeutralTemperatureK, else the black body's colour over the neutral one's at a
/// luminance of 1 (a warmer light is no darker, only warmer).
inline glm::vec3 temperatureColor(float kelvin) {
    if (kelvin == kNeutralTemperatureK) {
        return glm::vec3(1.0f); // exactly: a light as it is made is white
    }
    glm::vec3   color = blackBodyRgb(std::clamp(kelvin, kTemperatureMinK, kTemperatureMaxK)) / blackBodyRgb(kNeutralTemperatureK);
    const float luminance = 0.2126f * color.r + 0.7152f * color.g + 0.0722f * color.b;
    color /= std::max(luminance, 1.0e-4f);
    return glm::clamp(color, glm::vec3(0.0f), glm::vec3(8.0f));
}

/// What a light of gel @p gel (linear rgb) at @p kelvin gives: the gel times its temperature's colour.
inline glm::vec3 gelAtTemperature(const glm::vec3& gel, float kelvin) {
    return glm::max(gel, glm::vec3(0.0f)) * temperatureColor(kelvin);
}

} // namespace pose

#endif // COLORTEMPERATURE_H
