// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_meshes.cpp
 * @brief The import check's group for what is not about any one format: the mesh repairs
 *        (import/meshrepair.h), the occlusion bake (import/aobaker.h), the specular / glossiness
 *        solve (import/specgloss.h) and the material helpers (import/materialfill.h).
 */

#include "checks.h"

#include "aobaker.h"
#include "materialfill.h"
#include "meshrepair.h"
#include "modeldata.h"
#include "specgloss.h"

#include <glm/glm.hpp>

#include <cmath>
#include <limits>

using namespace pose;

namespace importcheck {

namespace {

Vertex vertexAt(float x, float y, float z, const glm::vec3& normal = glm::vec3(0.0f)) {
    Vertex v{};
    v.pos = glm::vec3(x, y, z);
    v.normal = normal;
    return v;
}

/// A square in the plane y = @p y, @p half across each way, facing up (its two triangles wound
/// counter-clockwise seen from above), with or without its normals.
MeshData square(float y, float half, bool withNormals) {
    MeshData        m;
    const glm::vec3 up = withNormals ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f);
    m.vertices = {vertexAt(-half, y, half, up), vertexAt(half, y, half, up), vertexAt(half, y, -half, up), vertexAt(-half, y, -half, up)};
    m.indices = {0, 1, 2, 0, 2, 3};
    return m;
}

/// An open box (no floor) of half-size @p half standing on y = 0, its five faces seen from
/// inside or outside alike (the bake's rays hit a triangle from either side).
MeshData lid(float half, float height) {
    MeshData m;
    const float h = half;
    m.vertices = {vertexAt(-h, 0, -h), vertexAt(h, 0, -h), vertexAt(h, 0, h), vertexAt(-h, 0, h),
                  vertexAt(-h, height, -h), vertexAt(h, height, -h), vertexAt(h, height, h), vertexAt(-h, height, h)};
    for (Vertex& v : m.vertices) {
        v.normal = glm::vec3(0.0f, 1.0f, 0.0f);
    }
    m.indices = {4, 5, 6, 4, 6, 7,  // the top
                 0, 1, 5, 0, 5, 4,  // the four walls
                 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7};
    return m;
}

void checkRepairs() {
    {
        MeshData m = square(0.0f, 1.0f, false);
        fillMissingNormals(m);
        bool up = true;
        for (const Vertex& v : m.vertices) {
            up = up && std::abs(v.normal.y - 1.0f) < 1e-6f && std::abs(v.normal.x) < 1e-6f && std::abs(v.normal.z) < 1e-6f;
        }
        check(up, "repairs: a mesh without normals gets them from its faces");
        check(m.normalsGenerated, "repairs: ... and says that all of them were generated (the import then smooths it by angle)");
    }
    {
        MeshData m = square(0.0f, 1.0f, true);
        m.vertices[2].normal = glm::vec3(0.0f); // one vertex came without
        m.vertices[1].normal = glm::vec3(0.6f, 0.8f, 0.0f); // an authored one, not the face's
        fillMissingNormals(m);
        check(std::abs(m.vertices[2].normal.y - 1.0f) < 1e-6f, "repairs: one missing normal among authored ones is filled");
        check(std::abs(m.vertices[1].normal.x - 0.6f) < 1e-6f, "repairs: ... the authored normals are left as they are");
        check(!m.normalsGenerated, "repairs: ... and the mesh is not flagged as having none of its own");
    }
    {
        MeshData m = square(0.0f, 1.0f, true);
        m.vertices[0].normal = glm::vec3(std::numeric_limits<float>::infinity(), 0.0f, 0.0f);
        fillMissingNormals(m);
        const glm::vec3& n = m.vertices[0].normal;
        check(std::isfinite(n.x) && std::abs(n.y - 1.0f) < 1e-6f, "repairs: a normal that is not a number counts as missing");
    }
    {
        MeshData m;
        m.vertices = {vertexAt(0, 0, 0), vertexAt(1, 0, 0), vertexAt(0, 1, 0), vertexAt(std::numeric_limits<float>::quiet_NaN(), 0, 0),
                      vertexAt(1, 1, 0)};
        m.indices = {0, 1, 2, 1, 3, 2, 1, 4, 2};
        m.baseVertex = {10, 11, 12, 13, 14};
        const std::size_t removed = removeNonFiniteVertices(m);
        check(removed == 1 && m.vertices.size() == 4, "repairs: a vertex at a position that is not a number is taken out");
        check(m.indices.size() == 6 && m.indices[3] == 1 && m.indices[4] == 3 && m.indices[5] == 2,
              "repairs: ... with its triangle, and the others' indices renumbered");
        check(m.baseVertex.size() == 4 && m.baseVertex[3] == 14, "repairs: ... the base-vertex list kept in step");
    }
    {
        ModelData model;
        model.meshes.push_back(square(0.0f, 1.0f, true));
        MeshData broken = square(1.0f, 1.0f, true);
        for (Vertex& v : broken.vertices) {
            v.pos.x = std::numeric_limits<float>::infinity();
        }
        model.meshes.push_back(broken);
        const std::size_t removed = removeNonFiniteVertices(model);
        check(removed == 4 && model.meshes.size() == 1, "repairs: a mesh left without a triangle leaves the model");
    }
    {
        MeshData m;
        fillMissingNormals(m);
        check(removeNonFiniteVertices(m) == 0 && m.vertices.empty() && !m.normalsGenerated, "repairs: an empty mesh is left alone");
    }
}

void checkOcclusion() {
    {
        ModelData model;
        model.meshes.push_back(square(0.0f, 1.0f, true));
        bakeVertexAO(model);
        bool open = true;
        for (const Vertex& v : model.meshes[0].vertices) {
            open = open && v.ao > 0.999f;
        }
        check(open, "occlusion: an open plane is fully lit");
    }
    {
        // A floor under a lid: the floor's middle vertex sees the lid's top and walls all round.
        ModelData model;
        MeshData  floor = square(0.0f, 0.2f, true);
        floor.vertices.push_back(vertexAt(0.0f, 0.0f, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f)));
        floor.indices = {0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4};
        model.meshes.push_back(floor);
        model.meshes.push_back(lid(0.2f, 0.1f));
        bakeVertexAO(model);
        const float inside = model.meshes[0].vertices[4].ao;
        check(inside < 0.5f, "occlusion: a vertex under a lid is in its shadow");
        // The same lid as glass, and as a cutout card: neither blocks light.
        ModelData clear = model;
        for (MeshData& mesh : clear.meshes) {
            for (Vertex& v : mesh.vertices) {
                v.ao = 1.0f;
            }
        }
        clear.meshes[1].transmission = 0.9f;
        bakeVertexAO(clear);
        check(clear.meshes[0].vertices[4].ao > 0.999f, "occlusion: a pane of glass casts none");
        clear.meshes[1].transmission = 0.0f;
        clear.meshes[1].hasOpacityMask = true;
        bakeVertexAO(clear);
        check(clear.meshes[0].vertices[4].ao > 0.999f, "occlusion: a cutout card casts none");
    }
    {
        // Triangles the bake must pass over: one names a vertex its mesh has not got, one has a
        // corner at a position that is not a number. The sound geometry bakes as it did alone.
        ModelData sound;
        MeshData  floor = square(0.0f, 0.2f, true);
        floor.vertices.push_back(vertexAt(0.0f, 0.0f, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f)));
        floor.indices = {0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4};
        sound.meshes.push_back(floor);
        sound.meshes.push_back(lid(0.2f, 0.1f));
        ModelData damaged = sound;
        MeshData  broken = square(0.05f, 0.1f, true);
        broken.indices = {0, 1, 99, 0, 2, 3};
        broken.vertices[3].pos.y = std::numeric_limits<float>::quiet_NaN();
        damaged.meshes.push_back(broken);
        bakeVertexAO(sound);
        bakeVertexAO(damaged);
        check(damaged.meshes[0].vertices[4].ao == sound.meshes[0].vertices[4].ao && damaged.meshes[0].vertices[4].ao < 0.5f,
              "occlusion: a triangle with a bad index or a corner that is not a number is passed over, the rest baked as before");
    }
    {
        ModelData model;
        bakeVertexAO(model);
        model.meshes.emplace_back();
        bakeVertexAO(model);
        check(model.meshes[0].vertices.empty(), "occlusion: a model with nothing in it is left alone");
    }
}

void checkMaterialHelpers() {
    {
        // A grey specular near the standard dielectric's 4 % is no metal; gold's specular is one.
        const MetallicRoughness plastic = convertSpecGloss(glm::vec3(0.5f, 0.1f, 0.1f), glm::vec3(0.04f), 0.75f);
        checkNear(plastic.metalness, 0.0, 0.02, "spec/gloss: a 4 % grey specular is a dielectric");
        checkNear(plastic.roughness, 0.25, 1e-5, "spec/gloss: the roughness is one less the glossiness");
        checkNear(plastic.baseColor.r, 0.5, 0.03, "spec/gloss: ... and its base color the diffuse");
        const glm::vec3         goldF0(1.0f, 0.77f, 0.34f);
        const MetallicRoughness gold = convertSpecGloss(glm::vec3(0.0f), goldF0, 0.9f);
        check(gold.metalness > 0.95f, "spec/gloss: a bright colored specular over a black diffuse is a metal");
        check(std::abs(gold.baseColor.g - goldF0.g) < 0.03f && std::abs(gold.baseColor.b - goldF0.b) < 0.03f,
              "spec/gloss: ... whose base color is the specular color");
        checkNear(phongSpecularWeight(glm::vec3(0.5f)), 1.0, 1e-6, "spec/gloss: a Phong specular of 0.5 grey is the standard dielectric");
        checkNear(phongSpecularWeight(glm::vec3(0.0f)), 0.0, 1e-6, "spec/gloss: a black Phong specular is matte");
        checkNear(phongSpecularWeight(glm::vec3(1.0f)), 1.0, 1e-6, "spec/gloss: ... and its weight never exceeds the dielectric's");
    }
    {
        MeshData m;
        startInterchangeMaterial(m);
        check(m.roughness == 0.65f && m.specularWeight == 0.6f && m.specularWeightWithMap == 0.6f,
              "materials: an interchange material starts from its three values");
        check(setEmission(m, glm::vec3(2.0f, 1.0f, 0.5f), 3.0f), "materials: an emission color is taken");
        check(m.emissionColor == glm::vec3(1.0f, 0.5f, 0.25f) && m.emission == 6.0f, "materials: ... as a full-brightness color and a factor");
        MeshData dark;
        check(!setEmission(dark, glm::vec3(0.0f), 5.0f) && dark.emission == MeshData().emission, "materials: a black emission sets nothing");
    }
    {
        // No maps: the scalar solve lands in the base color and the metalness.
        MeshData m;
        applySpecGloss(m, glm::vec3(0.0f), glm::vec3(1.0f, 0.77f, 0.34f), glm::vec3(1.0f, 0.77f, 0.34f), 0.9f);
        check(m.convertSpecGloss && m.metalness > 0.95f && m.specularWeight == 1.0f, "materials: a spec/gloss material without maps is solved at once");
        check(m.diffuseFactor == glm::vec4(0.0f, 0.0f, 0.0f, 1.0f) && m.glossinessFactor == 0.9f,
              "materials: ... and keeps its factors for the decode layer");
        // A diffuse map: the texels decide, the scalars stay.
        MeshData mapped;
        mapped.diffuse.path = "skin.png";
        const glm::vec3 before = mapped.baseColor;
        applySpecGloss(mapped, glm::vec3(0.2f), glm::vec3(0.04f), glm::vec3(1.0f), 0.5f);
        check(mapped.convertSpecGloss && mapped.baseColor == before && mapped.metalness == MeshData().metalness,
              "materials: with a diffuse map the per-texel bake decides, not the scalar solve");
    }
}

} // namespace

void checkMeshes() {
    checkRepairs();
    checkOcclusion();
    checkMaterialHelpers();
}

} // namespace importcheck
