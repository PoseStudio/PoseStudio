// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
// correctives.glsl — the per-model pose-corrective buffers and their per-vertex blend.
//
// Pose correctives are blended BEFORE skinning: each vertex carries a packed range into the
// model's corrective-delta buffer (binding 2 — entries sorted per vertex), and the per-frame
// corrective weights (binding 1) scale those deltas. The corrected bind mesh is then skinned,
// exactly what the CPU re-morph used to produce — but a weight change is now a tiny per-frame
// buffer write instead of a device-idle + vertex-buffer re-upload, which is what lets the
// correctives track a drag live rather than popping in on release.
//
// Shared by mesh.vert and shadow.vert (the shadow and the outline must trace the corrected
// surface) — both bind the buffers at SKIN_SET, defined by the including shader (see skinning.glsl).

#ifndef SKIN_SET
#error "Define SKIN_SET (the descriptor set index of the corrective buffers) before including correctives.glsl"
#endif

layout(std430, set = SKIN_SET, binding = 1) readonly buffer CorrectiveWeights {
    float w[];
} jcmWeights;
struct CorrectiveDelta {
    uint  corrective; // index into jcmWeights.w, under the entry's KIND in its top two bits (below)
    float dx;         // at weight 1: a bind-space displacement (model units) — or a bind-space
    float dy;         // normal delta, or (dx) an occlusion 0..1, by the kind
    float dz;
};
// WHAT A DELTA ENTRY CHANGES (correctiveset.h's CorrectiveKind): the bind POSITION — every pose
// corrective, every soft-body field — or, for a field that also says how its moved skin is lit
// (a fold's contact: a calf pressed flat against a thigh), the bind NORMAL, or an OCCLUSION that
// takes that share of the environment's light away. One weight serves a field's three kinds.
const uint kCorrectiveKindShift = 30u;
const uint kCorrectiveIndexMask = 0x3FFFFFFFu;
const uint kCorrectiveNormal = 1u;
const uint kCorrectiveOcclusion = 2u;
const uint kCorrectiveDent = 3u;
layout(std430, set = SKIN_SET, binding = 2) readonly buffer CorrectiveDeltas {
    CorrectiveDelta d[];
} jcmDeltas;
// THE DENT (2026-12-05; scene/breastdent.h): where a limb presses a breast, the skin under it is
// pushed in to lie on the limb and the skin about it follows in a smooth rim. A DENT entry's index
// is the vertex's slot here — two vec4 a slot, the bind-space displacement and the bind-space
// normal delta — rewritten whenever the pose moves; zero with nothing pressing.
layout(std430, set = SKIN_SET, binding = 4) readonly buffer DentValues {
    vec4 v[];
} dentValues;

// The bind position plus this vertex's weighted corrective deltas. @p range is the vertex's
// packed (first delta entry << 8) | count — empty for untouched vertices and every static-mesh
// vertex, so the loop is free there. @p normalDelta and @p occlusion get the sums of the entries
// that are no displacement (zero for a vertex with none: nearly every vertex).
vec3 applyCorrectives(vec3 inPos, uint range, out vec3 normalDelta, out float occlusion) {
    vec3 bindPos = inPos;
    normalDelta = vec3(0.0);
    occlusion = 0.0;
    uint jcmCount = range & 0xFFu;
    uint jcmFirst = range >> 8;
    for (uint k = 0u; k < jcmCount; ++k) {
        CorrectiveDelta cd = jcmDeltas.d[jcmFirst + k];
        uint kind = cd.corrective >> kCorrectiveKindShift;
        uint index = cd.corrective & kCorrectiveIndexMask;
        if (kind == kCorrectiveDent) {
            // (No weight: the index is a slot of the dent buffer.)
            bindPos += dentValues.v[2u * index].xyz;
            normalDelta += dentValues.v[2u * index + 1u].xyz;
            continue;
        }
        float weight = jcmWeights.w[index];
        if (kind == 0u) {
            bindPos += weight * vec3(cd.dx, cd.dy, cd.dz);
        } else if (kind == kCorrectiveNormal) {
            normalDelta += weight * vec3(cd.dx, cd.dy, cd.dz);
        } else {
            occlusion += weight * cd.dx;
        }
    }
    return bindPos;
}

// ... the position alone: what the shadow and the outline trace.
vec3 applyCorrectives(vec3 inPos, uint range) {
    vec3  normalDelta;
    float occlusion;
    return applyCorrectives(inPos, range, normalDelta, occlusion);
}
