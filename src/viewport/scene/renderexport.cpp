// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderexport.cpp
 * @brief The scene's vocabulary translated for a render engine. See renderexport.h.
 */

#include "renderexport.h"

#include "scenelight.h"

#include "camera.h"
#include "cameraubo.h" // keyLightDirection
#include "headlamp.h"
#include "lightingsettings.h"
#include "materialparams.h"
#include "viewportcolors.h"

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>

namespace pose {

namespace {

void set3(float out[3], const glm::vec3& v) {
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
}

// The viewport's background as linear values: the scene pass's own clear color (viewportcolors.h).
const glm::vec3 kViewportGrey(kViewportGreyLinear[0], kViewportGreyLinear[1], kViewportGreyLinear[2]);
// The key light's color (lightingsettings.h: fillCameraUbo's lightColor).
const glm::vec3 kKeyColor(kKeyLightColor[0], kKeyLightColor[1], kKeyLightColor[2]);
// The distances light diffuses under skin, relative to red's, used where a material names none:
// red light travels furthest, blue hardly at all.
const glm::vec3 kSkinProfile(1.0f, 0.2f, 0.1f);
// Red's diffusion distance under skin where a material says nothing of its volume, metres.
constexpr float kDefaultScatterRadius = 0.005f;
// A scattering radius is kept within these, metres: under the first a channel does not scatter
// at all to a renderer, and over the second a body is wax.
constexpr float kMinScatterRadius = 0.0001f;
constexpr float kMaxScatterRadius = 0.02f;
// The least the Diffuse dial counts as while the backdrop is ON (renderEnvironment says why).
constexpr float kLeastBackdropLight = 1.0e-4f;

/// How far light DIFFUSES under the surface before it comes back out, per channel, in metres —
/// what a renderer's skin-type subsurface takes for its radius.
///
/// A native figure's skin describes a VOLUME: how far light goes between two scatterings (the
/// scattering distance, with its direction) and what a given depth of the medium absorbs (the
/// transmission color at its depth: red hardly at all, green and blue most of it). The distance
/// light then diffuses is the diffusion length of that medium, 1 / sqrt(3 σa (σa + σs')) with
/// σs' = (1 − g) / distance and σa = −ln(color) / depth — which is where skin's red bleed comes
/// from: red is scattered as often as the others and absorbed a fortieth as much.
/// Elsewhere the scattering distance IS the radius, per channel by the scattering color (skin's
/// profile where it names none).
glm::vec3 scatterRadius(const MaterialParams& m, bool volumeAuthored) {
    const float     distance = std::max(m.subsurfaceRadius, 0.0f) * 0.01f; // cm -> m
    const glm::vec3 color = glm::clamp(m.subsurfaceRadiusColor, glm::vec3(0.0f), glm::vec3(1.0f));
    const float     peak = std::max(color.r, std::max(color.g, color.b));
    const bool      colored = peak > 0.02f && color != glm::vec3(1.0f); // (black and white both say "none named")
    glm::vec3       radius = kSkinProfile * kDefaultScatterRadius;
    if (distance > 0.0f && volumeAuthored && m.transmissionDepth > 0.0f) {
        const float     g = std::clamp(m.subsurfaceAnisotropy, -0.9f, 0.9f);
        const glm::vec3 scatter = glm::vec3((1.0f - g) / distance) * (colored ? glm::max(color, glm::vec3(0.05f)) : glm::vec3(1.0f));
        const glm::vec3 absorb = -glm::log(glm::clamp(m.transmissionColor, glm::vec3(1.0e-3f), glm::vec3(0.999f))) / m.transmissionDepth;
        radius = 1.0f / glm::sqrt(3.0f * absorb * (absorb + scatter));
    } else if (distance > 0.0f && !volumeAuthored) {
        radius = (colored ? glm::max(color, glm::vec3(0.01f)) : kSkinProfile) * distance;
    }
    return glm::clamp(radius, glm::vec3(kMinScatterRadius), glm::vec3(kMaxScatterRadius));
}

} // namespace

renderapi::Material renderMaterial(const MaterialParams& m, const MaterialParams& imported, const char* name,
                                   const RenderMaterialContext& context) {
    renderapi::Material out;
    out.name = name;

    // --- Base and specular ---
    set3(out.baseColor, m.baseEnabled ? m.baseColor : glm::vec3(0.0f));
    out.metallic = m.baseEnabled ? std::clamp(m.metalness, 0.0f, 1.0f) : 0.0f;
    out.diffuseRoughness = std::clamp(m.diffuseRoughness, 0.0f, 1.0f);
    out.specular = m.specularEnabled ? std::max(m.specular, 0.0f) : 0.0f;
    set3(out.specularColor, m.specularColor);
    out.roughness = std::clamp(m.roughness, 0.0f, 1.0f);
    out.ior = std::max(m.ior, 1.0f);
    out.anisotropy = std::clamp(m.anisotropy, 0.0f, 1.0f);
    out.anisotropyRotation = glm::radians(m.anisotropyRotation);

    // --- Transmission. The viewport draws a clear shell at a low opacity because it cannot
    // transmit through alpha alone; a renderer transmits, so a transmissive zone is solid to it
    // by as much as it transmits. ---
    const float transmission = m.transmissionEnabled ? std::clamp(m.transmission, 0.0f, 1.0f) : 0.0f;
    out.transmission = transmission;
    set3(out.transmissionColor, m.transmissionColor);
    out.transmissionDepth = std::max(m.transmissionDepth, 0.0f);
    out.transmissionRoughness = m.transmissionRoughness >= 0.0f ? std::min(m.transmissionRoughness, 1.0f) : -1.0f;
    if (m.thinWalled) {
        out.flags |= renderapi::kMaterialThinWalled;
    }
    out.opacity = std::clamp(m.opacity + (1.0f - m.opacity) * transmission, 0.0f, 1.0f);

    // --- Subsurface: the zone's translucency weight under the Subsurface dial (0.5, its
    // default, leaves the weight as authored). See RenderMaterialContext for which zones scatter.
    const bool scatters = m.subsurfaceEnabled && transmission < 0.999f &&
                          (context.translucencyAuthored || m.translucency != imported.translucency);
    if (scatters) {
        out.subsurface = std::clamp(m.translucency * context.subsurfaceDial * 2.0f, 0.0f, 1.0f);
        set3(out.subsurfaceRadius, scatterRadius(m, context.translucencyAuthored));
        out.subsurfaceAnisotropy = std::clamp(m.subsurfaceAnisotropy, -1.0f, 1.0f);
    }

    // --- Sheen, coat, thin film, emission ---
    if (m.sheenEnabled) {
        out.sheen = std::clamp(m.sheen, 0.0f, 1.0f);
        set3(out.sheenColor, m.sheenColor);
        out.sheenRoughness = std::clamp(m.sheenRoughness, 0.0f, 1.0f);
    }
    if (m.topCoatEnabled) {
        out.coat = std::clamp(m.topCoat, 0.0f, 1.0f);
        out.coatRoughness = std::clamp(m.topCoatRoughness, 0.0f, 1.0f);
        out.coatIor = std::max(m.coatIor, 1.0f);
        set3(out.coatColor, m.coatColor);
    }
    if (m.thinFilmEnabled && m.thinFilm > 0.0f) {
        out.thinFilmThickness = std::max(m.thinFilmThickness, 0.0f) * std::clamp(m.thinFilm, 0.0f, 1.0f);
        out.thinFilmIor = std::max(m.thinFilmIor, 1.0f);
    }
    if (m.emissionEnabled && m.emission > 0.0f) {
        set3(out.emissionColor, m.emissionColor);
        out.emissionStrength = m.emission;
    }

    // --- The surface maps' strengths and the UV transform ---
    out.normalStrength = m.geometryEnabled ? std::max(m.normalStrength, 0.0f) : 0.0f;
    if (m.flipNormal) {
        out.flags |= renderapi::kMaterialFlipNormalY;
    }
    out.bumpStrength = m.geometryEnabled ? m.bumpStrength : 0.0f;
    if (m.detailEnabled && m.detailWeight > 0.0f && m.detailTiles >= 1.0f) {
        out.detailWeight = std::clamp(m.detailWeight, 0.0f, 1.0f);
        out.detailTiling[0] = m.detailTiles;
        out.detailTiling[1] = m.detailTilesV > 0.0f ? m.detailTilesV : m.detailTiles;
        out.detailOffset[0] = m.detailOffset.x;
        out.detailOffset[1] = m.detailOffset.y;
    }
    if (m.tilingEnabled) {
        out.uvTiling[0] = m.uvTiling.x;
        out.uvTiling[1] = m.uvTiling.y;
        out.uvOffset[0] = m.uvOffset.x;
        out.uvOffset[1] = m.uvOffset.y;
        out.uvRotation = glm::radians(m.uvRotation);
    }
    return out;
}

renderapi::Camera renderCamera(const Camera& camera) {
    renderapi::Camera out;
    glm::mat4         cameraToWorld = glm::inverse(camera.view());
    out.nearClip = camera.nearPlane();
    out.farClip = camera.farPlane();
    if (const float behind = camera.orthoBehind(); behind > 0.0f) {
        // A zoomed-in orthographic view's clip volume begins BEHIND the eye plane
        // (Camera::orthoBehind: zooming in must not cut the subject open). Start the engine's
        // camera as far back along its own axis — a slide along the view changes nothing in a
        // parallel picture — and let it see as far: the render then cuts what the viewport cuts,
        // which is nothing of the subject, where it clipped the figure at the eye plane.
        cameraToWorld[3] += cameraToWorld[2] * behind; // (the camera looks down its -Z)
        out.farClip += behind;
    }
    std::copy(glm::value_ptr(cameraToWorld), glm::value_ptr(cameraToWorld) + 16, out.cameraToWorld);
    out.fovY = camera.fovY();
    out.orthoHeight = camera.orthographic() ? camera.orthographicHeight() : 0.0f;
    // A scene camera's lens (Camera::setLens; the viewport's own views have none of it): the
    // field of view of the picture's larger side — the render may have another shape than the
    // viewport, and the engine fits the lens to its own picture —, the shift, and the aperture.
    // An ORTHOGRAPHIC scene camera's picture is as wide, along its larger side, as that lens
    // sees at the orbit's distance (its focus distance).
    const bool sceneLens = camera.lensFit() == Camera::FovFit::LargerSide;
    if (!camera.orthographic() && sceneLens) {
        out.fovLargerSide = camera.lensFov();
    } else if (camera.orthographic() && sceneLens) {
        out.orthoLargerSide = 2.0f * camera.distance() * std::tan(0.5f * camera.lensFov());
    }
    if (!camera.orthographic() || sceneLens) {
        out.shiftX = camera.shiftX();
        out.shiftY = camera.shiftY();
        const Camera::Aperture& aperture = camera.aperture();
        out.apertureRadius = std::max(aperture.radius, 0.0f);
        // (… measured from where the engine's camera starts: see `behind` above.)
        out.focusDistance = std::max(aperture.focusDistance, 0.01f) + std::max(camera.orthoBehind(), 0.0f);
        out.apertureBlades = aperture.blades;
        out.apertureRotation = aperture.bladeRotation;
        out.apertureRatio = std::max(aperture.ratio, 0.01f);
    }
    return out;
}

renderapi::Light renderKeyLight(const LightingSettings& lighting) {
    renderapi::Light sun;
    sun.type = renderapi::LightType::Sun;
    // (A light's direction is the way it SHINES: from the light, the opposite of the dial's.)
    set3(sun.direction, -glm::normalize(keyLightDirection(lighting, /*pbrFollowsRotation=*/true)));
    set3(sun.color, kKeyColor);
    sun.strength = std::max(lighting.keyIntensity, 0.0f);
    // The Softness dial is the light's size: a crisp sun at 0 (one degree), a broad softbox's
    // eleven at 1.
    sun.angle = glm::radians(1.0f + 10.0f * std::clamp(lighting.shadowSoftness, 0.0f, 1.0f));
    return sun;
}

renderapi::Light renderLight(const SceneLight& light) {
    renderapi::Light out;
    switch (light.kind) {
    case LightKind::Spot: out.type = renderapi::LightType::Spot; break;
    case LightKind::Area: out.type = renderapi::LightType::Area; break;
    case LightKind::Sun: out.type = renderapi::LightType::Sun; break;
    default: out.type = renderapi::LightType::Point; break;
    }
    set3(out.position, light.position);
    set3(out.direction, lightDirection(light));
    set3(out.color, lightEmission(light)); // (its gel at its temperature: scenelight.h)
    out.strength = std::max(light.intensity, 0.0f);
    out.radius = std::max(light.radius, 0.0f);
    out.angle = light.kind == LightKind::Sun ? glm::radians(std::clamp(light.sunAngleDeg, 0.0f, 90.0f))
                                             : glm::radians(std::clamp(light.coneDeg, 1.0f, 179.0f));
    out.blend = std::clamp(light.blend, 0.0f, 1.0f);
    out.sizeU = std::max(light.width, 1.0e-3f);
    out.sizeV = std::max(light.height, 1.0e-3f);
    out.castShadow = light.castShadow ? 1 : 0;
    return out;
}

renderapi::Light renderHeadlamp(const Headlamp& headlamp, const glm::vec3& toward) {
    renderapi::Light out;
    out.type = renderapi::LightType::Sun;
    const float length = glm::length(toward);
    set3(out.direction, length > 1.0e-6f ? -toward / length : glm::vec3(0.0f, 0.0f, -1.0f));
    set3(out.color, glm::max(headlamp.color, glm::vec3(0.0f)));
    out.strength = headlamp.lit ? std::max(headlamp.intensity, 0.0f) : 0.0f;
    out.angle = glm::radians(kHeadlampAngleDeg);
    out.specular = std::clamp(headlamp.specular, 0.0f, 1.0f);
    out.shadow = std::clamp(headlamp.shadow, 0.0f, 1.0f);
    out.castShadow = out.shadow > 0.0f ? 1 : 0;
    return out;
}

LightingSettings renderLightingDials(const LightingSettings& lighting) {
    const LightingSettings defaults;
    LightingSettings       read = lighting;
    read.specularIntensity = defaults.specularIntensity;
    read.rimIntensity = defaults.rimIntensity;
    read.shadowIntensity = defaults.shadowIntensity;
    read.shadowReach = defaults.shadowReach;
    read.backdropBlur = defaults.backdropBlur;
    read.domeRadius = defaults.domeRadius;
    read.tonemap = defaults.tonemap;
    read.subsurface = defaults.subsurface;
    // The ENVIRONMENT backdrop is on or off to a render (the Dome is drawn as the Environment),
    // and its Brightness is read only while it is on (renderEnvironment). An IMAGE or a COLOR
    // backdrop is no engine's: it is laid behind the render by the viewport's side (a final
    // render's composite, the Rendered mode's scene pass) — to the engine it says only that the
    // film is transparent, so its own dials are nothing here.
    const bool environmentBackdrop =
        lighting.backdropMode == kBackdropEnvironment || lighting.backdropMode == kBackdropDome;
    const bool frameBackdrop = lighting.backdropMode == kBackdropImage || lighting.backdropMode == kBackdropColor;
    read.backdropMode = environmentBackdrop ? kBackdropEnvironment : (frameBackdrop ? lighting.backdropMode : kBackdropOff);
    if (!environmentBackdrop) {
        read.backdropBrightness = defaults.backdropBrightness;
    }
    read.backdropImageFit = defaults.backdropImageFit;
    read.backdropImageZoom = defaults.backdropImageZoom;
    read.backdropImageOffsetX = defaults.backdropImageOffsetX;
    read.backdropImageOffsetY = defaults.backdropImageOffsetY;
    read.backdropImageBrightness = defaults.backdropImageBrightness;
    read.backdropImageContrast = defaults.backdropImageContrast;
    read.backdropImageSaturation = defaults.backdropImageSaturation;
    read.backdropImageBlur = defaults.backdropImageBlur;
    read.backdropColorFill = defaults.backdropColorFill;
    read.backdropColorR = defaults.backdropColorR;
    read.backdropColorG = defaults.backdropColorG;
    read.backdropColorB = defaults.backdropColorB;
    read.backdropColor2R = defaults.backdropColor2R;
    read.backdropColor2G = defaults.backdropColor2G;
    read.backdropColor2B = defaults.backdropColor2B;
    read.backdropGradientAngle = defaults.backdropGradientAngle;
    read.backdropGradientCenterX = defaults.backdropGradientCenterX;
    read.backdropGradientCenterY = defaults.backdropGradientCenterY;
    read.backdropGradientStart = defaults.backdropGradientStart;
    read.backdropGradientEnd = defaults.backdropGradientEnd;
    // No sun is handed over for a key light dialed out (renderKeyLight's strength 0): where it
    // stood and how soft it was say nothing then.
    if (!(lighting.keyIntensity > 0.0f)) {
        read.keyIntensity = 0.0f;
        read.keyAzimuthDeg = defaults.keyAzimuthDeg;
        read.keyElevationDeg = defaults.keyElevationDeg;
        read.shadowSoftness = defaults.shadowSoftness;
    }
    return read;
}

void renderEnvironment(const LightingSettings& lighting, float luminanceScale, renderapi::Environment& environment) {
    const float diffuse = std::max(lighting.diffuseIntensity, 0.0f);
    environment.strength = diffuse * luminanceScale;
    environment.ambient = std::max(lighting.ambientFill, 0.0f);
    environment.rotation = glm::radians(lighting.environmentRotationDeg);
    if (lighting.backdropMode == kBackdropEnvironment || lighting.backdropMode == kBackdropDome) {
        // The viewport draws the backdrop at its Brightness, whatever the Diffuse dial says — and
        // the interface gives the backdrop as the environment's strength × backdropStrength. So
        // with the Diffuse dial at (or all but at) 0 — the panorama kept as the picture's
        // background while the key light and the light objects alone light the scene — the
        // strength is held a hair above nothing: the environment then lights by a ten-thousandth
        // of its radiance, which no picture shows, and the product is the backdrop the viewport
        // draws. (Zeroed, as it was, the render's backdrop came out black under a lit viewport.)
        const float lit = std::max(diffuse, kLeastBackdropLight);
        environment.strength = lit * luminanceScale;
        environment.backdrop = 1;
        environment.backdropStrength = lighting.backdropBrightness / lit;
    } else {
        // No backdrop (or an IMAGE or COLOR one, which a render is laid over by the viewport's side: the
        // grey is what shows beside the picture): the viewport's own grey, which its composite puts through the tonemap
        // like the rest of the frame — so it is given as the radiance that IS that grey under
        // the exposure the image will have, and the picture's display transform does the rest.
        environment.backdrop = 0;
        const float exposure = std::max(lighting.exposure, 1.0e-4f);
        set3(environment.backdropColor, kViewportGrey / exposure);
    }
}

} // namespace pose
