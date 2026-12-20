// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// The key light's shadow map, the MASKED CARDS' half (paired with shadowcutout.vert): depth
// where the card's strands are, IN PROPORTION TO HOW MUCH OF THE TEXEL THEY COVER — the mask
// (times the opacity) against a dither fixed on the map's texels, so a texel of the map that a
// lock covers by two thirds casts in two thirds of the shadow-map texels it falls on, and the
// lookup's filter (key_shadow.glsl) makes that a two-thirds shadow: light through hair, as a
// path tracer's shadow rays find it. (A cut at a half, as the viewport's own samples take, would
// make a lock seen from the light's distance a solid shadow, and a sparse fringe none.)
//
// Pass:    the shadow-map pass (depth only).
// Inputs:  set 1.0 the base color map, with the card's mask baked into its alpha
//          (bakeCutoutIntoBaseColor); the UV and opacity from shadowcutout.vert.
// Outputs: none — rasterized depth is the entire output, as shadow.frag's.

layout(set = 1, binding = 0) uniform sampler2D uDiffuse;

layout(location = 0) in vec2 vUv;
layout(location = 1) flat in float vOpacity;

void main() {
    float cover = texture(uDiffuse, vUv).a * vOpacity;
    float dither = fract(52.9829189 * fract(dot(floor(vUv * 2048.0), vec2(0.06711056, 0.00583715))));
    if (cover <= dither) {
        discard;
    }
}
