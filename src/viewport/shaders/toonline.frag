// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// toonline.frag — THE CARTOON RENDERER'S LINES, second pass: the line's WIDTH, and the line laid
// over the scene.
//
// toonedge.frag leaves a band about a pixel wide (of a 1080-pixel-high picture) wherever a line
// belongs, as color × strength and strength. A wider line is that band BLURRED and CUT: a
// separable Gaussian (this shader run twice, across and then down) spreads the band, and where
// what is left stands over a threshold there is ink. The threshold is the blurred value of a
// full-strength band at half the line's width — computed by the caller, with the values half a
// pixel to either side of it as the two ends of a one-pixel antialiased edge, a STRAIGHT ramp
// between them (an S-shaped one, the first cut, made the edge half as wide: a hard line with a
// faint fringe, its stair-steps showing) — so a strong line
// is exactly as wide as asked, round at its ends and its corners, and a WEAKER one (a crease, a
// faint texture border) comes out thinner and gives out sooner: the weight of the line follows
// the strength of what it draws, as a pen's does. A line no wider than the band is the band
// itself (sigma 0: one tap), at its strength.
//
// Run as the across pass it writes the blurred band on; as the down pass it writes the line —
// its color, with its coverage as alpha — and the pipeline BLENDS that over the scene's color.
//
// Pass:    ToonLines::record (rendering/toonlines.h) — across into the second scratch target, down into the
//          scene's color (the overlay pass: loaded, blended).
// Inputs:  set 0.0 the previous pass's target; push: ToonPush (toonlines.cpp).
// Outputs: location 0 -> the blurred band (across), or the line's color and coverage (down).

layout(set = 0, binding = 0) uniform sampler2D uSrc;

layout(push_constant) uniform PC {
    vec4 texel;  // xy = one pixel in UV, z = the Gaussian's sigma in pixels (0 = no blur)
    vec4 dir;    // xy = the blur's direction; z = 1 for the pass that lays the line down
    vec4 cut;    // x, y = the threshold's two ends (the band's value half a pixel outside and
                 // inside the line's edge); z = 1 when the band itself is the line (no cut);
                 // w = the line's opacity
    vec4 unused;
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    const float sigma = pc.texel.z;
    vec4 sum = textureLod(uSrc, vUv, 0.0);
    if (sigma > 0.3) {
        // (Taps at whole pixels out to 2.6 sigma: under one part in a hundred of the weight is
        // left beyond.)
        const int   radius = min(int(ceil(sigma * 2.6)), 48);
        const vec2  stride = pc.texel.xy * pc.dir.xy;
        const float falloff = -0.5 / (sigma * sigma);
        float weight = 1.0;
        for (int i = 1; i <= radius; ++i) {
            const float w = exp(float(i * i) * falloff);
            sum += (textureLod(uSrc, vUv + stride * float(i), 0.0) + textureLod(uSrc, vUv - stride * float(i), 0.0)) * w;
            weight += 2.0 * w;
        }
        sum /= weight;
    }
    if (pc.dir.z < 0.5) {
        outColor = sum;
        return;
    }
    const float coverage = pc.cut.z > 0.5 ? clamp(sum.a, 0.0, 1.0) : clamp((sum.a - pc.cut.x) / (pc.cut.y - pc.cut.x), 0.0, 1.0);
    outColor = vec4(sum.rgb / max(sum.a, 1.0e-5), coverage * pc.cut.w);
}
