// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// Mesh fragment shader with a selectable *shade mode* (the viewport's shader picker). One über-shader
// branches on cam.params.x — a per-frame uniform, so every fragment in a draw takes the same branch
// (coherent, cheap). Modes (the picker's rows map onto these through scene/shademode.h — the
// picker's own order is NOT this numbering; 3 and 4 are UNUSED numbers, kept vacant so the
// reachable modes stay stable — the skin/metal matcaps that lived there never had a picker row):
//   0 Rendered (the picker's "Texture Shaded")    1 PBR         2 Matcap (Studio)   3-4 unused
//   5 Cartoon (the cartoon renderer's surface: toonShade, toon.glsl)    6 Clay    7 Lighting Only
//   8 Flat Shaded    9 Normals         10 Albedo (unlit) 11 UV Checker
//   12 Ambient Occlusion (the baked vAo)   13 Silhouette (flat fill)
//   14 Specular only (the PBR path's material specular — key GGX + environment + top coat —
//      without diffuse or rim: the roughness and spec maps at work; HDR like PBR)
//   15 Roughness map (the material's scalar roughness × its map, as grey: white = matte)
// Shared across the shaded modes: a detail map (tangent-space normal = mode 1, grayscale bump = mode 2)
// perturbs the normal through the import-baked UV tangent frame (vTangent; a screen-space
// cotangent frame is the fallback for geometry without baked tangents — see tangentFrame(),
// tangent_frame.glsl);
// lighting is two-sided (the normal AND the tangent frame's handedness flip to face the viewer
// regardless of winding); and alpha = the per-draw opacity, so the same shader serves the opaque
// and the alpha-blended transparent pass. Two further DRAW KINDS bypass the modes entirely
// (pc.meta.y): the wireframe overlay's edges (a flat grey) and the hidden-line surface fill
// (depth only; its pipeline masks the color writes).
//
// WHERE THINGS ARE: this file is the shader's CONTRACT (the push block, the material, the
// samplers, the varyings, the outputs), shade() — the surface point's construction (the detail
// maps, the cut-out), the small modes and the PBR branch — and main() (the transmission
// fallback, the selection highlight). The helpers stand in shaders/include/, by concern:
// tangent_frame.glsl, ibl.glsl, brdf.glsl, sheen.glsl, thin_film.glsl, key_shadow.glsl,
// lights.glsl (the scene's light objects), stylized.glsl (the matcap) and toon.glsl (the whole
// cartoon surface, with toon_record.glsl: what it records for the line passes).
//
// Pass:    the HDR scene pass (HdrTarget), through every mesh pipeline of ScenePipelines: opaque,
//          transparent, the transmission pair, wire, hidden-line — and, compiled with
//          MESH_CUTOUT as meshcutout.frag.spv, the masked cards of every lit mode (cut along
//          their masks, with depth: the cartoon renderer's rule, or the photoreal modes' test of
//          each sample).
// Inputs:  set 0.0 the camera/lighting UBO (camera_ubo.glsl); set 1.0-10 the material maps
//          (MaterialBinding, mesh.h: 10 is the cartoon map); set 2.3 the model's material buffer
//          (material.glsl); set 3 the IBL maps + shadow map; push: MeshPushConstants (mesh.h: the
//          model matrix + meta).
// Outputs: location 0 -> color attachment 0 (scene; alpha = SSS mask in the opaque pass),
//          location 1 -> color attachment 1 (the PBR opaque pass's specular; masked elsewhere).
//          In the CARTOON mode the opaque pass uses the same two for what the line passes read:
//          attachment 1 = (view normal.xy, depth, a color signature), attachment 0's alpha = a
//          second signature (toonShade, toon.glsl; toon_record.glsl; toonedge.frag).

#extension GL_GOOGLE_include_directive : enable
#include "camera_ubo.glsl" // the set-0 camera/lighting block (cam) + rotateY
#include "color.glsl"     // tonemapACES (the matcap mode), luminance

#define MATERIAL_SET 2 // the per-model material buffer (binding 3 of the pose set)
#include "material.glsl"

// The push block (MeshPushConstants in mesh.h): the model matrix and meta — x the mesh's index
// into the material buffer, y the draw kind (MeshDrawKind: 0 opaque (alpha = SSS mask),
// 1 transparent (alpha = blend opacity), 2 wireframe edges, 3 hidden-line depth fill, 4 and 5 a
// transmissive zone's MULTIPLY and ADD draws — see the PBR branch's end; 6 and 7 are
// depthcutout.frag's) packed with the selected joint + its twist twin (read by the vertex
// stage); z WHAT KIND OF ZONE the cartoon renderer draws its own way (0 none, 1 a surface of an
// eyeball — Mesh::isEyeSurface —, 2 a zone outlined as a feature (lips), 3 lashes, 4 a brow);
// w which PART of the eyeball an eye surface is (Mesh::eyePart: 1 the white, 2 the iris, 3 the
// pupil, 0 not said). z and w are read by toonShade (toon.glsl) and the cut-out variant alone.
// The MATERIAL itself — base color, roughness, metalness, the lobes, the coat, the detail
// layers — is the buffer entry main() fetches into `surf` before shading (it rode in the push
// block until 2026-11-09, at the 128-byte limit).
layout(push_constant) uniform Push {
    mat4 model;
    vec4 meta;
} pc;

MaterialGpu surf; // this draw's material (set in main)

// The most radiance (linear, before the exposure) a HAIR surface reflects — its specular sum: the
// key light's lobes, the environment's, the coat's (see HAIR GLINTS ARE BOUNDED in shade()).
const float kHairGlintMost = 0.2;
bool gTransmitShaded = false; // a transmission draw (kinds 4 / 5) answered by the PBR branch (see main)

layout(set = 1, binding = 0) uniform sampler2D uDiffuse;   // sRGB color map (white 1x1 fallback)
layout(set = 1, binding = 1) uniform sampler2D uDetail;    // linear normal/bump map (flat fallback)
layout(set = 1, binding = 2) uniform sampler2D uRoughMap;  // linear PARAMETER map: roughness (R), metalness (G), ambient occlusion (B), transmission weight (A); white fallback
layout(set = 1, binding = 3) uniform sampler2D uSpecMask;  // linear spec-weight mask (white fallback)
layout(set = 1, binding = 4) uniform sampler2D uTransMap;    // sRGB translucency tint/weight map (white)
layout(set = 1, binding = 5) uniform sampler2D uMicroNormal; // linear tiled pore-normal map (flat)
layout(set = 1, binding = 6) uniform sampler2D uBump;        // linear bump / height map beside a normal map (flat fallback)
layout(set = 1, binding = 7) uniform sampler2D uEmission;    // sRGB emission map (white fallback)
layout(set = 1, binding = 8) uniform sampler2D uLayerMap;    // linear LAYER map: coat weight (R), coat roughness (G), sheen weight (B), thin-film thickness (A); white fallback
layout(set = 1, binding = 9) uniform sampler2D uSheenColor;  // sRGB sheen color map (white fallback)
layout(set = 1, binding = 10) uniform sampler2D uToonColor;  // sRGB CARTOON MAP: the base color map repainted in flat areas with sharp borders (scene/toonmap.h); the base color map itself until one is made

// IBL maps (set 3): the specular half of split-sum image-based lighting. The diffuse half is the SH
// in the camera UBO. Prefiltered cube: mip = roughness. BRDF LUT: (NdotV, roughness) -> (scale, bias).
layout(set = 3, binding = 0) uniform samplerCube uPrefilteredSpec;
layout(set = 3, binding = 1) uniform sampler2D  uBrdfLut;
// The key light's shadow map (comparison sampler: each tap returns 1 = lit). Rendered by the
// depth-only shadow pass each frame; the border is opaque white so outside-frustum reads are lit.
layout(set = 3, binding = 2) uniform sampler2DShadow uShadowMap;

layout(location = 0) in vec3 vWorldNormal;
layout(location = 1) in vec2 vUv;
layout(location = 2) in vec3 vWorldPos;
layout(location = 3) in float vAo; // baked ambient occlusion (1 = open; import-time hemisphere bake)
layout(location = 4) in vec4 vTangent; // baked UV tangent + handedness (w = 0 -> none)
layout(location = 5) in vec2 vSelect; // x = skin weight on the SELECTED joint (+ twin): the highlight amount;
                                      // y = skin weight on the HOVERED joint (the hover highlight)

layout(location = 0) out vec4 outColor;
// The HDR pass's second color attachment: the PBR opaque pass's SPECULAR, kept out of the
// screen-space SSS blur (blurred glints smear into a wet-looking film) and added back by the
// blur's V pass. Only the opaque mesh pipeline writes this attachment (others mask it off).
layout(location = 1) out vec4 outSpec;

const float PI = 3.14159265359;

// The shading's helpers, by concern (each file says what it needs of this one). ORDER MATTERS:
// a file may call what stands above it (toon.glsl calls keyShadow), and GLSL has no forward
// use without a prototype.
#include "tangent_frame.glsl" // bumpSlope, cotangentFrame, tangentFrame: the detail maps' frame
#include "ibl.glsl"           // shIrradiance: the environment's diffuse light (the SH in `cam`)
#include "brdf.glsl"          // GGX / Smith / Schlick, the anisotropic lobe
#include "sheen.glsl"         // the Charlie sheen lobe
#include "thin_film.glsl"     // thinFilmFresnel: interference colors
#include "key_shadow.glsl"    // keyShadow: the key light's shadow-map lookup
#include "lights.glsl"        // sceneLightAt, wrappedLambert: the scene's light objects
#include "stylized.glsl"      // matcapStudio
#include "toon_record.glsl"   // the cartoon record's layout (what toonShade writes for the line passes)
#include "toon.glsl"          // toonShade: the cartoon renderer's surface (mode 5)

#ifdef MESH_CUTOUT
// THE STANDARD SAMPLE LOCATIONS (the Vulkan specification's table, which desktop devices use:
// VkPhysicalDeviceLimits::standardSampleLocations), as offsets from the pixel's centre in pixels —
// where each of the pass's samples lies, for the photoreal cut's test of the mask at each. (On a
// device that places its samples elsewhere the test is made a little off its sample: the coverage
// it counts is still the pixel's.)
vec2 cutSampleOffset(int count, int i) {
    if (count == 2) {
        return i == 0 ? vec2(0.25, 0.25) : vec2(-0.25, -0.25);
    }
    if (count == 4) {
        const vec2 at4[4] = vec2[](vec2(-0.125, -0.375), vec2(0.375, -0.125), vec2(-0.375, 0.125), vec2(0.125, 0.375));
        return at4[i];
    }
    if (count == 8) {
        const vec2 at8[8] = vec2[](vec2(0.0625, -0.1875), vec2(-0.0625, 0.1875), vec2(0.3125, 0.0625),
                                   vec2(-0.1875, -0.3125), vec2(-0.3125, 0.3125), vec2(-0.4375, -0.0625),
                                   vec2(0.1875, 0.4375), vec2(0.4375, -0.4375));
        return at8[i];
    }
    return vec2(0.0);
}

// THE PHOTOREAL CUT (every lit mode but the cartoon's; 2026-12-18): which of the pixel's samples
// this card covers SOLIDLY — with its depth, so a card hides what lies behind it and is hidden by
// what lies in front, whatever order the cards are drawn in. (Blended and sorted mesh by mesh, as
// they were, a hair's scalp cap — one mesh, solid on top — came in front of the cards lying on it
// and was drawn over them, and the hair was a thin veil where a render has hair.)
// HOW MANY: never more than the card's COVERAGE of the pixel allows (@p coverage: the mask over
// the pixel's whole footprint — its mip chain's average, the share of the pixel the strands cover —
// times the opacity): floor(coverage x samples); the FRINGE, the card's second draw, blends what is
// left into the other samples, so the pixel is covered by the share of it the strands really
// cover, as by a path tracer's many samples. WHICH: those where the mask, read over the sample's
// own footprint (the samples half a pixel apart at 4x: a level of detail finer than the pixel's),
// is highest, and a half at least, so a solid sample lies on a strand. (Cut wherever the sample's
// mask was a half, as it was first, the pixel's coverage was the mask THRESHOLDED at a coarse level
// of its mip chain: where strands are sparse they vanished, and where they are dense — a lock
// seen from a little way off — the card came out solid black with stepped edges, where a render
// has a soft lock the skin shows through.) Equal samples — a solid card's — are taken in an order
// turned by a dither fixed on the map's texels, so two layers of a half-transparent card keep
// different samples and do not hide each other.
int photorealCut(int samples, float coverage) {
    vec2  dx = dFdx(vUv);
    vec2  dy = dFdy(vUv);
    // (A sample's own footprint: the pixel's, narrowed to the samples' spacing — the level of
    // detail is the sampler's own from there.)
    float spacing = inversesqrt(float(samples));
    float mask[8];
    for (int i = 0; i < samples; ++i) {
        vec2 o = cutSampleOffset(samples, i);
        mask[i] = textureGrad(uDiffuse, vUv + dx * o.x + dy * o.y, dx * spacing, dy * spacing).a;
    }
    float dither = fract(52.9829189 * fract(dot(floor(vUv * 2048.0), vec2(0.06711056, 0.00583715))));
    int   turn = int(dither * float(samples));
    int   want = int(floor(clamp(coverage, 0.0, 1.0) * float(samples) + 1.0e-3));
    int   keep = 0;
    for (int n = 0; n < want; ++n) {
        int   best = -1;
        float bestMask = 0.5 - 1.0e-6; // (a half at least)
        for (int j = 0; j < samples; ++j) {
            int i = (j + turn) % samples;
            if ((keep & (1 << i)) == 0 && mask[i] > bestMask) {
                best = i;
                bestMask = mask[i];
            }
        }
        if (best < 0) {
            break;
        }
        keep |= 1 << best;
    }
    return keep;
}
#endif

// The shading proper (main() below wraps it with the selection highlight). Every mode returns
// from here with outColor (and, in the PBR mode, outSpec) written.
void shade() {
    // Only the PBR paths route specular into attachment 1, and the cartoon's opaque pass its
    // RECORD (toon.glsl); every other draw must leave what lies there as it is, since the
    // transparent pipelines BLEND the attachment (blendColorAttachment1, 2026-12-18): alpha 0 under
    // the over blend, nothing added under the add — and 1 under the transmission's MULTIPLY (kind
    // 4), which a 0 would turn into an erasure: the cartoon renderer's record under an eye's clear
    // shell was wiped, and the lines round the eye came out a pixel thinner (found by the suite's
    // exact compare of the cartoon gallery).
    outSpec = abs(mod(pc.meta.y, 8.0) - 4.0) < 0.5 ? vec4(1.0) : vec4(0.0);
    // pc.meta.y packs the DRAW KIND (its low 3 bits — the rest is the selected joint, read by
    // the vertex stage). Kinds beyond the lit passes: the hidden-line DEPTH FILL (3) has every
    // color write masked in its pipeline — nothing to shade, so return before any texture
    // fetch — and the WIREFRAME edges (2) are a flat grey from the UBO's wire level (the wire
    // pipeline rasterizes each triangle as its edges; alpha 0 keeps the SSS mask untouched).
    // (The transmission's kinds 4 and 5 are LIT draws of the transparent pass: see the PBR
    // branch's end, and main() for the other modes.)
    float drawKind = mod(pc.meta.y, 8.0);
    if (drawKind > 2.5 && drawKind < 3.5) {
        outColor = vec4(0.0);
        return;
    }
    if (drawKind > 1.5 && drawKind < 2.5) {
        outColor = vec4(vec3(cam.params4.w), 0.0);
        return;
    }
    int mode = int(cam.params.x + 0.5);

    vec3 n = normalize(vWorldNormal);
    vec4 tangent = vTangent;
    if (!gl_FrontFacing) {
        // Light back faces as if they faced us (no back-face culling; winding is inconsistent).
        // The baked handedness flips WITH the normal: the frame's bitangent is cross(n, t) * w,
        // so negating n alone mirrored the frame and a detail map on a back face perturbed toward
        // the wrong side of its tangent — the flipped-winding "front" faces some imports produce
        // shaded their normal maps inverted.
        n = -n;
        tangent.w = -tangent.w;
    }

    // Detail-map normal perturbation (uniform branch on the per-draw normalMode). material.y packs
    // mode + authored strength (floor = mode, fract×8 = strength): heavily-detailed skins dial
    // e.g. Normal Map 2.5 / Bump 4, and applying their maps at a fixed 1x left the surface so
    // coherent that the broad specular sheen read as wet plastic on smooth body regions.
    int nm = int(floor(surf.material.y));
    float detailStrength = fract(surf.material.y) * 8.0;
    if (nm == 1) {
        vec3 mapN = texture(uDetail, vUv).xyz * 2.0 - 1.0;
        // THE MAP'S CONVENTION: the frame's bitangent runs DOWN the image (the baked tangents'
        // handedness: dP/dv, v down), and an OpenGL-style normal map's green says how the surface
        // leans UP it — so the green is negated (material3.z = -1, the default). A DirectX-style
        // map (the material's Flip Normal: +1) says "down" and is read as it is.
        mapN.y *= surf.material3.z;
        mapN.xy *= detailStrength; // authored strength steepens/flattens the mapped slope
        n = normalize(tangentFrame(n, vWorldPos, vUv, tangent) * mapN);
        // A bump map CARRIED BESIDE the normal map (extra.w = 1 when one is bound, emission.w its
        // strength — the Materials tab's Bump Strength): its grain over the mapped normal.
        if (surf.extra.w > 0.5) {
            vec2 dH = bumpSlope(uBump, vUv, surf.emission.w);
            n = normalize(tangentFrame(n, vWorldPos, vUv, tangent) * vec3(-dH.x, -dH.y, 1.0));
        }
    } else if (nm == 2) {
        // (The packed strength is a magnitude; the SIGN of a bump map alone — a height map read
        // inverted — rides emission.w, the bump strength as set. Times 1 for a positive one.)
        vec2 dH = bumpSlope(uDetail, vUv, detailStrength) * (surf.emission.w < 0.0 ? -1.0 : 1.0); // (the high-passed bump: see bumpSlope, tangent_frame.glsl)
        n = normalize(tangentFrame(n, vWorldPos, vUv, tangent) * vec3(-dH.x, -dH.y, 1.0));
    }

    // Micro-detail (pore) normal: the newer skin shader's tiled grain layer, applied over the base
    // perturbation. material3.w packs it (integer part = UV tiling, fraction = weight; 0 = none —
    // a packing kept from when the material rode the push block, so the arithmetic is unchanged).
    float detailPacked = surf.material3.w;
    if (detailPacked >= 1.0) {
        // Its placement rides material.detail (xy tiling — x the count the packing floors — zw
        // offset): a square layer at no offset samples exactly as the packed count did.
        vec2  detailTiles = surf.detail.xy;
        float detailWeight = fract(detailPacked);
        vec3 dn = texture(uMicroNormal, vUv * detailTiles + surf.detail.zw).xyz * 2.0 - 1.0;
        dn.y = -dn.y; // (an OpenGL-style map, as above: green up the image, the bitangent down it)
        dn.xy *= detailWeight;
        n = normalize(tangentFrame(n, vWorldPos, vUv, tangent) * normalize(dn));
    }

    // Alpha = per-draw opacity × the diffuse texel's alpha. The decode layer bakes any opacity
    // (cutout) mask into the diffuse map's alpha channel (lash/brow cards, legacy eye shells), so
    // one sample covers both; unmasked textures carry alpha 1 and the multiply is a no-op. Only the
    // transparent pass blends, so opaque-pass meshes are unaffected either way.
    vec4  diffuseTexel = texture(uDiffuse, vUv);
    vec3  albedo = surf.baseColor.rgb * diffuseTexel.rgb;
    float alpha  = surf.baseColor.a * diffuseTexel.a;
#ifdef MESH_CUTOUT
    // THE CUTOUT VARIANT (this file compiled with MESH_CUTOUT, as meshcutout.frag.spv): a masked
    // card — hair, lashes, brows, a leaf — drawn as a SOLID surface cut along its mask, through
    // the opaque pipeline's state (ScenePipelines::cardCutout). EVERY lit mode draws such cards
    // this way since 2026-12-18, the photoreal ones by photorealCut (above: each sample tests the
    // mask where it lies). THE CARTOON RENDERER cut them first, by the rule below: a blended card
    // writes no depth and records nothing for the line passes, so its lines would be those of
    // whatever is behind it, and in a line drawing it would not be there at all. WHAT IS CUT IS
    // THE MASK — the texture's own alpha — whatever the material says beside it: hair is often
    // exported half transparent, or as a transmitting surface, to soften it in a photoreal
    // render, and a drawing's hair is solid. (Only a card all but switched off by its opacity —
    // a tear line at a tenth — stays away.) THE CARTOON LEVEL GATHERS THE STRANDS: the mask is
    // read from a coarser level of its mip chain, so hair painted strand by strand becomes locks
    // with a clean edge — a drawing's hair, and far fewer lines inside it — and the level it is
    // cut at falls a little, so a thin thing (a lash, a wisp) thickens rather than goes. The cut
    // is sharpened to a pixel — an edge is crisp however far the texture is enlarged — and
    // antialiased by coverage: how many of the pixel's samples the card covers. (A card whose
    // mask is a gradient and not a shape — an eye's occlusion shadow — is not drawn this way at
    // all: Mesh::isCutoutCard. A variant rather than a branch: a shader that may discard costs
    // every opaque draw its early depth write, and one that writes the sample mask must write it
    // on every path.)
    // A DEPENDENCY TO KNOW OF: the `discard` below comes BEFORE the derivatives the rest of the
    // shader takes (dFdx(n) for the specular anti-aliasing; in toonShade textureQueryLod,
    // dFdx(vUv), fwidth of the tone and of the highlight, and every implicit-LOD fetch). A
    // discarded fragment's neighbours in its 2x2 quad still need its values for theirs; desktop
    // drivers keep a discarded invocation running as a helper, and this variant relies on that —
    // the only shader here that does. If cut edges ever show wrong mip levels or tone borders on
    // some driver, the fix is `demote` (GL_EXT_demote_to_helper_invocation, core in Vulkan 1.3),
    // or no kill at all: write gl_SampleMask[0] = 0 and shade on.
    if (int(cam.params.x + 0.5) == 5) {
        // LASHES AND A BROW (pc.meta.z 3 / 4: Mesh::isLashZone / isBrowZone) are gathered much
        // further: a drawing's lash line is ONE stroke along the lid and a brow one shape — not
        // hairs. A brow is cut lower still, so it thickens; LASHES are cut where they are DENSE:
        // the upper lid's become a thick stroke, and the sparse ones under the eye — which
        // gathered and cut low are a row of blots — go: a drawn lower lid is a line.
        float gather = clamp(cam.toonA.x, 0.0, 1.0);
        float lashes = pc.meta.z > 2.5 && pc.meta.z < 3.5 ? 1.0 : 0.0;
        float brow = pc.meta.z > 3.5 ? 1.0 : 0.0;
        float mask = texture(uDiffuse, vUv, gather * (2.0 + 3.0 * lashes + 2.0 * brow)).a;
        float cutAt = mix(0.5, 0.36 - 0.13 * lashes - 0.12 * brow, gather);
        float sharp = clamp((mask - cutAt) / max(fwidth(mask), 1.0e-4) + 0.5, 0.0, 1.0);
        float cover = sharp * smoothstep(0.15, 0.45, surf.baseColor.a);
        int   samples = max(int(cam.toonE.a + 0.5), 1);
        int   covered = int(cover * float(samples) + 0.5);
        if (covered <= 0) {
            discard;
        }
        gl_SampleMask[0] = (1 << covered) - 1;
        alpha = 1.0;
    } else {
        int samples = clamp(int(cam.toonE.a + 0.5), 1, 8);
        int keep = photorealCut(samples, alpha);
        if (drawKind > 0.5) {
            // THE FRINGE — the card's second draw, in the transparent pass (Scene::recordTransparent;
            // ScenePipelines::cardFringe: blended, no depth write): WHAT THE CUT LEFT of the
            // pixel's coverage. `alpha` is the mask over the whole pixel's footprint by now (the
            // base color texel above), times the opacity; the cut has counted `cut` of it; the
            // rest goes, blended, into the samples the cut left open — a strand thinner than the
            // samples' spacing, which the cut misses or breaks into dots, comes out a faint,
            // whole strand, as the path tracer's many samples give it; a lock whose strands cover
            // two thirds of the pixel is two thirds there. The cut never counts more than `alpha`,
            // so the pixel's coverage comes out at `alpha` — where the cut accounts for all of it,
            // a strand's core, nothing is added. (The samples the
            // cut kept are left out by the mask below and by the depth test: this draw's depth is
            // the cut draw's, and the test is LESS.)
            float cut = float(bitCount(keep)) / float(samples);
            float rest = cut < 1.0 ? clamp((alpha - cut) / (1.0 - cut), 0.0, 1.0) : 0.0;
            if (rest < 1.0 / 255.0) {
                discard;
            }
            gl_SampleMask[0] = ~keep;
            alpha = rest;
        } else {
            if (keep == 0) {
                discard;
            }
            gl_SampleMask[0] = keep;
            alpha = 1.0;
        }
    }
#endif

    vec3  l  = normalize(cam.lightDir.xyz);
    // (The view vector: toward the eye POINT in a perspective view, cameraPos.w = 1 — and the
    // view's own direction in an orthographic one, w = 0: camera_ubo.glsl.)
    vec3  v  = normalize(cam.cameraPos.xyz - vWorldPos * cam.cameraPos.w);
    vec3  hv = normalize(l + v);
    float rawNdl = dot(n, l);
    float ndl = max(rawNdl, 0.0);
    float ndh = max(dot(n, hv), 0.0);
    // (Clamped at 1 too: the dot of two unit vectors can exceed it by a rounding error, and the
    // Fresnel-style powers below — pow(1 - ndv, 3 or 5), the thin film's — are undefined for a
    // negative base: a NaN on a driver that lowers pow to exp2(y log2 x), which the SSS blur and
    // the bloom would then spread into a blotch.)
    float ndv = clamp(dot(n, v), 0.0, 1.0);
    float vdh = clamp(dot(v, hv), 0.0, 1.0);
    // THE PARAMETER MAP, fetched once: R the roughness map, G the metalness map, B an ambient
    // occlusion map, A a transmission weight map — 1 where the material has none.
    vec4  paramTexel = texture(uRoughMap, vUv);
    // Scalar roughness × its per-texel map (white fallback = scalar-only): the source materials
    // author per-region variation — T-zone oil, matte body, glossy lips — in these maps.
    float roughTexel = paramTexel.r;
    // Geometric specular anti-aliasing (Kaplanyan/Tokuyoshi-style): where the SHADED normal turns
    // fast across the screen — the ridges of a strong detail map (stretch marks, pores), silhouette
    // curvature — a pixel really covers a whole fan of normals, and evaluating a narrow lobe at
    // just one of them draws hot white streaks (the classic normal-map specular aliasing; one test
    // character's 2.5x-strength stretch-mark ridges lit them up under the environment). Widen the
    // lobes by the normal's screen-space variance so ridge highlights broaden into a sheen instead.
    vec3  dndx = dFdx(n);
    vec3  dndy = dFdy(n);
    // Screen-space variance fades as the camera closes in (the pixel footprint shrinks), so add a
    // ZOOM-INDEPENDENT term: how far the detail map bent this pixel's normal off the geometric
    // one. A strongly-authored ridge (stretch marks at 2.5x) is a steep micro-slope whose real
    // reflection is spread by the ridge's own curvature — evaluating a narrow lobe on it draws a
    // hot white streak at any viewing distance.
    vec3  geomN = normalize(vWorldNormal) * (gl_FrontFacing ? 1.0 : -1.0);
    float slopeDev = 1.0 - clamp(dot(n, geomN), 0.0, 1.0);
    float normalVariance =
        clamp(0.5 * (dot(dndx, dndx) + dot(dndy, dndy)) + 0.8 * slopeDev, 0.0, 0.35);
    float rough = clamp(surf.material.x * roughTexel + normalVariance, 0.04, 1.0);
    // The detail layer's roughness multiplier (extra2.x, 1 = none) by the layer's weight: the
    // pores read a little rougher than the skin between them. A uniform branch — at 1 every
    // lobe is as it was.
    float detailRoughMul = 1.0;
    if (detailPacked >= 1.0 && surf.extra2.x != 1.0) {
        detailRoughMul = mix(1.0, max(surf.extra2.x, 0.0), fract(detailPacked));
        rough = clamp(rough * detailRoughMul, 0.04, 1.0);
    }

    // --- Data / unlit modes (return early; no lighting) ---
    if (mode == 9) {              // Normals: world-space normal as RGB
        outColor = vec4(n * 0.5 + 0.5, 1.0);
        return;
    }
    if (mode == 10) {             // Albedo: flat base color × diffuse map, unlit
        outColor = vec4(albedo, alpha);
        return;
    }
    if (mode == 11) {             // UV Checker: 16×16 checker, faintly tinted by uv for orientation
        vec2 g = floor(vUv * 16.0);
        float chk = mod(g.x + g.y, 2.0);
        vec3 c = mix(vec3(0.09, 0.09, 0.11), vec3(0.85, 0.85, 0.85), chk);
        c = mix(c, vec3(fract(vUv), 0.35), 0.12);
        outColor = vec4(c, 1.0);
        return;
    }
    if (mode == 12) {             // Ambient Occlusion: the import-time per-vertex bake, as grey
        outColor = vec4(vec3(clamp(vAo, 0.0, 1.0)), alpha);
        return;
    }
    if (mode == 13) {             // Silhouette: one flat light fill — pose readability, nothing else
        outColor = vec4(vec3(0.8), alpha);
        return;
    }
    if (mode == 15) {             // Roughness Map: the material's roughness as authored (scalar × map),
                                  // WITHOUT the specular-AA widening the lit modes add — the data itself
        outColor = vec4(vec3(clamp(surf.material.x * roughTexel, 0.0, 1.0)), alpha);
        return;
    }

    // --- Matcap (view-space normal): the procedural studio sphere. Its HDR range is tonemapped
    // inline — unlike the PBR family it writes a display-ready value (the composite passes it through).
    if (mode == 2) {
        vec3 vn = normalize(mat3(cam.view) * n);
        outColor = vec4(tonemapACES(matcapStudio(vn)), alpha);
        return;
    }

    // --- Flat Shaded: geometric (per-triangle) normal from position derivatives → faceted look ---
    if (mode == 8) {
        vec3 gN = normalize(cross(dFdx(vWorldPos), dFdy(vWorldPos)));
        if (dot(gN, v) < 0.0) gN = -gN;
        float fndl = max(dot(gN, l), 0.0);
        outColor = vec4(albedo * (cam.ambient.rgb + cam.lightColor.rgb * fndl), alpha);
        return;
    }

    // --- CARTOON (mode 5): the cartoon renderer's surface — see toonShade(), toon.glsl ---
    if (mode == 5) {
        toonShade(n, geomN, l, v, hv, alpha, drawKind, clamp(surf.material.x * roughTexel, 0.04, 1.0),
                  clamp(surf.material.z * paramTexel.g, 0.0, 1.0));
        return;
    }

    // --- Clay: matte neutral material, wrapped lambert — pure form study, ignores textures ---
    if (mode == 6) {
        const vec3 clay = vec3(0.72, 0.70, 0.67);
        float wrapd = max((rawNdl + 0.3) / 1.3, 0.0);
        outColor = vec4(clay * (cam.ambient.rgb + cam.lightColor.rgb * wrapd), alpha);
        return;
    }

    // --- Lighting Only: shading on a neutral white surface (checks the lighting, hides the texture) ---
    if (mode == 7) {
        float wrapd = max((rawNdl + 0.2) / 1.2, 0.0);
        float spec = pow(ndh, 48.0) * ndl;
        vec3 c = vec3(0.85) * (cam.ambient.rgb + cam.lightColor.rgb * wrapd) + cam.lightColor.rgb * spec * 0.3;
        outColor = vec4(c, alpha);
        return;
    }

    // --- PBR: Cook-Torrance GGX with image-based lighting (the default photoreal mode) ---
    // The environment does the heavy lifting: SH-reconstructed diffuse irradiance gives the soft,
    // directional, color-bleeding ambient a flat term never could, and one analytic key light adds
    // crisp form + a highlight on top. No fill/rim lights — the environment supplies wrap + rim.
    // Mode 14 (the Specular Only view) runs this same path and outputs only the
    // material specular it accumulates (see the end of the branch).
    if (mode == 1 || mode == 14) {
        // Live dials from the Environment panel (via the UBO).
        float exposure    = cam.params.y;
        float specScale   = cam.params.z;
        float ambientFill = cam.params.w;
        float diffuseInt  = cam.params2.x;
        float keyInt      = cam.params2.y;
        float envRot      = cam.params2.z;   // environment Y-rotation (radians)
        float sssAmount   = cam.params3.x;   // 0 = opaque Lambert, 1 = strongly translucent skin
        float rimInt      = cam.params3.y;   // photographic back-rim intensity (0 = off)

        // The metalness: the scalar × the parameter map's GREEN channel — the metalness map where
        // the material has one (glTF's metallic-roughness texture's blue, an FBX / USD / MTL map,
        // read into this channel by the decode layer), 1 where it has none.
        float metallic = clamp(surf.material.z * paramTexel.g, 0.0, 1.0);
        // Dielectric F0 = 4% × the material's specular weight — the import layer derives the weight
        // from the source material's active specular lobe (its reflectivity: skin authors ~0.3,
        // i.e. ~2% F0 — the real thing) × the per-texel spec-mask map (white fallback = scalar
        // only; when the real mask decoded, material.w carries the UNdiscounted fold and the mask
        // texels do the regional scaling). Clamped to 1 = the dielectric ceiling either way, then
        // ramping to metal = albedo tint.
        float specWeight = min(surf.material.w * texture(uSpecMask, vUv).r, 1.0);
        // The dielectric's own reflectance is its INDEX OF REFRACTION's, ((ior-1)/(ior+1))²: 4% at
        // the standard 1.5 (the literal, so every material at the default is bit-identical to
        // before), 2% at water's 1.33, 17% at a diamond's 2.4 — × the weight, tinted by the
        // material's specular color (white for nearly every real material).
        float ior = surf.transmission.w;
        float f0Dielectric = ior == 1.5 ? 0.04 : pow((ior - 1.0) / (ior + 1.0), 2.0);
        vec3  f0 = mix(vec3(f0Dielectric) * specWeight * surf.specularColor.rgb, albedo, metallic);
        vec3  diffuseAlbedo = albedo * (1.0 - metallic); // metals have no diffuse
        float a = rough * rough;

        // Fresnel energy split shared by the key + environment diffuse (kS + kD = 1).
        vec3  kS = fresnelSchlick(ndv, f0);
        vec3  kD = (1.0 - kS) * (1.0 - metallic);

        // THIN FILM (extra.y weight, sheenColor.w thickness in nm, coatColor.w the film's index):
        // the film's interference colors replace the base's plain Fresnel by the film's weight
        // — at the key light's half vector below, and at the view for the environment here.
        // (The LAYER map: the coat weight (R), the coat roughness (G), the sheen weight (B) and the
        // thin-film thickness (A) per texel — 1 where the material has no such map.)
        vec4  layerTexel = texture(uLayerMap, vUv);
        float filmW = clamp(surf.extra.y, 0.0, 1.0);
        float filmThickness = surf.sheenColor.w * layerTexel.a;
        vec3  f0Env = f0;
        if (filmW > 0.0) {
            f0Env = mix(f0, thinFilmFresnel(surf.coatColor.w, ndv, filmThickness, f0), filmW);
        }

        // ANISOTROPY (specularColor.w its strength, sheen.z the grain's direction about the
        // normal; the coat's own in extra2.y / .z): the tangent frame, turned to the grain, built
        // once for whichever lobe asks.
        float aniso = clamp(surf.specularColor.w, 0.0, 1.0);
        float anisoCoat = clamp(surf.extra2.y, 0.0, 1.0);
        bool  anisotropic = aniso > 0.001;
        bool  anisotropicCoat = anisoCoat > 0.001;
        vec3  T = vec3(0.0);
        vec3  B = vec3(0.0);
        vec3  Tc = vec3(0.0);
        vec3  Bc = vec3(0.0);
        if (anisotropic || anisotropicCoat) {
            mat3 frame = tangentFrame(n, vWorldPos, vUv, tangent);
            if (anisotropic) {
                float cr = cos(surf.sheen.z);
                float sr = sin(surf.sheen.z);
                T = frame[0] * cr + frame[1] * sr;
                B = frame[1] * cr - frame[0] * sr;
            }
            if (anisotropicCoat) {
                float cr = cos(surf.extra2.z);
                float sr = sin(surf.extra2.z);
                Tc = frame[0] * cr + frame[1] * sr;
                Bc = frame[1] * cr - frame[0] * sr;
            }
        }

        vec3 color = vec3(0.0);   // DIFFUSE light — diffuses through skin (the SSS blur's input)
        vec3 specSum = vec3(0.0); // SPECULAR — surface reflection, must stay crisp (own attachment)

        // Key light — kept modest (the environment already lights the form; a strong key double-lights
        // the facing side and blows the skin out). Its diffuse is a per-channel *wrapped* Lambert, the
        // classic cheap skin-translucency model: red wraps farthest past the terminator, then green,
        // then blue — producing the warm terminator band of real skin that decays to NEUTRAL darkness
        // deep in shadow (the previous additive band saturated across the whole far side, which is what
        // tinted the figure's back red). The (1+w)² denominator keeps each channel energy-conserving,
        // which also slightly relaxes the lit side instead of stacking onto it. Subsurface = 0 reduces
        // to plain Lambert.
        // Shadow the key light (diffuse + specular + top coat alike): self-shadowing under the
        // chin/nose, arm-on-torso, etc. The environment terms stay unshadowed (that's AO's job).
        // The panel's shadow-intensity dial blends the occlusion toward lit (0 = shadowing off).
        float ndlGeom = clamp(dot(geomN, l), 0.0, 1.0);
        float shadow = 1.0;
        if (cam.params4.z > 0.0) { // dial at 0 = shadowing off: skip the 9-tap PCF entirely
            shadow = mix(1.0, keyShadow(vWorldPos, geomN, ndlGeom), cam.params4.z);
        }

        // Dual-lobe specular: skin authors a broad + a tighter GGX lobe blended by a ratio; a
        // ratio of 1 marks a single-lobe material (OBJ, glossy-lobe surfaces) which uses the
        // ratio-blended `rough` exactly as before. Both lobes share the roughness map.
        float lobeRatio = clamp(surf.material2.z, 0.0, 1.0);
        // Both lobes get the same specular-AA variance widening as the single-lobe path — the
        // TIGHT lobe is exactly where ridge aliasing shows.
        float rough1 = clamp(surf.material2.x * roughTexel + normalVariance, 0.04, 1.0);
        float rough2 = clamp(surf.material2.y * roughTexel + normalVariance, 0.04, 1.0);
        if (detailRoughMul != 1.0) {
            rough1 = clamp(rough1 * detailRoughMul, 0.04, 1.0);
            rough2 = clamp(rough2 * detailRoughMul, 0.04, 1.0);
        }
        bool  dualLobe = lobeRatio < 0.999;

        // Per-region translucency: authored weight × the map (a flesh-red color map carries the
        // transmitted tint; a grayscale weight map reads through its luminance; white fallback =
        // uniform). Scales the skin wrap AND the backlit transmission — cloth/props authored at
        // 0 stop wrapping like skin.
        vec3  transTexel = texture(uTransMap, vUv).rgb;
        float transAmount = clamp(surf.material2.w, 0.0, 1.0) *
                            clamp(dot(transTexel, vec3(0.299, 0.587, 0.114)), 0.0, 1.0);
        // 2×: the neutral default (weight 0.5 × white map) reproduces the plain dial behaviour.
        float sssLocal = clamp(sssAmount * 2.0 * transAmount, 0.0, 1.0);

        {
            vec3 wrapped = wrappedLambert(rawNdl, sssLocal);
            vec3 keyDiffuse = kD * diffuseAlbedo * (1.0 / PI) * wrapped * cam.lightColor.rgb * keyInt * shadow;
            // DIFFUSE ROUGHNESS (extra.x): Oren-Nayar's retro-reflection over Lambert — cloth,
            // chalk, the moon brighten toward the light's side and flatten (Fujii's form; 0 is
            // Lambert exactly). On the key light; the environment's irradiance is its own.
            float sigma = clamp(surf.extra.x, 0.0, 1.0);
            if (sigma > 0.0) {
                float s = dot(l, v) - rawNdl * ndv;
                float t = s <= 0.0 ? 1.0 : max(ndl, ndv);
                keyDiffuse *= (1.0 + sigma * s / max(t, 1e-4)) / (1.0 + (0.5 - 2.0 / (3.0 * PI)) * sigma);
            }
            color += keyDiffuse;
            if (rawNdl > 0.0 && shadow > 0.0) {
                // GGX at full strength (materials tame themselves via real roughness + F0); the
                // dual-lobe path blends the two lobes' distributions.
                float D;
                float G;
                if (dualLobe) {
                    float a1 = rough1 * rough1;
                    float a2 = rough2 * rough2;
                    D = mix(distGGX(ndh, a2), distGGX(ndh, a1), lobeRatio);
                    G = mix(geomSmith(ndv, rawNdl, a2), geomSmith(ndv, rawNdl, a1), lobeRatio);
                } else {
                    D = distGGX(ndh, a);
                    G = geomSmith(ndv, rawNdl, a);
                }
                vec3  F = fresnelSchlick(vdh, f0);
                if (filmW > 0.0) {
                    F = mix(F, thinFilmFresnel(surf.coatColor.w, vdh, filmThickness, f0), filmW);
                }
                vec3  keySpec;
                if (anisotropic) {
                    float tdh = dot(T, hv);
                    float bdh = dot(B, hv);
                    float tdv = dot(T, v);
                    float bdv = dot(B, v);
                    float tdl = dot(T, l);
                    float bdl = dot(B, l);
                    float DV;
                    if (dualLobe) {
                        DV = mix(ggxAnisoDV(rough2 * rough2, aniso, ndh, ndv, rawNdl, tdh, bdh, tdv, bdv, tdl, bdl),
                                 ggxAnisoDV(rough1 * rough1, aniso, ndh, ndv, rawNdl, tdh, bdh, tdv, bdv, tdl, bdl),
                                 lobeRatio);
                    } else {
                        DV = ggxAnisoDV(a, aniso, ndh, ndv, rawNdl, tdh, bdh, tdv, bdv, tdl, bdl);
                    }
                    keySpec = DV * F;
                } else {
                    keySpec = (D * G) * F / max(4.0 * ndv * rawNdl, 1e-4);
                }
                specSum += keySpec * cam.lightColor.rgb * keyInt * rawNdl * shadow;
            }
            // Backlit transmission: key light entering from BEHIND glows through thin translucent
            // regions (ears, nostrils, finger webbing). The through-vector is the light bent by
            // the surface; blood makes transmitted light red, so the tint is the translucency
            // map's color × a warm absorption profile over the albedo. Deliberately NOT gated by
            // the shadow map — this is exactly the light that passes through the occluder.
            if (transAmount > 0.0) {
                vec3  through = normalize(-l + n * 0.35);
                float transDot = pow(clamp(dot(v, -through), 0.0, 1.0), 4.0);
                vec3  transTint = transTexel * albedo * vec3(1.0, 0.42, 0.25);
                color += transTint * transDot * transAmount * sssAmount * 1.2 *
                         cam.lightColor.rgb * keyInt;
            }
        }

        // THE SCENE'S LIGHT OBJECTS (cam.lights: point, spot, area and sun lights the user placed —
        // scenelight.h). Each lights the surface by the irradiance it puts there: its intensity
        // (the irradiance a metre away, on its axis) over the distance squared, inside a spot's
        // cone, by the cosine off an area light's face; a sun's as it is. The same wrapped
        // diffuse the key light has and the base specular lobes — and NO SHADOW: the viewport
        // shadows the key light alone (a render, and the Rendered mode, trace every light's).
        // (Where each light stands to this point, and how strongly it reaches it: sceneLightAt,
        // lights.glsl — the cartoon surface's lights ask the same function.)
        int lightCount = int(cam.lightInfo.x);
        for (int li = 0; li < lightCount; ++li) {
            vec3  ll;
            float falloff = sceneLightAt(li, vWorldPos, ll);
            if (falloff <= 0.0) {
                continue;
            }
            vec3  lightIrradiance = cam.lights[li].color.rgb * falloff;
            float lNdl = dot(n, ll);
            vec3  lWrapped = wrappedLambert(lNdl, sssLocal);
            color += kD * diffuseAlbedo * (1.0 / PI) * lWrapped * lightIrradiance;
            if (lNdl > 0.0) {
                vec3  lh = normalize(ll + v);
                float lNdh = max(dot(n, lh), 0.0);
                float lVdh = max(dot(v, lh), 0.0);
                float lD;
                float lG;
                if (dualLobe) {
                    float a1 = rough1 * rough1;
                    float a2 = rough2 * rough2;
                    lD = mix(distGGX(lNdh, a2), distGGX(lNdh, a1), lobeRatio);
                    lG = mix(geomSmith(ndv, lNdl, a2), geomSmith(ndv, lNdl, a1), lobeRatio);
                } else {
                    lD = distGGX(lNdh, a);
                    lG = geomSmith(ndv, lNdl, a);
                }
                // (A camera headlamp's highlights by its specular share: params.y is the share left out.)
                specSum += (lD * lG) * fresnelSchlick(lVdh, f0) / max(4.0 * ndv * lNdl, 1e-4) * lightIrradiance * lNdl *
                           (1.0 - cam.lights[li].params.y);
            }
        }

        // Baked ambient occlusion gates the ENVIRONMENT terms only (the key light has real shadow
        // mapping): cavities — eye sockets, nostrils, under the chin, between fingers — stop
        // receiving full sky light. Specular occlusion uses the tighter ao² curve (reflections die
        // in cavities faster than diffuse skylight does).
        float ao = clamp(vAo, 0.0, 1.0);
        // An AMBIENT OCCLUSION MAP (the parameter map's blue) by its weight (extra.z) over the
        // baked per-vertex term: a prop's authored occlusion where the vertex bake is coarse.
        if (surf.extra.z > 0.0) {
            ao *= mix(1.0, paramTexel.b, surf.extra.z);
        }
        float specAo = ao * ao;
#ifdef MESH_CUTOUT
        // A MASKED CARD (hair, lashes, a leaf) takes the environment's reflection as the plain split
        // sum (2026-12-18): specAo = ao here, and below no grazing damping, no fade with roughness
        // and no coat fade. Those measures were tuned on SKIN, against the wet look a broad lobe
        // gave it; on cards of hair they took most of the reflection away, and a head of frizzy
        // hair read 15 % (key-lit side) to 34 % (back) darker than a Cycles render of it, its curls
        // with no sheen. With the plain split sum the same hair's radiance came within 0-7 % of the
        // render's, and 10-14 % under it once the card shadow rule of key_shadow.glsl shades its
        // inner layers too (measured on whole-coverage hair pixels: CLAUDE.md, THE HAIR IN THE
        // VIEWPORT).
        specAo = ao;
#endif

        // Environment diffuse: per-normal irradiance from the SH bake (sampled through the environment
        // rotation), Fresnel-split so grazing angles hand energy to the specular.
        vec3 irradiance = shIrradiance(rotateY(n, envRot));
        color += kD * diffuseAlbedo * irradiance * (1.0 / PI) * diffuseInt * ao;

        // Ambient fill: a small flat lift on the diffuse albedo so the shadow side of a directional
        // HDRI (the figure's back/far side) doesn't crush to near-black — reduces front-to-back contrast.
        color += diffuseAlbedo * ambientFill * ao;

        // Environment specular (split-sum): prefiltered environment radiance sampled along the (rotated)
        // reflection at a mip chosen by roughness, scaled by the environment-BRDF LUT and the panel's
        // Specular dial. The grazing (F90) bias term also scales with the material's specular weight,
        // so a matte-authored surface stays matte at glancing angles instead of picking up a wet sheen.
        vec3 R = reflect(-v, n);
        vec3 Rb = anisotropic ? anisoReflect(v, n, B, aniso) : R; // the base lobes' (R keeps the horizon)
        float maxMip = float(textureQueryLevels(uPrefilteredSpec) - 1);
        // Dominant-direction correction (Frostbite): a rough lobe is wide, but the split-sum
        // prefilter is sampled along a single direction — strictly along R, a bumpy normal aiming
        // R at a bright ceiling softbox draws a hot white streak even at near-max roughness (the
        // "wet streak marks" on strongly normal-mapped skin). Bend the sample direction toward the
        // normal as the lobe widens (α = rough²), so a broad lobe averages the hemisphere around
        // the SURFACE rather than mirroring whatever R hits.
        vec3 prefiltered;
        vec2 brdf;
        if (dualLobe) {
            // Two prefiltered samples + two LUT fetches, blended by the lobe ratio — the broad
            // lobe's soft sheen and the tight lobe's sharper reflection coexist like real skin.
            vec3 dir1 = rotateY(normalize(mix(Rb, n, rough1 * rough1)), envRot);
            vec3 dir2 = rotateY(normalize(mix(Rb, n, rough2 * rough2)), envRot);
            prefiltered = mix(textureLod(uPrefilteredSpec, dir2, rough2 * maxMip).rgb,
                              textureLod(uPrefilteredSpec, dir1, rough1 * maxMip).rgb, lobeRatio);
            brdf = mix(texture(uBrdfLut, vec2(ndv, rough2)).rg,
                       texture(uBrdfLut, vec2(ndv, rough1)).rg, lobeRatio);
        } else {
            vec3 envDir = rotateY(normalize(mix(Rb, n, a)), envRot);
            prefiltered = textureLod(uPrefilteredSpec, envDir, rough * maxMip).rgb;
            brdf = texture(uBrdfLut, vec2(ndv, rough)).rg;
        }
        // Horizon fade: a detail-map-perturbed normal can point the reflection vector below the
        // real surface horizon — environment light from *under* the skin, which reads as an oily
        // film sitting on every bump. Fade the environment specular as R sinks under the vertex
        // (geometric) normal's hemisphere.
        vec3 vertexN = geomN; // the geometric normal computed for the specular-AA slope term
        float horizon = clamp(1.0 + dot(R, vertexN), 0.0, 1.0);
        horizon *= horizon;
        // Grazing (F90) bias: the split-sum's white B-term models the coherent grazing sheen of a
        // SMOOTH dielectric interface. A micro-rough surface (broad-lobe skin) loses that
        // coherence to micro self-shadowing and multiple scattering — left undamped, the white
        // term over a bright studio environment lays a milky "wet" veil across the environment-lit
        // side of the figure (worst exactly on the roughness map's roughest blotches, and most
        // visible from behind where no key light competes). Damp it by (1 − roughness): the
        // smooth cornea keeps its grazing glint, rough skin dries out. specWeight already carries
        // the per-texel spec mask (≤ 1 by construction).
        float grazing = brdf.y * specWeight * (1.0 - rough);
#ifdef MESH_CUTOUT
        grazing = brdf.y * specWeight; // a card's: undamped (see specAo above)
#endif
        // A rough lobe's gathered environment light is the same light the diffuse term already
        // integrates — the split-sum overshoots it, and what remains reads as a milky veil pinned
        // to the roughness map's brightest (roughest) blotches, worst on the environment-lit back
        // where no key light competes. Fade the environment specular out DECISIVELY as roughness
        // rises: gone by rough ≈ 0.95, at half strength ≈ 0.7 — broad-rough skin keeps only a
        // whisper of sheen, while the smooth cornea/lips (rough ≲ 0.45) are untouched.
        float envSpecFade = 1.0 - smoothstep(0.45, 0.95, rough);
#ifdef MESH_CUTOUT
        envSpecFade = 1.0; // a card's: no fade with roughness (see specAo above)
#endif
        specSum +=
            prefiltered * (f0Env * brdf.x + grazing) * specScale * horizon * specAo * envSpecFade;

        // Top Coat: the thin clear/oily layer skins author over the base lobes (weight ~0.35-0.45,
        // roughness ~0.6-0.7) — a second dielectric specular layer at the standard 4% F0, on both
        // the key light and the environment. The subtle extra sheen that reads as living skin
        // rather than dry clay. (Base-layer attenuation under the coat is skipped — at these
        // weights it's below visibility.)
        // (Gated on the material's SCALAR, a per-draw value, not on the weight with its map's texel
        // in it: the body fetches textures at an implicit level of detail, which is undefined
        // under a per-texel condition. Where the map's texel is 0 the body adds exactly nothing —
        // every term carries tcWeight, and the tint is mix(1, color, 0).)
        float tcWeight = clamp(surf.material3.x * layerTexel.r, 0.0, 1.0);
        if (surf.material3.x > 0.0) {
            float tcRough = clamp(surf.material3.y * layerTexel.g, 0.04, 1.0);
            // The coat's reflectance from ITS index (sheen.w): 4% at the standard 1.5 (the literal,
            // so every skin's coat is bit-identical), 5.3% at a 1.6 lacquer, 2% at water's 1.33.
            float coatIor = surf.sheen.w;
            vec3  f0c = vec3(coatIor == 1.5 ? 0.04 : pow((coatIor - 1.0) / (coatIor + 1.0), 2.0));
            // COAT COLOR (coatColor.rgb): what passes through the coat to the surface takes its
            // tint — the base, diffuse and specular, under a colored lacquer (candy-apple red
            // over metal flakes). White leaves it as it was.
            if (any(lessThan(surf.coatColor.rgb, vec3(0.999)))) {
                vec3 coatTint = mix(vec3(1.0), clamp(surf.coatColor.rgb, 0.0, 1.0), tcWeight);
                color *= coatTint;
                specSum *= coatTint;
            }
            if (rawNdl > 0.0 && shadow > 0.0) {
                float aC = tcRough * tcRough;
                vec3  Fc = fresnelSchlick(vdh, f0c);
                if (anisotropicCoat) {
                    float DVc = ggxAnisoDV(aC, anisoCoat, ndh, ndv, rawNdl, dot(Tc, hv), dot(Bc, hv), dot(Tc, v),
                                           dot(Bc, v), dot(Tc, l), dot(Bc, l));
                    specSum += DVc * Fc * cam.lightColor.rgb * keyInt * rawNdl * shadow * tcWeight;
                } else {
                    float Dc = distGGX(ndh, aC);
                    float Gc = geomSmith(ndv, rawNdl, aC);
                    specSum += (Dc * Gc) * Fc / max(4.0 * ndv * rawNdl, 1e-4) * cam.lightColor.rgb *
                               keyInt * rawNdl * shadow * tcWeight;
                }
            }
            vec3 Rc = anisotropicCoat ? anisoReflect(v, n, Bc, anisoCoat) : R;
            vec3 envDirC = rotateY(normalize(mix(Rc, n, tcRough * tcRough)), envRot);
            vec3 preC = textureLod(uPrefilteredSpec, envDirC, tcRough * maxMip).rgb;
            vec2 brdfC = texture(uBrdfLut, vec2(ndv, tcRough)).rg;
            // Same anti-veil treatment as the base lobes: damp the white grazing bias by the
            // coat's roughness and fade the term as it saturates (an undamped 0.65-rough coat's
            // grazing energy alone re-glazed figures whose coat IS their main specular).
            float grazingC = brdfC.y * (1.0 - tcRough);
            float coatFade = 1.0 - 0.75 * smoothstep(0.6, 1.0, tcRough);
#ifdef MESH_CUTOUT
            grazingC = brdfC.y; // a card's coat: undamped and unfaded (see specAo above)
            coatFade = 1.0;
#endif
            specSum += preC * (f0c * brdfC.x + grazingC) * specScale * horizon * specAo *
                       coatFade * tcWeight;
        }

        // SHEEN (sheen.x weight, sheen.y roughness, sheenColor.rgb): the back-scatter of fibres at
        // grazing angles — velvet, felt, peach fuzz. The Charlie lobe on the key light; for the
        // environment its directional albedo (the LUT's blue channel, baked beside the GGX
        // terms) over the environment's IRRADIANCE — the lobe is broad enough that the SH
        // irradiance stands for it, where the GGX-prefiltered cube's 128 importance samples
        // showed as rings of dots under a strong sheen at mid roughness. The fuzz is the
        // outermost layer: everything beneath it loses what the fuzz reflects.
        // (Gated on the material's scalar, like the coat: the sheen color map is fetched at an
        // implicit level of detail. At a texel of 0 the color is 0, the scale 1 and every term 0.)
        float shW = clamp(surf.sheen.x * layerTexel.b, 0.0, 1.0);
        if (surf.sheen.x > 0.0) {
            float shRough = clamp(surf.sheen.y, 0.07, 1.0);
            float shA = shRough * shRough;
            vec3  shColor = clamp(surf.sheenColor.rgb * texture(uSheenColor, vUv).rgb, 0.0, 1.0) * shW;
            float shE = texture(uBrdfLut, vec2(ndv, shRough)).b;
            float shScale = 1.0 - max(max(shColor.r, shColor.g), shColor.b) * shE;
            color *= shScale;
            specSum *= shScale;
            if (rawNdl > 0.0 && shadow > 0.0) {
                specSum += shColor * distCharlie(ndh, shA) * visNeubelt(ndv, rawNdl) * cam.lightColor.rgb *
                           keyInt * rawNdl * shadow;
            }
            specSum += irradiance * (1.0 / PI) * shColor * shE * specScale * ao;
        }

        // HAIR GLINTS ARE BOUNDED (subsurface.w: the mesh is hair — material.glsl). A hairstyle's
        // loose fibres are real geometry a tenth of a millimetre wide, and its cards are strips
        // seen edge-on everywhere inside the hair: at a grazing view the microfacet lobe's value
        // on such a strip runs to twenty times the light's (its 1 / n.v), over an area no wider
        // than a fraction of a pixel. A path tracer averages that over its samples into a faint
        // sheen; a rasterizer shades the one sample that lands on the strip, and the pixel came
        // out white — single sparkling pixels all over the hair, each spread by the bloom into a
        // square flare. What hair reflects is held to kHairGlintMost of radiance.
        bool hairSurface = surf.subsurface.w > 0.5;
        if (hairSurface) {
            specSum = min(specSum, vec3(kHairGlintMost));
        }

        // The Specular Only view: everything the MATERIAL reflects — the key light's
        // GGX lobes, the environment's split-sum specular, the top coat — and nothing else (no
        // diffuse, and no rim, which is a light rather than a material property). Highlight
        // breadth shows the roughness map, highlight strength the specular weight and its mask,
        // exactly as the PBR mode will render them. Linear HDR like PBR, so the composite's
        // ACES + bloom apply; alpha 0 = not skin for the SSS blur.
        if (mode == 14) {
            if (drawKind > 3.5) { // a transmissive zone: its reflection added over an untouched frame
                outColor = drawKind > 4.5 ? vec4(specSum * exposure, 0.0) : vec4(1.0);
                outSpec = drawKind > 4.5 ? vec4(0.0) : vec4(1.0); // (the multiply leaves the specular as it is)
                gTransmitShaded = true;
                return;
            }
            outColor = vec4(specSum * exposure, 0.0);
            return;
        }

        // Photographic back-rim: a cool edge where the surface grazes the view while facing the fixed
        // back light — the portrait rim that lifts the dark side off the background (what a studio
        // photographer adds precisely because the unlit side of a subject otherwise goes flat/dark).
        float rimEdge = pow(1.0 - ndv, 3.0) * max(dot(n, normalize(cam.rimDir.xyz)), 0.0);
#ifdef MESH_CUTOUT
        // ... but NOT ON A MASKED CARD (2026-12-18): the rim is an edge where a surface grazes
        // the view, and a hair card is a flat strip seen edge-on everywhere inside the hair, not
        // at its silhouette — every strip lit up as a grey-blue streak, and the hair read as
        // stringy and see-through where a render (which has no rim) has a dark, soft mass.
        rimEdge = 0.0;
#endif
        // ... NOR ON ANY HAIR (2026-12-23): a hairstyle's loose fibres are no cards — thin
        // geometry, drawn blended — and the rim lit each one as a grey-white sliver beside the
        // neck, where a render has a faint dark strand.
        if (hairSurface) {
            rimEdge = 0.0;
        }
        specSum += cam.rimColor.rgb * rimEdge * rimInt * ao; // no rim glow inside cavities

        // TRANSMISSION (transmission.x weight, .w the index, .z thin-walled, transmissionColor the
        // tint): a transmissive zone is drawn twice in the transparent pass — first MULTIPLYING the
        // frame behind it by what it lets through (kind 4), then ADDING its own reflection and
        // what is left of its diffuse (kind 5) — so the scene shows through tinted glass with the
        // environment's reflection on it. What passes is the transmission's share of the light
        // the surface does not reflect (1 − Fresnel), tinted by the transmission color; through
        // a SOLID the path lengthens as the view grazes it (Snell), so the tint deepens toward the
        // edges, while a thin-walled sheet is its color throughout. The view is not bent and a
        // rough glass does not blur what is behind it (that needs the opaque frame as a texture).
        float Tw = 0.0;
        vec3  transmittance = vec3(1.0);
        if (drawKind > 3.5) {
            Tw = clamp(surf.transmission.x * paramTexel.a, 0.0, 1.0) * (1.0 - metallic);
            vec3 tint = clamp(surf.transmissionColor.rgb, 0.0, 1.0);
            if (surf.transmission.z < 0.5) {
                float eta = 1.0 / max(surf.transmission.w, 1.0);
                float cosT = sqrt(max(1.0 - eta * eta * (1.0 - ndv * ndv), 0.0));
                tint = pow(max(tint, vec3(1e-4)), vec3(1.0 / max(cosT, 0.25)));
            }
            transmittance = vec3(1.0 - alpha) + alpha * Tw * (vec3(1.0) - kS) * tint;
            color *= 1.0 - Tw; // the diffuse the transmission replaces
            gTransmitShaded = true;
        }
        color *= exposure;
        specSum *= exposure;
        // EMISSION: the surface as a light — the material's color × luminance (emission.rgb, 0 = none)
        // × its map — added as radiance, which the composite's bloom then spreads for a lamp or a
        // screen. (A uniform branch: an unlit material's shading is untouched, sample and all.)
        if (surf.emission.x + surf.emission.y + surf.emission.z > 0.0) {
            color += surf.emission.rgb * texture(uEmission, vUv).rgb * exposure;
        }
        // LINEAR HDR out — the scene renders offscreen now and the composite pass applies ACES
        // (post-bloom, so bloom thresholds see real radiance). ALPHA SEMANTICS: in the opaque pass
        // alpha carries the per-pixel translucency as the SSS MASK (the screen-space subsurface
        // blur's kernel scale — skin ~0.9, cloth/props 0, eyes ~0, backdrop 0); the transparent
        // pass keeps real blend opacity (its pipeline doesn't write alpha, but the blend factors
        // read it). SPECULAR routing: the opaque pass writes it to attachment 1 so the SSS blur
        // can't smear it (the blur's V pass adds it back), and so does the transparent pass, WITH
        // ITS ALPHA: its pipelines blend attachment 1 as they blend the color, so a layer covers
        // the specular of what lies beneath by the share it covers the pixel, and the
        // transmission's multiply draw lets that specular through as it lets the color through
        // (2026-12-18). Kept in-line, as the transparent pass's specular was, the specular of the
        // skin or the strands under a half-covering hair card came back at full strength over the
        // card — white sparkles all over a head of hair — and a layer's own glints were blurred by
        // the SSS of the skin beneath it.
        if (drawKind > 4.5) { // the transmission's ADD draw: the zone's own light over the frame
            outColor = vec4(color * alpha, 0.0);
            outSpec = vec4(specSum * alpha, 0.0);
            return;
        }
        if (drawKind > 3.5) { // … and its MULTIPLY draw: what it lets through
            outColor = vec4(transmittance, 1.0);
            outSpec = vec4(transmittance, 1.0);
            return;
        }
        if (drawKind > 0.5) { // draw kind 1 = the transparent pass
            outColor = vec4(color, alpha);
            outSpec = vec4(specSum, alpha);
        } else {
#ifdef MESH_CUTOUT
            // (A cut card is no skin: the screen-space subsurface blur would smear its strands
            // into each other. Its translucency stays in its shading, the wrapped light above.)
            outColor = vec4(color, 0.0);
#else
            outColor = vec4(color, sssLocal);
#endif
            outSpec = vec4(specSum, 0.0);
        }
        return;
    }

    // --- Rendered (mode 0): skin-friendly Blinn-Phong + subsurface, lit by the analytic 3-point rig ---
    float shininess = 2.0 / (rough * rough) - 2.0;
    float spec = pow(ndh, max(shininess, 1.0)) * ndl;
    float fresnel = mix(0.03, 1.0, pow(1.0 - ndv, 5.0));
    vec3 specular = cam.lightColor.rgb * spec * mix(0.12, 0.4, fresnel);

    const float wrap = 0.35;
    float ndlWrap = max((rawNdl + wrap) / (1.0 + wrap), 0.0);
    float sssBand = pow(clamp(0.45 - rawNdl, 0.0, 1.0), 2.2);
    vec3 sss = vec3(0.35, 0.09, 0.05) * sssBand;

    // Fill light: a soft cool wash from the opposite side that opens up the shadow side; rim/back light:
    // a thin edge on grazing angles facing the back light, separating the figure from the background.
    float fillNdl = max(dot(n, normalize(cam.fillDir.xyz)), 0.0);
    float rimEdge = pow(1.0 - ndv, 3.0) * max(dot(n, normalize(cam.rimDir.xyz)), 0.0);
#ifdef MESH_CUTOUT
    rimEdge = 0.0; // (a masked card has no silhouette of its own to rim: see the PBR branch)
#endif
    if (surf.subsurface.w > 0.5) {
        rimEdge = 0.0; // (nor has a hair fibre: see the PBR branch)
    }

    vec3 lighting = cam.ambient.rgb + cam.lightColor.rgb * ndlWrap + cam.fillColor.rgb * fillNdl * 0.5;
    vec3 color = albedo * (lighting + cam.lightColor.rgb * sss) + specular
                 + cam.rimColor.rgb * rimEdge * 0.09;
    outColor = vec4(color, alpha);
}

// The SELECTED-JOINT highlight, over whatever shade() produced, in every shade mode (the wire
// modes tint their wires): vSelect is the vertex's skin weight on the selected joint and its
// twist twin, so exactly the flesh that joint drives tints toward the selection color, fading
// where the weights blend into the neighbouring bones — the "you grabbed THIS part" cue, with
// no bones drawn. Luminance-matched: the surface keeps its shading (form, highlights) and only
// its hue moves, with a floor so dark cavities still read as selected. Alpha is untouched (it
// is the SSS mask / blend opacity), and the specular attachment stays clean.
void main() {
    surf = materials.m[int(pc.meta.x + 0.5)]; // this draw's material (a uniform read per draw)
    float drawKind = mod(pc.meta.y, 8.0);
#ifdef MESH_CUTOUT
    gl_SampleMask[0] = -1; // (every sample, until the cut says otherwise: written on every path)
#endif
    shade();
    if (drawKind > 3.5 && !gTransmitShaded) {
        // A transmissive zone in a mode other than PBR (which answers its own draws above): the
        // frame behind it shows through by the transmission weight, tinted (the MULTIPLY draw),
        // under what is left of the mode's shaded surface (the ADD draw); at a weight of 0 the
        // two draws together are the plain alpha blend.
        float Tw = clamp(surf.transmission.x, 0.0, 1.0);
        float a = clamp(outColor.a, 0.0, 1.0);
        if (drawKind > 4.5) {
            outColor = vec4(outColor.rgb * a * (1.0 - Tw), 0.0);
        } else {
            outColor = vec4(vec3(1.0 - a) + a * Tw * clamp(surf.transmissionColor.rgb, 0.0, 1.0), 1.0);
        }
    }
    if (vSelect.x > 0.001 && !(drawKind > 3.5 && drawKind < 4.5)) { // (a multiply draw tints nothing)
        // cam.selection (Preferences -> Selection; selectionstyle.h): rgb = the highlight's color,
        // linear (the accent #5b87cc unless set), a = its opacity at a full weight (0.75);
        // cam.params2.w = that color's own Rec.709 luminance (0.239 for the accent), divided out.
        float lum = max(luminance(outColor.rgb), 0.08);
        vec3 target = cam.selection.rgb * (lum / cam.params2.w) * 1.3;
        outColor.rgb = mix(outColor.rgb, target, clamp(vSelect.x, 0.0, 1.0) * cam.selection.a);
    }
    // THE HOVER HIGHLIGHT: the part whose joint a click at the pointer would select, fainter than
    // the selection's and by default colorless (cam.hover: rgb = the color over its own luminance
    // times its gain, a = its opacity). Only as far as the hovered joints outweigh the selected
    // ones: the selected part itself shows none (the two weights are then the same sum), and where
    // a hovered part borders the selection the selection's tint has the border.
    float hover = max(vSelect.y - clamp(vSelect.x, 0.0, 1.0), 0.0);
    if (hover > 0.001 && cam.hover.a > 0.0 && !(drawKind > 3.5 && drawKind < 4.5)) {
        // A VEIL, not a plain brightening: the tint's light follows the surface's while that is
        // dark or mid (so the part keeps its shading and is lifted a little) and levels off
        // toward kHoverPivot's ceiling, so a surface that is white already - Clay, Matcap,
        // Lighting Only - is DIMMED where a brightening would have nowhere to go and show nothing.
        const float kHoverPivot = 0.43;
        float lum = max(luminance(outColor.rgb), 0.08);
        float veil = kHoverPivot * tanh(lum / kHoverPivot);
        outColor.rgb = mix(outColor.rgb, cam.hover.rgb * veil, clamp(hover, 0.0, 1.0) * cam.hover.a);
    }
}
