// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// Bloom bright-extract (half resolution): keeps only what's brighter than the threshold, with a
// soft knee so highlights ease into blooming instead of popping. Samples the resolved HDR scene.
//
// ALSO THE PLAIN HALF-SIZE COPY (params.z = 1): the picture's light as it is, never negative,
// with nothing taken out - what the image enhancement's two blurred copies are made of
// (PostProcess::recordDetail; composite.frag reads them for clarity, texture and dehaze).
//
// Pass:    the bloom render pass at half resolution, into bloom target A (or a detail target).
// Inputs:  set 0.0 the (SSS-diffused) HDR resolve; push: x = the luminance threshold, y = the
//          knee's width in luminance (1 = the bloom as it always was), z = 1 for the plain copy.
// Outputs: location 0 -> the pass's single RGBA16F attachment.

#extension GL_GOOGLE_include_directive : enable
#include "color.glsl" // luminance

layout(set = 0, binding = 0) uniform sampler2D uHdr;

layout(push_constant) uniform PC {
    vec4 params; // x = luminance threshold (post-exposure), y = the knee's width, z = plain copy (0/1)
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 hdr = texture(uHdr, vUv);
    vec3 c = hdr.rgb;
    if (pc.params.z > 0.5) {
        outColor = vec4(max(c, vec3(0.0)), 1.0); // the plain copy
        return;
    }
    float lum = luminance(c);
    // Soft knee: nothing below threshold, ramping to full contribution a knee's width above it
    // (one luminance unit unless the post processing's Bloom Softness says otherwise).
    float k = smoothstep(pc.params.x, pc.params.x + pc.params.y, lum);
    // An IMAGE BACKDROP (backdropimage.frag) marks itself with a negative alpha: a photograph
    // behind the scene is shown as it is and never blooms (its whites are far above the
    // threshold once taken back through the tonemap). Everything else's alpha is 0 or more.
    k *= clamp(1.0 + min(hdr.a, 0.0), 0.0, 1.0);
    outColor = vec4(c * k, 1.0);
}
