// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vertex.h
 * @brief The interleaved vertex layout shared by every model importer, the GPU mesh, and the mesh
 *        pipeline's vertex-input state.
 *
 * This is the geometry contract importers produce: position + normal + UV (the minimum that
 * supports lit, textured meshes), plus the skinning weights, the baked AO and tangent, and the
 * GPU-side corrective-run handle. It lives in import/ (alongside ModelData) because it defines what
 * an importer hands back; scene/ consumes it when uploading to the GPU. UVs are always carried (even
 * by importers that ignore textures) so adding texturing is additive and never re-churns the vertex
 * format. Plain data: std + GLM — no Qt and no Vulkan (the pipelines' vertex-input description of
 * this layout is scene/vertexlayout.h).
 */

#ifndef VERTEX_H
#define VERTEX_H

#include <glm/glm.hpp>

#include <cstdint>
#include <type_traits>

namespace pose {

struct Vertex {
    // Every member has an initialiser: GLM's vectors construct UNINITIALISED (the project builds
    // without GLM_FORCE_CTOR_INIT), and a `Vertex v;` whose reader then set two of these three
    // handed the third on as whatever the stack held — which smoothByAngle compares bytewise and
    // the device is sent as it is. A zero normal is also "no normal" to fillMissingNormals
    // (meshrepair.h).
    glm::vec3  pos{0.0f};
    glm::vec3  normal{0.0f};
    glm::vec2  uv{0.0f};
    // Skinning: up to 4 influencing joints (indices into the model's joint-matrix buffer) and their
    // weights. The defaults bind the vertex fully to joint 0, so meshes that don't skin (OBJ) — and
    // the model's single identity joint — leave the vertex untransformed. Figure importers overwrite
    // these from the parsed skin weights.
    glm::uvec4 joints{0, 0, 0, 0};
    glm::vec4  weights{1.0f, 0.0f, 0.0f, 0.0f};

    /// Baked per-vertex ambient occlusion (1 = fully open, 0 = fully occluded) — filled by
    /// bakeVertexAO() at import; the PBR shader scales the environment terms by it. The default
    /// leaves un-baked geometry fully lit.
    float      ao = 1.0f;

    /// UV-aligned tangent (xyz) + bitangent handedness (w = ±1) — filled by computeTangents() at
    /// import. w = 0 marks "no tangents" and makes the shader fall back to its screen-space
    /// cotangent frame, so geometry that skips the util still normal-maps.
    glm::vec4  tangent{0.0f};

    // Pose-corrective lookup, packed (first entry << 8) | count: where in the owning Model's
    // corrective-delta storage buffer this vertex's (corrective, displacement) entries start and
    // how many there are (0 = the vertex is untouched by any corrective). FILLED BY THE GPU LAYER
    // (Model, at upload) — importers leave it 0. The vertex shaders sum weight·delta over the
    // range before skinning, so joint-driven correctives blend live on the GPU (see mesh.vert).
    uint32_t   correctiveRange = 0;

    // (How a pipeline's vertex-input state describes these fields — the Vulkan binding and the
    // eight attribute locations mesh.vert / shadow.vert read — is scene/vertexlayout.h's:
    // vertexBindingDescription() / vertexAttributeDescriptions(). Add a field there too.)
};

// The layout is a contract with the vertex shaders and with every place that copies or compares
// vertices as bytes (the device upload, Model's smoothing, smoothByAngle's keys): no padding, and
// plain bytes.
static_assert(sizeof(Vertex) == 88, "Vertex: 22 four-byte fields, no padding (mesh.vert / shadow.vert read this layout)");
static_assert(std::is_trivially_copyable<Vertex>::value, "Vertex is copied and compared as bytes");

} // namespace pose

#endif // VERTEX_H
