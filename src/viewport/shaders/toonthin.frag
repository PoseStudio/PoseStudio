// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// toonthin.frag — THE CARTOON RENDERER'S FEATURE LINES, second pass: a fold's FLOOR.
//
// toonfeature.frag measures how sharply the surface folds inward at every pixel. A fold is a
// valley, and its measure stands over the threshold across the whole of it: some pixels in a
// view of the whole figure, dozens in a close-up — drawn as it is, the line under a breast would
// be a brush stroke up close and a hair from afar. A drawn line follows the valley's FLOOR:
// where the pixel's own normal is the mean of its two neighbours'. The first pass wrote how far
// from that each pixel is, signed; the floor is where the sign CHANGES between a pixel and the
// next across the fold, and of the two the one nearer zero is kept — a band a tap wide, which
// is what the eye's opening and the painted borders are already and what the width pass
// (toonline.frag) expects.
//
// (The first cut kept the pixel whose MEASURE was greatest across the fold. In a close-up a
// fold is one triangle of the mesh wide, the normal turns evenly across a triangle, the measure
// is the same over all of it — and "the greatest" of equal numbers is whichever the rounding
// favours: the line came out as a scatter of dots.)
//
// One more thing makes a fold a LINE and not a hollow: the turn is CONCENTRATED at its floor.
// Half way out to the neighbours the pixel's normal must be most of the way to theirs — in the
// even curve of a hollow (the bowl of an ear) it is half way everywhere, there is no floor, and
// no line is drawn: that is shading's to show. The line's strength grows with how far the
// measure is past the threshold, so a faint fold comes out a thinner line.
//
// It also gives the band its color: the line color, taken by the tint toward the darkened color
// of the surface it lies on (as toonedge.frag does for the first family).
//
// Pass:    PostProcess::recordToonLines, into the second scratch target.
// Inputs:  set 0.0 toonfeature.frag's target, 0.1 the scene's color; push: ToonPush.
// Outputs: location 0 -> rgb = the line's color × its strength, a = its strength.

layout(set = 0, binding = 0) uniform sampler2D uField;
layout(set = 0, binding = 1) uniform sampler2D uColor;

layout(push_constant) uniform PC {
    vec4 texel;      // xy = one pixel in UV, z = the tap distance in pixels
    vec4 lineColor;  // rgb = the line color (linear), a = how far a line takes its surface's color
    vec4 thresholds; // (the first pass's)
    vec4 weights;    // x = the form lines' strength
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    const vec2 kDirs[4] = vec2[4](vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(0.70710678, 0.70710678),
                                  vec2(0.70710678, -0.70710678));
    const vec4 field = textureLod(uField, vUv, 0.0);
    float strength = field.r;
    if (field.g > 1.0) {
        const int   dir = clamp(int(field.b + 1.0e-3), 0, 3);
        const float reach = fract(field.b) * 64.0;
        const vec2  unit = kDirs[dir] * pc.texel.xy;
        const vec2  stride = unit * max(pc.texel.z, 1.0);
        const float here = field.a;
        const float ahead = textureLod(uField, vUv + stride, 0.0).a;
        const float behind = textureLod(uField, vUv - stride, 0.0).a;
        const bool  floorHere = (here * ahead <= 0.0 && abs(here) <= abs(ahead) && ahead != 0.0) ||
                                (here * behind <= 0.0 && abs(here) < abs(behind));
        if (floorHere) {
            const float out0 = textureLod(uField, vUv + unit * reach * 0.5, 0.0).a;
            const float out1 = textureLod(uField, vUv - unit * reach * 0.5, 0.0).a;
            const float gathered = smoothstep(0.7, 1.2, abs(out0 - out1));
            strength = max(strength, pc.weights.x * smoothstep(1.0, 1.6, field.g) * gathered);
        }
    }
    if (strength <= 0.0) {
        outColor = vec4(0.0);
        return;
    }
    vec3 color = pc.lineColor.rgb;
    if (pc.lineColor.a > 0.0) {
        const vec3 surfaceColor = clamp(textureLod(uColor, vUv, 0.0).rgb, vec3(0.0), vec3(1.0));
        color = mix(color, surfaceColor * surfaceColor * 0.45, pc.lineColor.a);
    }
    outColor = vec4(color * strength, strength);
}
