// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// thin_film.glsl — THIN-FILM interference: the Fresnel reflectance of a base under a thin film.
//
// Pure functions. thinFilmFresnel() replaces the base's plain Schlick Fresnel by the material's
// film weight in mesh.frag's PBR branch — at the key light's half vector and, for the
// environment's F0, at the view.
//
// Included by: mesh.frag. Needs: the constant PI.

// --- Thin-film interference (Belcour & Barla 2017, in the form the glTF iridescence model takes):
// the reflectance of a film of index filmIor and thickness thicknessNm over a base of reflectance
// baseF0, seen at cosTheta — the colors of a soap bubble, oil on water, a beetle's shell. Three
// Gaussians stand in for the eye's spectral sensitivity (in XYZ, converted to linear Rec.709).
vec3 filmSensitivity(float opd, vec3 shift) {
    float phase = 2.0 * PI * opd * 1.0e-9;
    vec3  val = vec3(5.4856e-13, 4.4201e-13, 5.2481e-13);
    vec3  pos = vec3(1.6810e+06, 1.7953e+06, 2.2084e+06);
    vec3  var = vec3(4.3278e+09, 9.3046e+09, 6.6121e+09);
    vec3  xyz = val * sqrt(2.0 * PI * var) * cos(pos * phase + shift) * exp(-(phase * phase) * var);
    xyz.x += 9.7470e-14 * sqrt(2.0 * PI * 4.5282e+09) * cos(2.2399e+06 * phase + shift.x) *
             exp(-4.5282e+09 * phase * phase);
    xyz /= 1.0685e-7;
    const mat3 xyzToRec709 = mat3( 3.2404542, -0.9692660,  0.0556434,
                                  -1.5371385,  1.8760108, -0.2040259,
                                  -0.4985314,  0.0415560,  1.0572252);
    return xyzToRec709 * xyz;
}
vec3 fresnelFromIor(vec3 iorT, float iorI) {
    vec3 r = (iorT - vec3(iorI)) / (iorT + vec3(iorI));
    return r * r;
}
vec3 iorFromFresnel(vec3 f0) {
    vec3 s = sqrt(f0);
    return (vec3(1.0) + s) / (vec3(1.0) - s);
}
vec3 thinFilmFresnel(float filmIor, float cosTheta1, float thicknessNm, vec3 baseF0) {
    const float outsideIor = 1.0;
    // A vanishing film is no film: its index goes to the air's with its thickness.
    float filmIorEff = mix(outsideIor, filmIor, smoothstep(0.0, 0.03, thicknessNm));
    float eta = outsideIor / filmIorEff;
    float sinTheta2Sq = eta * eta * (1.0 - cosTheta1 * cosTheta1);
    float cosTheta2Sq = 1.0 - sinTheta2Sq;
    if (cosTheta2Sq < 0.0) {
        return vec3(1.0); // total internal reflection
    }
    float cosTheta2 = sqrt(cosTheta2Sq);
    // The air-film interface.
    float r0 = (filmIorEff - outsideIor) / (filmIorEff + outsideIor);
    r0 *= r0;
    float r12 = r0 + (1.0 - r0) * pow(1.0 - cosTheta1, 5.0);
    float t121 = 1.0 - r12;
    float phi12 = filmIorEff < outsideIor ? PI : 0.0;
    float phi21 = PI - phi12;
    // The film-base interface (the base's index read back from its reflectance).
    vec3  baseIor = iorFromFresnel(clamp(baseF0, vec3(0.0), vec3(0.9999)));
    vec3  r1 = fresnelFromIor(baseIor, filmIorEff);
    vec3  r23 = r1 + (vec3(1.0) - r1) * pow(1.0 - cosTheta2, 5.0);
    vec3  phi23 = vec3(baseIor.x < filmIorEff ? PI : 0.0, baseIor.y < filmIorEff ? PI : 0.0,
                       baseIor.z < filmIorEff ? PI : 0.0);
    // The optical path difference and the phase shifts, then the Airy sum's first terms.
    float opd = 2.0 * filmIorEff * thicknessNm * cosTheta2;
    vec3  phi = vec3(phi21) + phi23;
    vec3  r123 = clamp(r12 * r23, vec3(1e-5), vec3(0.9999));
    vec3  rs = t121 * t121 * r23 / (vec3(1.0) - r123);
    vec3  I = r12 + rs;
    vec3  cm = rs - vec3(t121);
    vec3  r123sqrt = sqrt(r123);
    for (int m = 1; m <= 2; ++m) {
        cm *= r123sqrt;
        I += cm * 2.0 * filmSensitivity(float(m) * opd, float(m) * phi);
    }
    return max(I, vec3(0.0));
}
