// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// The key light's shadow map, the MASKED CARDS' half (paired with shadowcutout.frag): a hair
// card, a lash or a brow that the photoreal modes draw cut along its mask (Mesh::isCutCard)
// casts the shape it is drawn with — not its quad, and not nothing, as it did while the shadow
// pass drew opaque meshes alone (until 2026-12-18 hair cast no shadow on the forehead, the
// face or the floor, and its inner strands were lit by a key light the outer ones should have
// hidden). The same position as shadow.vert — the corrective blend, then the dual-quaternion or
// linear skin, through the same includes — and the UV mesh.vert gives the fragment stage, so
// the mask is read where the card is drawn.
//
// Pass:    the shadow-map pass (depth only), after the opaque casters (ShadowPass::record).
// Inputs:  the MESH pipelines' layout — set 2.0-2 the per-model joint DQs + corrective
//          weights/deltas, set 2.3 the material buffer (the UV transform, the opacity); push:
//          MeshPushConstants, whose model matrix is the light's view-projection times the
//          model's (Model::recordShadowCards) and meta.x the mesh's material entry; vertex
//          attributes 0, 2, 3, 4, 7.
// Outputs: the card's UV and its opacity, for the mask test.

#extension GL_GOOGLE_include_directive : enable
#define SKIN_SET 2 // the mesh pipelines' layout: the pose set at 2, as in mesh.vert
#include "skinning.glsl"
#include "correctives.glsl"
#define MATERIAL_SET 2 // ... and the per-model material buffer (binding 3)
#include "material.glsl"

layout(push_constant) uniform Push {
    mat4 model; // the light's view-projection times the model matrix
    vec4 meta;  // x = the mesh's material entry (the rest is the main pass's: unread here)
} pc;

layout(location = 0) in vec3 inPos;
layout(location = 2) in vec2 inUv;
layout(location = 3) in uvec4 inJoints;
layout(location = 4) in vec4 inWeights;
layout(location = 7) in uint inCorrectiveRange; // (first delta entry << 8) | count; 0 = none

layout(location = 0) out vec2 vUv;
layout(location = 1) flat out float vOpacity;

void main() {
    vec3 bindPos = applyCorrectives(inPos, inCorrectiveRange);
    vec3 skinnedPos;
    if (linearSkinning()) { // (the model's rig was authored for it: see skinning.glsl)
        skinnedPos = linearSkinPoint(inJoints, inWeights, bindPos);
    } else {
        vec4 rAcc;
        vec4 dAcc;
        blendDualQuat(inJoints, inWeights, rAcc, dAcc);
        skinnedPos = dualQuatTransform(rAcc, dAcc, bindPos);
    }

    // The material's UV transform exactly as mesh.vert applies it (tiling, rotation about the
    // UV origin, offset), so the mask is read where the main pass reads it.
    MaterialGpu surf = materials.m[int(pc.meta.x + 0.5)];
    vec2 uvScaled = inUv * surf.uvTransform.xy;
    if (surf.extra2.w != 0.0) {
        float c = cos(surf.extra2.w);
        float s = sin(surf.extra2.w);
        uvScaled = vec2(c * uvScaled.x + s * uvScaled.y, -s * uvScaled.x + c * uvScaled.y);
    }
    vUv = uvScaled + surf.uvTransform.zw;
    vOpacity = clamp(surf.baseColor.a, 0.0, 1.0);
    gl_Position = pc.model * vec4(skinnedPos, 1.0);
}
