// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// ibl.glsl — the environment's DIFFUSE light: its irradiance from the spherical harmonics.
//
// Image-based lighting has two halves. The diffuse half is nine SH coefficients of the
// environment's irradiance, baked on the CPU (scene/environment.cpp) and carried by the camera
// block (cam.sh): shIrradiance() below reconstructs E(n) from them. The specular half — the
// prefiltered cube and the BRDF look-up table of set 3 — is sampled where it is used, in
// mesh.frag's PBR branch (the split sum, with its anti-veil measures).
//
// Included by: mesh.frag. Needs: camera_ubo.glsl (`cam`).

// Reconstructs the environment's diffuse irradiance E(n) from the 9 SH coefficients in the camera
// UBO (Ramamoorthi & Hanrahan's irradiance-environment-map form; the cosine-lobe convolution is
// folded into the c1..c5 constants). This is the real image-based ambient — soft, directional, and
// tinted by the environment — that replaces the old flat `ambient` constant for the PBR mode.
vec3 shIrradiance(vec3 n) {
    const float c1 = 0.429043, c2 = 0.511664, c3 = 0.743125, c4 = 0.886227, c5 = 0.247708;
    vec3 L00 = cam.sh[0].rgb;
    vec3 L1m1 = cam.sh[1].rgb, L10 = cam.sh[2].rgb, L11 = cam.sh[3].rgb;
    vec3 L2m2 = cam.sh[4].rgb, L2m1 = cam.sh[5].rgb, L20 = cam.sh[6].rgb;
    vec3 L21 = cam.sh[7].rgb, L22 = cam.sh[8].rgb;
    float x = n.x, y = n.y, z = n.z;
    vec3 E = c1 * L22 * (x * x - y * y) + c3 * L20 * (z * z) + c4 * L00 - c5 * L20
           + 2.0 * c1 * (L2m2 * x * y + L21 * x * z + L2m1 * y * z)
           + 2.0 * c2 * (L11 * x + L1m1 * y + L10 * z);
    return max(E, vec3(0.0));
}
