// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file usdfigureimporter.cpp
 * @brief The USD figure reader (see usdfigureimporter.h): LightUSD + its render-scene layer
 *        ("Tydra") -> ModelData.
 *
 * THE FOLDER: this file is the reader itself — a stage opened and converted, its skeleton
 * chosen, its meshes read part by part, as the steps of one UsdReader; usdmaterial.{h,cpp} is
 * where a file's textures come from and a material into the canonical one. What the three
 * rigged readers share is import/rigged/ (riggedskeleton.h while reading, riggedimport.h after),
 * import/texturefinder.h and import/materialfill.h.
 */

#include "usdfigureimporter.h"

#include "materialfill.h"
#include "meshrepair.h"
#include "riggedskeleton.h"
#include "usdmaterial.h"

#include <lightusd.hh>
#include <tydra/render-data-converter.hh>
#include <tydra/render-data.hh>

#include <glm/gtc/matrix_inverse.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace pose {

using namespace usd; // this reader's own helpers: usdmaterial.h

namespace {

namespace fs = std::filesystem;
namespace lu = lightusd;
namespace ty = lightusd::tydra;

/// USD's matrices are row-vector (p' = p · M, the translation in the last ROW); glm's are
/// column-vector. The column-vector equivalent is the transpose, and glm stores column i where
/// USD stores row i — so the storage is copied element for element.
glm::mat4 toGlm(const lu::value::matrix4d& m) {
    glm::mat4 g(1.0f);
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            g[i][j] = static_cast<float>(m.m[i][j]);
        }
    }
    return g;
}

glm::vec3 toGlm(const ty::vec3& v) {
    return glm::vec3(v[0], v[1], v[2]);
}

/// Reads element @p e of a vertex attribute as @p n floats (zero-filled past its components).
/// Returns false when the attribute has no such element.
bool readAttr(const ty::VertexAttribute& a, std::size_t e, float* out, std::size_t n) {
    const std::size_t stride = a.stride_bytes();
    if (stride == 0) {
        return false;
    }
    std::size_t index = e;
    if (a.is_indexed()) {
        if (e >= a.indices.size()) {
            return false;
        }
        index = a.indices[e];
    }
    const std::size_t offset = index * stride;
    if (offset + stride > a.data.size()) {
        return false;
    }
    const std::size_t comps = std::min<std::size_t>(n, a.format_size() / sizeof(float));
    for (std::size_t k = 0; k < n; ++k) {
        out[k] = 0.0f;
    }
    if (a.format == ty::VertexAttributeFormat::Float || a.format == ty::VertexAttributeFormat::Vec2 || a.format == ty::VertexAttributeFormat::Vec3 ||
        a.format == ty::VertexAttributeFormat::Vec4) {
        std::memcpy(out, a.data.data() + offset, comps * sizeof(float));
        return true;
    }
    return false;
}

/// One mesh being read, as its parts (one a material) are read: readMesh makes it, readMeshPart
/// reads by it.
struct UsdMesh {
    const ty::RenderMesh&          mesh;
    const std::vector<uint32_t>&   fvi;          ///< The face-vertex indices ...
    const std::vector<uint32_t>&   fvc;          ///< ... and how many each face has.
    std::size_t                    np;           ///< The points.
    const glm::mat4&               toWorld;      ///< Where each point stands in the world at bind ...
    const glm::mat3&               normalXform;  ///< ... and its normal.
    const std::vector<glm::uvec4>& pointJoints;  ///< Per point: the influences, normalized, as bone indices.
    const std::vector<glm::vec4>&  pointWeights;
    const std::vector<std::size_t>& faceStart;   ///< The first face-vertex of each face.
};

/// ONE USD FILE BEING READ. The members are what the steps share — what were the locals of one
/// 560-line load() — and the steps run in this order: open, collectNodeTransforms,
/// buildSkeleton, readMeshes (per mesh pointInfluences, then readMeshPart for each material),
/// finish.
struct UsdReader {
    UsdReader(const std::string& filePath, RiggedImportInfo* importInfo) : path(filePath), info(importInfo), usdz(lu::IsUSDZ(filePath)) {}

    void      open();
    void      collectNodeTransforms();
    void      buildSkeleton();
    void      readMeshes();
    void      readMesh(std::size_t mi);
    void      pointInfluences(const ty::RenderMesh& mesh, std::vector<glm::uvec4>& pointJoints, std::vector<glm::vec4>& pointWeights) const;
    void      readMeshPart(const UsdMesh& m, int materialId, const std::vector<std::size_t>& faces);
    ModelData finish();

    /// A point (a direction) of the stage in the world the readers settle: metres, Y up.
    glm::vec3 toWorldUnits(const glm::vec3& p) const { return axisTurn * (p * unit); }
    glm::vec3 toWorldDir(const glm::vec3& n) const { return axisTurn * n; }

    /// The bone a mesh's skeleton-joint index means: -1 for a joint this skeleton has not, or one
    /// that was pruned.
    int boneOfSkelJoint(int jointIndex) const {
        const auto it = boneOfJoint.find(jointIndex);
        if (it == boneOfJoint.end()) {
            return -1;
        }
        return boneOfJointNode[static_cast<std::size_t>(it->second)];
    }

    const ty::VertexAttribute* uvSlotFor(const ty::RenderMesh& mesh, int materialId) const;

    const std::string& path;
    RiggedImportInfo*  info; ///< The import's summary (may be null).
    const bool         usdz; ///< A USDZ package (its textures are inside it).
    lu::Stage          stage; ///< The loaded stage: kept for as long as the render scene made of it is read.
    ty::RenderScene    scene; ///< The render-scene layer's reading of it: meshes triangulated, materials, skeletons.
    float              unit = 1.0f;      ///< Metres per stage unit.
    glm::mat3          axisTurn{1.0f};   ///< A Z-up stage turned Y-up; the identity otherwise.

    std::unordered_map<int, glm::mat4> meshWorld; ///< The world transform of each mesh prim ...
    std::unordered_map<int, glm::mat4> skelWorld; ///< ... and of each skeleton prim.

    int                          skelIndex = -1;      ///< The figure's skeleton: the one with the most joints.
    glm::mat4                    skelXform{1.0f};     ///< Its prim's world transform.
    std::unordered_map<int, int> boneOfJoint;         ///< skeleton joint index -> joint list index
    std::vector<int>             boneOfJointNode;     ///< joint list index -> bone index (-1: pruned)
    std::vector<RawSkeletonBone> bones;
    int                          boneCount = 0;

    ModelData                    model;
    std::unique_ptr<UsdTextures> textures; ///< Made when the meshes are read (it may note a package it cannot read).
    bool                         anySkinned = false;
    bool                         notedMaterialX = false, notedShapes = false;
};

/// Loads the stage, settles its units and axes, and has the render-scene layer convert it.
void UsdReader::open() {
    lu::USDLoadOptions options;
    options.max_memory_limit_in_mb = 8192;
    options.max_allowed_asset_size_in_mb = 8192;
    options.load_sublayers = true;
    options.load_references = true;
    options.load_payloads = true;
    options.do_composition = true;
    std::string warn, err;
    const bool  loaded = usdz ? lu::LoadUSDZFromFile(path, &stage, &warn, &err, options) : lu::LoadUSDFromFile(path, &stage, &warn, &err, options);
    if (!loaded) {
        throw std::runtime_error("USD: " + (err.empty() ? std::string("the file could not be read") : err));
    }
    if (!warn.empty() && info != nullptr && warn.find("Threading is disabled") == std::string::npos) {
        info->notes.push_back("while reading: " + warn.substr(0, 300));
    }

    // Units and axes: the stage's metadata, with the format's own fallbacks (centimetres, Y up).
    const bool   unitAuthored = stage.metas().metersPerUnit.authored();
    const bool   upAuthored = stage.metas().upAxis.authored();
    const double metersPerUnit = unitAuthored ? stage.metas().metersPerUnit.get_value() : 0.01;
    const bool   zUp = upAuthored && stage.metas().upAxis.get_value() == lu::Axis::Z;
    if (info != nullptr) {
        char axes[96];
        std::snprintf(axes, sizeof(axes), "up %s%s; unit %.4g m%s", zUp ? "+Z" : "+Y", upAuthored ? "" : " (default)", metersPerUnit,
                      unitAuthored ? "" : " (default)");
        info->sourceAxes = axes;
    }
    unit = static_cast<float>(metersPerUnit);
    // A Z-up stage turned Y-up: (x, y, z) -> (x, z, -y).
    axisTurn = zUp ? glm::mat3(glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, 1.0f, 0.0f)) : glm::mat3(1.0f);

    // The render-scene layer: meshes triangulated, every UV set, textures left ENCODED (their
    // identifiers alone — the Qt layer decodes, as for every format).
    ty::RenderSceneConverterEnv env(stage);
    env.scene_config.load_texture_assets = false;
    env.mesh_config.triangulate = true;
    env.mesh_config.extract_all_texcoords = true;
    env.mesh_config.keep_triangulation_intermediates = true;
    env.material_config.allow_missing_asset = true;
    env.material_config.allow_texture_load_failure = true;
    env.usd_filename = path;
    env.set_search_paths({fs::path(path).parent_path().string()});
    ty::RenderSceneConverter converter;
    if (!converter.ConvertToRenderScene(env, &scene)) {
        throw std::runtime_error("USD: " + (converter.GetError().empty() ? std::string("the scene could not be converted") : converter.GetError()));
    }
    if (!converter.GetWarning().empty() && info != nullptr) {
        info->notes.push_back("while converting: " + converter.GetWarning().substr(0, 300));
    }
}

/// The world transform of every mesh and skeleton prim.
void UsdReader::collectNodeTransforms() {
    // ---- THE NODES: the world transform of every mesh and skeleton prim (the first node that
    // carries each wins).
    {
        std::vector<const ty::Node*> stack;
        for (const ty::Node& n : scene.nodes) {
            stack.push_back(&n);
        }
        static const bool kNodeTrace = std::getenv("POSESTUDIO_USD_NODE_TRACE") != nullptr; // the render-scene node tree
        while (!stack.empty()) {
            const ty::Node* n = stack.back();
            stack.pop_back();
            if (kNodeTrace) {
                const glm::mat4 g = toGlm(n->global_matrix);
                std::fprintf(stderr, "[usd-node] %-40s type %d id %d at (%.3f %.3f %.3f) scale %.4f\n", n->abs_path.c_str(), static_cast<int>(n->nodeType),
                             n->id, g[3][0], g[3][1], g[3][2], glm::length(glm::vec3(g[0])));
            }
            if (n->nodeType == ty::NodeType::Mesh && n->id >= 0) {
                meshWorld.emplace(n->id, toGlm(n->global_matrix));
            } else if (n->nodeType == ty::NodeType::Skeleton) {
                // (a Skeleton node carries no id: matched to the skeleton by its prim path)
                for (std::size_t s = 0; s < scene.skeletons.size(); ++s) {
                    if (scene.skeletons[s].abs_path == n->abs_path) {
                        skelWorld.emplace(static_cast<int>(s), toGlm(n->global_matrix));
                    }
                }
            }
            for (const ty::Node& c : n->children) {
                stack.push_back(&c);
            }
        }
    }
}

/// The skeleton: which joints are bones, where each stands.
void UsdReader::buildSkeleton() {
    // ---- THE SKELETON: the one with the most joints; its joints depth-first, parents first.
    skelIndex = -1;
    for (std::size_t s = 0; s < scene.skeletons.size(); ++s) {
        if (skelIndex < 0 || scene.skeletons[s].num_joints() > scene.skeletons[static_cast<std::size_t>(skelIndex)].num_joints()) {
            skelIndex = static_cast<int>(s);
        }
    }
    if (scene.skeletons.size() > 1 && info != nullptr) {
        info->notes.push_back("the file holds " + std::to_string(scene.skeletons.size()) + " skeletons: the largest is the figure's, the others' meshes import rigid");
    }
    skelXform = skelIndex >= 0 && skelWorld.count(skelIndex) != 0 ? skelWorld[skelIndex] : glm::mat4(1.0f);
    struct Joint {
        const ty::SkelNode* node;
        int                 parent;
    };
    std::vector<Joint>       joints; // (bone order)
    if (skelIndex >= 0) {
        const ty::SkelHierarchy& skel = scene.skeletons[static_cast<std::size_t>(skelIndex)];
        std::vector<Joint>       stack{{&skel.root_node, -1}};
        while (!stack.empty()) {
            const Joint j = stack.back();
            stack.pop_back();
            const int index = static_cast<int>(joints.size());
            joints.push_back(j);
            if (j.node->joint_id >= 0) {
                boneOfJoint.emplace(j.node->joint_id, index);
            }
            for (std::size_t c = j.node->children.size(); c-- > 0;) {
                stack.push_back({&j.node->children[c], index});
            }
        }
    }
    // The weight each joint carries over every mesh bound to this skeleton: a leaf joint nothing
    // is skinned to is an exporter's end marker, left out and kept as its parent's tip.
    std::vector<double> jointWeight(joints.size(), 0.0);
    for (const ty::RenderMesh& mesh : scene.meshes) {
        if (mesh.skel_id != skelIndex || skelIndex < 0) {
            continue;
        }
        const ty::JointAndWeight& jw = mesh.joint_and_weights;
        for (std::size_t i = 0; i < jw.jointIndices.size() && i < jw.jointWeights.size(); ++i) {
            const auto it = boneOfJoint.find(jw.jointIndices[i]);
            if (it != boneOfJoint.end() && jw.jointWeights[i] > 0.0f) {
                jointWeight[static_cast<std::size_t>(it->second)] += jw.jointWeights[i];
            }
        }
    }
    // The skinless leaves out (riggedskeleton.h): the joints as a plain tree, each joint's children
    // in the list's own order.
    SkeletonTree tree(joints.size());
    for (std::size_t i = 0; i < joints.size(); ++i) {
        tree.parent[i] = joints[i].parent;
        if (joints[i].parent >= 0) {
            tree.children[static_cast<std::size_t>(joints[i].parent)].push_back(static_cast<int>(i));
        }
    }
    std::vector<char> bound(joints.size(), 0);
    for (std::size_t i = 0; i < joints.size(); ++i) {
        bound[i] = jointWeight[i] > 0.0 ? 1 : 0;
    }
    std::vector<char> keep(joints.size(), 1);
    std::vector<char> prunedLeaf;
    const int         pruned = pruneSkinlessLeaves(tree, bound, keep, prunedLeaf);
    if (info != nullptr) {
        info->prunedLeaves += pruned;
    }
    boneOfJointNode.assign(joints.size(), -1);
    for (std::size_t i = 0; i < joints.size(); ++i) {
        const ty::SkelNode* node = joints[i].node;
        const glm::mat4     bindWorld = skelXform * toGlm(node->bind_transform);
        const glm::vec3     position = toWorldUnits(glm::vec3(bindWorld[3]));
        if (!keep[i]) {
            const int p = joints[i].parent;
            if (p >= 0 && boneOfJointNode[static_cast<std::size_t>(p)] >= 0) {
                RawSkeletonBone& parent = bones[static_cast<std::size_t>(boneOfJointNode[static_cast<std::size_t>(p)])];
                if (!parent.hasTip) {
                    parent.tip = position;
                    parent.hasTip = true;
                }
            }
            continue;
        }
        RawSkeletonBone bone;
        // The joint's NAME is the last element of its path ("root/hips/spine/chest" names the
        // chest): the skeleton layer hands the whole path back as the name where the file
        // authors no joint names, and a role read off "spine" in every chest's name is wrong.
        bone.name = !node->joint_name.empty() ? node->joint_name : node->joint_path;
        if (const std::size_t slash = bone.name.find_last_of('/'); slash != std::string::npos) {
            bone.name = bone.name.substr(slash + 1);
        }
        bone.parent = joints[i].parent >= 0 ? boneOfJointNode[static_cast<std::size_t>(joints[i].parent)] : -1;
        bone.position = position;
        boneOfJointNode[i] = static_cast<int>(bones.size());
        bones.push_back(std::move(bone));
    }
    boneCount = static_cast<int>(bones.size());
}

/// THE MESHES.
void UsdReader::readMeshes() {
    textures = std::make_unique<UsdTextures>(path, usdz, info);
    for (std::size_t mi = 0; mi < scene.meshes.size(); ++mi) {
        readMesh(mi);
    }
}

/// One mesh: where its points stand at the bind and what they are skinned to, its faces by
/// material, then one MeshData a material.
void UsdReader::readMesh(std::size_t mi) {
    const ty::RenderMesh& mesh = scene.meshes[mi];
    const std::vector<uint32_t>& fvi = mesh.faceVertexIndices();
    const std::vector<uint32_t>& fvc = mesh.faceVertexCounts();
    if (mesh.points.empty() || fvi.empty()) {
        return;
    }
    if (!mesh.targets.empty() && info != nullptr && !notedShapes) {
        info->notes.push_back("blend shapes are not read");
        notedShapes = true;
    }
    const bool skinned = skelIndex >= 0 && mesh.skel_id == skelIndex && !mesh.joint_and_weights.jointIndices.empty() &&
                         mesh.joint_and_weights.elementSize > 0;
    anySkinned = anySkinned || skinned;
    if (info != nullptr) {
        (skinned ? info->skinnedMeshes : info->rigidMeshes) += 1;
    }
    // Where each point stands in the world at bind: a skinned mesh through the geometry bind
    // transform and the skeleton's transform, a rigid one through its prim's.
    glm::mat4 toWorld = meshWorld.count(static_cast<int>(mi)) != 0 ? meshWorld[static_cast<int>(mi)] : glm::mat4(1.0f);
    if (skinned) {
        toWorld = skelXform * toGlm(mesh.joint_and_weights.geomBindTransform);
    }
    const glm::mat3 normalXform = glm::inverseTranspose(glm::mat3(toWorld));
    // Per point: the influences, normalized, as bone indices.
    const std::size_t       np = mesh.points.size();
    std::vector<glm::uvec4> pointJoints(np, glm::uvec4(0));
    std::vector<glm::vec4>  pointWeights(np, glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
    if (skinned) {
        pointInfluences(mesh, pointJoints, pointWeights);
    }
    // The triangles, and which material each belongs to (a GeomSubset's, else the mesh's).
    const std::size_t faceCount = fvc.size();
    std::vector<int>  faceMaterial(faceCount, mesh.material_id);
    for (const auto& [name, subset] : mesh.material_subsetMap) {
        for (const int f : subset.indices()) {
            if (f >= 0 && static_cast<std::size_t>(f) < faceCount) {
                faceMaterial[static_cast<std::size_t>(f)] = subset.material_id;
            }
        }
    }
    std::map<int, std::vector<std::size_t>> facesOfMaterial;
    for (std::size_t f = 0; f < faceCount; ++f) {
        facesOfMaterial[faceMaterial[f]].push_back(f);
    }
    std::size_t              fvStart = 0; // (the first face-vertex of each face: faces are consecutive)
    std::vector<std::size_t> faceStart(faceCount, 0);
    for (std::size_t f = 0; f < faceCount; ++f) {
        faceStart[f] = fvStart;
        fvStart += fvc[f];
    }
    const UsdMesh m{mesh, fvi, fvc, np, toWorld, normalXform, pointJoints, pointWeights, faceStart};
    for (const auto& [materialId, faces] : facesOfMaterial) {
        readMeshPart(m, materialId, faces);
    }
}

/// Per point of a skinned mesh: its influences cut to four, normalized, as bone indices.
void UsdReader::pointInfluences(const ty::RenderMesh& mesh, std::vector<glm::uvec4>& pointJoints, std::vector<glm::vec4>& pointWeights) const {
    const std::size_t np = mesh.points.size();
    const ty::JointAndWeight& jw = mesh.joint_and_weights;
    const std::size_t         es = static_cast<std::size_t>(jw.elementSize);
    std::vector<SkinInfluence> infl;
    for (std::size_t p = 0; p < np; ++p) {
        infl.clear();
        for (std::size_t k = 0; k < es; ++k) {
            const std::size_t i = p * es + k;
            if (i >= jw.jointIndices.size() || i >= jw.jointWeights.size() || jw.jointWeights[i] <= 0.0f) {
                continue;
            }
            const int bone = boneOfSkelJoint(jw.jointIndices[i]);
            if (bone >= 0) {
                infl.push_back({bone, jw.jointWeights[i], 0});
            }
        }
        if (infl.empty()) {
            continue;
        }
        normalizeInfluences(infl.data(), static_cast<int>(infl.size()), pointJoints[p], pointWeights[p]); // (riggedskeleton.h)
    }
}

/// The UV set the material's base map samples (its primvar name), else the first.
const ty::VertexAttribute* UsdReader::uvSlotFor(const ty::RenderMesh& mesh, int materialId) const {
    const ty::VertexAttribute* first = nullptr;
    for (const auto& [slot, attr] : mesh.texcoords) {
        if (first == nullptr) {
            first = &attr;
        }
    }
    if (materialId >= 0 && static_cast<std::size_t>(materialId) < scene.materials.size()) {
        const ty::RenderMaterial& m = scene.materials[static_cast<std::size_t>(materialId)];
        if (m.surfaceShader.has_value() && m.surfaceShader->diffuseColor.is_texture()) {
            const int tid = m.surfaceShader->diffuseColor.texture_id;
            if (tid >= 0 && static_cast<std::size_t>(tid) < scene.textures.size()) {
                const std::string& varname = scene.textures[static_cast<std::size_t>(tid)].varname_uv;
                for (const auto& [slot, attr] : mesh.texcoords) {
                    if (!varname.empty() && attr.name == varname) {
                        return &attr;
                    }
                }
            }
        }
    }
    return first;
}

/// The faces of one material of a mesh into one MeshData (a material zone): its corners
/// de-indexed into render vertices, then its material. A part without a triangle is left out.
void UsdReader::readMeshPart(const UsdMesh& m, int materialId, const std::vector<std::size_t>& faces) {
    const ty::RenderMesh&           mesh = m.mesh;
    const std::vector<uint32_t>&    fvi = m.fvi;
    const std::vector<uint32_t>&    fvc = m.fvc;
    const std::size_t               np = m.np;
    const glm::mat4&                toWorld = m.toWorld;
    const glm::mat3&                normalXform = m.normalXform;
    const std::vector<glm::uvec4>&  pointJoints = m.pointJoints;
    const std::vector<glm::vec4>&   pointWeights = m.pointWeights;
    const std::vector<std::size_t>& faceStart = m.faceStart;
    const std::vector<uint32_t>& fvMap = mesh.triangulatedToOrigFaceVertexIndexMap; // (a facevarying attribute's element for a triangulated corner)
    const auto corner = [&](std::size_t i) { return i < fvMap.size() ? fvMap[i] : static_cast<uint32_t>(i); };
    MeshData                   out;
    const ty::VertexAttribute* uvAttr = uvSlotFor(mesh, materialId);
    const ty::VertexAttribute& nAttr = mesh.normals;
    const bool                 haveNormals = !nAttr.empty();
    const bool                 haveUv = uvAttr != nullptr && !uvAttr->empty();
    std::unordered_map<CornerKey, uint32_t, CornerKeyHash> corners;
    for (const std::size_t f : faces) {
        const uint32_t count = fvc[f];
        if (count < 3) {
            continue;
        }
        // (triangulated meshes have three; a non-triangulated one is fanned)
        for (uint32_t t = 1; t + 1 < count; ++t) {
            const std::size_t cornerIndices[3] = {faceStart[f], faceStart[f] + t, faceStart[f] + t + 1};
            // A corner outside the face-vertex list or the points (a damaged file): the
            // triangle is left out WHOLE — one corner skipped alone would shift every
            // later triangle of the zone by an index.
            bool sound = true;
            for (const std::size_t ci : cornerIndices) {
                sound = sound && ci < fvi.size() && fvi[ci] < np;
            }
            if (!sound) {
                continue;
            }
            for (const std::size_t ci : cornerIndices) {
                const uint32_t p = fvi[ci];
                const uint32_t nIndex = !haveNormals ? 0u : (nAttr.is_facevarying() ? corner(ci) : (nAttr.is_vertex() ? p : 0u));
                const uint32_t uvIndex = !haveUv ? 0u : (uvAttr->is_facevarying() ? corner(ci) : (uvAttr->is_vertex() ? p : 0u));
                const CornerKey key{p, nIndex, uvIndex};
                auto            it = corners.find(key);
                if (it == corners.end()) {
                    Vertex vert;
                    vert.pos = toWorldUnits(glm::vec3(toWorld * glm::vec4(toGlm(mesh.points[p]), 1.0f)));
                    glm::vec3 n(0.0f);
                    if (haveNormals) {
                        float nn[3];
                        if (readAttr(nAttr, nAttr.is_facevarying() ? corner(ci) : (nAttr.is_vertex() ? p : 0u), nn, 3)) {
                            n = toWorldDir(normalXform * glm::vec3(nn[0], nn[1], nn[2]));
                        }
                    }
                    const float len = glm::length(n);
                    vert.normal = len > 1e-12f ? n / len : glm::vec3(0.0f);
                    vert.uv = glm::vec2(0.0f);
                    if (haveUv) {
                        float uv[2];
                        if (readAttr(*uvAttr, uvAttr->is_facevarying() ? corner(ci) : (uvAttr->is_vertex() ? p : 0u), uv, 2)) {
                            vert.uv = glm::vec2(uv[0], 1.0f - uv[1]); // (USD's origin is the bottom-left)
                        }
                    }
                    vert.joints = pointJoints[p];
                    vert.weights = pointWeights[p];
                    it = corners.emplace(key, static_cast<uint32_t>(out.vertices.size())).first;
                    out.vertices.push_back(vert);
                }
                out.indices.push_back(it->second);
            }
        }
    }
    if (out.indices.size() < 3) {
        return;
    }
    fillMissingNormals(out);
    // The material: UsdPreviewSurface.
    startInterchangeMaterial(out);
    if (materialId >= 0 && static_cast<std::size_t>(materialId) < scene.materials.size()) {
        readUsdMaterial(scene, materialId, *textures, info, notedMaterialX, out);
    }
    model.meshes.push_back(std::move(out));
}

/// What follows the meshes: the file refused if it gave none, the unit rule once more, the step
/// every rigged reader ends with, the skinning mode.
ModelData UsdReader::finish() {
    if (model.meshes.empty()) {
        throw std::runtime_error("USD: the file holds no mesh");
    }

    // ---- UNITS, once more: a stage that says metres and stands a character 20 m tall and more
    // was written in centimetres (a converted rig whose scale sat on a prim the skeleton layer
    // does not carry): brought down by a hundred, as the glTF reader does (riggedimport.h).
    rescaleCentimetreRig(model, bones, info);

    // ---- FACING, CENTRE AND FLOOR, and the raw bones: the step every rigged reader shares.
    finishRiggedModel(model, bones, info);

    // UsdSkel is linear blend skinning.
    finishLinearSkinning(model, info, anySkinned, boneCount);
    return std::move(model);
}

} // namespace

ModelData UsdFigureImporter::load(const std::string& path, RiggedImportInfo* info) const {
    UsdReader reader(path, info);
    reader.open();
    reader.collectNodeTransforms();
    reader.buildSkeleton();
    reader.readMeshes();
    return reader.finish();
}

} // namespace pose
