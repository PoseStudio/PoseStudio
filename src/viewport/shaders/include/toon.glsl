// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// toon.glsl — THE CARTOON RENDERER'S SURFACE: mesh.frag's shade mode 5 ("Cartoon Shaded").
//
// toonShade() shades one fragment as a drawing — the base color given way to its cartoon map,
// the light cut into tones, a highlight and a rim cut to shapes, the shadow solid or a printed
// pattern or pencil strokes — and, in the opaque pass, RECORDS what the line passes find the
// lines in (toonedge.frag, toonfeature.frag). scene/toonsettings.h has the model and the
// settings; the camera block's toonA..toonF carry them (camera_ubo.glsl).
//
// Included by: mesh.frag, AFTER everything it reads. It is not self-contained — it is the mode's
// body, moved out of the file for length — and needs of the includer: `cam` (camera_ubo.glsl),
// color.glsl (luminance), lights.glsl (sceneLightAt), toon_record.glsl (what it records), `surf` (this draw's MaterialGpu) and the push block `pc` (pc.meta.z / .w: what kind of zone
// this is — see mesh.frag's push block), the samplers uDiffuse, uToonColor and uEmission, the
// varyings vUv, vWorldPos and vAo, the outputs outColor and outSpec, the flag gTransmitShaded,
// and keyShadow() (key_shadow.glsl). Under MESH_CUTOUT (the cut-card variant) the surface's
// color is read differently: see the #ifdef in toonShade.

// --- THE CARTOON RENDERER'S SURFACE (mode 5; toonsettings.h has the model, cam.toonA..F the
// values) ------------------------------------------------------------------------------------
// How many of the tone borders the light signal has passed, as 0 (full shadow) .. 1 (lit): the
// first border is the shadow's own edge (`threshold`), further steps are spread over the lit
// side above it — half tones that model the form — so the lit tone stays the surface's color.
float toonTone(float signal, float threshold, float steps, float halfWidth) {
    if (steps < 1.5) {
        return 1.0; // one tone: no shading
    }
    float borders = steps - 1.0;
    float tone = 0.0;
    for (int k = 0; k < 4; ++k) {
        if (float(k) >= borders) {
            break;
        }
        float at = threshold + (1.0 - threshold) * 0.7 * float(k) / steps;
        tone += smoothstep(at - halfWidth, at + halfWidth, signal);
    }
    return tone / borders;
}

// The shadow drawn as a PRINTED PATTERN on the screen: how much of this pixel is ink for a
// surface `darkness` deep in shadow (0 lit .. 1 full). Halftone dots on a 45-degree screen whose
// area grows with the darkness until they merge; or pen strokes that widen, crossed by a second
// set in the deeper half.
float toonPattern(float darkness, float pattern, float cell) {
    if (darkness <= 0.01) {
        return 0.0;
    }
    // The pattern is written with its strokes at 45 degrees; the Pattern Angle turns the screen
    // under it (cam.toonF.a = the angle less 45 degrees: nothing at the default).
    float turnC = cos(cam.toonF.a);
    float turnS = sin(cam.toonF.a);
    vec2  screen = mat2(turnC, turnS, -turnS, turnC) * gl_FragCoord.xy;
    if (pattern < 1.5) {
        vec2  q = mat2(0.70710678, -0.70710678, 0.70710678, 0.70710678) * screen / cell;
        float r = length(fract(q) - 0.5);
        float radius = sqrt(darkness) * 0.72;
        float aa = 1.0 / cell;
        return 1.0 - smoothstep(radius - aa, radius + aa, r);
    }
    vec2  p = screen / cell;
    float aa = 2.0 / cell;
    float w1 = darkness * 0.85;
    float h1 = abs(fract(p.x + p.y) - 0.5) * 2.0;
    float ink = 1.0 - smoothstep(w1 - aa, w1 + aa, h1);
    float w2 = clamp((darkness - 0.55) * 2.0, 0.0, 1.0) * 0.75;
    if (w2 > 0.0) {
        float h2 = abs(fract(p.x - p.y) - 0.5) * 2.0;
        ink = max(ink, 1.0 - smoothstep(w2 - aa, w2 + aa, h2));
    }
    return ink;
}

// THE PENCIL (pattern 3): the WHOLE picture as graphite on the paper — not the shadow alone, as
// the two printed patterns are. How dark a pixel is becomes how much graphite it gets, and the
// pencil leaves STROKES: streaks of an elongated noise that all run one way (the Pattern Angle),
// long and a couple of pixels wide, a finer set over a broader one. The strokes swing the tone
// about its own value — most in the middle tones, where a hatched shadow is strokes with paper
// between them, less where they close up in the dark, not at all in a highlight, which is left
// as paper. A little of the paper's tooth on top, pixel by pixel.
float toonHash(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}
float toonNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(toonHash(i), toonHash(i + vec2(1.0, 0.0)), f.x),
               mix(toonHash(i + vec2(0.0, 1.0)), toonHash(i + vec2(1.0, 1.0)), f.x), f.y);
}
// How much of this pixel is graphite, for a tone `dark` deep (0 paper white .. 1 the pencil's
// darkest); `cell` is the pattern's cell in pixels.
float toonPencil(float dark, float cell) {
    float angle = cam.toonF.a + 0.78539816;
    // (Screen y runs down: a stroke at `angle` up from the horizontal runs along (cos, -sin).)
    vec2  run = vec2(cos(angle), -sin(angle));
    vec2  side = vec2(sin(angle), cos(angle));
    float along = dot(gl_FragCoord.xy, run);
    float across = dot(gl_FragCoord.xy, side);
    // A second set a few degrees off the first: no hand keeps one angle.
    vec2  run2 = vec2(cos(angle + 0.16), -sin(angle + 0.16));
    vec2  side2 = vec2(sin(angle + 0.16), cos(angle + 0.16));
    float broad = toonNoise(vec2(along / (cell * 9.0), across / (cell * 0.24)));
    float fine = toonNoise(vec2(dot(gl_FragCoord.xy, run2) / (cell * 4.0) + 17.0,
                                dot(gl_FragCoord.xy, side2) / (cell * 0.14) - 5.0));
    // (Two noises' mean crowds round a half: spread over the whole range, or every stroke is
    // the same faint grey.)
    float stroke = smoothstep(0.24, 0.76, 0.5 * broad + 0.5 * fine);
    // The strokes' swing grows WITH the tone: what is lit is all but clean paper (a swing by the
    // tone's root, the first cut, hatched a lit cheek as hard as a shadow).
    float swing = 1.7 * dark * (1.0 - 0.5 * dark);
    float graphite = dark + (stroke - 0.5) * swing;
    graphite *= 0.93 + 0.14 * toonHash(gl_FragCoord.xy);
    return clamp(graphite, 0.0, 1.0);
}

// Shades the fragment as the cartoon renderer does and writes the outputs. @p n is the
// detail-mapped normal, @p geomN the surface's own; @p rough / @p metallic the material's, map
// included. In the OPAQUE pass it also records what the line passes read (toonedge.frag): the
// view-space normal, the depth and two "signatures" of the flattened color — in the second
// attachment and in the color's alpha, which the cartoon mode has no other use for.
void toonShade(vec3 n, vec3 geomN, vec3 l, vec3 v, vec3 hv, float alpha, float drawKind, float rough,
               float metallic) {
    float level = clamp(cam.toonA.x, 0.0, 1.0);
    float steps = max(cam.toonA.y, 1.0);
    float threshold = clamp(cam.toonA.z, 0.02, 0.98);
    float softness = clamp(cam.toonA.w, 0.0, 1.0);
    float fill = clamp(cam.toonD.x, 0.0, 1.0);
    vec3  paper = cam.toonE.rgb;
    vec3  ink = cam.toonF.rgb;
    // How far the light has hardened into its steps: wholly by half the level (above that the
    // level goes on flattening the texture).
    float stepped = smoothstep(0.0, 0.5, level);

    // THE SURFACE'S COLOR.
    vec2  texSize = vec2(textureSize(uDiffuse, 0));
    float tiles = max(max(abs(surf.uvTransform.x), abs(surf.uvTransform.y)), 1.0);
    float fullLod = log2(max(max(texSize.x, texSize.y), 1.0)) + log2(tiles);
    float autoLod = textureQueryLod(uDiffuse, vUv).y;
    vec2  uvDx = dFdx(vUv);
    vec2  uvDy = dFdy(vUv);
    float catchlight = 0.0; // an eye's painted catchlight (the cartoon map's alpha), below
#ifdef MESH_CUTOUT
    // A MASKED CARD (hair, lashes) is simply read a little coarser — a level and a half at most:
    // its coarse levels average in the color of its CLEAR texels, whatever the image has where
    // nothing shows, often white. How much coarser is a measure of the IMAGE, not of the screen
    // (the level of a map 256 texels across at the Cartoon Level 1), so a card is simplified
    // alike in a close-up and from across the room.
    float grow = exp2(max(min(level * max(fullLod - 8.0, 0.0), 1.5) - autoLod, 0.0));
    vec3  albedo = surf.baseColor.rgb * textureGrad(uDiffuse, vUv, uvDx * grow, uvDy * grow).rgb;
    vec3  lineAlbedo = albedo;
#else
    // Every other surface is CARTOONIZED: the map as painted gives way to its CARTOON MAP —
    // the same map repainted in flat areas with sharp borders, made once on the CPU
    // (scene/toonmap.h says why not here) — by the Cartoon Level, wholly from 0.8: what is left
    // above that is the light's own flattening. Until a zone's cartoon map is made the binding
    // shows the base color map itself, and the mix is the map as painted. Both are read as any
    // map is, mips and anisotropy and all: a cartoon map's borders are antialiased by its own
    // mip chain at a distance.
    float cartooned = smoothstep(0.0, 0.8, level);
    vec3  painted = texture(uDiffuse, vUv).rgb;
    vec4  drawnTexel = texture(uToonColor, vUv);
    vec3  drawn = drawnTexel.rgb;
    vec3  albedo = surf.baseColor.rgb * mix(painted, drawn, cartooned);
    // An EYE's cartoon map carries its catchlight in the alpha (toonmap.cpp: 0 = the dot).
    if (pc.meta.z > 0.5 && pc.meta.z < 1.5) {
        catchlight = (1.0 - drawnTexel.a) * cartooned;
    }
    // What the texture lines are found in: the cartoon map — its borders ARE the lines — and,
    // as far as the map as painted still shows, that map never finer than one 512 texels across
    // (a pore is no line).
    float lineLod = max(fullLod - 9.0, 0.0);
    float lineGrow = exp2(max(lineLod - autoLod, 0.0));
    vec3  lineAlbedo = surf.baseColor.rgb * mix(textureGrad(uDiffuse, vUv, uvDx * lineGrow, uvDy * lineGrow).rgb, drawn, cartooned);
    // AN EYEBALL'S PARTS (pc.meta.w: Mesh::eyePart, where the model has a zone for each): the
    // WHITE is white and the PUPIL black, whatever their zones paint or tint — a white
    // photographed pink and veined, a material that greys the whole eye by its base color. (The
    // white is the eye map's paper, 0.94 in display values.)
    if (pc.meta.z > 0.5 && pc.meta.z < 1.5 && pc.meta.w > 0.5) {
        if (pc.meta.w < 1.5) {
            albedo = mix(albedo, vec3(0.869), cartooned);
            lineAlbedo = albedo;
        } else if (pc.meta.w > 2.5) {
            albedo = mix(albedo, vec3(0.0), cartooned);
            lineAlbedo = albedo;
        }
    }
#endif
    // A BROW that is a mesh of its own (pc.meta.z 4) is drawn in a darker shade of its color: a
    // drawn brow is a dark shape, whatever the hair's own tone.
    if (pc.meta.z > 3.5) {
        albedo *= mix(1.0, 0.5, smoothstep(0.0, 0.8, level));
        lineAlbedo = albedo;
    }

    // THE LIGHT: the key's half-Lambert on a normal whose fine relief fades with the level, cut
    // by the key's cast shadows — faded out where the surface only grazes the light, where a
    // shadow map's own noise would speckle a hard-edged tone (the form's shadow takes over there).
    vec3  nT = normalize(mix(n, geomN, level));
    float tNdl = dot(nT, l);
    float shadow = 1.0;
    if (cam.toonC.x > 0.0) {
        float ndlGeom = clamp(dot(geomN, l), 0.0, 1.0);
        shadow = mix(1.0, keyShadow(vWorldPos, geomN, ndlGeom), cam.toonC.x * smoothstep(0.0, 0.2, ndlGeom));
    }
    float signal = (tNdl * 0.5 + 0.5) * shadow;
    float aa = max(fwidth(signal), 1.0e-4);
    float halfWidth = max(softness * 0.25, aa * 0.75);
    float tone = toonTone(signal, threshold, steps, halfWidth);
    // At a low level the light falls off as on a real surface instead.
    float smoothTone = steps < 1.5 ? 1.0 : clamp((tNdl + 0.25) / 1.25, 0.0, 1.0) * shadow;
    tone = mix(smoothTone, tone, stepped);
    // AN EYE IS LIT FLAT (pc.meta.z: a surface of an eyeball, Mesh::isEyeSurface). An eyeball
    // sits under its lids, in their cast shadow and turned from the light over half its
    // width: cut into tones that is a grey eye with a white sliver, which no drawing has — the
    // white of a drawn eye is white. As far as the picture is a cartoon, the eye has no shadow.
    bool  eyeSurface = pc.meta.z > 0.5 && pc.meta.z < 1.5;
    bool  setApart = pc.meta.z > 0.5 && pc.meta.z < 2.5; // an eyeball's surface, or a zone outlined as a feature (lips)
    if (eyeSurface) {
        tone = mix(tone, 1.0, smoothstep(0.0, 0.8, level));
    }

    // THE SHADOW'S COLOR: the surface's own through the tint — a shadow shifts hue, it does not
    // go grey — and, where the fill gives way to the paper, the line color by the same strength.
    float strength = clamp(cam.toonB.a, 0.0, 1.0);
    vec3  shadowColor = albedo * mix(vec3(1.0), cam.toonB.rgb, strength);
    vec3  inkShadow = mix(paper, ink, strength);

    // How much of the pixel is shadow: the tone itself, or a printed pattern sized by a
    // continuous ramp about the shadow's edge.
    float shade = 1.0 - tone;
    if (cam.toonD.y > 0.5 && cam.toonD.y < 2.5 && steps > 1.5 && !eyeSurface) {
        float ramp = smoothstep(threshold - 0.32, threshold + 0.18, signal);
        shade = toonPattern(1.0 - ramp, cam.toonD.y, max(cam.toonD.z, 2.0));
    }
    vec3 color = mix(albedo, shadowColor, shade);

    // The scene's LIGHT OBJECTS, each a stepped light of its own color over the key's picture
    // (unshadowed, as in the PBR mode; sceneLightAt, lights.glsl, says where each stands to this
    // point and how strongly it reaches it).
    int lightCount = int(cam.lightInfo.x);
    for (int li = 0; li < lightCount; ++li) {
        vec3  ll;
        float falloff = sceneLightAt(li, vWorldPos, ll);
        if (falloff <= 0.0) {
            continue;
        }
        float lSignal = dot(nT, ll) * 0.5 + 0.5;
        float lTone = mix(clamp(dot(nT, ll), 0.0, 1.0),
                          smoothstep(threshold - halfWidth, threshold + halfWidth, lSignal), stepped);
        color += albedo * min(cam.lights[li].color.rgb * falloff, vec3(1.5)) * lTone * 0.6;
    }

    // THE HIGHLIGHT: a GLOSSY surface's, cut to a shape like the tones. Its size is the
    // material's — the lobe of its roughness, never tighter than a shape one can see (a cornea's
    // true highlight is a pixel) — and a matte surface has none: photographed skin is authored
    // around 0.5-0.7 of roughness, and a highlight there is a pale patch over half a cheek, an
    // oiled look no drawing has. Hair, eyes, lips, lacquer and metal keep theirs.
    float ndhT = max(dot(nT, hv), 0.0);
    float ndvT = max(dot(nT, v), 0.0);
    float alphaR = max(rough * rough, 0.03);
    float spec = pow(ndhT, clamp(2.0 / (alphaR * alphaR) - 2.0, 6.0, 140.0)) * step(0.0, tNdl) * shadow;
    float specEdge = max(softness * 0.25, max(fwidth(spec), 0.02));
    float specShape = mix(spec, smoothstep(0.5 - specEdge, 0.5 + specEdge, spec), stepped);
    float glossy = max(1.0 - smoothstep(0.26, 0.46, rough), metallic * (1.0 - smoothstep(0.45, 0.8, rough)));
    vec3  highlight = specShape * clamp(cam.toonC.y * glossy * 1.6, 0.0, 1.0) * mix(vec3(1.0), albedo, metallic);
    // AN EYE'S CATCHLIGHT IS PAINTED, not computed: one dot of white beside the pupil, in the
    // eye's cartoon map (its alpha), laid on by the Highlights setting. The highlight the light
    // would give falls under the upper lid from most sides, in the lashes' shadow, and is a
    // second dot from the rest — so as far as the picture is a cartoon an eye has the one.
    if (eyeSurface) {
        highlight *= 1.0 - smoothstep(0.0, 0.8, level);
    }
    // THE RIM: a light edge along the contour of the lit side.
    float rimSignal = (1.0 - ndvT) * clamp(tNdl * 0.5 + 0.5, 0.0, 1.0);
    float rimShape = smoothstep(0.5 - halfWidth - 0.02, 0.5 + halfWidth + 0.02, rimSignal);
    color += highlight + mix(vec3(1.0), albedo, 0.5) * rimShape * cam.toonC.z * 0.35;
    color = mix(color, vec3(1.0), catchlight * clamp(cam.toonC.y * 2.5, 0.0, 1.0));
    // Emission: the surface's own light, as it is.
    if (surf.emission.x + surf.emission.y + surf.emission.z > 0.0) {
        color += surf.emission.rgb * texture(uEmission, vUv).rgb;
    }
    // Vividness.
    color = max(mix(vec3(luminance(color)), color, cam.toonC.w), vec3(0.0));
    // THE PENCIL: the picture so far — its tones, its highlights — redrawn as graphite strokes on
    // the paper (toonPencil). A drawing in pencil leaves what is light and lit as PAPER and
    // spends its graphite on the shadows, the half tones and what is dark by nature: so the
    // picture's lightness is lifted first (a lit skin is near white), and what remains dark —
    // the side turned from the light, a cast shadow, hair — is what gets drawn. The pencil is
    // the line color; with a Saturation above 0 it takes the surface's own hue, as a colored
    // pencil would.
    if (cam.toonD.y > 2.5) {
        float dark = clamp(1.0 - 1.32 * sqrt(clamp(luminance(color), 0.0, 1.0)), 0.0, 1.0);
        // ... and a pencil SHADES the form itself, whatever the light: darker where a surface
        // lies in a hollow (the baked occlusion: under a chin, beside a nose, between fingers)
        // and where it turns away from the eye. And THE SHADOW IS DRAWN, not merely tinted: a
        // light skin in shadow is still a light color (its lightness alone asked for a fifth of
        // the graphite: the first pencil pictures had no shading to speak of), so the tone
        // itself — the side turned from the light, a cast shadow, each of the style's steps —
        // lays graphite on, whatever the surface's own color. Not an eye: its white stays paper.
        if (!eyeSurface) {
            float hollow = 1.0 - clamp(vAo, 0.0, 1.0);
            float turned = 1.0 - ndvT;
            // (... and between the steps the form goes on turning: a little more graphite the
            // further a surface faces from the light, so a cheek has a half tone before its shadow.)
            float away = 1.0 - clamp(tNdl * 0.5 + 0.5, 0.0, 1.0);
            dark = clamp(dark + (shade * 0.34 + away * 0.42) * clamp(cam.toonB.a, 0.0, 1.0) + hollow * 0.55 +
                         turned * turned * turned * 0.3, 0.0, 1.0);
        }
        vec3  hue = color / max(max(color.r, max(color.g, color.b)), 1.0e-3);
        vec3  pencil = mix(ink, hue * hue * 0.28, clamp(cam.toonC.w, 0.0, 1.0));
        color = mix(paper, pencil, toonPencil(dark, max(cam.toonD.z, 2.0)));
    }
    // THE FILL: the colors give way to the paper — and the shadow, there, to the line color.
    color = mix(mix(paper, inkShadow, shade), color, fill);
    // LASHES ARE INK (pc.meta.z 3): the lash line of a drawn eye is a stroke of the pen — in the
    // line color, unshaded, in a line drawing as much as in a colored one.
    if (pc.meta.z > 2.5 && pc.meta.z < 3.5) {
        color = mix(color, ink, smoothstep(0.0, 0.8, level));
    }

    if (drawKind > 3.5) {
        // A TRANSMISSIVE zone (glass, an eye's clear shells) is clear in a cartoon: what is
        // behind it shows through, lightly tinted (the MULTIPLY draw), under its highlight and
        // rim (the ADD draw) — an eye keeps its catchlight.
        float Tw = clamp(surf.transmission.x, 0.0, 1.0);
        if (drawKind > 4.5) {
            outColor = vec4((highlight + vec3(rimShape * cam.toonC.z * 0.35)) * fill + color * alpha * (1.0 - Tw), 0.0);
        } else {
            vec3 through = mix(vec3(1.0), clamp(surf.transmissionColor.rgb, 0.0, 1.0), 0.35);
            // (The tint loses its color with a Saturation under 1, like everything else: a grey
            // picture is grey behind an eye's clear shell too.)
            through = mix(vec3(luminance(through)), through, clamp(cam.toonC.w, 0.0, 1.0));
            outColor = vec4(vec3(1.0 - alpha) + alpha * Tw * through, 1.0);
        }
        gTransmitShaded = true;
        return;
    }
    if (drawKind > 0.5) { // the transparent pass: blended by its opacity
        outColor = vec4(color, alpha);
        return;
    }
    // THE OPAQUE PASS also records what the lines are found in (toon_record.glsl has the record's
    // layout). The depth is a quantity that runs STRAIGHT across the screen wherever a surface is
    // flat, so the line pass can look for where it does not: a perspective view's 1 / distance
    // (the rasterizer's own gl_FragCoord.w), an orthographic view's distance in units of the
    // camera's (cam.toonD.w); 0 = nothing there.
    vec3  viewN = normalize(mat3(cam.view) * geomN);
    float depth = gl_FragCoord.w;
    if (cam.toonD.w > 0.0) {
        float viewDepth = -(cam.view * vec4(vWorldPos, 1.0)).z;
        depth = toonRecordOrthoDepth(viewDepth, cam.toonD.w);
    }
    // The first signature carries the surface's CLASS on top (toon_record.glsl: nothing for an
    // ordinary surface, an offset for one SET APART from it — an eyeball's, or a zone a drawing
    // outlines (lips: pc.meta.z)). The line passes draw a feature line where the two meet
    // (toonfeature.frag) — an eye's opening, a mouth's outline — and compare signatures only
    // within a class. (A pixel the two share is resolved to a value in a band of its own,
    // whatever the split: read as neither.)
    outColor = vec4(color, toonRecordSecond(lineAlbedo));
    outSpec = vec4(viewN.xy, depth, toonRecordFirst(lineAlbedo, setApart));
}
