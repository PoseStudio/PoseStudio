// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
//
// THE FLOOR'S SHADOW (PCSS: percentage-closer soft shadows with contact hardening) — the key
// light's shadow on the plane y = 0, dark and crisp where the feet touch, widening and dissolving
// with the caster's height. Shared by the floor grid (grid.frag), which composites it under its
// lines over the viewport's grey, and the IMAGE BACKDROP (backdropimage.frag), which darkens its
// picture by it. One function, so the two can never disagree about where a shadow falls.
//
// The INCLUDER declares the two views of the scene's shadow map, by these names:
//   uniform sampler2DShadow uShadowMap;   (the comparison sampler: 1 = lit)
//   uniform sampler2D       uShadowDepth; (the same depths, raw: the blocker search's)
// — the scene's set 3 bindings 2 and 3, bound at whatever set index the includer's layout puts them.

// The fixed calibration the Environment tab's Shadow dials scale (LightingSettings holds the
// shipped default dial values).
const float kShadowOpacity   = 0.65;  // opacity at contact at intensity 1 (the darkest the floor gets)
const float kSearchWorld     = 0.3;   // blocker-search radius (world units ≈ m): how far the search reaches
const float kSpreadPerSoft   = 0.35;  // penumbra growth per world unit of caster height at softness 1
                                      // (tan of the key's area size; softness 0.35 ≈ a 60 cm softbox at 5 m)
const float kBaseSoftWorld   = 0.005; // minimum penumbra so even the contact edge isn't hard-pixel aliased
const float kBaseSoftPerSoft = 0.03;  // extra base softness with the dial (softens the contact edge too)

// 16-tap Poisson disk (unit radius) — shared by the blocker search (all 16 taps, plus the
// always-sampled center) and the PCF.
const vec2 kPoisson[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2( 0.94558609, -0.76890725),
    vec2(-0.09418410, -0.92938870), vec2( 0.34495938,  0.29387760),
    vec2(-0.91588581,  0.45771432), vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543,  0.27676845), vec2( 0.97484398,  0.75648379),
    vec2( 0.44323325, -0.97511554), vec2( 0.53742981, -0.47373420),
    vec2(-0.26496911, -0.41893023), vec2( 0.79197514,  0.19090188),
    vec2(-0.24188840,  0.99706507), vec2(-0.81409955,  0.91437590),
    vec2( 0.19984126,  0.78641367), vec2( 0.14383161, -0.14100790));

// PCSS ground-shadow occlusion of @p world (0 = lit floor, 1 = fully shadowed at contact).
// @p lightRow0..2 are the key light's ortho view-projection's first three MATH rows (an
// ortho·rigid transform's bottom row is always (0,0,0,1)); @p dials = (intensity 0..1,
// softness 0..1, reach in world units) — the Environment tab's Shadow group.
// Three steps: (1) a blocker search over raw depths finds the caster's average height above this
// floor point; (2) the PCF kernel radius grows with that height (an area light's penumbra widens
// with caster distance) — contact-hardening: crisp at the feet, soft far from them; (3) the
// shadow's intensity also fades with that height, so it trails off instead of staying a flat
// blob. The sampler's white border + the z-range check make anything outside the fitted frustum
// read unshadowed.
float groundShadowAt(vec3 world, vec4 lightRow0, vec4 lightRow1, vec4 lightRow2, vec3 dials) {
    if (dials.x <= 0.001) {
        return 0.0; // intensity dial at zero — skip all the sampling
    }
    vec4 w4 = vec4(world, 1.0);
    // The light transform arrives as its three math rows (ortho·rigid: w is always 1).
    vec3 p = vec3(dot(lightRow0, w4), dot(lightRow1, w4), dot(lightRow2, w4));
    if (p.z <= 0.0 || p.z >= 1.0) {
        return 0.0;
    }
    vec2 uv = p.xy * 0.5 + 0.5;

    // World-space scales straight from the ortho matrix (view is rigid, so row lengths are the
    // clip-axis scales): row 0 maps world → clip x over the frustum's 2·radius width, row 2 maps
    // world → depth over the near/far range. No extra uniforms needed.
    float uvPerWorld = 0.5 * length(lightRow0.xyz);
    float worldPerDepth = 1.0 / max(length(lightRow2.xyz), 1e-6);

    // Per-pixel kernel rotation: turns the sparse Poisson taps' banding into unstructured noise.
    float angle = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy,
                                                           vec2(0.06711056, 0.00583715))));
    float ca = cos(angle), sa = sin(angle);
    mat2 rot = mat2(ca, sa, -sa, ca);

    // 1. Blocker search: average raw depth of the map texels nearer the light than this floor
    // point, within the search radius. The radius shrinks with the Softness dial (a small light's
    // penumbra never reaches far, and a tight ring wastes fewer taps), and the CENTER is always
    // sampled — without it, a pixel squarely under a small caster (a foot) can have every sparse
    // ring tap miss, which showed as salt-noise speckles inside crisp contact shadows. No
    // blockers => open floor, no shadow.
    float searchUV = kSearchWorld * (0.25 + 0.75 * dials.y) * uvPerWorld;
    float blockerSum = 0.0;
    int blockerCount = 0;
    float dc = texture(uShadowDepth, uv).r;
    if (dc < p.z) {
        blockerSum += dc;
        ++blockerCount;
    }
    for (int i = 0; i < 16; ++i) {
        float d = texture(uShadowDepth, uv + rot * kPoisson[i] * searchUV).r;
        if (d < p.z) {
            blockerSum += d;
            ++blockerCount;
        }
    }
    if (blockerCount == 0) {
        return 0.0;
    }
    float casterHeight = (p.z - blockerSum / float(blockerCount)) * worldPerDepth;

    // 2. Contact-hardening PCF: penumbra ∝ caster height above the floor, scaled by the panel's
    // Softness dial.
    float softness = dials.y;
    float radiusUV = (kBaseSoftWorld + kBaseSoftPerSoft * softness +
                      kSpreadPerSoft * softness * casterHeight) * uvPerWorld;
    float lit = 0.0;
    for (int i = 0; i < 16; ++i) {
        lit += texture(uShadowMap, vec3(uv + rot * kPoisson[i] * radiusUV, p.z));
    }
    lit /= 16.0;

    // 3. Trail off: the higher the caster, the weaker its shadow (the area light wraps around it).
    // The panel's Reach dial sets where the trail fully dissolves.
    float fade = clamp(1.0 - casterHeight / max(dials.z, 0.1), 0.0, 1.0);
    return (1.0 - lit) * fade * dials.x;
}
