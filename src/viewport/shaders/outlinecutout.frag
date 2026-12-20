// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
#version 450

// outlinecutout.frag — a CUTOUT CARD of the selected object drawn into the selection-outline mask
// BY ITS OWN SHAPE (2026-12-18).
//
// The outline's mask is drawn by shadow.vert + outlinemask.frag, which read no material: a masked
// card (a lash, a brow, a strand of hair) would come out as its solid quad, so those are left out
// of it (Model::recordSilhouette). For a figure that costs nothing — her skin is her outline. A
// HAIR FITTED ONTO A FIGURE, an object of its own in the scene, is almost nothing BUT cards: left
// out, a selected hair had no outline at all. Its cards are drawn again through this stage —
// mesh.vert's (the mesh pipelines' layout: the camera block, the card's own map, the pose set with
// the material buffer) — where the card's coverage (the zone's opacity times its base color map's
// alpha) read kGatherLevels mip levels COARSER is a fifth or more: the strands of a lock gathered
// into one shape, so that the outline is drawn round the hair. Read at full detail, at depthcutout's
// half, every gap between two strands was a hole the outline ringed: a speckle of outline over the
// whole hair, over her face where it hangs in front of it (looked at, 2026-12-18).
//
// Pass:    the outline-mask pass (OutlineMask; the context's MSAA count, no depth).
// Outputs: location 0 -> the R8 coverage attachment, 1.0 where the card is.

#extension GL_GOOGLE_include_directive : enable

#define MATERIAL_SET 2
#include "material.glsl"

layout(push_constant) uniform Push {
    mat4 model;
    vec4 meta; // x = the mesh's material index; the rest is mesh.frag's (unread here)
} pc;

layout(set = 1, binding = 0) uniform sampler2D uDiffuse; // the cutout mask rides in its alpha

layout(location = 1) in vec2 vUv;

layout(location = 0) out float outCoverage;

const float kCardCoverage = 0.2;
const float kGatherLevels = 3.5;

void main() {
    float cover = materials.m[int(pc.meta.x + 0.5)].baseColor.a * texture(uDiffuse, vUv, kGatherLevels).a;
    if (cover < kCardCoverage) {
        discard;
    }
    outCoverage = 1.0;
}
