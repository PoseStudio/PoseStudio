// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// toon_record.glsl — THE CARTOON RENDERER'S RECORD: what the scene pass writes for the line
// passes, and how they read it. ONE definition of the contract for the shader that writes it
// (toon.glsl's toonShade, in mesh.frag) and the three that read it (toonedge.frag,
// toonfeature.frag, toonthin.frag).
//
// The cartoon renderer's lines are not geometry: they are found in a per-pixel RECORD of every
// opaque surface, which the cartoon mode's scene pass writes where the PBR mode writes its
// specular (the HDR pass's second attachment) and its SSS mask (the color's alpha):
//
//   record.xy = the view-space normal's x and y (z is positive: recordNormal)
//   record.z  = THE DEPTH, as a quantity that runs STRAIGHT across the screen wherever a surface
//               is flat — so an outline is where its second difference is not nothing, at any
//               angle to the view: one over the distance in a perspective view (the rasterizer's
//               own gl_FragCoord.w), and in an orthographic one 2 less the distance in units of
//               the camera's own (`orthoScale` = 1 / the camera's distance; 0 says "perspective").
//               0 = nothing there (the backdrop: the attachment's clear value).
//   record.w  = the FIRST color signature (under 1) + the surface's CLASS: nothing added for
//               an ordinary surface, kToonRecordApart (4) for one SET APART from it — an
//               eyeball's, or a zone a drawing outlines (lips). Signatures are compared within a
//               class; where the two classes meet is a feature line. WHY 4: the record is
//               written multisampled and RESOLVED BY AVERAGING, so a pixel the two classes share
//               holds k/N of the offset (N samples, k of them set apart) plus a mix of two
//               signatures that means nothing. With an offset of 4 every such mix lands in
//               [1, 4) — at 4 samples 1.x, 2.x or 3.x, at 2 samples 2.x — while a pure ordinary
//               pixel stays under 1 and a pure set-apart one at 4 or above: toonRecordClass
//               tells the three apart exactly. (With the first cut's offset of 2 only an even
//               split read as "shared": one sample of an eye over three of skin resolved to
//               0.5 + a mixed signature — an ORDINARY pixel with a color the skin does not have
//               — and the texture lines drew a second line along every eye opening and lip
//               outline, beside the feature line that owns them. A half float steps by 0.004 in
//               [4, 8): under every signature threshold.)
//   color.a   = the SECOND color signature.
//
// The two signatures are two different weighings of the surface's flattened color (the cartoon
// map, never finer than a 512-texel map): a border of the painted color is where either changes.
//
// Included by: mesh.frag (after toon.glsl's needs — it is pure), toonedge.frag, toonfeature.frag,
// toonthin.frag. Needs nothing of the includer: every value is passed in.

// What the first signature carries on top for a surface set apart (see record.w above).
const float kToonRecordApart = 4.0;

// The four directions the line passes look along (each both ways): across, down and the two
// diagonals of the pixel grid.
const vec2 kToonDirs[4] = vec2[4](vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(0.70710678, 0.70710678),
                                  vec2(0.70710678, -0.70710678));

// --- writing (the scene pass) ---------------------------------------------------------------

// record.z of an ORTHOGRAPHIC view for a point @p distance from the camera along the view.
// (A perspective view records gl_FragCoord.w as it is.)
float toonRecordOrthoDepth(float distance, float orthoScale) {
    return max(2.0 - distance * orthoScale, 0.05);
}

// record.w: the first signature of the flattened color @p lineColor, with the class.
float toonRecordFirst(vec3 lineColor, bool setApart) {
    float signature = min(sqrt(max(dot(lineColor, vec3(0.35, 0.5, 0.15)), 0.0)), 0.99);
    return signature + (setApart ? kToonRecordApart : 0.0);
}

// color.a: the second signature.
float toonRecordSecond(vec3 lineColor) {
    return 0.5 + 0.5 * (lineColor.r - lineColor.b);
}

// --- reading (the line passes) --------------------------------------------------------------

// The view-space normal of a record.
vec3 toonRecordNormal(vec4 record) {
    vec2 xy = record.xy;
    return vec3(xy, sqrt(max(1.0 - dot(xy, xy), 0.0)));
}

// The class of a record's fourth value: 0 an ordinary surface, 2 one set apart, 1 a pixel the
// two SHARE (its signature is a mix: compared with nothing) — and the first signature in it
// (meaningful for classes 0 and 2).
float toonRecordClass(float w) {
    return w < 1.0 ? 0.0 : (w >= kToonRecordApart ? 2.0 : 1.0);
}
float toonRecordSignature(float w) {
    return w >= kToonRecordApart ? w - kToonRecordApart : w;
}

// The distance from the camera of a recorded depth (record.z).
float toonRecordDistance(float depth, float orthoScale) {
    return orthoScale > 0.0 ? (2.0 - depth) / orthoScale : 1.0 / max(depth, 1.0e-6);
}

// A PAINTED BORDER between a pixel and a neighbour of its class: how much the painted color
// changes between the two, by either signature — reported on the DARKER side alone (the line is
// drawn there), 0 on the other.
float toonPaintedBorder(float centreSig, float centreSig2, float sideSig, float sideSig2) {
    if (centreSig <= sideSig + 0.004) {
        return max(sideSig - centreSig, abs(sideSig2 - centreSig2) * 0.8);
    }
    return 0.0;
}

// A line's color: the line color @p ink, taken by @p tint toward the color of the surface it
// outlines, deepened — a color multiplied by itself darkens and gains saturation, as a line
// drawn in a darker shade of the same paint does.
vec3 toonLineColor(vec3 ink, float tint, vec3 surface) {
    vec3 surfaceColor = clamp(surface, vec3(0.0), vec3(1.0));
    return mix(ink, surfaceColor * surfaceColor * 0.45, tint);
}
