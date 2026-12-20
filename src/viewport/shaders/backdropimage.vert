// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450
#extension GL_GOOGLE_include_directive : enable

// The image backdrop's fullscreen triangle (backdropimage.frag): the frame's UV, and — for the
// floor's shadow the picture is darkened by — each pixel's eye ray as two world points, on the
// near and the far plane, unprojected through the camera block (grid.vert's construction: on a
// plane of constant clip depth the unprojected point is affine in the screen, so interpolating
// it is exact).

#include "camera_ubo.glsl"
#include "fullscreen.glsl"

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec3 vNearPoint;
layout(location = 2) out vec3 vFarPoint;

vec3 unproject(vec2 ndcXY, float ndcZ, mat4 invViewProj) {
    vec4 world = invViewProj * vec4(ndcXY, ndcZ, 1.0);
    return world.xyz / world.w;
}

void main() {
    vec2 p = kTri[gl_VertexIndex];
    vUv = p * 0.5 + 0.5;
    mat4 invViewProj = inverse(cam.viewProj);
    vNearPoint = unproject(p, 0.0, invViewProj); // (Vulkan clip depth: 0 near, 1 far)
    vFarPoint = unproject(p, 1.0, invViewProj);
    gl_Position = vec4(p, 0.0, 1.0);
}
