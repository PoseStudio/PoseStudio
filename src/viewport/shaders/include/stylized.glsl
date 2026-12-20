// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// stylized.glsl — what the stylized (non-photoreal) shade modes need beyond a line or two.
//
// The Matcap mode's procedural material sphere. (The other stylized modes — Clay, Lighting
// Only, Flat Shaded, the data views — are a few lines each and stand in mesh.frag's shade();
// the cartoon mode is toon.glsl.)
//
// Included by: mesh.frag. Needs nothing of the includer.

// --- Procedural matcap: shade a "material sphere" from the view-space normal (vn.z points at eye) ---
vec3 matcapStudio(vec3 vn) {
    float t = smoothstep(-0.85, 1.0, vn.y);
    vec3 c = mix(vec3(0.06, 0.07, 0.09), vec3(0.82, 0.85, 0.90), t);
    c += vec3(1.0) * pow(max(dot(vn, normalize(vec3(-0.5, 0.55, 0.65))), 0.0), 28.0) * 0.9; // key
    c += vec3(0.18, 0.20, 0.26) * pow(max(dot(vn, normalize(vec3(0.6, 0.1, 0.6))), 0.0), 4.0); // fill
    // (The base clamped at 0: a unit normal's z can exceed 1 by a rounding error, and pow of a
    // negative base is undefined.)
    c += vec3(0.25, 0.30, 0.42) * pow(clamp(1.0 - vn.z, 0.0, 1.0), 3.0); // rim
    return c;
}
