// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// The fullscreen composite: HDR scene + bloom, then ACES into the sRGB swapchain, then the
// selection outline over the top. In the PBR mode the scene passes arrive LINEAR (mesh/background
// no longer tonemap inline) — tonemapping lives here so bloom thresholds/blurs operate on real
// radiance. The stylized modes still author display-ready values, so they pass through untouched
// (tonemap + bloom both off).
//
// The selection outline is a UI element, not scene light: it is painted AFTER tonemapping so it
// keeps its exact theme color whatever the exposure/tonemap dials do. uOutline is the selected
// object's coverage mask (OutlineMask, MSAA-resolved so its silhouette edge is fractional). The
// outline lives OUTSIDE the object: the mask is dilated by the outline width (the max over a ring
// of taps) and the outline weight is the excess of that dilation over the pixel's own coverage —
// zero inside the object, (1 − coverage) on its anti-aliased fringe (so outline and object blend
// exactly like the object blends with the background), full within the width, and softened by
// the mask's bilinear filtering along the outer edge.
//
// VR Mode draws through the same shader twice over: once per eye into the headset's swapchain
// (whose format may be UNORM — outline.w then asks for the sRGB encode the store cannot do), and
// once for the desktop MIRROR, which composites an eye's targets through a UV crop (uvRect) so
// the eye's near-square image fills the viewport's wider aspect without stretching.
//
// THE EDGE (2026-11-12) — a scene silhouette in front of a Gaussian splat scene. The scene is
// drawn multisampled and RESOLVED before this shader sees it: a pixel the figure half covers
// holds half her color and half the BACKDROP's. The splats are a single-sample layer tested
// against the NEAREST of the pixel's depth samples, so every splat behind her is kept out of
// that whole pixel. Laid together as they stood, the pixel showed her edge blended with the
// viewport's grey between her skin and the capture: a dark, stair-stepped line around her
// wherever a capture stood behind her. With the scene's COVERAGE of the pixel (uCover,
// photoresolve.frag: the share of its samples a surface covers) the pixel is put together as
// its samples would have been:
//     her own color      = (the resolve − (1 − cover) · the backdrop) / cover, in linear light,
//     the covered share  = that color, tonemapped,
//     the open share     = the capture (over the backdrop where it is see-through),
// with the backdrop and the capture read off the nearest OPEN pixels (coverage 0: one ring out,
// two if none) — what lies behind her edge is what shows beside it, a pixel away. Where no
// capture is behind the edge (its coverage there is 0) the pixel is the resolve as ever, and a
// silhouette nowhere near a capture is untouched to the bit. The splats in FRONT of her are
// this pixel's own photo texel, laid over the result as always.
//
// WITH THE LAYER SCALED DOWN (VR Mode's lever, edge.x = 2) the same defect is a band: a texel
// of the layer spans a block of scene pixels and is tested against the nearest depth of the
// whole block, so a texel the silhouette merely TOUCHES holds no splat from behind it — the
// backdrop showed around her for the width of a block, in steps. There uCover says which
// texels were touched (photoresolve.frag) and uCoverFull is the scene's coverage pixel for
// pixel. Where a pixel's 4x4 texel footprint holds both kinds, the layer is read as TWO: the
// touched texels' mean is what stands in FRONT of the scene here, the untouched texels' mean
// is the capture as it would be seen past her; an open pixel takes the second, a covered one
// the first over the scene, and a pixel she covers in part is put together as above. (Cubic
// B-spline weights within the band — all positive, so each kind's mean is well defined —
// where the rest of the layer is enlarged by Catmull-Rom.)
//
// THE PICTURE'S LOOK (2026-12-28) — the white balance and fisheye of the scene camera looked
// through, and the scene's post processing: the lens effects and the film grain (the bloom is
// this shader's own older step) (scene/cameralook.h is the design, and its processor twin: the
// two are kept alike constant for constant). All of it acts on the scene's linear light BEFORE
// the tone map,
// as a lens and a sensor do: the picture is READ where the lens's distortion and a fisheye's
// bend put each pixel (every input of this shader is read there, so the splats, the edge blend
// and the selection outline bend with the scene), red and blue a little apart (chromatic
// aberration), mixed with a blurred copy (softness), with ghosts of its bright lights added
// (flare), then multiplied by the white balance's gains, the vignette and the film grain — the
// photo layer, which is display-referred, by the same factors in display light. With no look
// (every lens number 0, the gains' offsets 0) none of it runs and the picture is the composite's
// as ever.
//
// THE PICTURE'S FINISH (2026-12-28) — the rest of the post processing, whose numbers come in a
// uniform block of their own (set 1: the push block is full): IMAGE ENHANCEMENT on the scene's
// light before the flare (sharpness against a ring of the picture's own taps; texture and
// clarity against two blurred copies of it, uDetailSmall and uDetailLarge; dehaze by the large
// copy's darkest channel); the bloom in a TINT and the HALATION beside it (a second blur of the
// same bright light, uHalation); the film grain's roughness and color; and, last of all, THE
// GRADE: the finished picture's display values adjusted (brightness, contrast, the four tonal
// ranges, saturation, vibrance, hue, three tints) and taken through a color LUT (uLut: the
// cube's blue slices laid out as a grid of tiles). cameralook.cpp's gradeDisplay and
// applyCameraLook are the same arithmetic. Every step is behind a flag of the block: a picture
// with none of it is the composite's as ever, to the bit.
//
// Pass:    the swapchain present pass (single-sample), the frame's only draw there.
// Inputs:  set 0.0 the (SSS-diffused) HDR resolve, 0.1 the bloom target, 0.2 the outline mask,
//          0.3 the PHOTO layer (the Gaussian splats: premultiplied color + coverage, sRGB-encoded),
//          0.4 the scene's COVERAGE per texel of the photo layer and 0.5 per pixel (read only
//          with edge.x set: photoresolve.frag has the two readings);
//          push: params (tonemap, bloom strength, bloom on, outline width px), the outline color
//          (+ the sRGB-encode flag in .w), the UV crop (scale.xy, offset.xy), the photo layer's
//          share + the outline's two, the edge mode + the white balance, the lens (three vec4);
//          set 1.0 THE FINISH's numbers (a dynamic uniform block), 1.1 the halation, 1.2 and 1.3
//          the picture's small and large blurred copies, 1.4 the color LUT's tiles.
// Outputs: location 0 -> the swapchain image (the sRGB store gamma-encodes, unless outline.w).

#extension GL_GOOGLE_include_directive : enable
#include "color.glsl" // tonemapACES

layout(set = 0, binding = 0) uniform sampler2D uHdr;
layout(set = 0, binding = 1) uniform sampler2D uBloom;
layout(set = 0, binding = 2) uniform sampler2D uOutline;
layout(set = 0, binding = 3) uniform sampler2D uPhoto;
layout(set = 0, binding = 4) uniform sampler2D uCover;
layout(set = 0, binding = 5) uniform sampler2D uCoverFull;

// THE FINISH (PostProcess's FinishBlock, member for member).
layout(set = 1, binding = 0) uniform Finish {
    vec4 flags;      // x = the grade is on; y = image enhancement: 1 = sharpness alone, 2 = with
                     // the blurred copies; z = the halation is added; w = the bloom is tinted
    vec4 tone;       // x = brightness as a gamma, y = contrast as a power, z = saturation, w = vibrance
    vec4 range;      // x = shadows, y = highlights, z = whites, w = blacks (display shifts)
    vec4 hue0;       // the hue's turn, a row a vec4; hue0.w = 1 when it turns at all
    vec4 hue1;
    vec4 hue2;
    vec4 tintShadow; // rgb = what the shadow tint adds to a black's display value
    vec4 tintMid;    // ... to a mid grey's
    vec4 tintHigh;   // ... to a white's
    vec4 lut;        // x = the LUT's strength (0 = none), y = its size N, zw = its tiles across and down
    vec4 bloomTint;  // rgb = the bloom's tint
    vec4 halation;   // rgb = the halation's tint times its strength
    vec4 enhance;    // x = sharpness, y = its radius (pixels of a picture 1080 high), z = clarity, w = texture
    vec4 grain;      // x = dehaze, y = the grain's power (1 = as it is), z = colored grain (0/1)
} fin;
layout(set = 1, binding = 1) uniform sampler2D uHalation;
layout(set = 1, binding = 2) uniform sampler2D uDetailSmall;
layout(set = 1, binding = 3) uniform sampler2D uDetailLarge;
layout(set = 1, binding = 4) uniform sampler2D uLut;

layout(push_constant) uniform PC {
    vec4 params;  // x = tonemap (0/1), y = bloom strength, z = bloom on (0/1),
                  // w = selection-outline width in pixels (0 = no outline this frame)
    vec4 outline; // rgb = the outline color, LINEAR (the swapchain's sRGB store encodes it);
                  // w = encode sRGB here (0/1) — for a target whose format cannot
    vec4 uvRect;  // xy = UV scale, zw = UV offset (1,1,0,0 = the whole source)
    vec4 photo;   // xy = the share of the photo layer drawn at its current scale (1,1 = all of it);
                  // z = 1 when the outline mask holds a SPLAT SCENE's accumulated opacity, which
                  // the outline reads through its 50% contour (a mesh's mask is coverage as is);
                  // w = the outline's opacity (1 = the color itself over the frame)
    vec4 edge;    // x = THE EDGE's mode: 0 off (no coverage this frame; the mirror); 1 = uCover is
                  // the scene's coverage, texel for texel with uHdr and uPhoto; 2 = the photo
                  // layer is scaled down: uCover marks its touched texels, uCoverFull is the
                  // scene's coverage;
                  // yzw = THE WHITE BALANCE: the camera's gains LESS ONE (0 = no change)
    vec4 lensA;   // THE LENS (cameralook.h's CameraLook): x = distortion k, y = chromatic
                  // aberration, z = fisheye share (0 = none), w = the fisheye's source tangent
    vec4 lensB;   // x = softness, y = flare, z = the film grain's strength (0 = none), w = a
                  // grain's size in pixels of a picture 1080 high
    vec4 lensC;   // x = vignette strength, y = its radius, z = its softness (w spare)
} pc;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

// The outline weight in [0,1] for this pixel: how much of the dilated selection mask exceeds
// the pixel's own coverage. Two rings of taps (16 at the full width, 8 at half) approximate the
// disc dilation; at the widths in use (2-3px) the 16-gon deviates from the disc by well under a
// tenth of a pixel.
// One tap of the selection mask. A mesh's mask is its coverage (0 or 1, fractional on the
// MSAA-resolved fringe) and reads as is; a splat scene's is its accumulated opacity, soft across
// the fuzzy edge and faint about the floaters, and reads through a steep step about 50% — so the
// outline is one line around the opacity's half contour, not a band around every hole and island
// of a soft edge.
float maskTap(vec2 uv) {
    // (An explicit level: the taps below are taken after outlineWeight's early return, and an
    // implicit level of detail is undefined under a per-pixel condition. The mask has one level.)
    float m = textureLod(uOutline, uv, 0.0).r;
    return pc.photo.z > 0.5 ? smoothstep(0.4, 0.6, m) : m;
}

float outlineWeight(vec2 uv, float widthPx) {
    float center = maskTap(uv);
    if (center >= 0.999) {
        return 0.0; // fully inside the object: never outlined
    }
    vec2 texel = 1.0 / vec2(textureSize(uOutline, 0));
    float dilated = center;
    const float kTwoPi = 6.28318530718;
    for (int i = 0; i < 16; ++i) {
        float a = kTwoPi * (float(i) + 0.5) / 16.0;
        vec2 dir = vec2(cos(a), sin(a));
        dilated = max(dilated, maskTap(uv + dir * texel * widthPx));
        if ((i & 1) == 0) {
            dilated = max(dilated, maskTap(uv + dir * texel * widthPx * 0.5));
        }
    }
    return clamp(dilated - center, 0.0, 1.0);
}

// THE PICTURE'S LOOK: what multiplies the scene's light before the tone map — the white
// balance's gains, the vignette and the film grain at this pixel — and whether anything does
// (set in main).
vec3 gLight = vec3(1.0);
bool gLit = false;

// The sRGB transfer function (IEC 61966-2-1), for a UNORM target: what an _SRGB store does.
vec3 encodeSrgb(vec3 c) {
    vec3 lo = c * 12.92;
    vec3 hi = 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055;
    return mix(lo, hi, step(vec3(0.0031308), c));
}

// Its inverse: an sRGB-encoded value back to linear.
vec3 decodeSrgb(vec3 c) {
    vec3 lo = c / 12.92;
    vec3 hi = pow((c + 0.055) / 1.055, vec3(2.4));
    return mix(lo, hi, step(vec3(0.04045), c));
}

// A photo texel (premultiplied, display-encoded) under the camera's look: the splats are a
// recorded picture, so the gains and the vignette are laid on its display light.
vec4 lookOn(vec4 p) {
    if (!gLit || p.a <= 0.0) {
        return p;
    }
    const vec3 c = decodeSrgb(clamp(p.rgb / p.a, vec3(0.0), vec3(1.0))) * gLight;
    return vec4(encodeSrgb(clamp(c, vec3(0.0), vec3(1.0))) * p.a, p.a);
}

// The photo layer's UV for a composite UV: the drawn share of the layer, held off its edge.
vec2 photoUvOf(vec2 uv) {
    return min(uv * pc.photo.xy, pc.photo.xy - 0.5 / vec2(textureSize(uPhoto, 0)));
}

// Catmull-Rom over the layer at its drawn scale: the 4x4 kernel as nine bilinear taps (the
// middle two weights of each axis merged into one tap between them), every tap held inside
// the drawn rectangle. Premultiplied color + coverage interpolate as one; the kernel's slight
// overshoot is clamped so no color exceeds its coverage.
vec4 samplePhotoCatmullRom(vec2 uv) {
    const vec2 size = vec2(textureSize(uPhoto, 0));
    const vec2 lo = vec2(0.5) / size;
    const vec2 hi = pc.photo.xy - lo;
    const vec2 p = uv * pc.photo.xy * size - 0.5; // in texels, the sample between texel centres
    const vec2 i = floor(p);
    const vec2 f = p - i;
    const vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    const vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    const vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    const vec2 w3 = f * f * (-0.5 + 0.5 * f);
    const vec2 w12 = w1 + w2;
    const vec2 t0 = clamp((i - 0.5) / size, lo, hi);
    const vec2 t12 = clamp((i + 0.5 + w2 / w12) / size, lo, hi);
    const vec2 t3 = clamp((i + 2.5) / size, lo, hi);
    vec4 c = texture(uPhoto, vec2(t0.x, t0.y)) * (w0.x * w0.y) + texture(uPhoto, vec2(t12.x, t0.y)) * (w12.x * w0.y) +
             texture(uPhoto, vec2(t3.x, t0.y)) * (w3.x * w0.y) + texture(uPhoto, vec2(t0.x, t12.y)) * (w0.x * w12.y) +
             texture(uPhoto, vec2(t12.x, t12.y)) * (w12.x * w12.y) + texture(uPhoto, vec2(t3.x, t12.y)) * (w3.x * w12.y) +
             texture(uPhoto, vec2(t0.x, t3.y)) * (w0.x * w3.y) + texture(uPhoto, vec2(t12.x, t3.y)) * (w12.x * w3.y) +
             texture(uPhoto, vec2(t3.x, t3.y)) * (w3.x * w3.y);
    c.a = clamp(c.a, 0.0, 1.0);
    c.rgb = clamp(c.rgb, vec3(0.0), vec3(c.a));
    return lookOn(c);
}

// The scene's linear value to the display's linear one: ACES for the PBR family, the stylized
// modes as they are.
vec3 toneOf(vec3 c) {
    if (gLit) {
        c *= gLight; // the camera's white balance and vignette: on the light, before the curve
    }
    return pc.params.x > 0.5 ? tonemapACES(c) : clamp(c, vec3(0.0), vec3(1.0));
}

// ---------------------------------------------------------------------------------------------
// THE LENS (scene/cameralook.h — the same arithmetic, constant for constant)
// ---------------------------------------------------------------------------------------------

// THE FILM GRAIN (cameralook.cpp's grainOfCell and grainAt, integer for integer): one grain is a
// noise in -1..1 fixed on its cell — the two halves of one integer hash, summed — and a pixel's
// grain is its own cell's where a grain is a pixel across, a smooth blend of the four nearest
// cells' where it is larger. `px` is the pixel's centre, in pixels from the picture's top left.
float grainOfCell(uvec2 c) {
    uint h = (c.x * 0x9E3779B1u) ^ (c.y * 0x85EBCA77u + 0xC2B2AE3Du);
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return (float(h & 0xFFFFu) + float(h >> 16)) / 65535.0 - 1.0;
}

float grainAt(vec2 px, float cell) {
    if (cell <= 1.0) {
        return grainOfCell(uvec2(max(floor(px), vec2(0.0))));
    }
    const vec2  g = max(px / cell + 0.5, vec2(0.0));
    const vec2  g0 = floor(g);
    vec2        t = g - g0;
    t = t * t * (3.0 - 2.0 * t);
    const uvec2 i = uvec2(g0);
    const float top = grainOfCell(i) * (1.0 - t.x) + grainOfCell(i + uvec2(1u, 0u)) * t.x;
    const float bottom = grainOfCell(i + uvec2(0u, 1u)) * (1.0 - t.x) + grainOfCell(i + uvec2(1u, 1u)) * t.x;
    return top * (1.0 - t.y) + bottom * t.y;
}

// The grain shaped by its roughness: the sign kept, the size raised to the grain's power.
float grainShaped(float n) {
    return sign(n) * pow(abs(n), fin.grain.y);
}

// ---------------------------------------------------------------------------------------------
// THE FINISH (scene/cameralook.cpp — the same arithmetic, constant for constant)
// ---------------------------------------------------------------------------------------------

float lumaOf(vec3 c) {
    return max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 0.0);
}

// How much brighter `over` is than `under`, EDGE-AWARE: a small difference counts in full, a
// large one (a silhouette against its backdrop) for little — cameralook.h says why, and
// cameralook.cpp's detailRatio is the same arithmetic (kDetailFloor; `soft` is kSharpenSoft,
// kTextureSoft or kClaritySoft).
float detailRatio(float over, float under, float soft) {
    const float d = log((over + 1.0e-3) / (under + 1.0e-3));
    return exp(d / (1.0 + (d / soft) * (d / soft)));
}

// The sharpening ring: eight taps a radius out (cameralook.cpp's kSharpenRing).
const vec2 kSharpRing[8] = vec2[8](vec2(1.0, 0.0), vec2(-1.0, 0.0), vec2(0.0, 1.0), vec2(0.0, -1.0),
                                   vec2(0.70710678, 0.70710678), vec2(-0.70710678, 0.70710678),
                                   vec2(0.70710678, -0.70710678), vec2(-0.70710678, -0.70710678));

// IMAGE ENHANCEMENT: the light `color` of the source place uv, with its detail made more or
// less of — a gain by how the picture there stands against its own surroundings (a ring of
// taps for sharpness, the small blurred copy for texture, the small against the large for
// clarity in the midtones) — and the haze taken off or laid on (the large copy's darkest
// channel is the veil).
vec3 enhanced(vec2 uv, vec3 color) {
    const vec3  here = textureLod(uHdr, uv, 0.0).rgb;
    const float l0 = lumaOf(here);
    float       gain = 1.0;
    if (fin.enhance.x > 0.0) {
        const vec2 size = vec2(textureSize(uHdr, 0));
        const vec2 ring = vec2(fin.enhance.y * size.y / 1080.0) / size;
        vec3       round = here;
        for (int i = 0; i < 8; ++i) {
            round += 0.5 * textureLod(uHdr, uv + kSharpRing[i] * ring, 0.0).rgb;
        }
        gain *= pow(detailRatio(l0, lumaOf(round) / 5.0, 0.7), 1.2 * fin.enhance.x);
    }
    if (fin.flags.y < 1.5) {
        return color * gain;
    }
    const vec3  small = textureLod(uDetailSmall, uv, 0.0).rgb;
    const vec3  large = textureLod(uDetailLarge, uv, 0.0).rgb;
    const float ls = lumaOf(small);
    const float ll = lumaOf(large);
    if (fin.enhance.w != 0.0) {
        gain *= pow(detailRatio(l0, ls, 0.35), 0.8 * fin.enhance.w);
    }
    if (fin.enhance.z != 0.0) {
        // (The midtones: where the small copy's own display brightness is about a half.)
        const float shown = sqrt(ls / (1.0 + ls));
        const float mid = 1.0 - (2.0 * shown - 1.0) * (2.0 * shown - 1.0);
        gain *= pow(detailRatio(ls, ll, 0.6), fin.enhance.z * mid);
    }
    color *= gain;
    if (fin.grain.x > 0.0) {
        const float veil = 0.6 * fin.grain.x * clamp(min(large.r, min(large.g, large.b)), 0.0, 1.0);
        color = max(color - vec3(veil), vec3(0.0)) / (1.0 - veil);
    } else if (fin.grain.x < 0.0) {
        color = mix(color, vec3(1.0), 0.4 * -fin.grain.x);
    }
    return color;
}

// THE GRADE of a display value (cameralook.cpp's gradeDisplay, line for line).
vec3 gradeOf(vec3 e) {
    const vec3 kLuma = vec3(0.2126, 0.7152, 0.0722);
    e = clamp(e, vec3(0.0), vec3(1.0));
    if (fin.tone.x != 1.0) {
        e = pow(e, vec3(fin.tone.x));
    }
    if (fin.tone.y != 1.0) {
        const vec3 low = 0.5 * pow(2.0 * e, vec3(fin.tone.y));
        const vec3 high = 1.0 - 0.5 * pow(2.0 * (1.0 - e), vec3(fin.tone.y));
        e = mix(high, low, lessThan(e, vec3(0.5)));
    }
    if (fin.range != vec4(0.0)) {
        const float y = dot(e, kLuma);
        const float d = 1.0 - y;
        const float shift = fin.range.x * 9.481481 * y * d * d * d + fin.range.y * 9.481481 * y * y * y * d +
                            fin.range.z * y * y * y + fin.range.w * d * d * d;
        e = clamp(e + vec3(shift), vec3(0.0), vec3(1.0));
    }
    if (fin.tone.z != 1.0 || fin.tone.w != 0.0) {
        const float y = dot(e, kLuma);
        const float spread = max(e.r, max(e.g, e.b)) - min(e.r, min(e.g, e.b));
        e = clamp(vec3(y) + (e - vec3(y)) * (fin.tone.z * (1.0 + fin.tone.w * (1.0 - spread))), vec3(0.0), vec3(1.0));
    }
    if (fin.hue0.w > 0.5) {
        e = clamp(vec3(dot(fin.hue0.rgb, e), dot(fin.hue1.rgb, e), dot(fin.hue2.rgb, e)), vec3(0.0), vec3(1.0));
    }
    if (fin.tintShadow.rgb != vec3(0.0) || fin.tintMid.rgb != vec3(0.0) || fin.tintHigh.rgb != vec3(0.0)) {
        const float y = dot(e, kLuma);
        const float d = 1.0 - y;
        e = clamp(e + fin.tintShadow.rgb * (d * d) + fin.tintMid.rgb * (4.0 * y * d) + fin.tintHigh.rgb * (y * y),
                  vec3(0.0), vec3(1.0));
    }
    return e;
}

// One blue slice of the LUT at the red and green places rg (in the slice's texels, from its
// first texel's centre): the slices are tiles of N x N texels, lut.z of them a row.
vec3 lutSlice(float slice, vec2 rg) {
    const float n = fin.lut.y;
    const vec2  tile = vec2(mod(slice, fin.lut.z), floor(slice / fin.lut.z));
    return textureLod(uLut, (tile * n + 0.5 + rg) / (fin.lut.zw * n), 0.0).rgb;
}

// The LUT's color for a display value: between the cube's eight nearest entries (the red and the
// green by the sampler within a slice, the blue between two slices).
vec3 lutAt(vec3 e) {
    const float n = fin.lut.y;
    const vec3  f = clamp(e, vec3(0.0), vec3(1.0)) * (n - 1.0);
    const float b0 = min(floor(f.b), n - 2.0);
    return mix(lutSlice(b0, f.rg), lutSlice(b0 + 1.0, f.rg), f.b - b0);
}

// Where the point p (lens units: the picture's middle is 0, its larger half side 1) is read
// from. False outside what a fisheye draws.
bool lensSource(vec2 p, vec2 halfSides, out vec2 q) {
    const float diagonal2 = dot(halfSides, halfSides);
    if (pc.lensA.x != 0.0) {
        const float shorter = min(halfSides.x, halfSides.y);
        const float kept = pc.lensA.x > 0.0 ? 1.0 : shorter * shorter / diagonal2;
        p *= (1.0 + pc.lensA.x * dot(p, p) / diagonal2) / (1.0 + pc.lensA.x * kept);
    }
    q = p;
    if (pc.lensA.z > 0.0) {
        const float r = length(p);
        const float s = r * pc.lensA.z;
        if (s >= 0.7) {
            return false;
        }
        const float theta = 2.0 * asin(s);
        const float sourceTan = max(pc.lensA.w, 1.0e-4);
        // THE IMAGE CIRCLE: where the source picture is too narrow for the lens (a very wide
        // fisheye: the source is a perspective picture, which ends well short of a half circle)
        // the picture ends in a CIRCLE, as a lens's own does — at the widest angle the source
        // holds every way round (its shorter half side), or where the lens stops outrunning the
        // source, whichever is further out. (A cut along the source's own edges is a pillow.)
        const float reach = tan(theta) / sourceTan;
        if (reach > max(r, min(halfSides.x, halfSides.y))) {
            return false;
        }
        const float scale = r > 1.0e-5 ? reach / r : 2.0 * pc.lensA.z / sourceTan;
        q = p * scale;
        if (abs(q.x) > halfSides.x || abs(q.y) > halfSides.y) {
            return false;
        }
    }
    return true;
}

// A light's share of the flare: nothing under 0.6, all of it from 1.2 (cameralook.h's kFlareFrom / kFlareFull).
vec3 flaring(vec3 light) {
    const vec3 c = clamp(light, vec3(0.0), vec3(8.0));
    return c * smoothstep(0.6, 1.2, dot(c, vec3(0.2126, 0.7152, 0.0722)));
}

// Five taps of the scene's flaring light about a place (nothing outside the picture).
vec3 flareTaps(vec2 at, vec2 spread) {
    if (at.x < 0.0 || at.x > 1.0 || at.y < 0.0 || at.y > 1.0) {
        return vec3(0.0);
    }
    vec3 sum = flaring(textureLod(uHdr, at, 0.0).rgb);
    sum += flaring(textureLod(uHdr, at + vec2(spread.x, 0.0), 0.0).rgb);
    sum += flaring(textureLod(uHdr, at - vec2(spread.x, 0.0), 0.0).rgb);
    sum += flaring(textureLod(uHdr, at + vec2(0.0, spread.y), 0.0).rgb);
    sum += flaring(textureLod(uHdr, at - vec2(0.0, spread.y), 0.0).rgb);
    return sum * 0.2;
}

// The flare's light at the source place uv: four ghosts of the picture scaled about its middle
// (a negative scale is mirrored through it), each in a tint, and a halo.
vec3 lensFlare(vec2 uv, vec2 halfSides) {
    const float kScale[4] = float[4](-0.35, -0.7, -1.3, 0.5);
    const float kWeight[4] = float[4](0.5, 0.35, 0.25, 0.3);
    const vec3  kTint[4] = vec3[4](vec3(1.0, 0.6, 0.4), vec3(0.5, 0.8, 1.0), vec3(0.7, 1.0, 0.6), vec3(0.9, 0.7, 1.0));
    const vec2  spread = 0.006 / (2.0 * halfSides);
    const vec2  c = uv - 0.5;
    vec3        flare = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        flare += flareTaps(0.5 + c * kScale[i], spread) * kTint[i] * kWeight[i];
    }
    const vec2  p = c * 2.0 * halfSides;
    const float r = length(p);
    if (r > 1.0e-4) {
        flare += flareTaps(uv - (p / r) * 0.45 / (2.0 * halfSides), spread) * vec3(0.8, 0.9, 1.0) * 0.3;
    }
    return flare;
}

// The scene blurred about the source place uv, out to `radius` lens units: a ring of taps on a
// golden spiral, weighted as a Gaussian of half that radius, turned from pixel to pixel so that
// what the taps miss is fine grain and not a pattern. (The processor's twin blurs in full.)
vec3 lensGlow(vec2 uv, vec2 halfSides, float radius) {
    const vec2  reach = radius / (2.0 * halfSides);
    const float turn = 6.28318530718 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    vec3  sum = textureLod(uHdr, uv, 0.0).rgb;
    float weights = 1.0;
    for (int i = 0; i < 40; ++i) {
        const float t = (float(i) + 0.5) / 40.0;
        const float a = float(i) * 2.39996323 + turn;
        const float w = exp(-2.0 * t);
        sum += textureLod(uHdr, uv + vec2(cos(a), sin(a)) * sqrt(t) * reach, 0.0).rgb * w;
        weights += w;
    }
    return sum / weights;
}

// A pixel counts as OPEN under this coverage and as wholly covered over one minus it (the
// coverage comes in steps of the sample count: a quarter at 4x).
const float kOpen = 0.1;

// The eight neighbours of a pixel, the four nearest first.
const vec2 kRing[8] = vec2[8](vec2(1.0, 0.0), vec2(-1.0, 0.0), vec2(0.0, 1.0), vec2(0.0, -1.0),
                              vec2(1.0, 1.0), vec2(-1.0, 1.0), vec2(1.0, -1.0), vec2(-1.0, -1.0));

// The scene's coverage of a pixel (by the mode: with the layer scaled, uCover is per block).
// (textureLod throughout THE EDGE: its taps sit under non-uniform control flow, where an
// implicit level of detail is undefined.)
float sceneCover(vec2 uv) {
    return pc.edge.x > 1.5 ? textureLod(uCoverFull, uv, 0.0).r : textureLod(uCover, uv, 0.0).r;
}

// The scene (linear) — and, where wanted, the photo layer — at the OPEN pixels nearest a pixel:
// the mean over the ring one out, else two. False where none is open within two.
bool openAround(vec2 uv, bool withCapture, out vec3 behind, out vec4 capture) {
    const vec2 texel = 1.0 / vec2(textureSize(uHdr, 0));
    behind = vec3(0.0);
    capture = vec4(0.0);
    float open = 0.0;
    for (int ring = 1; ring <= 2 && open == 0.0; ++ring) {
        for (int i = 0; i < 8; ++i) {
            const vec2 at = uv + kRing[i] * texel * float(ring);
            if (sceneCover(at) < kOpen) {
                behind += textureLod(uHdr, at, 0.0).rgb;
                if (withCapture) {
                    capture += lookOn(textureLod(uPhoto, photoUvOf(at), 0.0));
                }
                open += 1.0;
            }
        }
    }
    if (open == 0.0) {
        return false;
    }
    behind /= open;
    capture /= open;
    return true;
}

// The display-space scene for a pixel the scene covers by `cover`, with the capture `capture`
// (premultiplied color + coverage) behind her and the scene `behind` (linear) at the open
// pixels beside her: her own color is the resolve less the backdrop's share of it, over her
// share (at least a sample of hers is in it, so `cover` is a quarter or more: nothing is
// amplified far). By the capture's own coverage: none = the resolve as it stands (`here`);
// whole = her share of her color and the open share of the capture's.
vec3 edgeBlend(float cover, vec3 hdr, vec3 bloom, vec3 here, vec3 behind, vec4 capture) {
    const vec3 own = max((hdr - (1.0 - cover) * behind) / cover, vec3(0.0));
    const vec3 ownShown = encodeSrgb(toneOf(own + bloom));
    return (1.0 - capture.a) * here + capture.a * cover * ownShown + (1.0 - cover) * capture.rgb;
}

// THE EDGE with the layer at the scene's size (see the file comment): the display-space scene
// for a pixel the scene covers by `cover`. False — `shown` unset — where no open pixel is
// within two, or no capture is behind: the pixel then stays the resolve.
bool edgeScene(vec2 uv, float cover, vec3 hdr, vec3 bloom, vec3 toned, out vec3 shown) {
    vec3 behind;
    vec4 capture;
    if (!openAround(uv, true, behind, capture) || capture.a <= 0.0) {
        return false;
    }
    capture.a = min(capture.a, 1.0);
    shown = edgeBlend(cover, hdr, bloom, encodeSrgb(clamp(toned, vec3(0.0), vec3(1.0))), behind, capture);
    return true;
}

// THE EDGE with the layer SCALED DOWN: the whole pixel, display-space, the splats laid in.
// False — `laid` unset — outside the band (the pixel's 4x4 texel footprint is all touched or
// all untouched: the layer is whole there and is enlarged as ever).
bool edgeScaled(vec2 uv, vec3 hdr, vec3 bloom, vec3 toned, out vec3 laid) {
    const vec2  size = vec2(textureSize(uPhoto, 0));
    const ivec2 last = ivec2(pc.photo.xy * size + 0.5) - ivec2(1); // the last texel drawn
    const vec2  lo = vec2(0.5) / size;
    const vec2  hi = pc.photo.xy - lo;
    const vec2  p = uv * pc.photo.xy * size - 0.5; // in texels, the sample between texel centres
    const vec2  i = floor(p);
    const vec2  f = p - i;
    // The band: four bilinear taps, each between four texels, together the 4x4 footprint.
    float touched = 0.0;
    for (int y = 0; y <= 2; y += 2) {
        for (int x = 0; x <= 2; x += 2) {
            touched += textureLod(uCover, clamp((i + vec2(x, y)) / size, lo, hi), 0.0).r;
        }
    }
    touched *= 0.25;
    if (touched < 0.01 || touched > 0.99) {
        return false;
    }
    // The layer read as two: the touched texels (what is in FRONT of the scene) and the open
    // ones (the capture as seen past it), each a cubic B-spline mean over its own texels.
    const vec2 f2 = f * f;
    const vec2 f3 = f2 * f;
    vec2 w[4];
    w[0] = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0;
    w[1] = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
    w[2] = (1.0 + 3.0 * f + 3.0 * f2 - 3.0 * f3) / 6.0;
    w[3] = f3 / 6.0;
    vec4  front = vec4(0.0);
    vec4  past = vec4(0.0);
    float frontWeight = 0.0;
    float pastWeight = 0.0;
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            const ivec2 at = clamp(ivec2(i) + ivec2(x - 1, y - 1), ivec2(0), last);
            const float weight = w[x].x * w[y].y;
            const vec4  texel = lookOn(texelFetch(uPhoto, at, 0));
            if (texelFetch(uCover, at, 0).r > 0.5) {
                front += weight * texel;
                frontWeight += weight;
            } else {
                past += weight * texel;
                pastWeight += weight;
            }
        }
    }
    if (pastWeight < 1e-4) {
        return false; // (no open texel carries weight here: nothing to go by)
    }
    past /= pastWeight;
    past.a = min(past.a, 1.0);
    front = frontWeight > 1e-4 ? front / frontWeight : past;
    front.a = min(front.a, 1.0);
    const vec3  here = encodeSrgb(clamp(toned, vec3(0.0), vec3(1.0)));
    const float cover = textureLod(uCoverFull, uv, 0.0).r;
    if (cover < kOpen) {
        laid = past.rgb + (1.0 - past.a) * here; // an open pixel: the capture as it is past her
        return true;
    }
    vec3 under = here; // the scene under what stands in front of it
    if (cover < 1.0 - kOpen && past.a > 0.0) {
        vec3 behind;
        vec4 unused;
        if (openAround(uv, false, behind, unused)) {
            under = edgeBlend(cover, hdr, bloom, here, behind, past);
        }
    }
    laid = front.rgb + (1.0 - front.a) * under;
    return true;
}

void main() {
    vec2 uv = vUv * pc.uvRect.xy + pc.uvRect.zw;
    // THE CAMERA'S LOOK (see the file comment). Uniform conditions throughout: a picture with no
    // look takes none of these branches.
    const bool lens = pc.lensA != vec4(0.0) || pc.lensB.xy != vec2(0.0) || pc.lensC.x != 0.0;
    bool       outside = false; // a fisheye's dark surround
    vec2       halfSides = vec2(1.0);
    if (pc.edge.yzw != vec3(0.0)) {
        gLight = vec3(1.0) + pc.edge.yzw;
        gLit = true;
    }
    if (lens) {
        const vec2 size = vec2(textureSize(uHdr, 0));
        halfSides = size / max(size.x, size.y);
        const vec2 p = (uv - 0.5) * 2.0 * halfSides;
        vec2       q;
        if (lensSource(p, halfSides, q)) {
            uv = 0.5 + q / (2.0 * halfSides);
        } else {
            outside = true;
        }
        if (pc.lensC.x > 0.0) {
            const float v = length(p) / length(halfSides);
            gLight *= 1.0 - pc.lensC.x * smoothstep(pc.lensC.y * (1.0 - pc.lensC.z), pc.lensC.y * (1.0 + pc.lensC.z), v);
            gLit = true;
        }
    }
    if (pc.lensB.z > 0.0) {
        // THE FILM GRAIN: on the light, fixed on the picture's pixels (0.5 = kGrainMost).
        const float cell = max(pc.lensB.w * float(textureSize(uHdr, 0).y) / 1080.0, 1.0);
        if (fin.grain.y != 1.0 || fin.grain.z > 0.5) {
            // ITS ROUGHNESS AND COLOR: the noise shaped by the grain's power, and - colored
            // grain - a grain of its own for the green and the blue (the grain some cells away:
            // cameralook.h's kGrainGreenX .. kGrainBlueY).
            const float amount = 0.5 * pc.lensB.z;
            const float n = grainShaped(grainAt(gl_FragCoord.xy, cell));
            vec3        noise = vec3(n);
            if (fin.grain.z > 0.5) {
                noise.g = grainShaped(grainAt(gl_FragCoord.xy + vec2(113.0, 71.0) * cell, cell));
                noise.b = grainShaped(grainAt(gl_FragCoord.xy + vec2(229.0, 157.0) * cell, cell));
            }
            gLight *= max(vec3(1.0) + amount * noise, vec3(0.0));
        } else {
            gLight *= max(1.0 + 0.5 * pc.lensB.z * grainAt(gl_FragCoord.xy, cell), 0.0);
        }
        gLit = true;
    }
    vec3 hdr = texture(uHdr, uv).rgb;
    if (lens) {
        if (pc.lensA.y != 0.0) {
            const vec2 c = uv - 0.5;
            hdr.r = textureLod(uHdr, 0.5 + c * (1.0 + pc.lensA.y), 0.0).r;
            hdr.b = textureLod(uHdr, 0.5 + c * (1.0 - pc.lensA.y), 0.0).b;
        }
        if (pc.lensB.x > 0.0) {
            hdr = mix(hdr, lensGlow(uv, halfSides, 0.010 + 0.030 * pc.lensB.x), 0.7 * pc.lensB.x);
        }
    }
    if (fin.flags.y > 0.5) {
        hdr = enhanced(uv, hdr); // IMAGE ENHANCEMENT: after the lens's blur, before its flare
    }
    if (lens && pc.lensB.y > 0.0) {
        hdr += lensFlare(uv, halfSides) * (0.35 * pc.lensB.y);
    }
    // The bloom target is sampled only while bloom is ON. Off, nothing has rendered into it since
    // it was created (a resize in a stylized mode or the Rendered mode, a headset with reduced
    // effects): its texels are undefined, and an undefined texel weighted by zero is not zero if
    // it happens to hold an infinity or a NaN.
    vec3 bloom = vec3(0.0);
    if (pc.params.z > 0.5) {
        bloom = texture(uBloom, uv).rgb * pc.params.y * pc.params.z;
        if (fin.flags.w > 0.5) {
            bloom *= fin.bloomTint.rgb;
        }
    }
    if (fin.flags.z > 0.5) {
        bloom += texture(uHalation, uv).rgb * fin.halation.rgb; // THE HALATION: a second glow of the same bright light
    }
    vec3 color = toneOf(hdr + bloom);
    // THE PHOTO LAYER: the Gaussian splats, accumulated in the HDR pass as premultiplied color +
    // coverage in the trainers' own display-referred space, laid OVER the tonemapped scene in
    // that space — so a capture's photographed colors come out as they went into training,
    // whatever the lighting dials, and a figure inside it is covered exactly as the splats
    // cover her.
    // The layer is drawn into the sub-rectangle its scale picks (hdrtarget.h): sampled at
    // uv × that share, and never past the last texel drawn, whose bilinear neighbour outside
    // the rectangle holds whatever an earlier, larger scale left there. A layer drawn smaller
    // than the eye is enlarged here, and bilinear enlargement is soft: Catmull-Rom (nine
    // bilinear taps standing in for sixteen) keeps edges where they are at a fraction of the
    // sharpness lost. At the eye's own size the pixels and texels coincide and one tap is exact.
    vec4 photo = pc.photo.x < 0.98 ? samplePhotoCatmullRom(uv) : lookOn(texture(uPhoto, photoUvOf(uv)));
    // THE EDGE: a pixel the scene covers in part, with a capture behind it — or, with the
    // layer scaled down, any pixel of the band along her silhouette.
    bool edged = false;
    vec3 shown = vec3(0.0);
    if (pc.edge.x > 1.5) {
        if (edgeScaled(uv, hdr, bloom, color, shown)) {
            edged = true;
            photo = vec4(0.0); // (the splats are laid into `shown` already)
        }
    } else if (pc.edge.x > 0.5) {
        const float cover = textureLod(uCover, uv, 0.0).r;
        if (cover > kOpen && cover < 1.0 - kOpen) {
            edged = edgeScene(uv, cover, hdr, bloom, color, shown);
        }
    }
    if (edged) {
        color = decodeSrgb(photo.rgb + (1.0 - photo.a) * shown);
    } else if (photo.a > 0.0) {
        color = decodeSrgb(photo.rgb + (1.0 - photo.a) * encodeSrgb(clamp(color, vec3(0.0), vec3(1.0))));
    }
    if (fin.flags.x > 0.5) {
        // THE GRADE: the finished picture's display values, adjusted and taken through the LUT.
        vec3 shownAs = gradeOf(encodeSrgb(clamp(color, vec3(0.0), vec3(1.0))));
        if (fin.lut.x > 0.0) {
            shownAs = mix(shownAs, lutAt(shownAs), fin.lut.x);
        }
        color = decodeSrgb(shownAs);
    }
    if (pc.params.w > 0.0) {
        color = mix(color, pc.outline.rgb, outlineWeight(uv, pc.params.w) * pc.photo.w);
    }
    if (outside) {
        color = vec3(0.0); // nothing of the scene is drawn there: black, as round a fisheye's picture
    }
    if (pc.outline.w > 0.5) {
        color = encodeSrgb(clamp(color, vec3(0.0), vec3(1.0)));
    }
    outColor = vec4(color, 1.0);
}
