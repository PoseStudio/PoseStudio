// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materialoverlay.cpp
 * @brief The overlay's TABLES and non-trivial functions (materialoverlay.h): the blends',
 *        elements' and fields' names, the fields' display values and their setters, the hold of a
 *        file's overlay to its ranges — and, with the material's slots (materialparams.h), which
 *        slots an overlay paints into and what of a stack decides a slot's composite
 *        (overlayAffects, overlaySignature).
 *
 * In a .cpp for the reason materialparams.cpp gives: the two headers are plain-data contracts
 * most of the viewport includes. The PAINTING is overlaycompositor.cpp's. Qt-free: std + glm.
 */

#include "materialoverlay.h"

#include "materialparams.h" // MaterialMap; overlayAffects, overlaySignature
#include "materialrange.h"  // hold(): a value held to its range

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace pose {

// ============================================================================================
// NAMES — the blends', the elements', and a new overlay's own
// ============================================================================================

const char* overlayBlendName(OverlayBlend blend) {
    switch (blend) {
    case OverlayBlend::Multiply: return "multiply";
    case OverlayBlend::Normal: return "normal";
    case OverlayBlend::SoftLight: return "softlight";
    case OverlayBlend::Overlay: return "overlay";
    case OverlayBlend::Screen: return "screen";
    case OverlayBlend::Darken: return "darken";
    case OverlayBlend::Lighten: return "lighten";
    default: return "";
    }
}

bool overlayBlendByName(const std::string& name, OverlayBlend& out) {
    for (int i = 0; i < static_cast<int>(OverlayBlend::Count); ++i) {
        if (name == overlayBlendName(static_cast<OverlayBlend>(i))) {
            out = static_cast<OverlayBlend>(i);
            return true;
        }
    }
    return false;
}

const char* overlayElementName(OverlayElement element) {
    switch (element) {
    case OverlayElement::Color: return "color";
    case OverlayElement::Opacity: return "opacity";
    case OverlayElement::Metallic: return "metallic";
    case OverlayElement::Bump: return "bump";
    case OverlayElement::Normal: return "normal";
    case OverlayElement::Displacement: return "displacement";
    default: return "";
    }
}

bool overlayElementByName(const std::string& name, OverlayElement& out) {
    for (int i = 0; i < static_cast<int>(OverlayElement::Count); ++i) {
        if (name == overlayElementName(static_cast<OverlayElement>(i))) {
            out = static_cast<OverlayElement>(i);
            return true;
        }
    }
    return false;
}

int nextOverlayNumber(const std::vector<MaterialOverlay>& overlays, const std::string& prefix) {
    int number = static_cast<int>(overlays.size()) + 1;
    const auto taken = [&](int n) {
        const std::string name = prefix + " " + std::to_string(n);
        return std::any_of(overlays.begin(), overlays.end(), [&](const MaterialOverlay& o) { return o.name == name; });
    };
    while (taken(number)) {
        ++number;
    }
    return number;
}

// ============================================================================================
// THE CONTROLS AS FIELDS — display values, setters, the hold of a file's values, script names
// ============================================================================================

float overlayFieldValue(const MaterialOverlay& o, OverlayField field) {
    switch (field) {
    case OverlayField::Enabled: return o.enabled ? 1.0f : 0.0f;
    case OverlayField::Blend: return static_cast<float>(o.blend);
    case OverlayField::Opacity: return o.opacity * 100.0f;
    case OverlayField::Brightness: return o.brightness * 100.0f;
    case OverlayField::Contrast: return o.contrast * 100.0f;
    case OverlayField::Gamma: return o.gamma;
    case OverlayField::Hue: return o.hue;
    case OverlayField::Saturation: return o.saturation * 100.0f;
    case OverlayField::Gloss: return o.gloss * 100.0f;
    case OverlayField::BumpStrength: return o.bumpStrength * 100.0f;
    case OverlayField::NormalStrength: return o.normalStrength * 100.0f;
    case OverlayField::DisplacementStrength: return o.displacementStrength * 100.0f;
    case OverlayField::OffsetX: return o.offset.x * 100.0f;
    case OverlayField::OffsetY: return o.offset.y * 100.0f;
    case OverlayField::Rotation: return o.rotation;
    case OverlayField::Scale: return o.scale * 100.0f;
    case OverlayField::Metallic: return o.metallic * 100.0f;
    default: return 0.0f;
    }
}

void setOverlayField(MaterialOverlay& o, OverlayField field, float v) {
    if (!std::isfinite(v)) {
        return; // (what is no number sets nothing: std::clamp would hand a NaN through — see setMaterialField)
    }
    switch (field) {
    case OverlayField::Enabled: o.enabled = v >= 0.5f; break;
    case OverlayField::Blend:
        o.blend = static_cast<OverlayBlend>(std::clamp(static_cast<int>(std::lround(v)), 0, static_cast<int>(OverlayBlend::Count) - 1));
        break;
    case OverlayField::Opacity: o.opacity = std::clamp(v / 100.0f, 0.0f, 1.0f); break;
    case OverlayField::Brightness: o.brightness = std::clamp(v / 100.0f, -1.0f, 1.0f); break;
    case OverlayField::Contrast: o.contrast = std::clamp(v / 100.0f, -1.0f, 1.0f); break;
    case OverlayField::Gamma: o.gamma = std::clamp(v, 0.2f, 5.0f); break;
    case OverlayField::Hue: o.hue = std::clamp(v, -180.0f, 180.0f); break;
    case OverlayField::Saturation: o.saturation = std::clamp(v / 100.0f, -1.0f, 1.0f); break;
    case OverlayField::Gloss: o.gloss = std::clamp(v / 100.0f, -1.0f, 1.0f); break;
    case OverlayField::BumpStrength: o.bumpStrength = std::clamp(v / 100.0f, -4.0f, 4.0f); break;
    case OverlayField::NormalStrength: o.normalStrength = std::clamp(v / 100.0f, 0.0f, 4.0f); break;
    case OverlayField::DisplacementStrength: o.displacementStrength = std::clamp(v / 100.0f, -4.0f, 4.0f); break;
    // (A whole map either way: beyond it nothing of the overlay is left on the map.)
    case OverlayField::OffsetX: o.offset.x = std::clamp(v / 100.0f, -1.0f, 1.0f); break;
    case OverlayField::OffsetY: o.offset.y = std::clamp(v / 100.0f, -1.0f, 1.0f); break;
    case OverlayField::Rotation: o.rotation = std::clamp(v, -180.0f, 180.0f); break;
    case OverlayField::Scale: o.scale = std::clamp(v / 100.0f, kOverlayScaleMin, kOverlayScaleMax); break;
    case OverlayField::Metallic: o.metallic = std::clamp(v / 100.0f, -1.0f, 1.0f); break;
    default: break;
    }
}

void clampMaterialOverlay(MaterialOverlay& o) {
    // (setOverlayField's ranges, in the values' own units.)
    hold(o.offset.x, -1.0f, 1.0f);
    hold(o.offset.y, -1.0f, 1.0f);
    hold(o.rotation, -180.0f, 180.0f);
    hold(o.scale, kOverlayScaleMin, kOverlayScaleMax);
    hold(o.opacity, 0.0f, 1.0f);
    hold(o.tint.x, 0.0f, 1.0f);
    hold(o.tint.y, 0.0f, 1.0f);
    hold(o.tint.z, 0.0f, 1.0f);
    hold(o.brightness, -1.0f, 1.0f);
    hold(o.contrast, -1.0f, 1.0f);
    hold(o.gamma, 0.2f, 5.0f);
    hold(o.hue, -180.0f, 180.0f);
    hold(o.saturation, -1.0f, 1.0f);
    hold(o.gloss, -1.0f, 1.0f);
    hold(o.metallic, -1.0f, 1.0f);
    hold(o.bumpStrength, -4.0f, 4.0f);
    hold(o.normalStrength, 0.0f, 4.0f);
    hold(o.displacementStrength, -4.0f, 4.0f);
}

const char* overlayFieldName(OverlayField field) {
    switch (field) {
    case OverlayField::Enabled: return "enabled";
    case OverlayField::Blend: return "blend";
    case OverlayField::Opacity: return "opacity";
    case OverlayField::Brightness: return "brightness";
    case OverlayField::Contrast: return "contrast";
    case OverlayField::Gamma: return "gamma";
    case OverlayField::Hue: return "hue";
    case OverlayField::Saturation: return "saturation";
    case OverlayField::Gloss: return "gloss";
    case OverlayField::BumpStrength: return "bumpstrength";
    case OverlayField::NormalStrength: return "normalstrength";
    case OverlayField::DisplacementStrength: return "displacementstrength";
    case OverlayField::OffsetX: return "offsetx";
    case OverlayField::OffsetY: return "offsety";
    case OverlayField::Rotation: return "rotation";
    case OverlayField::Scale: return "scale";
    case OverlayField::Metallic: return "metallic";
    default: return "";
    }
}

bool overlayFieldByName(const std::string& name, OverlayField& out) {
    for (int i = 0; i < static_cast<int>(OverlayField::Count); ++i) {
        if (name == overlayFieldName(static_cast<OverlayField>(i))) {
            out = static_cast<OverlayField>(i);
            return true;
        }
    }
    return false;
}

// ============================================================================================
// WHICH SLOTS AN OVERLAY PAINTS INTO, and what of a stack decides a slot's composite
// ============================================================================================

bool overlayAffects(const MaterialOverlay& o, MaterialMap map) {
    if (!o.enabled) {
        return false;
    }
    switch (map) {
    // (The color is a picture, or a flat Base Color — through an opacity map, or over the whole
    // map when it is not white; the gloss and the metal go wherever the overlay does.)
    case MaterialMap::BaseColor: return overlayHasColor(o) && o.opacity > 0.0f;
    case MaterialMap::Roughness: return o.gloss != 0.0f;
    case MaterialMap::Metalness: return o.metallic != 0.0f;
    case MaterialMap::Bump: return !o.bump.empty() && o.bumpStrength != 0.0f;
    case MaterialMap::Normal: return !o.normal.empty() && o.normalStrength != 0.0f;
    case MaterialMap::Displacement: return !o.displacement.empty() && o.displacementStrength != 0.0f;
    default: return false;
    }
}

std::string overlaySignature(const std::vector<MaterialOverlay>& overlays, MaterialMap map, bool bumpAsNormal) {
    std::string out;
    char        buffer[256];
    char        number[160];
    for (const MaterialOverlay& o : overlays) {
        // The overlay's PLACE moves every one of its images: its offset, its rotation, its scale
        // — and, turned or scaled, the image it does so about (another anchor is another centre).
        std::snprintf(number, sizeof(number), "@%a,%a,%a,%a", static_cast<double>(o.offset.x), static_cast<double>(o.offset.y),
                      static_cast<double>(o.rotation), static_cast<double>(o.scale));
        std::string place = number;
        if (overlayTransformed(o)) {
            place += '^';
            place += overlayAnchorSource(o);
        }
        if (bumpAsNormal && map == MaterialMap::Normal && overlayAffects(o, MaterialMap::Bump)) {
            std::snprintf(buffer, sizeof(buffer), "|bump %a|", static_cast<double>(o.bumpStrength));
            out += o.bump;
            out += buffer;
            out += place;
        }
        if (!overlayAffects(o, map)) {
            continue;
        }
        switch (map) {
        case MaterialMap::BaseColor:
            std::snprintf(buffer, sizeof(buffer), "|%d;%a;%a;%a;%a;%a;%a;%a;%a;%a|", static_cast<int>(o.blend),
                          static_cast<double>(o.opacity), static_cast<double>(o.tint.x), static_cast<double>(o.tint.y),
                          static_cast<double>(o.tint.z), static_cast<double>(o.brightness), static_cast<double>(o.contrast),
                          static_cast<double>(o.gamma), static_cast<double>(o.hue), static_cast<double>(o.saturation));
            out += o.color;
            out += '~'; // (the opacity map: the shape of the color, the gloss and the metal)
            out += o.opacityMap;
            break;
        case MaterialMap::Roughness:
            std::snprintf(buffer, sizeof(buffer), "|%a|", static_cast<double>(o.gloss));
            out += o.color;
            out += '~';
            out += o.opacityMap;
            break;
        case MaterialMap::Metalness:
            std::snprintf(buffer, sizeof(buffer), "|%a|", static_cast<double>(o.metallic));
            out += o.color;
            out += '~';
            out += o.opacityMap;
            out += '&';
            out += o.metallicMap;
            break;
        case MaterialMap::Bump:
            std::snprintf(buffer, sizeof(buffer), "|%a|", static_cast<double>(o.bumpStrength));
            out += o.bump;
            break;
        case MaterialMap::Normal:
            std::snprintf(buffer, sizeof(buffer), "|%a|", static_cast<double>(o.normalStrength));
            out += o.normal;
            break;
        default:
            std::snprintf(buffer, sizeof(buffer), "|%a|", static_cast<double>(o.displacementStrength));
            out += o.displacement;
            break;
        }
        out += buffer;
        out += place;
    }
    return out;
}

} // namespace pose
