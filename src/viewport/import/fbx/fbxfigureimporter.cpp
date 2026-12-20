// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file fbxfigureimporter.cpp
 * @brief The FBX figure reader (see fbxfigureimporter.h): ufbx -> ModelData.
 *
 * THE FOLDER: this file is the reader itself — a file opened, its skeleton chosen and placed at
 * the bind, its meshes skinned and read part by part, as the steps of one FbxReader;
 * fbxmaterial.{h,cpp} reads a material into the canonical one; fbxdetail.h is what the two
 * share. What the three rigged readers share is import/rigged/ (riggedskeleton.h while reading,
 * riggedimport.h after), import/texturefinder.h and import/materialfill.h.
 */

#include "fbxfigureimporter.h"

#include "fbxdetail.h"
#include "fbxmaterial.h"
#include "materialfill.h"
#include "riggedskeleton.h"

#include <ufbx.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pose {

using namespace fbx; // this reader's own helpers: fbxdetail.h, fbxmaterial.h

namespace {

namespace fs = std::filesystem;

glm::vec3 toGlm(const ufbx_vec3& v) {
    return glm::vec3(static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z));
}

glm::mat4 toGlm(const ufbx_matrix& m) {
    glm::mat4 r(1.0f);
    r[0] = glm::vec4(static_cast<float>(m.m00), static_cast<float>(m.m10), static_cast<float>(m.m20), 0.0f);
    r[1] = glm::vec4(static_cast<float>(m.m01), static_cast<float>(m.m11), static_cast<float>(m.m21), 0.0f);
    r[2] = glm::vec4(static_cast<float>(m.m02), static_cast<float>(m.m12), static_cast<float>(m.m22), 0.0f);
    r[3] = glm::vec4(static_cast<float>(m.m03), static_cast<float>(m.m13), static_cast<float>(m.m23), 1.0f);
    return r;
}

const char* axisName(ufbx_coordinate_axis a) {
    switch (a) {
    case UFBX_COORDINATE_AXIS_POSITIVE_X: return "+X";
    case UFBX_COORDINATE_AXIS_NEGATIVE_X: return "-X";
    case UFBX_COORDINATE_AXIS_POSITIVE_Y: return "+Y";
    case UFBX_COORDINATE_AXIS_NEGATIVE_Y: return "-Y";
    case UFBX_COORDINATE_AXIS_POSITIVE_Z: return "+Z";
    case UFBX_COORDINATE_AXIS_NEGATIVE_Z: return "-Z";
    default: return "?";
    }
}

/// One mesh's vertices at the bind (skinVertices): per logical vertex its influences (up to
/// four, normalized) and the matrix that puts the geometry at its BIND position in the world.
struct MeshSkin {
    std::vector<glm::uvec4> joints;
    std::vector<glm::vec4>  weights;
    std::vector<glm::mat4>  toWorld;
    bool                    skinned = false; ///< A skin deformer placed them (else the mesh rides one bone).
};

/// ONE FBX FILE BEING READ. The members are what the steps share — what were the locals of one
/// 670-line load() — and the steps run in this order: open, selectSkeleton, bindBones, readMeshes
/// (per mesh skinVertices, then readPart for each material part), finish.
struct FbxReader {
    FbxReader(const std::string& filePath, RiggedImportInfo* importInfo)
        : path(filePath), info(importInfo), textures(fs::path(filePath).parent_path()) {}
    ~FbxReader() {
        if (scene != nullptr) {
            ufbx_free_scene(scene);
        }
    }
    FbxReader(const FbxReader&) = delete;
    FbxReader& operator=(const FbxReader&) = delete;

    void      open();
    void      selectSkeleton();
    void      bindBones();
    void      readMeshes();
    void      readMesh(const ufbx_mesh* mesh);
    MeshSkin  skinVertices(const ufbx_mesh* mesh, const ufbx_node* inst, const ufbx_skin_deformer* skin);
    void      readPart(const ufbx_mesh* mesh, std::size_t pi, const MeshSkin& bind, std::vector<uint32_t>& tri, bool haveNormals, bool haveUv);
    ModelData finish();

    int       attachBone(const ufbx_node* node) const;
    glm::mat4 geometryAtBind(const ufbx_node* inst, int bone) const;

    const std::string& path;
    RiggedImportInfo*  info;            ///< The import's summary (may be null).
    ufbx_scene*        scene = nullptr; ///< The loaded file; freed with the reader.

    std::unordered_map<const ufbx_node*, const ufbx_skin_cluster*> clusterOf;  ///< The cluster that binds a bone (the first, if several skins do).
    std::unordered_map<const ufbx_node*, const ufbx_matrix*>       bindPoseOf; ///< A bone's matrix in the file's bind pose, where it lists one.
    std::vector<int>                                               tipOf;      ///< Per node: the pruned leaf child that marks its tip, or -1.

    std::vector<const ufbx_node*>             boneNodes;   ///< The skeleton: each bone's node, parents first ...
    std::vector<int>                          boneParent;  ///< ... its parent bone ...
    std::unordered_map<const ufbx_node*, int> boneIndexOf; ///< ... and back.
    int                                       boneCount = 0;
    std::vector<RawSkeletonBone>              bones;
    std::vector<glm::mat4>                    boneWorld;   ///< Each bone's BIND frame in the world.

    ModelData     model;
    TextureFinder textures;
    std::string   skinningMethod;
};

/// Loads the file through ufbx: metres, Y up, right-handed, the geometry converted with it.
void FbxReader::open() {
    ufbx_load_opts opts = {};
    opts.target_axes = ufbx_axes_right_handed_y_up;
    opts.target_unit_meters = 1.0;
    opts.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
    opts.generate_missing_normals = true;
    opts.ignore_animation = true;
    opts.load_external_files = false;
    opts.filename.data = path.c_str();
    opts.filename.length = path.size();

    ufbx_error  error;
    scene = ufbx_load_file(path.c_str(), &opts, &error);
    if (scene == nullptr) {
        char buffer[1024];
        ufbx_format_error(buffer, sizeof(buffer), &error);
        throw std::runtime_error(std::string("FBX: ") + buffer);
    }

    if (info != nullptr) {
        char axes[128];
        std::snprintf(axes, sizeof(axes), "up %s, front %s, right %s; unit %.4g m", axisName(scene->settings.axes.up),
                      axisName(scene->settings.axes.front), axisName(scene->settings.axes.right),
                      static_cast<double>(scene->settings.unit_meters));
        info->sourceAxes = axes;
    }
}

/// Which nodes are the skeleton's bones, and in what order.
void FbxReader::selectSkeleton() {
    // ---- THE SKELETON: the nodes that are bones (a bone attribute, or a skin cluster's target)
    // and their ancestors up to the scene root, in depth-first order with parents first.
    const std::size_t nodeCount = scene->nodes.count;
    std::vector<char> wanted(nodeCount, 0);
    for (std::size_t i = 0; i < nodeCount; ++i) {
        const ufbx_node* node = scene->nodes.data[i];
        if (node->bone != nullptr && !node->is_root) {
            wanted[i] = 1;
        }
    }
    for (std::size_t s = 0; s < scene->skin_deformers.count; ++s) {
        const ufbx_skin_deformer* skin = scene->skin_deformers.data[s];
        for (std::size_t c = 0; c < skin->clusters.count; ++c) {
            const ufbx_skin_cluster* cluster = skin->clusters.data[c];
            if (cluster->bone_node != nullptr && !cluster->bone_node->is_root) {
                wanted[cluster->bone_node->typed_id] = 1;
                clusterOf.emplace(cluster->bone_node, cluster);
            }
        }
    }
    for (std::size_t i = 0; i < nodeCount; ++i) {
        if (!wanted[i]) {
            continue;
        }
        for (const ufbx_node* p = scene->nodes.data[i]->parent; p != nullptr && !p->is_root; p = p->parent) {
            wanted[p->typed_id] = 1;
        }
    }
    // The nodes as a plain tree, and the steps every rigged reader shares (riggedskeleton.h): the
    // SKINLESS LEAVES pruned — here a bone no cluster binds and no wanted child hangs from, an
    // exporter's "_end" marker at a chain's tip, a leaf control — each kept as its parent's TIP,
    // and the bones in depth-first order with THE FIGURE'S TREE FIRST (of the root's children,
    // the one with the most wanted nodes below it).
    SkeletonTree tree(nodeCount);
    for (std::size_t i = 0; i < nodeCount; ++i) {
        const ufbx_node* node = scene->nodes.data[i];
        tree.parent[i] = node->parent != nullptr ? static_cast<int>(node->parent->typed_id) : -1;
        tree.children[i].reserve(node->children.count);
        for (std::size_t c = 0; c < node->children.count; ++c) {
            tree.children[i].push_back(static_cast<int>(node->children.data[c]->typed_id));
        }
    }
    std::vector<char> bound(nodeCount, 0);
    for (std::size_t i = 0; i < nodeCount; ++i) {
        bound[i] = clusterOf.count(scene->nodes.data[i]) != 0 ? 1 : 0;
    }
    std::vector<char> prunedLeaf;
    const int         pruned = pruneSkinlessLeaves(tree, bound, wanted, prunedLeaf);
    if (info != nullptr) {
        info->prunedLeaves += pruned;
    }
    tipOf = tipChildren(tree, wanted, prunedLeaf);
    for (std::size_t p = 0; p < scene->poses.count; ++p) {
        const ufbx_pose* pose = scene->poses.data[p];
        if (!pose->is_bind_pose) {
            continue;
        }
        for (std::size_t b = 0; b < pose->bone_poses.count; ++b) {
            const ufbx_bone_pose& bp = pose->bone_poses.data[b];
            if (bp.bone_node != nullptr) {
                bindPoseOf.emplace(bp.bone_node, &bp.bone_to_world);
            }
        }
    }
    const ufbx_node* root = scene->root_node;
    std::vector<int> tops;
    for (std::size_t c = 0; c < root->children.count; ++c) {
        tops.push_back(static_cast<int>(root->children.data[c]->typed_id));
    }
    std::vector<int> boneNodeIds;
    orderSkeleton(tops, tree, wanted, boneNodeIds, boneParent);
    for (std::size_t i = 0; i < boneNodeIds.size(); ++i) {
        const ufbx_node* node = scene->nodes.data[boneNodeIds[i]];
        boneNodes.push_back(node);
        boneIndexOf.emplace(node, static_cast<int>(i));
    }
}

/// Where each bone stands at the BIND, and where its tip lies.
void FbxReader::bindBones() {
    boneCount = static_cast<int>(boneNodes.size());
    bones.assign(boneNodes.size(), RawSkeletonBone());
    boneWorld.assign(boneNodes.size(), glm::mat4(1.0f));
    static const bool kBoneTrace = std::getenv("POSESTUDIO_FBX_BONE_TRACE") != nullptr; // where each bone's place came from
    for (int i = 0; i < boneCount; ++i) {
        const ufbx_node* node = boneNodes[static_cast<std::size_t>(i)];
        RawSkeletonBone& bone = bones[static_cast<std::size_t>(i)];
        glm::mat4        world = toGlm(node->node_to_world);
        const char*      source = "node";
        if (const auto it = clusterOf.find(node); it != clusterOf.end()) {
            world = toGlm(it->second->bind_to_world); // (what the skin is bound against)
            source = "cluster";
        } else if (const auto bp = bindPoseOf.find(node); bp != bindPoseOf.end()) {
            world = toGlm(*bp->second);
            source = "bind pose";
        } else if (boneParent[static_cast<std::size_t>(i)] >= 0) {
            // A bone no cluster binds and no bind pose lists RIDES ITS PARENT, as a marker does:
            // its offset in the parent's frame as the file stands, carried to the parent's bind.
            // Read at its own node_to_world it stood where the file's CURRENT pose put it — a
            // biped export whose feet are pointed in the saved pose had its clusterless toe bone,
            // the ball of the foot, 11cm under the floor at a bind whose skin rests on it
            // (2026-11-03): every floor phase read a joint 111mm through the floor.
            const int        p = boneParent[static_cast<std::size_t>(i)];
            const ufbx_node* parent = boneNodes[static_cast<std::size_t>(p)];
            const glm::mat4  local = glm::inverse(toGlm(parent->node_to_world)) * toGlm(node->node_to_world);
            world = boneWorld[static_cast<std::size_t>(p)] * local;
            source = "parent";
        }
        boneWorld[static_cast<std::size_t>(i)] = world;
        bone.name = toStd(node->name);
        bone.parent = boneParent[static_cast<std::size_t>(i)];
        bone.position = glm::vec3(world[3]);
        if (const int tip = tipOf[node->typed_id]; tip >= 0) {
            // The marker rides its parent: its offset in the parent's frame, carried to the bind.
            const glm::mat4 local = glm::inverse(toGlm(node->node_to_world)) * toGlm(scene->nodes.data[tip]->node_to_world);
            bone.tip = glm::vec3((world * local)[3]);
            bone.hasTip = true;
        }
        if (kBoneTrace) {
            const glm::vec3 own(toGlm(node->node_to_world)[3]);
            std::fprintf(stderr, "[fbx-bone] %3d %-28s %-9s at (%.3f %.3f %.3f) node (%.3f %.3f %.3f)%s\n", i, bone.name.c_str(), source,
                         bone.position.x, bone.position.y, bone.position.z, own.x, own.y, own.z, bone.hasTip ? " +tip" : "");
        }
    }
}

/// The bone a node hangs from — itself, or its nearest ancestor that is one; -1 where there is
/// none (a part beside the skeleton, which then rides the first bone from where the file has it).
int FbxReader::attachBone(const ufbx_node* node) const {
    for (const ufbx_node* n = node; n != nullptr && !n->is_root; n = n->parent) {
        if (const auto it = boneIndexOf.find(n); it != boneIndexOf.end()) {
            return it->second;
        }
    }
    return -1;
}

/// WHERE A RIGID PART STANDS AT THE BIND. The skeleton and the skinned vertices are placed at
/// the bind (above); a part that only hangs from a bone — eyeballs, teeth, an accessory — has
/// no bind of its own and stands where the file's CURRENT pose has its node. In a file saved
/// posed it must be carried with its bone: by the cluster's own definition a thing fixed to
/// bone b moves from the file's pose to the bind through bind(b) · node_to_world(b)⁻¹ (ufbx:
/// a skinned vertex is at node_to_world · geometry_to_bone now and bind_to_world ·
/// geometry_to_bone at the bind). Applied only where that carry is more than rounding, so a
/// file saved AT its bind — the two matrices then differ in their last bits — reads bit for
/// bit as it did.
glm::mat4 FbxReader::geometryAtBind(const ufbx_node* inst, int bone) const {
    const glm::mat4 inFile = toGlm(inst->geometry_to_world);
    if (bone < 0) {
        return inFile;
    }
    const glm::mat4 carry = boneWorld[static_cast<std::size_t>(bone)] *
                            glm::inverse(toGlm(boneNodes[static_cast<std::size_t>(bone)]->node_to_world));
    constexpr float kPosed = 1.0e-4f; // a tenth of a millimetre, six thousandths of a degree
    bool            posed = false;
    for (glm::length_t c = 0; c < 4; ++c) {
        for (glm::length_t r = 0; r < 4; ++r) {
            if (!std::isfinite(carry[c][r])) {
                return inFile; // (a bone node of no size: nothing to carry by)
            }
            posed = posed || std::abs(carry[c][r] - (c == r ? 1.0f : 0.0f)) > kPosed;
        }
    }
    return posed ? carry * inFile : inFile;
}

/// THE MESHES.
void FbxReader::readMeshes() {
    skinningMethod = boneCount > 0 ? "rigid" : "none";
    for (std::size_t mi = 0; mi < scene->meshes.count; ++mi) {
        const ufbx_mesh* mesh = scene->meshes.data[mi];
        if (mesh->instances.count == 0 || mesh->num_faces == 0) {
            continue;
        }
        readMesh(mesh);
    }
}

/// One mesh: its vertices placed at the bind, then one MeshData a material part.
void FbxReader::readMesh(const ufbx_mesh* mesh) {
    const ufbx_node*          inst = mesh->instances.data[0];
    const ufbx_skin_deformer* skin = mesh->skin_deformers.count > 0 ? mesh->skin_deformers.data[0] : nullptr;
    if (mesh->instances.count > 1 && info != nullptr) {
        info->notes.push_back("mesh '" + toStd(mesh->name) + "' is instanced " + std::to_string(mesh->instances.count) + " times: the first instance imported");
    }
    const MeshSkin bind = skinVertices(mesh, inst, skin);
    const bool     skinned = bind.skinned;
    if (info != nullptr) {
        (skinned ? info->skinnedMeshes : info->rigidMeshes) += 1;
    }
    // Per material part: a MeshData.
    std::vector<uint32_t>   tri(std::max<std::size_t>(3, mesh->max_face_triangles * 3));
    const bool              haveNormals = mesh->vertex_normal.exists;
    const bool              haveUv = mesh->vertex_uv.exists;
    const std::size_t       partCount = mesh->material_parts.count > 0 ? mesh->material_parts.count : 1;
    for (std::size_t pi = 0; pi < partCount; ++pi) {
        readPart(mesh, pi, bind, tri, haveNormals, haveUv);
    }
}

/// A mesh's vertices at the bind: skinned by its clusters, or riding the bone its node hangs from.
MeshSkin FbxReader::skinVertices(const ufbx_mesh* mesh, const ufbx_node* inst, const ufbx_skin_deformer* skin) {
    // Per logical vertex: the influences (up to four, normalized) and the matrix that puts the
    // geometry at its BIND position in the world (the clusters' bind matrices blended by weight).
    const std::size_t          nv = mesh->num_vertices;
    const int                  attach = attachBone(inst);
    const unsigned             rideBone = static_cast<unsigned>(std::max(0, attach));
    std::vector<glm::uvec4>    joints(nv, glm::uvec4(0));
    std::vector<glm::vec4>     weights(nv, glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
    std::vector<glm::mat4>     toWorld(nv, geometryAtBind(inst, attach));
    bool                       skinned = false;
    if (skin != nullptr && boneCount > 0) {
        if (skin->skinning_method == UFBX_SKINNING_METHOD_DUAL_QUATERNION) {
            skinningMethod = "dual quaternion";
        } else if (skinningMethod != "dual quaternion") {
            skinningMethod = "linear";
        }
        std::vector<glm::mat4> clusterToWorld(skin->clusters.count, glm::mat4(1.0f));
        std::vector<int>       clusterBone(skin->clusters.count, -1);
        for (std::size_t c = 0; c < skin->clusters.count; ++c) {
            const ufbx_skin_cluster* cluster = skin->clusters.data[c];
            clusterToWorld[c] = toGlm(cluster->bind_to_world) * toGlm(cluster->geometry_to_bone);
            if (const auto it = boneIndexOf.find(cluster->bone_node); it != boneIndexOf.end()) {
                clusterBone[c] = it->second;
            }
        }
        std::vector<SkinInfluence> infl;
        for (std::size_t v = 0; v < nv && v < skin->vertices.count; ++v) {
            const ufbx_skin_vertex& sv = skin->vertices.data[v];
            infl.clear();
            for (uint32_t k = 0; k < sv.num_weights; ++k) {
                const ufbx_skin_weight& sw = skin->weights.data[sv.weight_begin + k];
                if (sw.cluster_index >= skin->clusters.count || clusterBone[sw.cluster_index] < 0 || sw.weight <= 0.0) {
                    continue;
                }
                infl.push_back({clusterBone[sw.cluster_index], static_cast<float>(sw.weight), static_cast<int>(sw.cluster_index)});
            }
            if (infl.empty()) {
                joints[v] = glm::uvec4(rideBone);
                continue;
            }
            // (the heaviest four, normalized — riggedskeleton.h — and their bind matrices blended)
            const int kept = normalizeInfluences(infl.data(), static_cast<int>(infl.size()), joints[v], weights[v]);
            glm::mat4 blend(0.0f);
            for (int k = 0; k < kept; ++k) {
                const SkinInfluence& in = infl[static_cast<std::size_t>(k)];
                blend += clusterToWorld[static_cast<std::size_t>(in.source)] * in.weight;
            }
            toWorld[v] = blend;
        }
        skinned = true;
    } else if (boneCount > 0) {
        for (std::size_t v = 0; v < nv; ++v) {
            joints[v] = glm::uvec4(rideBone);
        }
    }
    return MeshSkin{std::move(joints), std::move(weights), std::move(toWorld), skinned};
}

/// One material part of a mesh into one MeshData (a material zone): its corners de-indexed into
/// render vertices, then its material. A part without a triangle is left out.
void FbxReader::readPart(const ufbx_mesh* mesh, std::size_t pi, const MeshSkin& bind, std::vector<uint32_t>& tri, bool haveNormals, bool haveUv) {
    const std::vector<glm::uvec4>& joints = bind.joints;
    const std::vector<glm::vec4>&  weights = bind.weights;
    const std::vector<glm::mat4>&  toWorld = bind.toWorld;
    const ufbx_mesh_part* part = mesh->material_parts.count > 0 ? &mesh->material_parts.data[pi] : nullptr;
    const ufbx_material*  mat = nullptr;
    if (part != nullptr && part->index < mesh->materials.count) {
        mat = mesh->materials.data[part->index];
    } else if (part == nullptr && mesh->materials.count > 0) {
        mat = mesh->materials.data[0];
    }
    MeshData out;
    out.normalsGenerated = mesh->generated_normals; // (the file had none: the import smooths by angle, smoothnormals.h)
    std::unordered_map<CornerKey, uint32_t, CornerKeyHash> corners;
    const std::size_t faceCount = part != nullptr ? part->num_faces : mesh->num_faces;
    for (std::size_t fi = 0; fi < faceCount; ++fi) {
        const uint32_t  faceIndex = part != nullptr ? part->face_indices.data[fi] : static_cast<uint32_t>(fi);
        const ufbx_face face = mesh->faces.data[faceIndex];
        if (face.num_indices < 3) {
            continue;
        }
        const uint32_t triangles = ufbx_triangulate_face(tri.data(), tri.size(), mesh, face);
        for (uint32_t t = 0; t < triangles * 3; ++t) {
            const uint32_t  index = tri[t];
            const uint32_t  v = mesh->vertex_indices.data[index];
            const CornerKey key{v, haveNormals ? mesh->vertex_normal.indices.data[index] : 0u,
                                haveUv ? mesh->vertex_uv.indices.data[index] : 0u};
            auto it = corners.find(key);
            if (it == corners.end()) {
                Vertex vert;
                const glm::mat4& m = toWorld[v];
                vert.pos = glm::vec3(m * glm::vec4(toGlm(mesh->vertex_position.values.data[mesh->vertex_position.indices.data[index]]), 1.0f));
                glm::vec3 n(0.0f, 1.0f, 0.0f);
                if (haveNormals) {
                    n = glm::mat3(m) * toGlm(mesh->vertex_normal.values.data[key.normal]);
                    const float len = glm::length(n);
                    n = len > 1e-12f ? n / len : glm::vec3(0.0f, 1.0f, 0.0f);
                }
                vert.normal = n;
                if (haveUv) {
                    const ufbx_vec2 uv = mesh->vertex_uv.values.data[key.uv];
                    vert.uv = glm::vec2(static_cast<float>(uv.x), 1.0f - static_cast<float>(uv.y)); // (V origin bottom-left -> top-left)
                } else {
                    vert.uv = glm::vec2(0.0f);
                }
                vert.joints = joints[v];
                vert.weights = weights[v];
                it = corners.emplace(key, static_cast<uint32_t>(out.vertices.size())).first;
                out.vertices.push_back(vert);
            }
            out.indices.push_back(it->second);
        }
    }
    if (out.indices.size() < 3) {
        return;
    }
    // The material: base color and maps from the PBR view of the material (ufbx unifies
    // the vendor materials), the classic FBX channels as the fallback.
    startInterchangeMaterial(out);
    if (mat != nullptr) {
        readFbxMaterial(mat, textures, info, out);
    }
    model.meshes.push_back(std::move(out));
}

/// What follows the meshes: the file refused if it gave none, the step every rigged reader ends
/// with, the skinning mode.
ModelData FbxReader::finish() {
    if (model.meshes.empty()) {
        throw std::runtime_error("FBX: the file holds no mesh");
    }

    // ---- FACING, CENTRE AND FLOOR, and the raw bones: the step every rigged reader shares.
    finishRiggedModel(model, bones, info);

    // The skinning method is the rig's: a file authored for linear blend skinning is blended
    // linearly in the viewport (MeshData::linearSkinning; the native figures stay dual quaternion).
    static const bool kForceDq = std::getenv("POSESTUDIO_FBX_DQ_SKINNING") != nullptr; // A/B: dual quaternions as before
    if (!kForceDq && skinningMethod == "linear") {
        for (MeshData& mesh : model.meshes) {
            mesh.linearSkinning = true;
        }
    }
    if (info != nullptr) {
        info->skinningMethod = skinningMethod;
    }
    return std::move(model);
}

} // namespace

ModelData FbxFigureImporter::load(const std::string& path, RiggedImportInfo* info) const {
    FbxReader reader(path, info);
    reader.open();
    reader.selectSkeleton();
    reader.bindBones();
    reader.readMeshes();
    return reader.finish();
}

} // namespace pose
