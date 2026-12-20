// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file toonsettings.cpp
 * @brief The cartoon renderer's field tables, its styles and its ranges. See toonsettings.h.
 */

#include "toonsettings.h"

#include "colorcurves.h" // the sRGB decode, the Rec. 709 luminance

#include <algorithm>
#include <cmath>

namespace pose {

namespace {

/// A display (sRGB) color as the linear one the settings hold — the styles below are written as
/// the colors one sees.
glm::vec3 fromDisplay(float r, float g, float b) {
    using colorcurves::srgbToLinear;
    return glm::vec3(srgbToLinear(r), srgbToLinear(g), srgbToLinear(b));
}

bool sameColor(const glm::vec3& a, const glm::vec3& b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

} // namespace

bool toonGateOpen(const ToonSettings& settings, ToonGate gate) {
    switch (gate) {
    case ToonGate::None:
        return true;
    case ToonGate::Lines:
        return settings.lines;
    case ToonGate::Pattern:
        return settings.pattern != static_cast<int>(ToonPattern::Solid);
    case ToonGate::IrisCustom:
        return settings.irisCustom;
    }
    return true;
}

// The scalar settings, in the tab's order. (min / max in the member's units; display = what the
// tab multiplies by; step and decimals in display units; then, where they are not the defaults,
// whether the setting is a whole count and the switch its row is greyed with.)
const ToonField kToonFields[kToonFieldCount] = {
    {"cartoon",        &ToonSettings::cartoon,        0.0f,  1.0f,  100.0f, 1.0f,  0},
    {"colorMerge",     &ToonSettings::colorMerge,     0.0f,  1.0f,  100.0f, 1.0f,  0},
    {"saturation",     &ToonSettings::saturation,     0.0f,  2.0f,  100.0f, 1.0f,  0},
    {"boldFeatures",   &ToonSettings::boldFeatures,   0.0f,  1.0f,  100.0f, 1.0f,  0},
    {"steps",          &ToonSettings::steps,          1.0f,  5.0f,  1.0f,   1.0f,  0, true},
    {"shadowSize",     &ToonSettings::shadowSize,     0.0f,  1.0f,  100.0f, 1.0f,  0},
    {"softness",       &ToonSettings::softness,       0.0f,  1.0f,  100.0f, 1.0f,  0},
    {"shadowStrength", &ToonSettings::shadowStrength, 0.0f,  1.0f,  100.0f, 1.0f,  0},
    {"castShadows",    &ToonSettings::castShadows,    0.0f,  1.0f,  100.0f, 1.0f,  0},
    {"highlights",     &ToonSettings::highlights,     0.0f,  1.0f,  100.0f, 1.0f,  0},
    {"rim",            &ToonSettings::rim,            0.0f,  1.0f,  100.0f, 1.0f,  0},
    {"patternScale",   &ToonSettings::patternScale,   0.25f, 4.0f,  100.0f, 5.0f,  0, false, ToonGate::Pattern},
    {"patternAngle",   &ToonSettings::patternAngle,   0.0f,  180.0f, 1.0f,  1.0f,  0, false, ToonGate::Pattern},
    {"lineWidth",      &ToonSettings::lineWidth,      0.25f, 12.0f, 1.0f,   0.1f,  1, false, ToonGate::Lines},
    {"lineTint",       &ToonSettings::lineTint,       0.0f,  1.0f,  100.0f, 1.0f,  0, false, ToonGate::Lines},
    {"outline",        &ToonSettings::outline,        0.0f,  1.0f,  100.0f, 1.0f,  0, false, ToonGate::Lines},
    {"crease",         &ToonSettings::crease,         0.0f,  1.0f,  100.0f, 1.0f,  0, false, ToonGate::Lines},
    {"textureLines",   &ToonSettings::textureLines,   0.0f,  1.0f,  100.0f, 1.0f,  0, false, ToonGate::Lines},
    {"featureLines",   &ToonSettings::featureLines,   0.0f,  1.0f,  100.0f, 1.0f,  0, false, ToonGate::Lines},
    {"featureWidth",   &ToonSettings::featureWidth,   0.25f, 12.0f, 1.0f,   0.1f,  1, false, ToonGate::Lines},
    {"fill",           &ToonSettings::fill,           0.0f,  1.0f,  100.0f, 1.0f,  0},
    {"glow",           &ToonSettings::glow,           0.0f,  1.0f,  100.0f, 1.0f,  0},
};

const ToonField* toonField(const std::string& key) {
    for (const ToonField& field : kToonFields) {
        if (key == field.key) {
            return &field;
        }
    }
    return nullptr;
}

const ToonColor kToonColors[kToonColorCount] = {
    {"shadowTint", &ToonSettings::shadowTint},
    {"lineColor", &ToonSettings::lineColor, ToonGate::Lines},
    {"paper", &ToonSettings::paper},
    {"irisColor", &ToonSettings::irisColor, ToonGate::IrisCustom},
};

const ToonColor* toonColor(const std::string& key) {
    for (const ToonColor& color : kToonColors) {
        if (key == color.key) {
            return &color;
        }
    }
    return nullptr;
}

bool ToonSettings::operator==(const ToonSettings& o) const {
    for (const ToonField& field : kToonFields) {
        if (this->*field.member != o.*field.member) {
            return false;
        }
    }
    for (const ToonColor& color : kToonColors) {
        if (!sameColor(this->*color.member, o.*color.member)) {
            return false;
        }
    }
    return pattern == o.pattern && lines == o.lines && paperBackground == o.paperBackground && irisCustom == o.irisCustom;
}

const char* const kToonPresetNames[kToonPresetCount] = {
    "Anime", "Classic Cel", "Soft Toon", "Flat Color", "Comic Book",
    "Ink Drawing", "Manga", "Pencil Sketch", "Noir", "Blueprint",
    "Pencil Drawing",
};

ToonSettings toonPreset(int index) {
    ToonSettings s; // 0 = Anime: the defaults
    switch (index) {
    case 1: // Classic Cel: the hand-painted cel — two hard tones under a bold black line.
        s.cartoon = 1.0f;
        s.softness = 0.0f;
        s.shadowStrength = 0.8f;
        s.shadowTint = fromDisplay(0.50f, 0.50f, 0.62f);
        s.highlights = 0.5f;
        s.rim = 0.0f;
        s.saturation = 1.15f;
        s.lineWidth = 2.2f;
        s.lineColor = fromDisplay(0.03f, 0.03f, 0.03f);
        s.lineTint = 0.0f;
        break;
    case 2: // Soft Toon: three tones with soft borders, colored lines, a little glow.
        s.cartoon = 0.6f;
        s.steps = 3.0f;
        s.softness = 0.3f;
        s.shadowStrength = 0.6f;
        s.shadowTint = fromDisplay(0.74f, 0.62f, 0.72f);
        s.highlights = 0.3f;
        s.rim = 0.35f;
        s.saturation = 1.05f;
        s.lineWidth = 1.2f;
        s.lineTint = 1.0f;
        s.glow = 0.25f;
        break;
    case 3: // Flat Color: no shading at all — the colors and the line.
        s.cartoon = 1.0f;
        s.steps = 1.0f;
        s.castShadows = 0.0f;
        s.highlights = 0.0f;
        s.rim = 0.0f;
        s.lineWidth = 1.8f;
        s.lineTint = 0.3f;
        break;
    case 4: // Comic Book: printed — halftone shadows, strong color, a heavy black line.
        s.cartoon = 1.0f;
        s.softness = 0.0f;
        s.shadowStrength = 0.8f;
        s.shadowTint = fromDisplay(0.45f, 0.42f, 0.66f);
        s.highlights = 0.6f;
        s.rim = 0.0f;
        s.saturation = 1.3f;
        s.pattern = static_cast<int>(ToonPattern::Halftone);
        s.lineWidth = 2.8f;
        s.lineColor = fromDisplay(0.02f, 0.02f, 0.02f);
        s.lineTint = 0.0f;
        s.textureLines = 0.45f;
        break;
    case 5: // Ink Drawing: lines alone on white paper.
        s.cartoon = 1.0f;
        s.fill = 0.0f;
        s.shadowStrength = 0.0f;
        s.highlights = 0.0f;
        s.rim = 0.0f;
        s.paperBackground = true;
        s.lineWidth = 1.6f;
        s.lineColor = fromDisplay(0.05f, 0.05f, 0.06f);
        s.lineTint = 0.0f;
        s.outline = 0.65f;
        s.crease = 0.5f;
        s.textureLines = 0.55f;
        break;
    case 6: // Manga: ink lines with screentone shadows.
        s.cartoon = 1.0f;
        s.fill = 0.0f;
        s.softness = 0.0f;
        s.shadowStrength = 1.0f;
        s.highlights = 0.0f;
        s.rim = 0.0f;
        s.pattern = static_cast<int>(ToonPattern::Halftone);
        s.patternScale = 0.8f;
        s.paperBackground = true;
        s.lineWidth = 1.8f;
        s.lineColor = fromDisplay(0.04f, 0.04f, 0.04f);
        s.lineTint = 0.0f;
        s.textureLines = 0.5f;
        break;
    case 7: // Pencil Sketch: graphite on warm paper, the shadows hatched.
        s.cartoon = 1.0f;
        s.fill = 0.0f;
        s.softness = 0.15f;
        s.shadowStrength = 0.75f;
        s.highlights = 0.0f;
        s.rim = 0.0f;
        s.pattern = static_cast<int>(ToonPattern::Hatching);
        s.paperBackground = true;
        s.paper = fromDisplay(0.95f, 0.93f, 0.88f);
        s.lineWidth = 1.2f;
        s.lineColor = fromDisplay(0.24f, 0.23f, 0.25f);
        s.lineTint = 0.0f;
        s.crease = 0.55f;
        s.textureLines = 0.5f;
        break;
    case 8: // Noir: black shadow shapes and a line, nothing between.
        s.cartoon = 1.0f;
        s.fill = 0.0f;
        s.softness = 0.0f;
        s.shadowSize = 0.56f;
        s.shadowStrength = 1.0f;
        s.highlights = 0.0f;
        s.rim = 0.0f;
        s.paperBackground = true;
        s.lineWidth = 1.8f;
        s.lineColor = fromDisplay(0.02f, 0.02f, 0.02f);
        s.lineTint = 0.0f;
        s.textureLines = 0.3f;
        break;
    case 9: // Blueprint: pale lines on blue.
        s.cartoon = 1.0f;
        s.fill = 0.0f;
        s.shadowStrength = 0.0f;
        s.highlights = 0.0f;
        s.rim = 0.0f;
        s.paperBackground = true;
        s.paper = fromDisplay(0.07f, 0.22f, 0.47f);
        s.lineWidth = 1.3f;
        s.lineColor = fromDisplay(0.86f, 0.93f, 1.0f);
        s.lineTint = 0.0f;
        s.crease = 0.6f;
        s.textureLines = 0.2f;
        break;
    case 10: // Pencil Drawing: the whole picture in graphite — what is lit left as paper, the
             // half tones and the shadows drawn in strokes that all run one way, darker the
             // deeper the shadow.
        s.cartoon = 1.0f;
        s.saturation = 0.0f;
        s.boldFeatures = 0.6f;
        s.steps = 5.0f;
        s.shadowSize = 0.56f;
        s.softness = 0.5f;
        s.shadowStrength = 0.85f;
        s.shadowTint = fromDisplay(0.42f, 0.42f, 0.42f);
        s.castShadows = 0.85f;
        s.highlights = 0.5f;
        s.rim = 0.25f;
        s.pattern = static_cast<int>(ToonPattern::Pencil);
        s.patternAngle = 50.0f;
        s.paperBackground = true;
        s.paper = fromDisplay(0.98f, 0.98f, 0.97f);
        s.lineWidth = 1.5f;
        s.lineColor = fromDisplay(0.20f, 0.20f, 0.21f);
        s.lineTint = 0.0f;
        s.crease = 0.5f;
        s.textureLines = 0.45f;
        s.featureLines = 0.55f;
        break;
    default:
        break;
    }
    return s;
}

ToonSettings toonStyle(int index, const ToonSettings& current) {
    ToonSettings style = toonPreset(index);
    style.irisCustom = current.irisCustom;
    style.irisColor = current.irisColor;
    return style;
}

int toonPresetOf(const ToonSettings& settings) {
    // (The eyes' settings are no part of a style: a style with the iris's color set is that style.)
    for (int i = 0; i < kToonPresetCount; ++i) {
        if (toonStyle(i, settings) == settings) {
            return i;
        }
    }
    return -1;
}

ToonSettings clampedToonSettings(ToonSettings s) {
    const auto finite = [](float v, float fallback) { return std::isfinite(v) ? v : fallback; };
    const ToonSettings defaults;
    for (const ToonField& field : kToonFields) {
        s.*field.member = std::clamp(finite(s.*field.member, defaults.*field.member), field.min, field.max);
    }
    s.steps = std::round(s.steps);
    for (const ToonColor& color : kToonColors) {
        glm::vec3& c = s.*color.member;
        for (int i = 0; i < 3; ++i) {
            c[i] = std::clamp(finite(c[i], (defaults.*color.member)[i]), 0.0f, 1.0f);
        }
    }
    s.pattern = std::clamp(s.pattern, 0, static_cast<int>(ToonPattern::Count) - 1);
    return s;
}

float toonPixelScale(float heightPx) {
    return std::max(heightPx / 1080.0f, 0.6f);
}

namespace {

/// @p color taken toward its own grey as far as the Saturation is under 1 (mesh.frag's weights).
glm::vec3 fadedWith(const glm::vec3& color, float saturation) {
    const float keep = std::clamp(saturation, 0.0f, 1.0f);
    const float grey = colorcurves::luminance709(color);
    return glm::mix(glm::vec3(grey), color, keep);
}

} // namespace

glm::vec3 toonInk(const ToonSettings& settings) {
    return fadedWith(settings.lineColor, settings.saturation);
}

glm::vec3 toonPaper(const ToonSettings& settings) {
    return fadedWith(settings.paper, settings.saturation);
}

} // namespace pose
