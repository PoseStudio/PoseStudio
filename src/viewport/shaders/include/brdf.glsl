// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// brdf.glsl — the microfacet terms of the PBR mode's specular lobes.
//
// Pure functions of cosines and roughness: the isotropic Cook-Torrance terms (GGX distribution,
// Smith geometry, Schlick Fresnel) the key light and the scene's light objects are evaluated
// with, and the ANISOTROPIC lobe (a stretched GGX with the height-correlated Smith visibility)
// with the bent reflection its environment term is sampled along.
//
// Included by: mesh.frag. Needs: the constant PI.

// --- Cook-Torrance microfacet BRDF terms (GGX / Smith / Schlick) ------------------------------------
float distGGX(float ndh, float a) {
    float a2 = a * a;
    float d = (ndh * ndh) * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-6);
}
float geomSmith(float ndv, float ndl, float a) {
    // @p a is roughness²; the Schlick-GGX direct-light remap is k = roughness²/2 (i.e. a/2).
    float k = a * 0.5;
    float gv = ndv / (ndv * (1.0 - k) + k);
    float gl = ndl / (ndl * (1.0 - k) + k);
    return gv * gl;
}
vec3 fresnelSchlick(float cosTheta, vec3 f0) {
    return f0 + (1.0 - f0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// --- Anisotropic GGX (Burley's stretched lobe with the height-correlated Smith visibility, as
// Filament): the highlight drawn out along the surface's tangent frame — brushed metal, hair, a
// record's grooves. at / ab are the roughness α along the two tangent axes; at = ab is the
// isotropic lobe exactly. The visibility carries the 1 / (4 N·V N·L) already.
float distGGXAniso(float ndh, float tdh, float bdh, float at, float ab) {
    float a2 = at * ab;
    vec3  d = vec3(ab * tdh, at * bdh, a2 * ndh);
    float d2 = dot(d, d);
    float w2 = a2 / max(d2, 1e-12);
    return a2 * w2 * w2 / PI;
}
float visSmithGGXAniso(float ndv, float ndl, float tdv, float bdv, float tdl, float bdl, float at, float ab) {
    float lambdaV = ndl * length(vec3(at * tdv, ab * bdv, ndv));
    float lambdaL = ndv * length(vec3(at * tdl, ab * bdl, ndl));
    return 0.5 / max(lambdaV + lambdaL, 1e-5);
}
// One stretched lobe's D·V for a roughness α and an anisotropy in 0..1 (0 = round): α along the
// grain grows by (1 + anisotropy), across it shrinks by (1 − anisotropy).
float ggxAnisoDV(float a, float aniso, float ndh, float ndv, float ndl, float tdh, float bdh, float tdv,
                 float bdv, float tdl, float bdl) {
    float at = max(a * (1.0 + aniso), 1e-3);
    float ab = max(a * (1.0 - aniso), 1e-3);
    return distGGXAniso(ndh, tdh, bdh, at, ab) * visSmithGGXAniso(ndv, ndl, tdv, bdv, tdl, bdl, at, ab);
}
// The environment's reflection under a stretched lobe: the normal bent toward the grain's plane
// (Filament's bent normal), so the prefiltered environment smears along the stretch too.
vec3 anisoReflect(vec3 v, vec3 n, vec3 bitangent, float aniso) {
    vec3 anisoT = cross(bitangent, v);
    vec3 anisoN = cross(anisoT, bitangent);
    return reflect(-v, normalize(mix(n, anisoN, aniso)));
}
