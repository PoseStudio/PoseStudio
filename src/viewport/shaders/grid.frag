// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450
#extension GL_GOOGLE_include_directive : enable

// Fragment half of the infinite grid (see grid.vert). Intersects the per-pixel eye ray with
// the ground plane y=0, draws anti-aliased lines using screen-space derivatives, writes a
// correct depth so scene geometry interacts with the grid, and fades the lines out with
// distance so the floor dissolves toward the horizon instead of ending in a hard edge.

layout(push_constant) uniform PC {
    mat4 viewProj;     // also used here to compute correct fragment depth
    vec4 lightRow0;    // key light's ortho view-projection, math rows 0..2 (the bottom row of an
    vec4 lightRow1;    // ortho·rigid transform is always (0,0,0,1), so it's dropped to make room
    vec4 lightRow2;    // for the shadow dials within the 128-byte push budget)
    vec4 shadowParams; // x = intensity (0..1), y = softness (0..1), z = reach (world),
                       // w = 1: no grid lines, the shadow alone (a picture, not the viewport)
} pc;

// The scene's shadow map (set 3 bindings 2/3 in the mesh path; the grid's pipeline binds that
// same set at index 0 and declares only these). Binding 2: comparison sampler (1 = lit).
// Binding 3: the SAME depth image through a non-comparison sampler — raw depths, so the PCSS
// blocker search can measure how far above the floor the caster sits.
layout(set = 0, binding = 2) uniform sampler2DShadow uShadowMap;
layout(set = 0, binding = 3) uniform sampler2D uShadowDepth;

layout(location = 0) in vec3 vNearPoint;
layout(location = 1) in vec3 vFarPoint;
layout(location = 0) out vec4 outColor;

// --- Tunables. Colors are LINEAR: the swapchain is sRGB, so the GPU encodes on store. ---
const vec3  kLineColor    = vec3(0.16);  // soft grey, a touch lighter than the #3E4042 floor (the orthographic
                                         // side views' floor LINE is drawn in it too: lineoverlay.cpp, kGridLineGrey)
const float kMinorSpacing = 1.0;         // world units between fine lines
const float kMajorEvery   = 10.0;        // every Nth line is a brighter "major" line
const float kMajorBoost    = 1.7;        // how much brighter major lines are
const float kFadeDistance  = 60.0;       // grid fully faded out by this distance from camera
const vec3  kShadowColor   = vec3(0.012); // the contact shadow's tint (near-black, linear)
// The PCSS ground shadow — its calibration, its Poisson disk and the function — is shared with
// the image backdrop, which darkens its picture by the same shadow (include/ground_shadow.glsl).
#include "ground_shadow.glsl"

// Anti-aliased line coverage for a lattice with the given world-space spacing. Uses fwidth so
// lines stay ~1px wide at any distance/zoom (and merge gracefully into a tone far away).
float gridCoverage(vec2 worldXZ, float spacing) {
    vec2 coord = worldXZ / spacing;
    vec2 derivative = fwidth(coord);
    vec2 g = abs(fract(coord - 0.5) - 0.5) / derivative;
    return 1.0 - min(min(g.x, g.y), 1.0);
}

// PCSS ground-shadow occlusion of @p world (0 = lit floor, 1 = fully shadowed at contact): the
// shared function, fed this pass's push constants.
float groundShadow(vec3 world) {
    return groundShadowAt(world, pc.lightRow0, pc.lightRow1, pc.lightRow2, pc.shadowParams.xyz);
}

void main() {
    // Ray/plane intersection with y=0. t<=0 means the plane is behind the camera here. A LEVEL
    // ray — every ray of an orthographic side view, where the floor is edge-on — has no
    // intersection at all: dy is 0 (or rounding dust) and t infinite or NaN. Those are discarded
    // here by name: left to go on, the shader wrote a non-finite depth and color and relied on
    // the depth test failing on a NaN to keep them off the screen, which nothing promises. (For
    // every finite t the test is the old `t <= 0`.)
    float dy = vFarPoint.y - vNearPoint.y;
    float t = -vNearPoint.y / dy;
    if (!(t > 0.0) || isinf(t)) {
        discard;
    }
    vec3 fragPos = vNearPoint + t * (vFarPoint - vNearPoint);

    // Write true depth so the grid is occluded by / occludes scene geometry correctly.
    // (Vulkan clip-space z is already in [0,1], the range gl_FragDepth expects.)
    vec4 clip = pc.viewProj * vec4(fragPos, 1.0);
    gl_FragDepth = clip.z / clip.w;

    float minor = gridCoverage(fragPos.xz, kMinorSpacing);
    float major = gridCoverage(fragPos.xz, kMinorSpacing * kMajorEvery);
    float coverage = max(minor, major * kMajorBoost);

    // Fade by distance from the camera (the near-plane point is a good stand-in for the eye. In
    // an orthographic view zoomed in past the camera's near reach it lies up to that reach —
    // 2.6 m of kFadeDistance — BEHIND the eye, Camera::orthoBehind, and stays where it was as the
    // view zooms in: the grid keeps its strength through the zoom).
    float dist = length(fragPos - vNearPoint);
    float fade = clamp(1.0 - dist / kFadeDistance, 0.0, 1.0);

    // Ground/contact shadow: where the key light is occluded, the (otherwise invisible) floor
    // shows the PCSS soft shadow — dark and crisp at the figure's contact points, widening and
    // dissolving with caster height — which is what visually grounds the figure on the plane.
    // Composite the grid lines OVER the shadow patch; both share the distance fade.
    float lineA = pc.shadowParams.w > 0.5 ? 0.0 : clamp(coverage, 0.0, 1.0) * fade;
    float shadowA = groundShadow(fragPos) * kShadowOpacity * fade;
    float outA = lineA + shadowA * (1.0 - lineA);
    if (outA < 0.003) {
        discard; // fully empty floor pixel — skip the blend entirely
    }
    vec3 outCol = (kLineColor * lineA + kShadowColor * shadowA * (1.0 - lineA)) / outA;
    outColor = vec4(outCol, outA);
}
