// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file scenelight.h
 * @brief A LIGHT OBJECT of the scene — a point, spot, area or sun light the user adds, places and
 *        aims — as plain data, and the few rules every reader of one shares.
 *
 * The lighting environment (the panorama, the key light that stands for its sun: lightingsettings.h)
 * lights a subject; light objects are what a scene is LIT with beyond it — a lamp in a room, a
 * softbox beside a face, a rim light behind a shoulder. The Scene keeps the list
 * (Scene::lights); the viewport's PBR mode shades with the first kMaxViewportLights of the
 * enabled ones, without shadows of their own; a render engine — and the Rendered viewport mode
 * that is one — traces them all, shadows and bounces included.
 *
 * ONE NUMBER FOR BRIGHTNESS, whatever the kind: the INTENSITY is the irradiance the light puts
 * on a surface facing it — a Sun's wherever the surface is; a Point's, a Spot's and an Area
 * light's ONE METRE from it, on its axis — in the units the key light's Intensity dial is in.
 * Twice as far, a quarter. So a light a metre from a face at the key light's intensity lights
 * it like the key light, and an Area light's size changes how soft its shadows are, not how
 * bright the subject is — a photographer's softbox.
 *
 * WHERE IT SHINES is two angles, as the key light's are: TURN, about the vertical (0 = toward
 * -Z, the way a light in front of a figure shines at her; positive counter-clockwise seen from
 * above, as the figure's own Turn), and TILT, below the horizon (90 = straight down). lightDirection() is the one reading of them, aimLightAt() its
 * inverse, lightFrame() the frame an Area light's rectangle lies in — the same rule the render
 * engine builds its light by (engines/cycles/scenebuilder.cpp), so the rectangle drawn is the
 * rectangle that shines.
 *
 * Qt-free (std + GLM): the Qt layer shows and edits these, the render core reads them.
 */

#ifndef SCENELIGHT_H
#define SCENELIGHT_H

#include "colortemperature.h"
#include "sceneoutline.h"

#include <glm/glm.hpp>

#include <cmath>
#include <string>
#include <vector>

namespace pose {

enum class LightKind : int {
    Point = 0, ///< shines every way from a point (a bulb, a candle)
    Spot = 1,  ///< a point light held to a cone (a stage light, a torch)
    Area = 2,  ///< a rectangle that shines from one face (a softbox, a window)
    Sun = 3,   ///< a distant light: the same direction and brightness everywhere
};
inline constexpr int kLightKindCount = 4;

/// The kind's name as the interface shows it.
inline const char* lightKindName(LightKind kind) {
    switch (kind) {
    case LightKind::Spot: return "Spot Light";
    case LightKind::Area: return "Area Light";
    case LightKind::Sun: return "Sun";
    default: return "Point Light";
    }
}

/// The kind's KEY — its word in a project file and in the scripted test's `lamp` — indexed by
/// LightKind; and the kind a key names (false, @p out untouched, for a word that is none).
inline constexpr const char* kLightKindKeys[kLightKindCount] = {"point", "spot", "area", "sun"};
inline const char* lightKindKey(LightKind kind) {
    return kLightKindKeys[static_cast<int>(kind) & 3];
}
inline bool lightKindFromKey(const std::string& key, LightKind& out) {
    for (int k = 0; k < kLightKindCount; ++k) {
        if (key == kLightKindKeys[k]) {
            out = static_cast<LightKind>(k);
            return true;
        }
    }
    return false;
}

/// How many light objects the viewport's PBR mode shades with (the first enabled ones; a render
/// traces them all). The camera block carries exactly this many (cameraubo.h, camera_ubo.glsl).
inline constexpr int kMaxViewportLights = 8;

struct SceneLight {
    std::string name;
    LightKind   kind = LightKind::Point;
    bool        enabled = true;
    glm::vec3   position{0.0f, 1.8f, 1.5f}; ///< metres (a Sun's is only where its marker stands)
    float       turnDeg = 0.0f;             ///< where it shines, about the vertical (see the file comment)
    float       tiltDeg = 30.0f;            ///< … and below the horizon
    float       temperatureK = kNeutralTemperatureK; ///< its light's colour temperature (colortemperature.h: 5500 K is white)
    glm::vec3   color{1.0f, 1.0f, 1.0f};    ///< its GEL: LINEAR rgb, the filter over it (white lets the temperature's colour through)
    float       intensity = 4.0f;           ///< see ONE NUMBER FOR BRIGHTNESS
    float       radius = 0.05f;             ///< Point / Spot: the source's radius, metres (soft shadows in a render)
    float       coneDeg = 50.0f;            ///< Spot: the cone's full angle
    float       blend = 0.2f;               ///< Spot: the share of the cone its edge fades over
    float       width = 0.8f;               ///< Area: metres across (level)
    float       height = 0.8f;              ///< Area: metres up its face
    float       sunAngleDeg = 2.0f;         ///< Sun: its angular size (soft shadows in a render)
    bool        castShadow = true;          ///< in a render (the viewport's PBR mode draws no shadows for light objects)
    /// Its place in the Scene panel's outline and its two visibility switches (sceneoutline.h).
    /// In the WINDOW's list the switches are the light's own; in the copy the Scene draws from
    /// they are the EFFECTIVE ones (its own, or a collection above it hidden).
    OutlineSlot outline;

    bool operator==(const SceneLight& o) const {
        return name == o.name && kind == o.kind && enabled == o.enabled && position == o.position && turnDeg == o.turnDeg &&
               tiltDeg == o.tiltDeg && temperatureK == o.temperatureK && color == o.color && intensity == o.intensity && radius == o.radius &&
               coneDeg == o.coneDeg && blend == o.blend && width == o.width && height == o.height &&
               sunAngleDeg == o.sunAngleDeg && castShadow == o.castShadow && outline == o.outline;
    }
    bool operator!=(const SceneLight& o) const { return !(*this == o); }
};

/// @p lights with each light's two visibility switches made the EFFECTIVE ones: its own, or a
/// collection above it hidden (sceneoutline.h) — the list the Scene draws from.
inline std::vector<SceneLight> lightsAsShown(std::vector<SceneLight> lights,
                                             const std::vector<OutlineCollection>& collections) {
    for (SceneLight& light : lights) {
        const bool inViewport = slotHidden(collections, light.outline, false);
        const bool inRender = slotHidden(collections, light.outline, true);
        // (Where it is FILED is no part of how it is drawn: left out, so that a light moved in the
        // Scene panel is the same light to everything that compares these lists — a render's stamp.)
        light.outline = OutlineSlot{};
        light.outline.hiddenViewport = inViewport;
        light.outline.hiddenRender = inRender;
    }
    return lights;
}

/// Whether @p light lights the picture: switched on, with an intensity, and not hidden in the
/// Scene panel — in a render (@p forRender) or in the viewport. (Asked of the list the Scene
/// draws from, whose switches are the effective ones.)
inline bool lightShines(const SceneLight& light, bool forRender) {
    return light.enabled && light.intensity > 0.0f &&
           !(forRender ? light.outline.hiddenRender : light.outline.hiddenViewport);
}

/// The intensity a NEW light of @p kind has, and the one its Intensity row is restored to: the
/// struct's own for a light whose number is its brightness a metre away, 1 for a Sun, whose
/// number is its brightness everywhere (see ONE NUMBER FOR BRIGHTNESS) — a sun at a lamp's 4
/// would light the scene four times over.
inline float defaultLightIntensity(LightKind kind) {
    return kind == LightKind::Sun ? 1.0f : SceneLight().intensity;
}

/// The colour @p light gives (linear rgb): its gel at its temperature (colortemperature.h) —
/// white for a light as it is made. Its brightness is the intensity's.
inline glm::vec3 lightEmission(const SceneLight& light) {
    return gelAtTemperature(light.color, light.temperatureK);
}

/// The unit direction @p light SHINES in (a Point light shines every way: its angles only turn
/// its marker).
inline glm::vec3 lightDirection(const SceneLight& light) {
    const float turn = glm::radians(light.turnDeg);
    const float tilt = glm::radians(light.tiltDeg);
    return glm::vec3(-std::sin(turn) * std::cos(tilt), -std::sin(tilt), -std::cos(turn) * std::cos(tilt));
}

/// Turns @p light to shine at @p target from where it is (left alone when it stands on it).
inline void aimLightAt(SceneLight& light, const glm::vec3& target) {
    const glm::vec3 to = target - light.position;
    const float     length = glm::length(to);
    if (length < 1.0e-5f) {
        return;
    }
    const glm::vec3 d = to / length;
    light.tiltDeg = glm::degrees(std::asin(glm::clamp(-d.y, -1.0f, 1.0f)));
    if (std::abs(d.x) > 1.0e-6f || std::abs(d.z) > 1.0e-6f) {
        light.turnDeg = glm::degrees(std::atan2(-d.x, -d.z));
    }
}

/// The frame a light lies in: `back` points from where it shines back at the light (the render
/// engine's object Z), `across` is level — an Area light's width — wherever the light does not
/// shine straight up or down, and `up` completes it (an Area light's height).
struct LightFrame {
    glm::vec3 across;
    glm::vec3 up;
    glm::vec3 back;
};
inline LightFrame lightFrame(const glm::vec3& shines) {
    LightFrame frame;
    frame.back = -shines;
    frame.across = std::abs(frame.back.y) < 0.999f ? glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), frame.back))
                                                   : glm::vec3(1.0f, 0.0f, 0.0f);
    frame.up = glm::cross(frame.back, frame.across);
    return frame;
}

/// The first free name of the form "<kind> N" among @p lights ("Spot Light 2").
inline std::string nextLightName(const std::vector<SceneLight>& lights, LightKind kind) {
    const std::string prefix = std::string(lightKindName(kind)) + " ";
    for (int n = 1;; ++n) {
        const std::string candidate = prefix + std::to_string(n);
        bool              taken = false;
        for (const SceneLight& light : lights) {
            taken = taken || light.name == candidate;
        }
        if (!taken) {
            return candidate;
        }
    }
}

} // namespace pose

#endif // SCENELIGHT_H
