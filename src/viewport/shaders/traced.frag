// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// THE RENDERED VIEWPORT MODE's picture (rendering/tracedview.h): a path-traced image of the scene,
// made by the render engine, drawn as the HDR scene pass's whole content in place of the
// rasterized scene. Linear radiance with the exposure already applied — what the scene passes
// write in the PBR mode — so the composite tonemaps it like any frame and paints the selection
// outline over it. Blended premultiplied over what the pass holds (TracedView): over an IMAGE
// BACKDROP (backdropimage.frag) the engine rendered over nothing, its floor's shadow kept as
// coverage, and the picture is laid over the backdrop by its own alpha — in linear light, as a
// final render's composite lays it; otherwise its alpha is taken for 1. (The HDR alpha, the
// subsurface mask, is left alone: a path-traced picture has done its own scattering.)
//
// Pass:    the HDR scene pass, first (depth test/write off; the line overlays draw over it).
// Inputs:  set 0.0 the picture (RGBA32F, nearest: it is the window's size, texel for pixel);
//          push: x = 1 over an image backdrop.
// Outputs: location 0 -> the HDR color (location 1, the specular attachment, is masked off).

layout(set = 0, binding = 0) uniform sampler2D uTraced;

layout(push_constant) uniform PC {
    vec4 params; // x = 1: over an image backdrop (the picture's alpha is its coverage)
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 picture = texture(uTraced, vUv);
    float cover = pc.params.x > 0.5 ? clamp(picture.a, 0.0, 1.0) : 1.0;
    outColor = vec4(max(picture.rgb, vec3(0.0)), cover);
}
