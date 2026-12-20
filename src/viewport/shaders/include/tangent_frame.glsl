// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// tangent_frame.glsl — the surface's tangent frame, and the slope a bump map gives it.
//
// What the detail maps of a material are applied through: tangentFrame() is the basis a
// tangent-space normal map (or a bump map's slope, bumpSlope()) is taken into the world by —
// the import-baked UV tangents where the geometry has them, a screen-space cotangent frame
// (cotangentFrame()) where it has not. The anisotropic lobes of the PBR mode take their grain
// from the same frame.
//
// Included by: mesh.frag (and its MESH_CUTOUT variant). FRAGMENT STAGE ONLY — cotangentFrame()
// takes screen-space derivatives. Needs nothing of the includer: the maps and the varyings are
// passed in.

// The slope a grayscale bump (height) map gives the normal at uv — tangent space, applied as
// (-dH.x, -dH.y, 1): a mip-stable texture-space central difference, HIGH-PASSED — a second
// central difference with a 4-texel arm captures the broad, low-frequency slope (veins, stretch
// bands, large forms), which is subtracted out; for a feature wider than the arm the two
// gradients cancel exactly. The bump layer must read as pore-scale GRAIN only: the source
// renderer's tiny physical bump scale never shows its maps' vein content, but our slope-space
// bump did, drawing "weird stretch-mark lines" down every figure's thighs at any overall factor.
// 1.5 = the height→slope base for the remaining grain, scaled by the authored strength.
vec2 bumpSlope(sampler2D map, vec2 uv, float strength) {
    vec2 texel = 1.0 / vec2(textureSize(map, 0));
    float hL = texture(map, uv - vec2(texel.x, 0.0)).r;
    float hR = texture(map, uv + vec2(texel.x, 0.0)).r;
    float hD = texture(map, uv - vec2(0.0, texel.y)).r;
    float hU = texture(map, uv + vec2(0.0, texel.y)).r;
    vec2 dFine = vec2(hR - hL, hU - hD);
    float bL = texture(map, uv - vec2(4.0 * texel.x, 0.0)).r;
    float bR = texture(map, uv + vec2(4.0 * texel.x, 0.0)).r;
    float bD = texture(map, uv - vec2(0.0, 4.0 * texel.y)).r;
    float bU = texture(map, uv + vec2(0.0, 4.0 * texel.y)).r;
    vec2 dBroad = vec2(bR - bL, bU - bD) * 0.25; // normalized to the fine gradient's units
    return (dFine - dBroad) * 1.5 * strength;
}

// Builds a tangent basis from screen-space derivatives of position + uv (Schüler's cotangent frame).
// The fallback for geometry without baked tangents — see tangentFrame() below.
mat3 cotangentFrame(vec3 N, vec3 p, vec2 uv) {
    vec3 dp1 = dFdx(p);
    vec3 dp2 = dFdy(p);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float m = max(dot(T, T), dot(B, B));
    // Degenerate UVs (constant across the triangle) leave no tangent direction — inversesqrt(0)
    // is inf, and one non-finite normal spreads through the SSS/bloom blurs as a blotch. Fall
    // back to an arbitrary orthonormal frame; detail perturbation degrades to (finite) noise.
    if (m < 1e-16) {
        vec3 t = normalize(abs(N.y) < 0.99 ? cross(vec3(0.0, 1.0, 0.0), N)
                                           : cross(vec3(1.0, 0.0, 0.0), N));
        return mat3(t, cross(N, t), N);
    }
    float invmax = inversesqrt(m);
    return mat3(T * invmax, B * invmax, N);
}

// The surface tangent frame: the import-baked UV tangents when present (cleaner + stable across
// UDIM seams — see tangentgen.h), else the screen-space cotangent fallback. @p tangent is the
// interpolated vTangent with its handedness (w) already flipped for a back face (see shade()).
mat3 tangentFrame(vec3 n, vec3 p, vec2 uv, vec4 tangent) {
    if (abs(tangent.w) > 0.5) {
        // Gram-Schmidt the interpolated tangent against the shaded normal — guarding the
        // degenerate case where interpolation across a UV-seam split lands the tangent (near-)
        // parallel to n: normalize(≈0) is NaN, and one NaN pixel spreads through the blurs.
        vec3 tRaw = tangent.xyz - n * dot(n, tangent.xyz);
        float len2 = dot(tRaw, tRaw);
        if (len2 > 1e-12) {
            vec3 t = tRaw * inversesqrt(len2);
            vec3 b = cross(n, t) * tangent.w;
            return mat3(t, b, n);
        }
    }
    return cotangentFrame(n, p, uv);
}
