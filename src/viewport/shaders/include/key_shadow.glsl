// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// key_shadow.glsl — the KEY LIGHT's visibility from its shadow map.
//
// The one shadowed light of the viewport: the shadow pass (scene/shadowpass.cpp) renders the
// scene's depth from the key light each frame and hands its fitted matrix to the camera block;
// keyShadow() is the lit-test the PBR mode and the cartoon mode make against it. (The floor's
// soft shadow reads the same map by its own, contact-hardening search: grid.frag.)
//
// Included by: mesh.frag. Needs: camera_ubo.glsl (`cam.lightViewProj`) and the comparison
// sampler `uShadowMap` (set 3, binding 2), declared by the includer.

// Key-light visibility from the shadow map: 3x3 PCF through the hardware comparison sampler
// (1 = fully lit). Depth bias is applied at shadow-raster time (the pipeline's static bias);
// z outside [0,1] or uv outside the map (white border) simply read lit.
// @p geomN / @p ndlGeom: the GEOMETRIC surface normal and its N·L against the key — the sample
// point is pushed off the surface along it (normal-offset shadows) before projecting. The static
// raster-time depth bias alone under-compensates at grazing key angles (a low raking key across a
// vertical thigh), where self-shadowing acne draws soft streak lines down every figure — the
// offset grows as N·L falls, exactly where acne lives, while contact shadows stay put.
float keyShadow(vec3 worldPos, vec3 geomN, float ndlGeom) {
    // One shadow texel in world units, from the fitted ortho matrix's row scale (row0 length =
    // 1 / frustum half-width; the map is square).
    vec3  r0 = vec3(cam.lightViewProj[0][0], cam.lightViewProj[1][0], cam.lightViewProj[2][0]);
    float mapSize = float(textureSize(uShadowMap, 0).x);
    float texelWorld = 2.0 / (max(length(r0), 1e-6) * mapSize);
    vec3  offsetPos = worldPos + geomN * texelWorld * (1.0 + 2.5 * (1.0 - ndlGeom));

    vec4 lp = cam.lightViewProj * vec4(offsetPos, 1.0);
    vec3 p = lp.xyz / lp.w;
    if (p.z <= 0.0 || p.z >= 1.0) {
        return 1.0;
    }
    vec2 uv = p.xy * 0.5 + 0.5;
    vec2 texel = 1.0 / vec2(textureSize(uShadowMap, 0));
    float sum = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            sum += texture(uShadowMap, vec3(uv + vec2(x, y) * texel, p.z));
        }
    }
    return sum / 9.0;
}
