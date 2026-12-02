// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// toonfeature.frag — THE CARTOON RENDERER'S FEATURE LINES, first pass: WHERE a feature is.
//
// The outline, the creases and the texture lines (toonedge.frag) draw a figure's contour. What a
// drawing adds inside it are the FEATURES: the eyes' openings, the mouth and the wing of a nose,
// the folds of an ear, the line under a breast, a navel, the edge of the lips and of an areola.
// They are a second family of lines, with a width of their own, found here in the same record:
//
//   THE EYE'S OPENING, THE MOUTH'S OUTLINE — where a surface SET APART (the record's class 2:
//   mesh.frag — an eyeball's, or a zone the model outlines as a feature: lips) meets one that is
//   not: the lids, the skin round the mouth. A band on the ordinary surface's side.
//
//   FORM LINES — where the surface FOLDS INWARD: the normals of two points either side of the
//   pixel lean toward each other. The two points stand a fixed distance apart IN THE SCENE (three
//   and a half millimetres each way — two pixels in a view of the whole figure, dozens close up),
//   and the measure is a CURVATURE, the normals' turn over that distance: so the threshold is a
//   property of the form and means the same in a close-up and across the room. A fold is a
//   valley that wide, though, and a drawn line follows its FLOOR: this pass also writes WHERE IN
//   THE FOLD the pixel is — how much nearer its own normal is to one neighbour's than to the
//   other's, zero where it is their mean — and the next (toonthin.frag) keeps the pixels where
//   that changes sign. Convex forms — a nose's bridge, a knuckle — turn the other way and draw
//   nothing; a step in depth is the outline's.
//
//   PAINTED FEATURES — a border of the painted color too faint for the texture lines' own
//   setting: lips, an areola. The same test as theirs (toonedge.frag), at this family's threshold.
//
// Pass:    PostProcess::recordToonLines, into the first scratch target.
// Inputs:  set 0.0 the scene's color (alpha = the second color signature), 0.1 the record
//          (normal.xy, depth, the first signature + the class); push: ToonPush (postprocess.cpp).
// Outputs: location 0 -> r = the strength of what is a band already (the eye's opening, a painted
//          border), g = the form measure over its threshold (1 = at it; capped at 8), b = the
//          direction it was found along (its index, the whole part) and how far out its two
//          points stand (pixels / 64, the fraction), a = where in the fold the pixel is (-1 .. 1).

layout(set = 0, binding = 0) uniform sampler2D uColor;
layout(set = 0, binding = 1) uniform sampler2D uRecord;

layout(push_constant) uniform PC {
    vec4 texel;      // xy = one pixel in UV, z = the tap distance in pixels; w = an orthographic
                     // view's depth scale (one over the camera's distance), 0 = perspective
    vec4 lineColor;  // (the next pass's)
    vec4 thresholds; // x = form: the curvature a fold must have, per metre; y = painted: the
                     // signature difference; 0 = that kind is off; z = 1: the eyes' openings;
                     // w = the size of a pixel in the scene at a distance of one (a perspective
                     // view) or at any (an orthographic one)
    vec4 weights;    // x = form, y = painted, z = the eye's opening: each kind's strength;
                     // w = how far either side of the pixel a fold's two points stand, in metres
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// The record's fourth value is the first color signature (under 1) plus the surface's class:
// 0 an ordinary surface, 2 an eyeball's; a pixel the two share resolves to something between.
float classOf(float w) {
    return floor(w + 1.0e-3);
}

// The distance from the camera of a recorded depth (toonShade: one over it in a perspective
// view; 2 less it, in units of the camera's own distance, in an orthographic one).
float distanceOf(float depth) {
    return pc.texel.w > 0.0 ? (2.0 - depth) / pc.texel.w : 1.0 / max(depth, 1.0e-6);
}

void main() {
    const vec2 kDirs[4] = vec2[4](vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(0.70710678, 0.70710678),
                                  vec2(0.70710678, -0.70710678));
    const vec4  centre = textureLod(uRecord, vUv, 0.0);
    if (centre.z <= 0.0) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0); // the backdrop: its border is the outline's
        return;
    }
    const float centreClass = classOf(centre.w);
    const float centreSig = fract(centre.w);
    const float centreSig2 = textureLod(uColor, vUv, 0.0).a;
    const float centreDistance = distanceOf(centre.z);
    // A pixel's size in the scene, here.
    const float pixel = pc.thresholds.w * (pc.texel.w > 0.0 ? 1.0 : centreDistance);

    float eye = 0.0;
    float paint = 0.0;
    float form = 0.0;
    float formDir = 0.0;
    float formAt = 0.0;
    // The fold's reach in pixels: its distance in the scene, never under two taps (far away a
    // fold is as wide as that or is not found) nor over 32 (the closest close-ups).
    const float reach = clamp(pc.weights.w / max(pixel, 1.0e-7), 2.0 * pc.texel.z, min(32.0 * pc.texel.z, 63.0));
    // A FOLD is one continuous surface: how far the pixel may lie behind the line through its two
    // neighbours and still be the floor of one — walls as steep as two in one — in the record's
    // own units (a step in depth beyond that is two surfaces: the outline's).
    const float reachWorld = reach * pixel;
    const float foldDepth = 4.0 * reachWorld * (pc.texel.w > 0.0 ? pc.texel.w : centre.z * centre.z);
    for (int i = 0; i < 4; ++i) {
        // --- the eye's opening and the painted borders: neighbours a tap away ---
        const vec2 offset = kDirs[i] * pc.texel.xy * pc.texel.z;
        for (int s = 0; s < 2; ++s) {
            const vec2  sideUv = vUv + (s == 0 ? offset : -offset);
            const vec4  side = textureLod(uRecord, sideUv, 0.0);
            if (side.z <= 0.0) {
                continue;
            }
            const float sideClass = classOf(side.w);
            if (centre.w < 2.0 && side.w >= 2.0) {
                eye = 1.0; // an eyeball's surface next to what is not one
            }
            if (sideClass != centreClass || centreClass != 0.0) {
                continue; // (signatures compare within a class — and what is set apart, an eye,
                          // has its strong borders drawn by the texture lines: at this family's
                          // finer threshold an iris fills with rings)
            }
            if (abs(side.z - centre.z) > 0.06 * max(side.z, centre.z)) {
                continue; // (another surface: the outline's border)
            }
            const float sideSig = fract(side.w);
            const float sideSig2 = textureLod(uColor, sideUv, 0.0).a;
            if (centreSig <= sideSig + 0.004) {
                paint = max(paint, max(sideSig - centreSig, abs(sideSig2 - centreSig2) * 0.8));
            }
        }
        // --- the form: the two neighbours further out, on an ordinary surface ---
        if (pc.thresholds.x <= 0.0 || centreClass != 0.0) {
            continue;
        }
        const vec2  formOffset = kDirs[i] * pc.texel.xy * reach;
        const vec4  a = textureLod(uRecord, vUv + formOffset, 0.0);
        const vec4  b = textureLod(uRecord, vUv - formOffset, 0.0);
        if (a.z <= 0.0 || b.z <= 0.0 || classOf(a.w) != 0.0 || classOf(b.w) != 0.0) {
            continue;
        }
        const float most = max(max(a.z, b.z), centre.z);
        if (abs(a.z - centre.z) > 0.06 * most || abs(b.z - centre.z) > 0.06 * most ||
            abs(a.z + b.z - 2.0 * centre.z) > foldDepth) {
            continue;
        }
        // The normals' turn TOWARD each other along this direction (the screen's y runs down,
        // the view's up): positive in a hollow, negative on a bulge.
        const vec2  along = vec2(kDirs[i].x, -kDirs[i].y);
        const float turn = dot(b.xy - a.xy, along);
        if (turn <= 0.0) {
            continue;
        }
        // ... over the distance between the two points in the scene.
        const float across = 2.0 * reach * pixel;
        const float deep = distanceOf(a.z) - distanceOf(b.z);
        const float curvature = turn / max(sqrt(across * across + deep * deep), 1.0e-6);
        if (curvature > form) {
            form = curvature;
            formDir = float(i);
            // Where in the fold: +1 with the pixel's normal at the one neighbour's, -1 at the
            // other's, 0 where it is their mean — the floor.
            formAt = clamp(dot(2.0 * centre.xy - a.xy - b.xy, along) / turn, -1.0, 1.0);
        }
    }

    float band = 0.0;
    if (pc.thresholds.z > 0.5) {
        band = max(band, pc.weights.z * eye);
    }
    if (pc.thresholds.y > 0.0) {
        band = max(band, pc.weights.y * smoothstep(pc.thresholds.y, pc.thresholds.y * 2.0, paint));
    }
    const float measure = pc.thresholds.x > 0.0 ? min(form / pc.thresholds.x, 8.0) : 0.0;
    outColor = vec4(band, measure, formDir + reach / 64.0, formAt);
}
