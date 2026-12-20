// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file objimporter.cpp
 * @brief OBJ/MTL parsing via tinyobjloader. See objimporter.h.
 *
 * This is the project's single tinyobjloader translation unit: it defines
 * TINYOBJLOADER_IMPLEMENTATION before the header (the same pattern vma_impl.cpp uses for VMA).
 */

#define TINYOBJLOADER_IMPLEMENTATION
#include <tiny_obj_loader.h>
#include "specgloss.h"
#include <algorithm>
#include <cmath>

#include "objimporter.h"

#include "meshrepair.h"
#include "texturefinder.h"

#include <glm/glm.hpp>

#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <unordered_map>

namespace pose {

namespace {

// Identity of a wavefront face-vertex: indices into the position / normal / texcoord pools.
// Two face-vertices with the same triple share one de-indexed Vertex.
struct IndexKey {
    int v;
    int n;
    int t;
    bool operator==(const IndexKey& o) const { return v == o.v && n == o.n && t == o.t; }
};

struct IndexKeyHash {
    std::size_t operator()(const IndexKey& k) const {
        std::size_t h = std::hash<int>()(k.v);
        h ^= std::hash<int>()(k.n) + 0x9e3779b9 + (h << 6) + (h >> 2);
        h ^= std::hash<int>()(k.t) + 0x9e3779b9 + (h << 6) + (h >> 2);
        return h;
    }
};

// An MTL texture name as the reader takes it: surrounding whitespace and a single pair of quotes
// off (some exporters quote map_Kd paths that contain spaces, and tinyobjloader passes the quotes
// through verbatim). Empty for an empty name.
std::string cleanTextureName(const std::string& texName) {
    std::string name = texName;
    const std::size_t first = name.find_first_not_of(" \t");
    if (first == std::string::npos) {
        return std::string();
    }
    name = name.substr(first, name.find_last_not_of(" \t") - first + 1);
    if (name.size() >= 2 && ((name.front() == '"' && name.back() == '"') ||
                             (name.front() == '\'' && name.back() == '\''))) {
        name = name.substr(1, name.size() - 2);
    }
    return name;
}

/// Whether the file begins with a gzip header: a compressed download saved under an .obj name,
/// which the parser reads as a file with nothing in it.
bool startsWithGzipHeader(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    unsigned char magic[2] = {0, 0};
    in.read(reinterpret_cast<char*>(magic), 2);
    return in.gcount() == 2 && magic[0] == 0x1f && magic[1] == 0x8b;
}

} // namespace

ModelData ObjImporter::load(const std::string& path) const {
    tinyobj::ObjReaderConfig config;
    config.triangulate = true;
    // Resolve the .mtl (and its relative texture paths) next to the .obj.
    const std::size_t slash = path.find_last_of("/\\");
    config.mtl_search_path = (slash == std::string::npos) ? std::string() : path.substr(0, slash);

    tinyobj::ObjReader reader;
    if (!reader.ParseFromFile(path, config)) {
        std::string msg = "Failed to load OBJ: " + path;
        if (!reader.Error().empty()) {
            msg += "\n" + reader.Error();
        }
        throw std::runtime_error(msg);
    }

    const tinyobj::attrib_t& attrib = reader.GetAttrib();
    const std::vector<tinyobj::shape_t>& shapes = reader.GetShapes();
    const std::vector<tinyobj::material_t>& materials = reader.GetMaterials();
    const bool fileHasNormals = !attrib.normals.empty();

    // THE TEXTURES an MTL names are FOUND, not just joined to the .obj's folder: as written,
    // relative to the .obj, to the folder above it, then by file NAME beside the .obj and under
    // it (import/texturefinder.h — the search the FBX, glTF and USD readers make). An MTL from
    // another machine names its maps by that machine's paths, or by a folder layout that was
    // flattened when the files were packed; the dead path used to go to the decoder as it was,
    // and the model came in grey. A map that is nowhere leaves its slot EMPTY and is noted.
    TextureFinder       textures(std::filesystem::path(path).parent_path());
    TextureSearchReport textureReport;
    const auto          texturePath = [&](const std::string& texName) -> std::string {
        const std::string name = cleanTextureName(texName);
        return name.empty() ? std::string() : textures.resolve({name}, &textureReport, name).path;
    };

    // Group faces by material id across all shapes, de-indexing as we go. A material id of -1
    // (faces with no material) collapses into one default group.
    std::unordered_map<int, std::size_t> materialToMesh; // material id -> index into result.meshes
    std::vector<std::unordered_map<IndexKey, uint32_t, IndexKeyHash>> vertexCaches;
    ModelData result;

    auto meshForMaterial = [&](int materialId) -> std::size_t {
        auto it = materialToMesh.find(materialId);
        if (it != materialToMesh.end()) {
            return it->second;
        }
        const std::size_t meshIndex = result.meshes.size();
        materialToMesh.emplace(materialId, meshIndex);
        MeshData mesh;
        if (materialId >= 0 && materialId < static_cast<int>(materials.size())) {
            const tinyobj::material_t& mat = materials[materialId];
            mesh.name = mat.name; // the Materials tab's zone name
            mesh.diffuse.path = texturePath(mat.diffuse_texname);
            // UNDER A BASE COLOR MAP THE BASE COLOR IS WHITE: the map carries the color (the base
            // color multiplies it in the shader). Kd beside map_Kd is what an exporter writes by
            // default (0.8 grey), and where an MTL gives map_Kd WITHOUT Kd the parser fills in a
            // placeholder of 0.6 — either way the texture was drawn dimmed, where the same model
            // as glTF, FBX or USD comes in at full brightness (their readers' rule). A map that
            // was not found leaves Kd: the surface then at least has its authored color.
            mesh.baseColor = mesh.diffuse.path.empty() ? glm::vec3(mat.diffuse[0], mat.diffuse[1], mat.diffuse[2]) : glm::vec3(1.0f);
            // THE PBR EXTENSION of the MTL format (Pr / Pm / map_Pr / map_Pm / norm — what Blender
            // and most current exporters write), and the classic channels read into the one
            // material model (specgloss.h): Ks is a PHONG specular, whose grey level is the
            // specular weight (Blender's default 0.5 = the standard dielectric; black = matte; an
            // absent Ks reads black in the parser and keeps the default), map_Ks the specular mask,
            // Ns the glossiness in Blender's own convention (Ns = (1 − roughness)² × 1000, the
            // most common source of an MTL today; 3ds Max's default 96 lands at 0.69, the old
            // default) where no Pr is given, d / map_d the opacity, map_bump / bump a height map
            // with its -bm multiplier.
            //
            // A FACTOR THAT STANDS IN FOR ITS MAP NEEDS THE MAP: map_Pr, map_Pm or map_Ke without
            // a value beside it means "the map says it all", read as a factor of one over the
            // map — and with the map NOWHERE that factor of one was the whole surface: fully
            // rough, fully metal, glowing white. A map that was not found is as if not named.
            mesh.roughnessMap.path = texturePath(mat.roughness_texname);
            const bool hasPr = mat.roughness > 0.0f || !mesh.roughnessMap.path.empty();
            if (hasPr) {
                mesh.roughness = std::clamp(mat.roughness > 0.0f ? mat.roughness : 1.0f, 0.05f, 1.0f);
            } else if (mat.shininess > 1.0f) { // (the parser's default for an absent Ns is 1: no authored value reads as the old default roughness)
                mesh.roughness = std::clamp(1.0f - std::sqrt(std::clamp(mat.shininess / 1000.0f, 0.0f, 1.0f)), 0.05f, 1.0f);
            }
            mesh.lobe1Roughness = mesh.roughness;
            mesh.lobe2Roughness = mesh.roughness;
            mesh.metalnessMap.path = texturePath(mat.metallic_texname);
            if (mat.metallic > 0.0f || !mesh.metalnessMap.path.empty()) {
                mesh.metalness = std::clamp(mat.metallic > 0.0f ? mat.metallic : 1.0f, 0.0f, 1.0f);
            }
            const glm::vec3 ks(mat.specular[0], mat.specular[1], mat.specular[2]);
            if (ks.r + ks.g + ks.b > 0.0f) {
                mesh.specularWeight = phongSpecularWeight(ks);
                mesh.specularWeightWithMap = mesh.specularWeight;
            }
            mesh.specMask.path = texturePath(mat.specular_texname);
            if (!mat.normal_texname.empty()) {
                mesh.normal.path = texturePath(mat.normal_texname);
                mesh.normalMode = mesh.normal.path.empty() ? 0 : 1;
            } else if (!mat.bump_texname.empty()) {
                // (a height map, read as one — mode 2 — at its -bm multiplier)
                mesh.normal.path = texturePath(mat.bump_texname);
                mesh.normalMode = mesh.normal.path.empty() ? 0 : 2;
                mesh.normalStrength = std::clamp(mat.bump_texopt.bump_multiplier, 0.1f, 8.0f);
            }
            if (!mat.displacement_texname.empty()) {
                mesh.displacementMap.path = texturePath(mat.displacement_texname); // disp (a render displaces by it)
            }
            if (mat.dissolve > 0.0f && mat.dissolve < 1.0f) {
                mesh.opacity = mat.dissolve;
            }
            mesh.opacityMask.path = texturePath(mat.alpha_texname);
            // THE CANONICAL MATERIAL's further channels: Ke / map_Ke the emission, Ni the index of
            // refraction, Pc / Pcr the clearcoat, Ps the sheen, aniso / anisor the anisotropy, Tf the
            // transmission filter (a tint; the MTL has no weight to go with it).
            {
                const glm::vec3 ke(mat.emission[0], mat.emission[1], mat.emission[2]);
                const float     peak = std::max(ke.r, std::max(ke.g, ke.b));
                mesh.emissionMap.path = texturePath(mat.emissive_texname);
                if (peak > 0.0f || !mesh.emissionMap.path.empty()) {
                    mesh.emissionColor = peak > 0.0f ? ke / peak : glm::vec3(1.0f);
                    mesh.emission = peak > 0.0f ? peak : 1.0f;
                }
            }
            if (mat.ior > 1.0f) {
                mesh.ior = std::clamp(mat.ior, 1.0f, 3.0f);
            }
            if (mat.clearcoat_thickness > 0.0f) {
                mesh.topCoatWeight = std::clamp(mat.clearcoat_thickness, 0.0f, 1.0f);
                mesh.topCoatRoughness = std::clamp(mat.clearcoat_roughness, 0.0f, 1.0f);
            }
            if (mat.sheen > 0.0f) {
                mesh.sheen = std::clamp(mat.sheen, 0.0f, 1.0f);
            }
            if (mat.anisotropy > 0.0f) {
                mesh.anisotropy = std::clamp(mat.anisotropy, 0.0f, 1.0f);
                mesh.anisotropyRotation = std::clamp(mat.anisotropy_rotation, 0.0f, 1.0f) * 360.0f; // (a turn)
            }
            {
                const glm::vec3 tf(mat.transmittance[0], mat.transmittance[1], mat.transmittance[2]);
                if (tf != glm::vec3(1.0f) && tf != glm::vec3(0.0f)) {
                    mesh.transmissionColor = tf;
                }
            }
        }
        result.meshes.push_back(std::move(mesh));
        vertexCaches.emplace_back();
        return meshIndex;
    };

    // Pool sizes for index validation: tinyobjloader reports out-of-range indices only as a
    // *warning* (ParseFromFile still succeeds), so `f 999999 ...` over an 8-vertex pool would
    // otherwise read far out of bounds below. Faces with a bad position index are skipped;
    // bad normal/texcoord indices degrade to "absent".
    const int vertexPool = static_cast<int>(attrib.vertices.size() / 3);
    const int normalPool = static_cast<int>(attrib.normals.size() / 3);
    const int texcoordPool = static_cast<int>(attrib.texcoords.size() / 2);

    for (const tinyobj::shape_t& shape : shapes) {
        std::size_t indexOffset = 0;
        for (std::size_t f = 0; f < shape.mesh.num_face_vertices.size(); ++f) {
            const int faceVertices = shape.mesh.num_face_vertices[f]; // 3 after triangulation
            const int materialId = shape.mesh.material_ids.empty() ? -1 : shape.mesh.material_ids[f];

            bool faceValid = true;
            for (int v = 0; v < faceVertices; ++v) {
                const int vi = shape.mesh.indices[indexOffset + v].vertex_index;
                if (vi < 0 || vi >= vertexPool) {
                    faceValid = false;
                    break;
                }
            }
            if (!faceValid) {
                indexOffset += faceVertices;
                continue;
            }

            const std::size_t meshIndex = meshForMaterial(materialId);
            MeshData& mesh = result.meshes[meshIndex];
            auto& cache = vertexCaches[meshIndex];

            for (int v = 0; v < faceVertices; ++v) {
                const tinyobj::index_t idx = shape.mesh.indices[indexOffset + v];
                const IndexKey key{idx.vertex_index, idx.normal_index, idx.texcoord_index};

                auto cached = cache.find(key);
                if (cached != cache.end()) {
                    mesh.indices.push_back(cached->second);
                    continue;
                }

                Vertex vertex{};
                vertex.pos = glm::vec3(attrib.vertices[3 * idx.vertex_index + 0],
                                       attrib.vertices[3 * idx.vertex_index + 1],
                                       attrib.vertices[3 * idx.vertex_index + 2]);
                if (idx.normal_index >= 0 && idx.normal_index < normalPool) {
                    vertex.normal = glm::vec3(attrib.normals[3 * idx.normal_index + 0],
                                              attrib.normals[3 * idx.normal_index + 1],
                                              attrib.normals[3 * idx.normal_index + 2]);
                }
                if (idx.texcoord_index >= 0 && idx.texcoord_index < texcoordPool) {
                    // OBJ's V origin is bottom-left; flip to Vulkan's top-left UV convention.
                    vertex.uv = glm::vec2(attrib.texcoords[2 * idx.texcoord_index + 0],
                                          1.0f - attrib.texcoords[2 * idx.texcoord_index + 1]);
                }

                const uint32_t newIndex = static_cast<uint32_t>(mesh.vertices.size());
                mesh.vertices.push_back(vertex);
                mesh.indices.push_back(newIndex);
                cache.emplace(key, newIndex);
            }
            indexOffset += faceVertices;
        }
    }

    // NO FACE AT ALL is not a model. The parser reports success for a file with vertices and no
    // faces, with lines or points alone, or that is not OBJ text in the first place, and the empty
    // model that came of it was added to the scene with nothing to see, select or delete by.
    if (result.meshes.empty()) {
        if (startsWithGzipHeader(path)) {
            throw std::runtime_error("OBJ: the file is gzip-compressed (it begins with a gzip header, whatever its name says); unpack it first");
        }
        throw std::runtime_error("OBJ: the file holds no faces (vertices, lines or points alone are not imported)");
    }

    // A position that is not a number (a coordinate whose exponent is past a float's range reads
    // as an infinity) goes with its triangles before anything is measured over the model: see
    // meshrepair.h.
    if (const std::size_t removed = removeNonFiniteVertices(result); removed > 0) {
        if (result.meshes.empty()) {
            throw std::runtime_error("OBJ: no face of the file has finite vertex positions");
        }
        result.notes.push_back(std::to_string(removed) + " vertices whose position is not a number (NaN or infinity) were left out with their triangles");
    }

    // (the maps that were not found: "texture not found: <name>", the first few)
    result.notes.insert(result.notes.end(), textureReport.notes.begin(), textureReport.notes.end());

    // NORMALS for the vertices that came without one (meshrepair.h, every reader's): all of them
    // in a file that has none, and in a file that has SOME the vertices of the faces that omit
    // theirs (mixed `f v//n` and plain `f v` faces are legal, common where exports were joined;
    // left at zero, normalize(0) is NaN in the shader) — or whose normal is not a number. Whether
    // the import then smooths the mesh by angle (smoothnormals.h) is decided here per FILE, not
    // per mesh as the shared step would: one zone of a file with normals whose faces all happen
    // to omit theirs is still a mesh of a file that authored its shading.
    for (MeshData& mesh : result.meshes) {
        fillMissingNormals(mesh);
        mesh.normalsGenerated = !fileHasNormals;
    }

    return result;
}

} // namespace pose
