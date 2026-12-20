// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// color.glsl — the tonemapping curve, and a color's luminance.
//
// Included by mesh.frag (the matcap mode tonemaps inline; the selection highlight and the cartoon
// surface weigh a color's luminance), composite.frag (the PBR chain's final ACES step) and
// bloombright.frag (the bloom's threshold). The stylized modes author display-ready values and
// never tonemap. (The selection highlight's color is a preference and rides the camera block:
// camera_ubo.glsl.)

// A linear color's luminance: the Rec.709 weights — the one definition of them for the shaders
// (the selection highlight's luminance match, the cartoon renderer's Saturation and pencil, the
// bloom's threshold). (mesh.frag's translucency map reads its WEIGHT through the older Rec.601
// weights, as the importers' maps were calibrated: that is another quantity and stays there.)
float luminance(vec3 color) {
    return dot(color, vec3(0.2126, 0.7152, 0.0722));
}

// ACES filmic tonemap. Applied in composite.frag for the PBR family (which renders linear HDR into
// the offscreen target, so bloom thresholds/blurs see real radiance) and inline by the matcap
// mode, whose procedural material sphere exceeds 1.0 and writes straight to a display-ready
// value. The sRGB swapchain then does its own gamma encode.
vec3 tonemapACES(vec3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

