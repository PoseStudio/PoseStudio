// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderexport.h
 * @brief The scene's own vocabulary translated for a render engine (render/renderengineapi.h):
 *        a zone's canonical material, the orbit camera, the lighting dials.
 *
 * THE RULES OF THE TRANSLATION live here, in one Qt-free place both the application's snapshot
 * (VulkanWindow::captureRenderScene) and a test can call: what a layer switch means to a
 * renderer, how the viewport's subsurface dial becomes a scattering weight, which sun stands for
 * the key light, what color the camera sees with the backdrop off. The TEXTURES are not here —
 * they are the window's (it owns the decoded images and paints the overlays into them).
 */

#ifndef RENDEREXPORT_H
#define RENDEREXPORT_H

#include "renderengineapi.h"

#include <glm/glm.hpp>

namespace pose {

class Camera;
struct Headlamp;
struct LightingSettings;
struct MaterialParams;
struct SceneLight;

/// What of a model's import says how its materials are to be read (see renderMaterial).
struct RenderMaterialContext {
    /// The Environment tab's Subsurface dial (LightingSettings::subsurface).
    float subsurfaceDial = 0.5f;
    /// Whether a zone's translucency weight is an AUTHORED subsurface weight. A native figure's
    /// is (its skin says 0.5 – 0.8, its cloth 0); the other formats carry none, and their zones
    /// arrive at the importers' default — a soft wrap in the viewport, which read as subsurface
    /// scattering would turn every prop to wax. For those a zone scatters only once its weight
    /// has been moved off the imported value.
    bool translucencyAuthored = false;
};

/// @p material as a renderer reads it: the VALUES (the maps are left empty). The layer switches
/// are applied — a layer that is off arrives with its weight at 0.
renderapi::Material renderMaterial(const MaterialParams& material, const MaterialParams& imported, const char* name,
                                   const RenderMaterialContext& context);

/// The viewport camera @p camera as a renderer's (its framing; the image's aspect is the
/// render's own). In an orthographic view zoomed in past Camera::kOrthoNearReach the renderer's
/// camera stands Camera::orthoBehind() further back along the view than the viewport's eye, so
/// that it clips where the viewport does (the picture is the same: the view is parallel).
renderapi::Camera renderCamera(const Camera& camera);

/// The key light as a sun: the direction the viewport's PBR mode lights from (it follows the
/// environment's rotation), at the viewport's own irradiance. Strength 0 with the key dialed out.
renderapi::Light renderKeyLight(const LightingSettings& lighting);

/// A light object (scenelight.h) as a renderer's light: its kind, where it stands and shines,
/// its color, and its intensity AS IT IS — the interface's strength is the same irradiance (a
/// sun's anywhere; the others' a metre away on their axis).
renderapi::Light renderLight(const SceneLight& light);

/// A camera's HEADLAMP (headlamp.h) as a renderer's light: a sun shining along the line of sight
/// (@p toward is the way TO it, headlampToward), at its color and intensity, a little soft, its
/// specular share and its shadows' strength as the camera's settings say (a renderer splits it:
/// renderapi::Light). Strength 0 when @p headlamp is unlit.
renderapi::Light renderHeadlamp(const Headlamp& headlamp, const glm::vec3& toward);

/// The lighting dials of @p environment that are not the panorama itself: its strength (the
/// Diffuse dial × @p luminanceScale, the factor the viewport normalized the panorama by — 1 for
/// an image handed over already normalized), the ambient fill, the rotation, and what the camera
/// sees — the panorama with the backdrop on (at the Backdrop's Brightness whatever the Diffuse
/// dial says, as the viewport draws it: also with the dial at 0), else the viewport's own
/// background grey, given as the radiance that is that grey under the exposure (the viewport
/// tonemaps its background with the rest of the frame, and so does a render's display transform).
void renderEnvironment(const LightingSettings& lighting, float luminanceScale, renderapi::Environment& environment);

/// WHAT OF THE LIGHTING DIALS A RENDER READS: @p lighting with every dial the functions above do
/// not read put at its default — so that two settings a render draws the SAME picture for compare
/// equal, and a viewport that renders interactively (the Rendered mode) is not started over by a
/// dial that changes nothing in it. Not read: the Specular dial (a path tracer has one
/// environment strength), the rim light, the shadow's Intensity and Reach, the backdrop's Blur
/// and the dome's radius (viewport shortcuts with no physical counterpart), the tonemap (applied
/// to the finished picture, never by an engine) and the Subsurface dial (a material's, to a
/// renderer: RenderMaterialContext — a change of the SCENE). A dial that only matters under
/// another is unread while that one is off: the Backdrop's Brightness with the backdrop off; the
/// key light's direction and Softness with the key dialed out.
/// KEEP IN STEP: a dial that the capture starts to read must be taken out of this function's
/// resets, or the Rendered mode will not follow it.
LightingSettings renderLightingDials(const LightingSettings& lighting);

} // namespace pose

#endif // RENDEREXPORT_H
