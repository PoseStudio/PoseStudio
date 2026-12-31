// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file cameraubo.h
 * @brief The per-frame camera + lighting uniform block (descriptor set 0) and the code that
 *        fills it from the camera, the Environment panel's dials, and the baked environment.
 *
 * The block is the one contract between the CPU and every scene shader that reads set 0
 * (mesh.vert/frag, background.vert/frag, skeleton.vert, splat.vert): its std140 layout must match
 * the `CameraUbo` block field for field — declared ONCE on the shader side, in
 * shaders/include/camera_ubo.glsl, which those shaders include. Keeping the struct and its fill routine in one
 * Qt-free file means a new dial is added in exactly two places — here and the shader — and the
 * Scene just memcpy's the result into this frame's mapped buffer. The analytic 3-point rig
 * (key/fill/rim) still lives here for the non-IBL shade modes; the PBR mode reads only the key,
 * the SH irradiance, and the dials.
 */

#ifndef CAMERAUBO_H
#define CAMERAUBO_H

#include <glm/glm.hpp>

#include <cstddef>
#include <vector>

namespace pose {

class Camera;
struct EnvironmentSH;
struct Headlamp;
struct LightingSettings;
struct SceneLight;
struct SelectionStyle;
struct ShadeMode;
struct ToonSettings;

/// One LIGHT OBJECT as the shaders read it (scenelight.h; camera_ubo.glsl's SceneLightUbo).
struct LightUbo {
    glm::vec4 position;  // xyz = where it is (world); w = its kind (0 point, 1 spot, 2 area, 3 sun)
    glm::vec4 direction; // xyz = the way it shines (unit); w = the least squared distance it is
                         //       evaluated at (its radius squared: no singularity on its surface)
    glm::vec4 color;     // rgb = its color × intensity (linear: the irradiance a metre away);
                         //       w = a spot's cos(half cone)
    glm::vec4 params;    // x = a spot's edge: 1 / ((1 - cos half cone) × blend); y = the share of its
                         //       highlights LEFT OUT (0 for a light object; 1 - a headlamp's specular
                         //       share: headlamp.h); zw spare
};
static_assert(sizeof(LightUbo) == 64, "LightUbo must match SceneLightUbo in camera_ubo.glsl");
/// How many of them the block carries (= kMaxViewportLights, scenelight.h).
inline constexpr int kCameraUboLights = 8;

/// std140-compatible camera + lighting block. vec3 fields are padded to vec4. Must match the
/// `CameraUbo` block of shaders/include/camera_ubo.glsl (std140) field for field.
struct CameraUbo {
    glm::mat4 viewProj;
    glm::mat4 view;          // world -> view (fragment modes derive view-space normals for matcaps)
    glm::mat4 lightViewProj; // key light's ortho view-projection (shadow-map space; see ShadowPass)
    glm::vec4 cameraPos;     // xyz world-space eye, w = 1; in an orthographic view the unit direction
                             // TO the eye, w = 0 (the shaders' view vector reads both: camera_ubo.glsl)
    glm::vec4 lightDir;    // xyz = normalized direction TO the key light
    glm::vec4 lightColor;  // rgb
    glm::vec4 fillDir;     // fill light (dir TO light)
    glm::vec4 fillColor;   // rgb (intensity baked in)
    glm::vec4 rimDir;      // rim / back light (dir TO light)
    glm::vec4 rimColor;    // rgb (intensity baked in)
    glm::vec4 ambient;     // rgb ambient/fill term
    glm::vec4 params;      // x = shade mode, y = exposure, z = specularIntensity, w = ambientFill
    glm::vec4 sh[9];       // environment diffuse irradiance: 9 SH coefficients (rgb in .xyz)
    glm::vec4 params2;     // x = diffuseIntensity, y = keyIntensity, z = envRotation(rad),
                           // w = the joint highlight color's luminance (jointTintLuminance: what
                           // mesh.frag divides the tint by to match the surface's own)
    glm::vec4 params3;     // x = subsurface, y = rimIntensity, z = backdropMode, w = backdropBlur
    glm::vec4 params4;     // x = backdropBrightness, y = domeRadius, z = shadowIntensity,
                           // w = the wireframe overlay's linear grey (ShadeMode::wireLevel)
    glm::vec4 selection;   // the selected-joint highlight (SelectionStyle): rgb = its color, linear;
                           // a = its opacity at a full skin weight
    glm::vec4 lightInfo;   // x = how many of `lights` are in use; yzw spare
    LightUbo  lights[kCameraUboLights]; // the scene's light objects (the first enabled ones)
    // THE CARTOON RENDERER (toonsettings.h; fillCameraUboToon): see camera_ubo.glsl for each.
    glm::vec4 toonA;       // x = cartoon level, y = steps, z = shadow size, w = softness
    glm::vec4 toonB;       // rgb = shadow tint, a = shadow strength
    glm::vec4 toonC;       // x = cast shadows, y = highlights, z = rim, w = saturation
    glm::vec4 toonD;       // x = fill, y = pattern, z = the pattern's cell (pixels), w = orthographic depth scale
    glm::vec4 toonE;       // rgb = paper, a = the scene pass's sample count
    glm::vec4 toonF;       // rgb = line color (linear), a = the pattern's turn from 45 degrees, in radians
    glm::vec4 hover;       // the hover highlight (SelectionStyle): rgb = its color over its own luminance,
                           // times kJointHoverGain; a = its opacity at a full skin weight (0 = not drawn)
};
// The sizes camera_ubo.glsl's block has under std140 (every member is a mat4 or a vec4, so the
// C++ layout is the same with no padding): a member added on one side alone fails here.
static_assert(sizeof(CameraUbo) == 1184, "CameraUbo must match camera_ubo.glsl");
static_assert(offsetof(CameraUbo, lights) == 560, "CameraUbo::lights must match camera_ubo.glsl");
static_assert(offsetof(CameraUbo, toonA) == 1072, "CameraUbo::toonA must match camera_ubo.glsl");
static_assert(offsetof(CameraUbo, hover) == 1168, "CameraUbo::hover must match camera_ubo.glsl");

/// The normalized world-space direction TO the key light from the Environment panel's
/// azimuth/elevation dials (world-fixed relative to the subject; the defaults reproduce the old
/// hardcoded front-right ~30° direction). With @p pbrFollowsRotation the direction additionally
/// follows the panel's environment Rotation dial: in the image-based (PBR) mode the key stands in
/// for the environment's dominant light — the HDRI bake auto-aims the dials at it — so it must
/// turn with the visible environment. The shader samples the environment at
/// rotateY(worldDir, +rot) (mesh.frag), so the world direction matching a fixed environment-space
/// direction is rotateY(dir, -rot) with the same rotation convention, replicated here. The
/// analytic modes keep the dial as a plain world-space direction (their rig ignores the
/// environment).
glm::vec3 keyLightDirection(const LightingSettings& lighting, bool pbrFollowsRotation);

/// Fills @p ubo for one frame: the camera matrices, the fitted light matrix, the key direction
/// (@p keyDir, from keyLightDirection), the fixed fill/rim/ambient rig, the shade mode's fragment
/// mode + wire level, every live dial, the environment's SH irradiance, and the selected-joint
/// highlight's color and opacity (@p selection — the outline half of it is the composite's).
///
/// The default (PBR) mode is image-based-lit — its diffuse comes from the environment's SH
/// irradiance and its specular from the prefiltered-environment cubemap (set 3). The analytic
/// lights feed only the *non-IBL* shade modes: only Texture Shaded (mesh.frag mode 0) uses the
/// full key/fill/rim rig; the other analytic modes use just the key + ambient, and PBR uses only the key (scaled by
/// the panel's keyIntensity). The rig is world-space (fixed relative to the subject, so lighting
/// stays consistent as the camera orbits); dirs point TO each light — Fill = opposite the key,
/// lower + dimmer (opens the shadow side); Back/rim = behind + above (rims the shoulders so the
/// figure pops off the grid).
void fillCameraUbo(CameraUbo& ubo, const Camera& camera, const LightingSettings& lighting,
                   const ShadeMode& spec, const EnvironmentSH& sh, const glm::mat4& lightViewProj,
                   const glm::vec3& keyDir, const SelectionStyle& selection);

/// The scene's LIGHT OBJECTS into @p ubo: the first kCameraUboLights enabled ones of @p lights,
/// each as the PBR mode shades with it (mesh.frag) — unshadowed; a render traces them all.
/// … and, FIRST, a camera's HEADLAMP when @p headlamp is lit (headlamp.h): a sun shining away
/// from @p headlampToward (the unit direction TO it: back along the line of sight).
/// @p forRender: the frame is a render's (a Cartoon render): a light hidden in renders is left out,
/// where the viewport's frame leaves out one hidden in the viewport (lightShines).
void fillCameraUboLights(CameraUbo& ubo, const std::vector<SceneLight>& lights, const Headlamp* headlamp = nullptr,
                         const glm::vec3& headlampToward = glm::vec3(0.0f, 0.0f, 1.0f), bool forRender = false);

/// THE CARTOON RENDERER's values into @p ubo (mesh.frag's mode 5 reads them; every other mode
/// ignores them). @p camera says how the picture's depth is recorded for the line passes and how
/// big a "pixel of a 1080-pixel-high picture" is in this one (the pattern's cell).
/// @p sampleCount is the scene pass's multisample count (the cut cards' coverage: meshcutout.frag).
void fillCameraUboToon(CameraUbo& ubo, const ToonSettings& toon, const Camera& camera, int sampleCount);

} // namespace pose

#endif // CAMERAUBO_H
