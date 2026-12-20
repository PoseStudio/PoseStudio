// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// Screen-space subsurface scattering: one axis of a masked, per-channel-width Gaussian over the
// HDR scene (run twice, H then V). The source's ALPHA is the SSS mask the opaque mesh pass wrote
// (per-pixel translucency: skin ~0.9, cloth/eyes/backdrop 0) — it scales the kernel and weights
// every tap, so light diffuses within skin and never bleeds across the silhouette onto the
// background. Red diffuses farthest, then green, then blue — the diffusion profile that makes
// skin read as flesh (soft red shadow edges) instead of painted plastic.
//
// Pass:    the bloom render pass at FULL resolution, twice: H into the SSS scratch target, V
//          back into the HDR resolve image (in place).
// Inputs:  set 0.0 the source (the HDR resolve for H, the scratch for V); 0.1 the scene's
//          SPECULAR resolve (read by the V pass only); push: texel size + blur direction.
// Outputs: location 0 -> the pass's single RGBA16F attachment (alpha carries the mask through).

layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1) uniform sampler2D uSpec; // scene SPECULAR (V pass only; H binds uSrc)

layout(push_constant) uniform PC {
    vec4 params; // xy = texel size, zw = blur direction (1,0) or (0,1)
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

const float kRadiusPx = 6.0;                     // kernel half-width at full mask, in pixels
const vec3  kFalloff  = vec3(2.0, 6.0, 10.0);    // per-channel Gaussian falloff (R widest)

void main() {
    // Only DIFFUSE light diffuses through skin — the mesh pass routes specular to its own target,
    // and the V (final) pass adds it back here, over the blurred result. Blurring specular smeared
    // every glint into a wet-looking film, which no amount of material tuning could dry out.
    vec3 specAdd = (pc.params.w > 0.5) ? texture(uSpec, vUv).rgb : vec3(0.0);
    vec4 center = texture(uSrc, vUv);
    if (center.a < 0.03) {
        outColor = vec4(center.rgb + specAdd, center.a); // not skin — untouched (plus its specular)
        return;
    }
    vec2 stepUv = pc.params.xy * pc.params.zw * kRadiusPx * center.a;
    vec3 sum = center.rgb;
    vec3 wsum = vec3(1.0);
    for (int i = 1; i <= 4; ++i) {
        float t = float(i) * 0.25; // tap distance fraction: 0.25 .. 1.0
        vec3 w = exp(-t * t * kFalloff);
        // (Explicit level 0: these taps follow the early return above — a per-pixel condition,
        // under which an implicit level of detail is undefined. The source has one level.)
        vec4 s1 = textureLod(uSrc, vUv + stepUv * t, 0.0);
        vec4 s2 = textureLod(uSrc, vUv - stepUv * t, 0.0);
        // (max: an IMAGE BACKDROP writes a NEGATIVE alpha, its mark against the bloom —
        // backdropimage.frag — and is no skin either.)
        vec3 w1 = w * max(s1.a, 0.0); // taps weighted by THEIR mask: no pulling from non-skin
        vec3 w2 = w * max(s2.a, 0.0);
        sum += s1.rgb * w1 + s2.rgb * w2;
        wsum += w1 + w2;
    }
    outColor = vec4(sum / wsum + specAdd, center.a); // mask rides through for the second axis
}
