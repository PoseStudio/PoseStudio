// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file cameraubo.cpp
 * @brief The camera UBO fill and the key-light direction. See cameraubo.h.
 */

#include "cameraubo.h"

#include "camera.h"
#include "environment.h"
#include "envlever.h"
#include "headlamp.h"
#include "lightingsettings.h"
#include "scenelight.h"
#include "selectionstyle.h"
#include "shademode.h"
#include "toonsettings.h"

#include <algorithm>
#include <cmath>

namespace pose {

glm::vec3 keyLightDirection(const LightingSettings& lighting, bool pbrFollowsRotation) {
    const float az = glm::radians(lighting.keyAzimuthDeg);
    const float el = glm::radians(lighting.keyElevationDeg);
    glm::vec3 dir(std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az));
    if (pbrFollowsRotation) {
        const float a = -glm::radians(lighting.environmentRotationDeg);
        const float c = std::cos(a);
        const float s = std::sin(a);
        dir = glm::vec3(c * dir.x + s * dir.z, dir.y, -s * dir.x + c * dir.z);
    }
    return dir;
}

void fillCameraUbo(CameraUbo& ubo, const Camera& camera, const LightingSettings& lighting,
                   const ShadeMode& spec, const EnvironmentSH& sh, const glm::mat4& lightViewProj,
                   const glm::vec3& keyDir, const SelectionStyle& selection) {
    // The fixed halves of the analytic rig never change, so normalize them once rather than
    // once per frame.
    static const glm::vec4 kFillDir(glm::normalize(glm::vec3(-0.6f, 0.28f, 0.5f)), 0.0f);  // fill: opposite, lower
    static const glm::vec4 kRimDir(glm::normalize(glm::vec3(-0.15f, 0.55f, -0.9f)), 0.0f); // back: behind + above

    ubo.viewProj = camera.viewProjection();
    ubo.view = camera.view();
    ubo.lightViewProj = lightViewProj; // fitted by the shadow pass earlier this frame
    // THE EYE, as the shading's view vector reads it (mesh.frag: normalize(cameraPos.xyz -
    // worldPos × cameraPos.w)): a point in a perspective view (w = 1) — and in an ORTHOGRAPHIC
    // one, which looks along one direction from everywhere, the unit direction TO the eye with
    // w = 0, so every pixel's view vector is that direction. Taken from the eye point there, as
    // it was until 2026-12-01, highlights, Fresnel and the rims were shaded as if seen from a
    // point one orbit distance away — up to ten degrees off at the edge of a framed figure.
    if (camera.projectionIsOrthographic()) {
        const glm::mat4 view = camera.view();
        ubo.cameraPos = glm::vec4(glm::normalize(glm::vec3(view[0][2], view[1][2], view[2][2])), 0.0f);
    } else {
        ubo.cameraPos = glm::vec4(camera.position(), 1.0f);
    }
    ubo.lightDir = glm::vec4(keyDir, 0.0f);
    ubo.lightColor = glm::vec4(1.0f, 0.96f, 0.9f, 0.0f);
    ubo.fillDir = kFillDir;
    ubo.fillColor = glm::vec4(0.26f, 0.31f, 0.4f, 0.0f); // dim + cool (~1/4 key)
    ubo.rimDir = kRimDir;
    ubo.rimColor = glm::vec4(1.2f, 1.28f, 1.45f, 0.0f);  // cool, localised to edges
    ubo.ambient = glm::vec4(0.10f, 0.11f, 0.13f, 0.0f);
    // params.x is mesh.frag's mode for the SURFACE (the picker row's fragMode — the picker index
    // itself never reaches the shader); a row without a shaded surface pushes 0, unread.
    // params.z, THE ENVIRONMENT'S REFLECTION: the Specular dial × the Diffuse dial. The Diffuse
    // dial is how strongly the environment lights the scene — a render's environment strength
    // (renderEnvironment) — and a surface reflects the environment it is lit by, so the reflection
    // is scaled by it too; the Specular dial is a multiplier on top, 1 = as a render shows it.
    // (Read as the Specular dial alone, the viewport reflected the environment twice as brightly
    // as a render does at the default Diffuse of 0.5: a sheen over every glossy skin, which read
    // wet on a character whose skin is authored glossy.) POSESTUDIO_ENV_SPECULAR_UNCOUPLED=1 reads
    // the Specular dial alone, as before.
    static const bool specularAlone = envSet("POSESTUDIO_ENV_SPECULAR_UNCOUPLED");
    const float environmentReflection =
        specularAlone ? lighting.specularIntensity : lighting.specularIntensity * lighting.diffuseIntensity;
    ubo.params = glm::vec4(static_cast<float>(std::max(spec.fragMode, 0)), lighting.exposure,
                           environmentReflection, lighting.ambientFill);
    // params2.w: the joint highlight color's own luminance — the tint is the color over this,
    // times the surface's luminance (mesh.frag), so the part keeps its light and shadow.
    ubo.params2 = glm::vec4(lighting.diffuseIntensity, lighting.keyIntensity,
                            glm::radians(lighting.environmentRotationDeg),
                            jointTintLuminance(selection.jointColor));
    ubo.selection = glm::vec4(selection.jointColor, std::clamp(selection.jointOpacity, 0.0f, 1.0f));
    // THE HOVER HIGHLIGHT: luminance-matched like the selection's tint, the division made here.
    ubo.hover = glm::vec4(selection.hoverColor * (kJointHoverGain / jointTintLuminance(selection.hoverColor)),
                          std::clamp(selection.hoverOpacity, 0.0f, 1.0f));
    ubo.params3 = glm::vec4(lighting.subsurface, lighting.rimIntensity,
                            static_cast<float>(lighting.backdropMode), lighting.backdropBlur);
    ubo.params4 = glm::vec4(lighting.backdropBrightness, lighting.domeRadius,
                            lighting.shadowIntensity, spec.wireLevel);
    // Environment diffuse irradiance (SH). The PBR mode reconstructs per-normal ambient from these
    // instead of the flat `ambient` constant, so shadow sides pick up the environment's color.
    for (int i = 0; i < 9; ++i) {
        ubo.sh[i] = glm::vec4(sh.c[i], 0.0f);
    }
}

void fillCameraUboLights(CameraUbo& ubo, const std::vector<SceneLight>& lights, const Headlamp* headlamp,
                         const glm::vec3& headlampToward, bool forRender) {
    static_assert(kCameraUboLights == kMaxViewportLights, "the camera block carries the viewport's light objects");
    int count = 0;
    // THE HEADLAMP first (headlamp.h): a sun along the camera's line of sight, whose highlights a
    // surface shows by its specular share (params.y: the share LEFT OUT, so that a light object's
    // zero is all of it). It casts no shadow in the viewport — no light object does here, and a
    // lamp shining along the line of sight hides its shadows behind what casts them.
    if (headlamp != nullptr && headlamp->lit) {
        LightUbo& out = ubo.lights[count++];
        out.position = glm::vec4(0.0f, 0.0f, 0.0f, static_cast<float>(static_cast<int>(LightKind::Sun)));
        out.direction = glm::vec4(-headlampToward, 1.0e-4f);
        out.color = glm::vec4(headlamp->color * headlamp->intensity, 0.0f);
        out.params = glm::vec4(0.0f, 1.0f - std::clamp(headlamp->specular, 0.0f, 1.0f), 0.0f, 0.0f);
    }
    for (const SceneLight& light : lights) {
        if (count >= kCameraUboLights) {
            break;
        }
        if (!lightShines(light, forRender)) {
            continue;
        }
        LightUbo&       out = ubo.lights[count++];
        const float     radius = light.kind == LightKind::Point || light.kind == LightKind::Spot ? std::max(light.radius, 0.0f) : 0.0f;
        const float     cosHalf = std::cos(glm::radians(std::clamp(light.coneDeg, 1.0f, 179.0f)) * 0.5f);
        const float     blend = std::clamp(light.blend, 1.0e-3f, 1.0f);
        out.position = glm::vec4(light.position, static_cast<float>(static_cast<int>(light.kind)));
        // (The least squared distance: a centimetre at least — a surface AT a point light would
        // otherwise be divided by nothing.)
        out.direction = glm::vec4(lightDirection(light), std::max(radius * radius, 1.0e-4f));
        out.color = glm::vec4(lightEmission(light) * light.intensity, cosHalf); // (its gel at its temperature)
        out.params = glm::vec4(1.0f / ((1.0f - cosHalf) * blend), 0.0f, 0.0f, 0.0f);
    }
    ubo.lightInfo = glm::vec4(static_cast<float>(count), 0.0f, 0.0f, 0.0f);
}

void fillCameraUboToon(CameraUbo& ubo, const ToonSettings& toon, const Camera& camera, int sampleCount) {
    // The pattern's cell: 7 pixels of a 1080-pixel-high picture at a scale of 1, so a render of
    // any size prints the dots the viewport shows.
    constexpr float kPatternCellPx = 7.0f;
    const float     pixelScale = toonPixelScale(camera.viewportHeight());
    // THE DEPTH THE LINE PASSES READ must be a straight line across the screen wherever a surface
    // is flat (they look for where it is NOT: toonedge.frag). In a perspective view that is
    // 1 / distance, which the rasterizer has as gl_FragCoord.w; in an orthographic view the
    // distance itself is, and mesh.frag records 2 - distance × this scale — the camera's own
    // distance as the unit, so "a step of one percent" means the same in both. (The scale is the
    // camera's to say — Camera::orthoDepthScale — because the line passes decode with it too.)
    const float orthoScale = camera.orthoDepthScale();
    ubo.toonA = glm::vec4(toon.cartoon, std::clamp(std::round(toon.steps), 1.0f, 5.0f), toon.shadowSize, toon.softness);
    ubo.toonB = glm::vec4(toon.shadowTint, toon.shadowStrength);
    ubo.toonC = glm::vec4(toon.castShadows, toon.highlights, toon.rim, toon.saturation);
    ubo.toonD = glm::vec4(toon.fill, static_cast<float>(toon.pattern), kPatternCellPx * toon.patternScale * pixelScale,
                          orthoScale);
    // (The paper and the ink as DRAWN: greyed with a Saturation under 1 — toonPaper, toonInk.)
    ubo.toonE = glm::vec4(toonPaper(toon), static_cast<float>(std::max(sampleCount, 1)));
    // (The pattern's angle as its turn from the 45 degrees the patterns are written at: 0 there,
    // so a default pattern is drawn by the very same arithmetic as before the angle came.)
    ubo.toonF = glm::vec4(toonInk(toon), glm::radians(toon.patternAngle - 45.0f));
}

} // namespace pose
