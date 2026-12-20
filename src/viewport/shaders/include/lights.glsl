// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// lights.glsl — THE SCENE'S LIGHT OBJECTS as a surface point sees them, and the skin's wrapped
// diffuse response to a light.
//
// The light objects the user places (point, spot, area and sun lights: scene/scenelight.h, the
// Lights tab) ride the camera block as cam.lights[0 .. cam.lightInfo.x) (camera_ubo.glsl;
// scene/cameraubo.cpp fills them). Two shade modes loop over them — the PBR branch of mesh.frag
// and the cartoon surface (toon.glsl) — and both ask ONE question first: from where, and how
// strongly, does this light reach this point? sceneLightAt() answers it, so the two cannot come
// to disagree about a cone's edge or a light's reach. (No shadow: the viewport shadows the key
// light alone; a render and the Rendered mode trace every light's.)
//
// Included by: mesh.frag (before toon.glsl, which calls sceneLightAt). Needs: camera_ubo.glsl
// (`cam`).

// How strongly light object @p index lights @p worldPos — the factor on its color
// (cam.lights[index].color.rgb: the irradiance it gives a surface facing it a metre away, on its
// axis) — and, in @p toward, the unit direction from the point TO the light. By kind
// (position.w): a SUN (3) lights everything alike along its own direction; a POINT light (0)
// falls off with the distance squared, never nearer than its radius (direction.w = the least
// squared distance: no singularity on its surface); a SPOT (1) is a point light inside its cone,
// with a soft edge (color.w = the cosine of the half cone, params.x = the edge's slope); an AREA
// light (2) by the cosine off its face's own axis — nothing behind it. 0 = not lit at all.
float sceneLightAt(int index, vec3 worldPos, out vec3 toward) {
    vec4 lp = cam.lights[index].position;
    vec4 ld = cam.lights[index].direction;
    int  lightKind = int(lp.w + 0.5);
    if (lightKind == 3) {
        toward = -ld.xyz;
        return 1.0;
    }
    vec3 toLight = lp.xyz - worldPos;
    toward = normalize(toLight);
    float falloff = 1.0 / max(dot(toLight, toLight), ld.w);
    float along = dot(-toward, ld.xyz); // the cosine off the light's own axis
    if (lightKind == 1) {
        falloff *= smoothstep(0.0, 1.0, (along - cam.lights[index].color.w) * cam.lights[index].params.x);
    } else if (lightKind == 2) {
        falloff *= max(along, 0.0);
    }
    return falloff;
}

// A light's diffuse response on a surface that scatters it beneath the skin: a per-channel
// WRAPPED Lambert, the classic cheap skin-translucency model — red wraps farthest past the
// terminator, then green, then blue, giving the warm terminator band of real skin that decays to
// NEUTRAL darkness deep in shadow. The (1 + w)² denominator keeps each channel energy-conserving
// (it also relaxes the lit side a little instead of stacking onto it). @p ndl is the UNCLAMPED
// N·L; @p sssLocal the local subsurface amount in 0..1 — at 0 this is plain clamped Lambert.
// (Do NOT replace it with an additive "warm band": that saturated across the whole shadow side
// and tinted a figure's back red.)
vec3 wrappedLambert(float ndl, float sssLocal) {
    vec3 wrapW   = vec3(0.40, 0.16, 0.08) * sssLocal;
    vec3 onePlus = vec3(1.0) + wrapW;
    return clamp((vec3(ndl) + wrapW) / (onePlus * onePlus), 0.0, 1.0);
}
