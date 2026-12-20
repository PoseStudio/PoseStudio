// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// Bloom bright-extract (half resolution): keeps only what's brighter than the threshold, with a
// soft knee so highlights ease into blooming instead of popping. Samples the resolved HDR scene.
//
// Pass:    the bloom render pass at half resolution, into bloom target A.
// Inputs:  set 0.0 the (SSS-diffused) HDR resolve; push: x = the luminance threshold.
// Outputs: location 0 -> the pass's single RGBA16F attachment.

#extension GL_GOOGLE_include_directive : enable
#include "color.glsl" // luminance

layout(set = 0, binding = 0) uniform sampler2D uHdr;

layout(push_constant) uniform PC {
    vec4 params; // x = luminance threshold (post-exposure)
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 hdr = texture(uHdr, vUv);
    vec3 c = hdr.rgb;
    float lum = luminance(c);
    // Soft knee: nothing below threshold, ramping to full contribution one luminance unit above it.
    float k = smoothstep(pc.params.x, pc.params.x + 1.0, lum);
    // An IMAGE BACKDROP (backdropimage.frag) marks itself with a negative alpha: a photograph
    // behind the scene is shown as it is and never blooms (its whites are far above the
    // threshold once taken back through the tonemap). Everything else's alpha is 0 or more.
    k *= clamp(1.0 + min(hdr.a, 0.0), 0.0, 1.0);
    outColor = vec4(c * k, 1.0);
}
