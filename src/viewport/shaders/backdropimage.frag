// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450
#extension GL_GOOGLE_include_directive : enable

// THE IMAGE BACKDROP (scene/backdropimage.h): a picture behind the scene, in every shade mode,
// drawn FIRST in the HDR scene pass so that everything after — the meshes, the floor's shadow,
// a path-traced picture with a transparent film — lies over it in linear light. AND THE COLOR
// BACKDROP (2026-12-14): one color, or two in a linear or radial gradient, in the picture's
// place — drawn by this same shader as a picture with no texels (pc.fillA.w names the fill), so
// it comes out of the frame as the tab shows it, takes the floor's shadow and lies under a
// render exactly as a picture does. The gradient's geometry is worked out on the CPU
// (backdropimage.h: colorFillOf) and blended here in display values, dithered by a fraction of a
// level (colorFillDither is dither()'s twin) so that a slow gradient shows no bands.
//
// The picture is a photograph: DISPLAY colors, to come out of the frame as its file holds them.
// So what is written is the display color taken back through the frame's own display transform
// (the composite's): the sRGB curve alone in the stylized modes and with the tonemap off, and
// the ACES fit's inverse first in the PBR family with the tonemap on. The composite then shows
// it as it was. (Its whites lie far above the bloom's threshold once taken back through the
// fit: the alpha marks the backdrop, NEGATIVE, and the bloom's bright extract leaves such a
// pixel out — bloombright.frag; the SSS blur, which reads the alpha as its skin mask, takes a
// negative one for none.)
//
// The placement (Fill / Fit / Stretch, Zoom, Offset) is a map from this frame's UV to the
// picture's, worked out on the CPU (backdropimage.h: placementOf) and pushed; beside the
// picture the frame's own flat backdrop — its clear color — is written. The adjustments are
// adjustDisplay()'s, line for line.
//
// THE FLOOR'S SHADOW FALLS ON THE PICTURE HERE, not in the grid's pass: taken back through the
// ACES fit a picture's near-whites stand at 4-7 in linear light, and the grid's shadow, blended
// over them in that light, came out of the fit all but invisible — no shadow on a white bed
// (looked at). So the shadow (the grid's own, include/ground_shadow.glsl) darkens the picture in
// the PICTURE'S OWN LIGHT — its display values decoded, as a shadow pass is laid on a plate —
// before the decode to the frame's light; the grid is then not drawn (the renderer). A final
// render lays its shadow on the picture the same way (splatcomposite.h's backdrop merge).
//
// Pass:    the HDR scene pass, first draw (depth test/write off; attachment 1 masked).
// Inputs:  set 0 the camera block (the eye ray, the key light's matrix); set 1.0 the picture (an
//          sRGB texture with mips: sampled as linear light); set 2 bindings 2/3 the scene's
//          shadow map (the scene's set-3 layout); push: the placement, the adjustments and the
//          decode, the flat backdrop, the shadow dials, the color fill (w = 0: the picture).
// Outputs: location 0 -> the HDR color (linear; alpha = minus the picture's coverage).
//
// THE VARIANT backdroptraced.frag (BACKDROP_OVER_TRACED; cmake/Shaders.cmake's SHADER_VARIANTS):
// the Rendered viewport mode's draw. The engine rendered over NOTHING, its floor's shadow kept as
// coverage (vulkanwindow_traced.cpp); its picture (set 3) is laid over the backdrop HERE, in the
// picture's own light — what the frame shows of the engine's color by its coverage, the
// backdrop's by the rest — as a final render's composite lays it (splatcomposite.h). Laid by a
// fixed-function blend in the frame's light, its shadow was lost on a picture's whites as the
// grid's was. The variant draws no shadow of its own (the engine's is in the coverage).

#include "camera_ubo.glsl"

layout(set = 1, binding = 0) uniform sampler2D uPicture;
layout(set = 2, binding = 2) uniform sampler2DShadow uShadowMap;
layout(set = 2, binding = 3) uniform sampler2D uShadowDepth;

#include "ground_shadow.glsl"

#ifdef BACKDROP_OVER_TRACED
layout(set = 3, binding = 0) uniform sampler2D uTraced; // the Rendered mode's picture (tracedview.h)
#endif

// The floor's shadow fades out with distance as the grid's does (grid.frag: kFadeDistance).
const float kShadowFadeDistance = 60.0;

layout(push_constant) uniform PC {
    vec4 place;  // xy = scale, zw = offset: picture UV = frame UV * scale + offset
    vec4 adjust; // x = brightness, y = contrast, z = saturation (shares: 1 = as it is);
                 // w = 1: the frame ends in the ACES fit (take the color back through its inverse)
    vec4 flatColor; // rgb = the flat backdrop beside the picture (LINEAR: the frame's clear color)
    vec4 shadow;    // x = intensity, y = softness, z = reach (the Shadow dials); w = 1: draw the
                    // floor's shadow (0: a path-traced picture brings its own)
    vec4 fillA;     // rgb = color 1 (DISPLAY); w = the fill: 0 the picture, 1 solid, 2 linear, 3 radial
    vec4 fillB;     // rgb = color 2 (display); w = the stop of color 1 (t)
    vec4 fillAxis;  // xy = the centre (frame UV), zw = the axis (backdropimage.h: ColorFill)
    vec4 fillEnd;   // x = the stop of color 2 (t)
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec3 vNearPoint;
layout(location = 2) in vec3 vFarPoint;
layout(location = 0) out vec4 outColor;

// How much of the light the floor's shadow takes at this pixel (0 = none): the grid's shadow,
// with its opacity and its fade with distance.
float floorShadow() {
    if (pc.shadow.w < 0.5) {
        return 0.0;
    }
    float dy = vFarPoint.y - vNearPoint.y;
    float t = -vNearPoint.y / dy;
    if (!(t > 0.0) || isinf(t)) {
        return 0.0; // the floor is not under this pixel (a level ray: an edge-on view)
    }
    vec3 floorPoint = vNearPoint + t * (vFarPoint - vNearPoint);
    mat4 lightT = transpose(cam.lightViewProj); // (its rows, as the grid is handed them)
    float fade = clamp(1.0 - length(floorPoint - vNearPoint) / kShadowFadeDistance, 0.0, 1.0);
    return groundShadowAt(floorPoint, lightT[0], lightT[1], lightT[2], pc.shadow.xyz) * kShadowOpacity * fade;
}

vec3 encodeSrgb(vec3 c) {
    c = clamp(c, vec3(0.0), vec3(1.0));
    vec3 lo = c * 12.92;
    vec3 hi = 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055;
    return mix(lo, hi, step(vec3(0.0031308), c));
}

vec3 decodeSrgb(vec3 c) {
    vec3 lo = c / 12.92;
    vec3 hi = pow((c + 0.055) / 1.055, vec3(2.4));
    return mix(lo, hi, step(vec3(0.04045), c));
}

// The ACES fit (color.glsl's tonemapACES): what the frame shows of a linear value x.
vec3 acesFit(vec3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), vec3(0.0), vec3(1.0));
}

// The ACES fit's inverse (util/colorcurves.h: tonemapAcesInverse, the same five constants as
// color.glsl's tonemapACES): the linear value the fit shows as y.
vec3 acesInverse(vec3 y) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    y = clamp(y, vec3(0.0), vec3(1.0));
    vec3 qa = a - c * y;
    vec3 qb = b - d * y;
    vec3 qc = -e * y;
    return (-qb + sqrt(max(qb * qb - 4.0 * qa * qc, vec3(0.0)))) / (2.0 * qa);
}

// backdropimage.cpp's adjustDisplay(): Brightness on the light, Contrast about mid grey,
// Saturation about the Rec.709 luma, in display values.
vec3 adjust(vec3 display) {
    vec3 d = encodeSrgb(decodeSrgb(clamp(display, vec3(0.0), vec3(1.0))) * pc.adjust.x);
    d = clamp((d - 0.5) * pc.adjust.y + 0.5, vec3(0.0), vec3(1.0));
    float luma = dot(d, vec3(0.2126, 0.7152, 0.0722));
    return clamp(luma + (d - luma) * pc.adjust.z, vec3(0.0), vec3(1.0));
}

// The frame's display transform before the sRGB encode (the composite's): the ACES fit in the PBR
// family with the tonemap on, else nothing. shownOf is what the frame shows of a value in its
// light; frameOf the value in the frame's light that is shown as @p shown.
vec3 shownOf(vec3 frameLinear) {
    return pc.adjust.w > 0.5 ? acesFit(frameLinear) : frameLinear;
}
vec3 frameOf(vec3 shown) {
    return pc.adjust.w > 0.5 ? acesInverse(shown) : shown;
}

// backdropimage.cpp's colorFillShare(): how far from color 1 toward color 2 this pixel lies.
float colorFillShare(vec2 frameUv) {
    if (pc.fillA.w < 1.5) {
        return 0.0; // solid
    }
    vec2  d = frameUv - pc.fillAxis.xy;
    float t = pc.fillA.w < 2.5 ? dot(d, pc.fillAxis.zw) + 0.5 : length(d * pc.fillAxis.zw);
    float span = pc.fillEnd.x - pc.fillB.w;
    if (abs(span) < 1e-4) {
        return (span >= 0.0 ? t >= pc.fillB.w : t < pc.fillB.w) ? 1.0 : 0.0; // the stops meet: a hard edge
    }
    return clamp((t - pc.fillB.w) / span, 0.0, 1.0);
}

// backdropimage.cpp's colorFillDither(): interleaved gradient noise, a level's share either way.
float dither() {
    float noise = 52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)));
    return (fract(noise) - 0.5) / 255.0;
}

void main() {
    vec2 uv = vUv * pc.place.xy + pc.place.zw;
    // (The footprint is taken before the per-pixel branch below: under it an implicit level of
    // detail is undefined.)
    vec2 uvDx = dFdx(uv);
    vec2 uvDy = dFdy(uv);
    float lit = 1.0 - floorShadow();
    // What the frame SHOWS here, in display-linear light (the picture's own): the picture, or
    // beside it the frame's flat backdrop; the floor's shadow takes its share of that light.
    vec3  shown = shownOf(pc.flatColor.rgb);
    float cover = 0.0;
    if (pc.fillA.w > 0.5) {
        // The COLOR backdrop: the whole frame, in display values (a gradient dithered).
        vec3 display = mix(pc.fillA.rgb, pc.fillB.rgb, colorFillShare(vUv));
        if (pc.fillA.w > 1.5) {
            display = clamp(display + dither(), vec3(0.0), vec3(1.0));
        }
        shown = decodeSrgb(display);
        cover = 1.0;
    } else if (all(greaterThanEqual(uv, vec2(0.0))) && all(lessThanEqual(uv, vec2(1.0)))) {
        // (Held off the picture's edge by half a texel: the sampler repeats, and the texel beyond
        // the border is the opposite edge's.)
        vec2 texel = 0.5 / vec2(textureSize(uPicture, 0));
        vec4 picture = textureGrad(uPicture, clamp(uv, texel, 1.0 - texel), uvDx, uvDy);
        vec3 display = adjust(encodeSrgb(picture.rgb));
        cover = clamp(picture.a, 0.0, 1.0); // (a PNG cut-out: the flat backdrop through it)
        shown = mix(shown, decodeSrgb(display), cover);
    }
    shown *= lit;
#ifdef BACKDROP_OVER_TRACED
    // The engine's picture over it, premultiplied: its own color shown by its coverage, the
    // backdrop by the rest — a shadow-only pixel (no color, the shadow's coverage) darkens the
    // backdrop's light by that share.
    vec4  traced = texture(uTraced, vUv);
    float a = clamp(traced.a, 0.0, 1.0);
    vec3  own = a > 1e-4 ? max(traced.rgb, vec3(0.0)) / a : vec3(0.0);
    shown = a * shownOf(own) + (1.0 - a) * shown;
    cover *= 1.0 - a;
#endif
    outColor = vec4(frameOf(shown), -cover);
}
