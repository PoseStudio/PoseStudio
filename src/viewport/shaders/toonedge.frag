// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// toonedge.frag — THE CARTOON RENDERER'S LINES, first pass: WHERE a line belongs.
//
// The lines are not geometry. The scene pass of the cartoon mode records, per pixel of every
// opaque surface (mesh.frag's toonShade): the view-space normal, a depth that runs STRAIGHT
// across the screen wherever a surface is flat, and two signatures of the surface's flattened
// color. This pass looks at each pixel's neighbours in that record and writes how strongly a
// line belongs there, and in which color:
//
//   OUTLINES — where one surface stands in front of another, or of the backdrop. A flat surface's
//   recorded depth has no second difference at any angle to the view (that is what "runs
//   straight" buys: no false lines on a floor seen at a grazing angle), so the test is the
//   second difference itself, relative to the depth: a step of a few percent of the distance.
//   ONE-SIDED: the line is drawn on the FAR side of the step — outside the nearer surface, which
//   keeps its whole shape (a finger is not eaten by its own outline).
//
//   CREASES — where the surface's normal turns sharply between neighbours: a fold of cloth, the
//   wing of a nose, an eyelid. One-sided too: on the side that faces further from the viewer.
//
//   TEXTURE LINES — where the painted color changes: brows, lips, an iris, a garment's print.
//   Drawn on the darker side.
//
// Each kind has its own sensitivity (the threshold a difference must pass; 0 = that kind off)
// and its own weight, so a crease is a lighter line than an outline. The line's color is the
// line color, taken by `tint` toward a darkened version of the surface it outlines — the
// nearest surface among the pixel and its neighbours.
//
// The neighbours stand `tap` pixels away — one pixel of a 1080-pixel-high picture — so a render
// of any size finds the lines the viewport shows. What comes out is a band about that wide; the
// second pass (toonline.frag) widens it to the line's width and lays it over the scene.
//
// ANTIALIASED OUTLINES (the TOON_EDGE_MS variant, toonedgems.frag — every multisampled device).
// The record is one value a PIXEL, so a test made on it says "line" or "no line" for a whole
// pixel: the band follows the pixel grid in stair-steps, and no widening afterwards can take
// them out — the user's first look at the mode: "the outline needs antialiasing". But the scene
// was drawn multisampled, and its DEPTH is kept sample by sample. So the outline test is made
// once per SAMPLE — the same second difference, between a sample and the same-numbered samples
// of the neighbouring pixels, a grid of points shifted by that sample's place in the pixel —
// and the line's strength is the share of the pixel's samples that pass: at four samples a
// silhouette's outline has the edge the silhouette itself has. A stored depth is taken back to
// the record's quantity first (lineDepth), so the thresholds mean what they mean per pixel.
// Creases and texture lines lie INSIDE a surface, which is shaded once a pixel: they stay per
// pixel, and are smoothed by the second pass alone.
//
// Pass:    PostProcess::recordToonLines, into the full-size scratch target.
// Inputs:  set 0.0 the scene's color (alpha = the second color signature), 0.1 the record
//          (normal.xy, depth, the first signature + the surface's class), 0.2 the scene's depth, multisampled (the
//          variant alone); push: ToonPush (postprocess.cpp).
// Outputs: location 0 -> rgb = the line's color × its strength, a = its strength.

layout(set = 0, binding = 0) uniform sampler2D uColor;
layout(set = 0, binding = 1) uniform sampler2D uRecord;
#ifdef TOON_EDGE_MS
layout(set = 0, binding = 2) uniform sampler2DMS uDepth;
#endif

layout(push_constant) uniform PC {
    vec4 texel;      // xy = one pixel in UV, z = the tap distance in pixels; w = an orthographic
                     // view's depth scale (one over the camera's distance), 0 = perspective
    vec4 lineColor;  // rgb = the line color (linear), a = how far a line takes its surface's color
    vec4 thresholds; // x = outline (relative depth step), y = crease (1 - cos of the turn),
                     // z = texture (signature difference); 0 = that kind is off;
                     // w = the scene projection's [2][2]
    vec4 weights;    // x = outline, y = crease, z = texture: each kind's strength;
                     // w = the scene projection's [3][2]
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

vec3 normalOf(vec4 record) {
    vec2 xy = record.xy;
    return vec3(xy, sqrt(max(1.0 - dot(xy, xy), 0.0)));
}

#ifdef TOON_EDGE_MS
// The scene's depth at sample @p s of pixel @p p, as the quantity the scene pass records (mesh.frag,
// toonShade): one over the distance in a perspective view, 2 less the distance in units of the
// camera's own in an orthographic one — both straight lines across the screen on a flat surface
// — and 0 for the backdrop.
float lineDepth(ivec2 p, int s) {
    const float z = texelFetch(uDepth, p, s).r;
    if (z >= 1.0) {
        return 0.0;
    }
    if (pc.texel.w > 0.0) {
        const float distance = (pc.weights.w - z) / pc.thresholds.w;
        return max(2.0 - distance * pc.texel.w, 0.05);
    }
    return (z + pc.thresholds.w) / pc.weights.w;
}
#endif

void main() {
    const vec2 kDirs[4] = vec2[4](vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(0.70710678, 0.70710678),
                                  vec2(0.70710678, -0.70710678));
    const vec4  centre = textureLod(uRecord, vUv, 0.0);
    const vec3  centreN = normalOf(centre);
    const float centreSig2 = textureLod(uColor, vUv, 0.0).a;
    const bool  surface = centre.z > 0.0;
    // The first signature carries the surface's CLASS in its whole part (mesh.frag: 0 an ordinary
    // surface, 2 an eyeball's, something between where a pixel is shared). Signatures are
    // compared within a class: the border BETWEEN two — an eye's opening — is a feature line
    // (toonfeature.frag), with that family's width.
    const float centreClass = floor(centre.w + 1.0e-3);
    const float centreSig = fract(centre.w);

    float outline = 0.0;
    float crease = 0.0;
    float paint = 0.0;
    float nearest = centre.z;
    vec2  nearestUv = vUv;
    for (int i = 0; i < 4; ++i) {
        const vec2 offset = kDirs[i] * pc.texel.xy * pc.texel.z;
        vec4       side[2];
        vec2       sideUv[2];
        sideUv[0] = vUv + offset;
        sideUv[1] = vUv - offset;
        side[0] = textureLod(uRecord, sideUv[0], 0.0);
        side[1] = textureLod(uRecord, sideUv[1], 0.0);
        // The outline: this pixel lies BEHIND the line through its two neighbours.
        const float behind = side[0].z + side[1].z - 2.0 * centre.z;
        outline = max(outline, behind / max(max(side[0].z, side[1].z), max(centre.z, 1.0e-6)));
        for (int s = 0; s < 2; ++s) {
            if (side[s].z > nearest) {
                nearest = side[s].z;
                nearestUv = sideUv[s];
            }
            if (!surface || side[s].z <= 0.0) {
                continue; // (the backdrop has no normal and no color: its border is the outline's)
            }
            // Only between neighbours at about the same depth: across a depth step the two
            // belong to different surfaces, and that border is the outline's as well.
            if (abs(side[s].z - centre.z) > 0.06 * max(side[s].z, centre.z)) {
                continue;
            }
            const vec3 sideN = normalOf(side[s]);
            if (centreN.z <= sideN.z + 0.01) {
                crease = max(crease, 1.0 - dot(centreN, sideN));
            }
            if (floor(side[s].w + 1.0e-3) != centreClass || centreClass == 1.0) {
                continue;
            }
            const float sideSig = fract(side[s].w);
            const float sideSig2 = textureLod(uColor, sideUv[s], 0.0).a;
            if (centreSig <= sideSig + 0.004) {
                paint = max(paint, max(sideSig - centreSig, abs(sideSig2 - centreSig2) * 0.8));
            }
        }
    }

    float strength = 0.0;
    if (pc.thresholds.x > 0.0) {
#ifdef TOON_EDGE_MS
        // The outline, sample by sample (the file comment): the share of this pixel's samples
        // that lie behind the line through their two neighbours.
        const ivec2 last = textureSize(uDepth) - ivec2(1);
        const ivec2 pixel = ivec2(gl_FragCoord.xy);
        const int   samples = textureSamples(uDepth);
        float       passed = 0.0;
        for (int s = 0; s < samples; ++s) {
            const float own = lineDepth(pixel, s);
            float       most = 0.0;
            for (int i = 0; i < 4; ++i) {
                const ivec2 reach = ivec2(round(kDirs[i] * max(pc.texel.z, 1.0)));
                const float a = lineDepth(clamp(pixel + reach, ivec2(0), last), s);
                const float b = lineDepth(clamp(pixel - reach, ivec2(0), last), s);
                most = max(most, (a + b - 2.0 * own) / max(max(a, b), max(own, 1.0e-6)));
            }
            passed += smoothstep(pc.thresholds.x, pc.thresholds.x * 2.5, most);
        }
        strength = max(strength, pc.weights.x * passed / float(samples));
#else
        strength = max(strength, pc.weights.x * smoothstep(pc.thresholds.x, pc.thresholds.x * 2.5, outline));
#endif
    }
    if (pc.thresholds.y > 0.0) {
        strength = max(strength, pc.weights.y * smoothstep(pc.thresholds.y, pc.thresholds.y * 2.0, crease));
    }
    if (pc.thresholds.z > 0.0) {
        strength = max(strength, pc.weights.z * smoothstep(pc.thresholds.z, pc.thresholds.z * 2.0, paint));
    }
    if (strength <= 0.0) {
        outColor = vec4(0.0);
        return;
    }
    // The line's color: the line color, or — by the tint — the surface's own, deepened: a color
    // multiplied by itself darkens and gains saturation, as a line drawn in a darker shade of
    // the same paint does.
    vec3 color = pc.lineColor.rgb;
    if (pc.lineColor.a > 0.0) {
        const vec3 surfaceColor = clamp(textureLod(uColor, nearestUv, 0.0).rgb, vec3(0.0), vec3(1.0));
        color = mix(color, surfaceColor * surfaceColor * 0.45, pc.lineColor.a);
    }
    outColor = vec4(color * strength, strength);
}
