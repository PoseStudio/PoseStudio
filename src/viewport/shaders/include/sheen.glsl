// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// sheen.glsl — the SHEEN lobe: fibres' back-scatter at grazing angles.
//
// Pure functions. The lobe's directional albedo for the environment term is not here: it is
// integrated on the CPU into the BRDF look-up table's blue channel (scene/environment.cpp,
// integrateBrdfLut) with these same two forms.
//
// Included by: mesh.frag. Needs: the constant PI.

// --- Sheen: Estevez & Kulla's "Charlie" distribution with Neubelt's visibility — the back-scatter
// of fibres at grazing angles (velvet, felt, peach fuzz). @p a is the sheen roughness squared.
float distCharlie(float ndh, float a) {
    float invA = 1.0 / max(a, 1e-3);
    float sin2h = max(1.0 - ndh * ndh, 0.0078125); // 2^-7
    return (2.0 + invA) * pow(sin2h, invA * 0.5) / (2.0 * PI);
}
float visNeubelt(float ndv, float ndl) {
    return 1.0 / max(4.0 * (ndl + ndv - ndl * ndv), 1e-5);
}
