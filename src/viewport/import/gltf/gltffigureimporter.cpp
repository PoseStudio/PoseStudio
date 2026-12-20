// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file gltffigureimporter.cpp
 * @brief The glTF figure reader (see gltffigureimporter.h): cgltf -> ModelData.
 *
 * THE FOLDER: this file is the reader itself — a file opened, its skeleton chosen, its meshes
 * read primitive by primitive, as the steps of one GltfReader; gltfaccess.{h,cpp} is what every
 * read of the file's data goes through (the bounds cgltf does not check); gltfimages.{h,cpp}
 * where a texture's image comes from; gltfmaterial.{h,cpp} a material into the canonical one;
 * vrmhumanoid.{h,cpp} a VRM avatar's humanoid map; cgltf_impl.cpp compiles the library. What the
 * three rigged readers share is import/rigged/ (riggedskeleton.h while reading, riggedimport.h
 * after), import/texturefinder.h and import/materialfill.h.
 */

#include "gltffigureimporter.h"

#include "gltfaccess.h"
#include "gltfimages.h"
#include "gltfmaterial.h"
#include "materialfill.h"
#include "meshrepair.h"
#include "riggedskeleton.h"
#include "vrmhumanoid.h"

#include <cgltf.h>

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace pose {

using namespace gltf; // this reader's own helpers: gltfaccess.h, gltfimages.h, gltfmaterial.h, vrmhumanoid.h

namespace {

namespace fs = std::filesystem;

/// A node that carries a mesh, with what every primitive of the mesh is read by.
struct MeshNode {
    const cgltf_node* node;
    const cgltf_skin* skin;       ///< The node's skin, or null.
    glm::mat4         nodeWorld;  ///< Where a RIGID vertex of the mesh stands ...
    glm::mat3         nodeNormal; ///< ... and its normal.
    bool              skinned;    ///< The node has a skin and the file a skeleton.
    unsigned          rideBone;   ///< The bone a rigid vertex rides: the nearest bone at or above the node.
};

/// ONE glTF FILE BEING READ. The members are what the steps share — what were the locals of one
/// 720-line load() — and the steps run in this order: open, sceneTops, buildSkeleton, readMeshes
/// (readPrimitive for each primitive), finish.
struct GltfReader {
    GltfReader(const std::string& filePath, RiggedImportInfo* importInfo)
        : path(filePath), info(importInfo), textures(fs::path(filePath).parent_path()) {}
    ~GltfReader() {
        if (data != nullptr) {
            cgltf_free(data);
        }
    }
    GltfReader(const GltfReader&) = delete;
    GltfReader& operator=(const GltfReader&) = delete;

    void      open();
    void      sceneTops();
    void      buildSkeleton();
    void      readSpringChains(const cgltf_node* headNode);
    void      readMeshes();
    void      readPrimitive(const MeshNode& at, const cgltf_primitive& prim);
    ModelData finish();

    std::size_t nodeIndex(const cgltf_node* n) const { return static_cast<std::size_t>(n - data->nodes); }

    /// The bone a mesh node hangs from — itself, or its nearest ancestor that is one; the first
    /// bone where there is none.
    int attachBone(const cgltf_node* node) const {
        for (const cgltf_node* n = node; n != nullptr; n = n->parent) {
            if (const auto it = boneIndexOf.find(n); it != boneIndexOf.end()) {
                return it->second;
            }
        }
        return 0;
    }

    const std::vector<glm::mat4>& skinMatricesOf(const cgltf_skin* skin);

    const std::string& path;
    RiggedImportInfo*  info;           ///< The import's summary (may be null).
    cgltf_data*        data = nullptr; ///< The parsed file; freed with the reader.

    std::vector<const cgltf_node*> tops;      ///< The scene's top nodes.
    std::vector<const cgltf_node*> meshNodes; ///< The nodes that carry a mesh, in scene order.

    std::vector<const cgltf_node*>             boneNodes;   ///< The skeleton: each bone's node, parents first.
    std::unordered_map<const cgltf_node*, int> boneIndexOf; ///< ... and back.
    int                                        boneCount = 0;
    std::vector<RawSkeletonBone>               bones;

    ModelData     model;
    TextureFinder textures;
    bool          anySkinned = false;
    bool          notedMorphs = false, notedPoints = false, notedSecondSet = false;
    int           unreadable = 0; ///< Primitives left out because their data could not be read.
    /// Per skin, per joint: jointWorld · IBM (skinMatricesOf) — made once a skin, not once a primitive.
    std::unordered_map<const cgltf_skin*, std::vector<glm::mat4>> skinMatrices;
};

/// Parses the file, refuses what the reader cannot decode, loads the buffers.
void GltfReader::open() {
    cgltf_options options = {};
    cgltf_result  r = cgltf_parse_file(&options, path.c_str(), &data);
    if (r != cgltf_result_success) {
        throw std::runtime_error(std::string("glTF: ") + resultName(r));
    }

    // What the file REQUIRES that the reader has not got: compressed geometry, compressed textures.
    for (cgltf_size i = 0; i < data->extensions_required_count; ++i) {
        const char* ext = data->extensions_required[i];
        if (std::strcmp(ext, "KHR_draco_mesh_compression") == 0 || std::strcmp(ext, "EXT_meshopt_compression") == 0) {
            throw std::runtime_error(std::string("glTF: the file's meshes are compressed with ") + ext +
                                     ", which this reader does not decode; export it without mesh compression");
        }
        if (std::strcmp(ext, "KHR_texture_basisu") == 0) {
            throw std::runtime_error("glTF: the file's textures are Basis Universal (KHR_texture_basisu), which this reader does not decode; "
                                     "export it with PNG or JPEG textures");
        }
    }
    r = cgltf_load_buffers(&options, data, path.c_str());
    if (r != cgltf_result_success) {
        throw std::runtime_error(std::string("glTF: loading the buffers failed: ") + resultName(r));
    }
    if (info != nullptr) {
        info->sourceAxes = data->file_type == cgltf_file_type_glb ? "GLB container; metres, Y up" : "glTF JSON; metres, Y up";
    }
}

/// The scene's top nodes, and the nodes that carry a mesh.
void GltfReader::sceneTops() {
    // ---- THE SCENE'S TOP NODES (the default scene; the first; else every parentless node).
    const cgltf_scene* scene = data->scene != nullptr ? data->scene : (data->scenes_count > 0 ? &data->scenes[0] : nullptr);
    if (scene != nullptr) {
        for (cgltf_size i = 0; i < scene->nodes_count; ++i) {
            tops.push_back(scene->nodes[i]);
        }
    } else {
        for (cgltf_size i = 0; i < data->nodes_count; ++i) {
            if (data->nodes[i].parent == nullptr) {
                tops.push_back(&data->nodes[i]);
            }
        }
    }

    // The nodes that carry a mesh, in scene order.
    {
        std::vector<const cgltf_node*> stack(tops.rbegin(), tops.rend());
        while (!stack.empty()) {
            const cgltf_node* n = stack.back();
            stack.pop_back();
            if (n->mesh != nullptr) {
                meshNodes.push_back(n);
            }
            for (cgltf_size c = n->children_count; c-- > 0;) {
                stack.push_back(n->children[c]);
            }
        }
    }
}

/// The skeleton: which nodes are bones, in what order, where each stands.
void GltfReader::buildSkeleton() {
    // ---- THE SKELETON: every joint of every skin and their ancestors up to the top, in depth-first
    // order with parents first (the top with the most joints below it first: the figure's tree).
    // THE BIND IS THE NODES AS THE FILE STANDS: glTF keeps no bind pose apart from the skins'
    // inverse bind matrices, and exporters define those against different spaces (one against
    // the skin's world, another against the mesh node's local space); what every viewer shows at
    // the default pose is the vertices skinned by jointWorld · IBM with the joints where the
    // file's nodes put them, and that is what is read — a file whose nodes are saved posed
    // imports in that pose (its animation is not read).
    requireJointsInATree(data);
    std::vector<char> wanted(data->nodes_count, 0);
    std::vector<char> isJoint(data->nodes_count, 0);
    for (cgltf_size s = 0; s < data->skins_count; ++s) {
        const cgltf_skin& skin = data->skins[s];
        for (cgltf_size j = 0; j < skin.joints_count; ++j) {
            wanted[nodeIndex(skin.joints[j])] = 1;
            isJoint[nodeIndex(skin.joints[j])] = 1;
        }
    }
    for (cgltf_size i = 0; i < data->nodes_count; ++i) {
        if (!wanted[i]) {
            continue;
        }
        for (const cgltf_node* p = data->nodes[i].parent; p != nullptr; p = p->parent) {
            wanted[nodeIndex(p)] = 1;
        }
    }
    // The weight each joint carries, over every skinned mesh: a joint that carries none and no
    // wanted child hangs from is an exporter's end marker, not a joint (riggedskeleton.h — by
    // WEIGHT here and in the USD reader; the FBX reader asks whether a skin cluster names the bone).
    std::vector<double> jointWeightTotal(data->nodes_count, 0.0);
    for (cgltf_size i = 0; i < data->nodes_count; ++i) {
        const cgltf_node& node = data->nodes[i];
        if (node.mesh == nullptr || node.skin == nullptr) {
            continue;
        }
        for (cgltf_size pi = 0; pi < node.mesh->primitives_count; ++pi) {
            const cgltf_primitive& prim = node.mesh->primitives[pi];
            const cgltf_accessor*  jointsAcc = nullptr;
            const cgltf_accessor*  weightsAcc = nullptr;
            for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
                if (prim.attributes[a].index != 0) {
                    continue;
                }
                if (prim.attributes[a].type == cgltf_attribute_type_joints) {
                    jointsAcc = prim.attributes[a].data;
                } else if (prim.attributes[a].type == cgltf_attribute_type_weights) {
                    weightsAcc = prim.attributes[a].data;
                }
            }
            if (jointsAcc == nullptr || weightsAcc == nullptr) {
                continue;
            }
            const JointAttribute joints(jointsAcc, "skin joint");
            const FloatAttribute weights(weightsAcc, "skin weight");
            const cgltf_size     n = std::min(jointsAcc->count, weightsAcc->count);
            for (cgltf_size v = 0; v < n; ++v) {
                cgltf_uint j[4] = {0, 0, 0, 0};
                float      w[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                if (!joints.read(v, j) || !weights.read(v, w, 4)) {
                    continue;
                }
                for (int k = 0; k < 4; ++k) {
                    if (w[k] > 0.0f && j[k] < node.skin->joints_count) {
                        jointWeightTotal[nodeIndex(node.skin->joints[j[k]])] += w[k];
                    }
                }
            }
        }
    }
    // The nodes as a plain tree, and the steps every rigged reader shares (riggedskeleton.h): the
    // skinless leaves out, each kept as its parent's tip, the bones in depth-first order with the
    // figure's tree first.
    SkeletonTree tree(data->nodes_count);
    for (cgltf_size i = 0; i < data->nodes_count; ++i) {
        const cgltf_node& node = data->nodes[i];
        tree.parent[i] = node.parent != nullptr ? static_cast<int>(nodeIndex(node.parent)) : -1;
        tree.children[i].reserve(node.children_count);
        for (cgltf_size c = 0; c < node.children_count; ++c) {
            tree.children[i].push_back(static_cast<int>(nodeIndex(node.children[c])));
        }
    }
    std::vector<char> bound(data->nodes_count, 0);
    for (cgltf_size i = 0; i < data->nodes_count; ++i) {
        bound[i] = jointWeightTotal[i] > 0.0 ? 1 : 0;
    }
    std::vector<char> prunedLeaf;
    const int         pruned = pruneSkinlessLeaves(tree, bound, wanted, prunedLeaf);
    if (info != nullptr) {
        info->prunedLeaves += pruned;
    }
    const std::vector<int> tipOf = tipChildren(tree, wanted, prunedLeaf);
    std::vector<int>       topIndices;
    for (const cgltf_node* top : tops) {
        topIndices.push_back(static_cast<int>(nodeIndex(top)));
    }
    std::vector<int> boneNodeIndices;
    std::vector<int> boneParent;
    orderSkeleton(topIndices, tree, wanted, boneNodeIndices, boneParent);
    for (std::size_t i = 0; i < boneNodeIndices.size(); ++i) {
        const cgltf_node* node = &data->nodes[boneNodeIndices[i]];
        boneNodes.push_back(node);
        boneIndexOf.emplace(node, static_cast<int>(i));
    }
    boneCount = static_cast<int>(boneNodes.size());
    bones.assign(boneNodes.size(), RawSkeletonBone());
    static const bool kBoneTrace = std::getenv("POSESTUDIO_GLTF_BONE_TRACE") != nullptr;
    for (int i = 0; i < boneCount; ++i) {
        const cgltf_node* node = boneNodes[static_cast<std::size_t>(i)];
        RawSkeletonBone&  bone = bones[static_cast<std::size_t>(i)];
        const glm::mat4   world = worldOf(node);
        const char*       source = isJoint[nodeIndex(node)] ? "joint" : "node";
        bone.name = node->name != nullptr ? node->name : "";
        bone.parent = boneParent[static_cast<std::size_t>(i)];
        bone.position = glm::vec3(world[3]);
        if (const int tip = tipOf[nodeIndex(node)]; tip >= 0) {
            // (The marker's own place: here the bind IS the nodes as the file stands, so there is
            // nothing to carry it through — the FBX reader's carry to a separate bind pose, copied
            // here, only added an inverse that a zero-scaled joint turned into NaN.)
            bone.tip = glm::vec3(worldOf(&data->nodes[tip])[3]);
            bone.hasTip = true;
        }
        if (kBoneTrace) {
            std::fprintf(stderr, "[gltf-bone] %3d %-28s %-7s at (%.3f %.3f %.3f)%s\n", i, bone.name.c_str(), source, bone.position.x,
                         bone.position.y, bone.position.z, bone.hasTip ? " +tip" : "");
        }
    }
    // A VRM avatar's humanoid map names the bones outright: each mapped bone takes the rig
    // standard's name for its role here, ahead of the conformer (whose own, structural reading the
    // service then checks against the file's — a disagreement is logged, never silently taken).
    const cgltf_node* headNode = nullptr; // (the humanoid map's head: what the spring chains below hang from)
    {
        std::string avatar;
        const auto  humanoid = vrmHumanoidMap(data, avatar);
        if (!avatar.empty() && info != nullptr) {
            info->avatar = avatar;
        }
        int mapped = 0;
        for (const auto& [nodeIdx, standard] : humanoid) {
            if (standard == "head") {
                headNode = &data->nodes[nodeIdx];
            }
            const auto it = boneIndexOf.find(&data->nodes[nodeIdx]);
            if (it == boneIndexOf.end()) {
                continue; // (a mapped node no skin reaches and nothing hangs from: pruned, a tip)
            }
            bones[static_cast<std::size_t>(it->second)].name = standard;
            bones[static_cast<std::size_t>(it->second)].roleHint = standard;
            if (info != nullptr) {
                info->roleHints.emplace_back(it->second, standard);
            }
            ++mapped;
        }
        if (!avatar.empty() && info != nullptr) {
            info->notes.push_back("the avatar's humanoid map names " + std::to_string(mapped) + " bones");
        }
    }
    readSpringChains(headNode);
}

/// A VRM avatar's SPRING BONES (vrmSpringChains) as the model's chains: each chain's nodes as bone
/// indices, root first, for as long as each is a bone and the child of the one before — a node no
/// skin reaches and nothing hangs from (an end marker) is no bone, and the bone before it carries it
/// as its tip. A chain whose root has @p headNode above it hangs from the head (the hair reads those).
void GltfReader::readSpringChains(const cgltf_node* headNode) {
    int fromHead = 0;
    int others = 0;
    for (const VrmSpringChain& found : vrmSpringChains(data)) {
        ModelSpringChain chain;
        chain.name = found.name;
        chain.stiffness = found.stiffness;
        chain.gravity = found.gravity;
        chain.drag = found.drag;
        for (const cgltf_size n : found.nodes) {
            const cgltf_node* node = &data->nodes[n];
            const auto        it = boneIndexOf.find(node);
            if (it == boneIndexOf.end() || (!chain.bones.empty() && bones[static_cast<std::size_t>(it->second)].parent != chain.bones.back())) {
                // A node that is no bone, the child of the last bone: the end the file marked for the
                // strand (VRM 1.0 lists it as the chain's last joint) — that bone's tip, where it has
                // none (an end no skin reaches was never a candidate for the skeleton, so the pruning
                // above did not make it one).
                RawSkeletonBone* last = chain.bones.empty() ? nullptr : &bones[static_cast<std::size_t>(chain.bones.back())];
                if (it == boneIndexOf.end() && last != nullptr && !last->hasTip && node->parent == boneNodes[static_cast<std::size_t>(chain.bones.back())]) {
                    last->tip = glm::vec3(worldOf(node)[3]);
                    last->hasTip = true;
                }
                break;
            }
            chain.bones.push_back(it->second);
        }
        if (chain.bones.empty()) {
            continue;
        }
        for (const cgltf_node* up = data->nodes[found.nodes.front()].parent; up != nullptr && headNode != nullptr; up = up->parent) {
            if (up == headNode) {
                chain.fromHead = true;
                break;
            }
        }
        (chain.fromHead ? fromHead : others) += 1;
        model.springChains.push_back(std::move(chain));
    }
    if ((fromHead > 0 || others > 0) && info != nullptr) {
        info->notes.push_back("the avatar's spring bones: " + std::to_string(fromHead) + " chain(s) hang from the head, " +
                              std::to_string(others) + " from elsewhere");
    }
}

/// Per joint of a skin: jointWorld · IBM — what puts a vertex bound to that joint where the
/// file's nodes stand (the bind, see buildSkeleton). The inverse bind accessor has been checked
/// by the caller (requireReadable). One that is not an array of 4x4 matrices is no inverse bind
/// (the format allows nothing else there) and reads as the identity, as a missing one does:
/// cgltf's reader fills as many floats as the accessor's type HAS and reports success, so a
/// VEC4 accessor read as a matrix would leave twelve of the sixteen unset.
const std::vector<glm::mat4>& GltfReader::skinMatricesOf(const cgltf_skin* skin) {
    const auto known = skinMatrices.find(skin);
    if (known != skinMatrices.end()) {
        return known->second;
    }
    std::vector<glm::mat4>& mats = skinMatrices[skin];
    mats.resize(skin->joints_count, glm::mat4(1.0f));
    const cgltf_accessor* inverseBinds = skin->inverse_bind_matrices;
    const bool            areMatrices = inverseBinds != nullptr && inverseBinds->type == cgltf_type_mat4;
    for (cgltf_size k = 0; k < skin->joints_count; ++k) {
        float     ibm[16] = {};
        glm::mat4 inverseBind(1.0f);
        if (areMatrices && readFloats(inverseBinds, k, ibm, 16)) {
            inverseBind = glm::make_mat4(ibm);
        }
        mats[k] = worldOf(skin->joints[k]) * inverseBind;
    }
    return mats;
}

/// THE MESHES: every node that carries one, in scene order.
void GltfReader::readMeshes() {
    for (const cgltf_node* node : meshNodes) {
        const cgltf_mesh* mesh = node->mesh;
        const cgltf_skin* skin = node->skin;
        const glm::mat4   nodeWorld = worldOf(node);
        const glm::mat3   nodeNormal = glm::inverseTranspose(glm::mat3(nodeWorld));
        const bool        skinned = skin != nullptr && boneCount > 0;
        if (info != nullptr) {
            (skinned ? info->skinnedMeshes : info->rigidMeshes) += 1;
        }
        anySkinned = anySkinned || skinned;
        const unsigned rideBone = static_cast<unsigned>(attachBone(node));
        const MeshNode at{node, skin, nodeWorld, nodeNormal, skinned, rideBone};
        for (cgltf_size pi = 0; pi < mesh->primitives_count; ++pi) {
            readPrimitive(at, mesh->primitives[pi]);
        }
    }
}

/// One primitive of a mesh node into one MeshData (a material zone): its material, its vertices
/// placed where the file's nodes stand, its triangles. A primitive that holds nothing this
/// reader draws, or whose data cannot be read, is left out.
void GltfReader::readPrimitive(const MeshNode& at, const cgltf_primitive& prim) {
    const cgltf_skin* skin = at.skin;
    const glm::mat4&  nodeWorld = at.nodeWorld;
    const glm::mat3&  nodeNormal = at.nodeNormal;
    const bool        skinned = at.skinned;
    const unsigned    rideBone = at.rideBone;
    if (prim.type != cgltf_primitive_type_triangles && prim.type != cgltf_primitive_type_triangle_strip &&
        prim.type != cgltf_primitive_type_triangle_fan) {
        if (info != nullptr && !notedPoints) {
            info->notes.push_back("points and lines are not imported");
            notedPoints = true;
        }
        return;
    }
    if (prim.targets_count > 0 && info != nullptr && !notedMorphs) {
        info->notes.push_back("morph targets are not read");
        notedMorphs = true;
    }
    // The material first: which UV set its base map samples decides the texcoords read.
    MeshData out;
    startInterchangeMaterial(out);
    int uvSet = 0;
    if (prim.material != nullptr) {
        readGltfMaterial(prim.material, textures, info, out, uvSet);
    }
    // The attributes.
    const cgltf_accessor* posAcc = nullptr;
    const cgltf_accessor* normAcc = nullptr;
    const cgltf_accessor* uvAcc = nullptr;
    const cgltf_accessor* uv0Acc = nullptr;
    const cgltf_accessor* jointsAcc = nullptr;
    const cgltf_accessor* weightsAcc = nullptr;
    for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
        const cgltf_attribute& attr = prim.attributes[a];
        switch (attr.type) {
        case cgltf_attribute_type_position: posAcc = attr.data; break;
        case cgltf_attribute_type_normal: normAcc = attr.data; break;
        case cgltf_attribute_type_texcoord:
            if (attr.index == uvSet) {
                uvAcc = attr.data;
            }
            if (attr.index == 0) {
                uv0Acc = attr.data;
            }
            break;
        case cgltf_attribute_type_joints:
            if (attr.index == 0) {
                jointsAcc = attr.data;
            } else if (info != nullptr && !notedSecondSet) {
                info->notes.push_back("only the first four skin influences per vertex are read (JOINTS_1 and up are ignored)");
                notedSecondSet = true;
            }
            break;
        case cgltf_attribute_type_weights:
            if (attr.index == 0) {
                weightsAcc = attr.data;
            }
            break;
        default: break;
        }
    }
    if (uvAcc == nullptr) {
        uvAcc = uv0Acc;
    }
    if (posAcc == nullptr || posAcc->count == 0) {
        return;
    }
    if (!hasData(posAcc)) {
        // NOTHING TO READ where the positions should be: geometry compressed by an
        // extension the file uses without declaring it required (refused by name, as a
        // required one is above), or an accessor with no data at all — which read as
        // zeros and came in as triangles collapsed onto one point.
        if (prim.has_draco_mesh_compression) {
            throw std::runtime_error("glTF: the file's meshes are compressed with KHR_draco_mesh_compression, which this reader does not "
                                     "decode; export it without mesh compression");
        }
        if (posAcc->buffer_view != nullptr && posAcc->buffer_view->has_meshopt_compression) {
            throw std::runtime_error("glTF: the file's meshes are compressed with EXT_meshopt_compression, which this reader does not "
                                     "decode; export it without mesh compression");
        }
        ++unreadable;
        return;
    }
    const bool primSkinned = skinned && jointsAcc != nullptr && weightsAcc != nullptr;
    // Every accessor read below, checked against its buffer first (see spanInBuffer).
    const FloatAttribute positions(posAcc, "vertex position");
    const FloatAttribute normals(normAcc, "vertex normal");
    const FloatAttribute uvs(uvAcc, "texture coordinate");
    const JointAttribute skinJoints(primSkinned ? jointsAcc : nullptr, "skin joint");
    const FloatAttribute skinWeights(primSkinned ? weightsAcc : nullptr, "skin weight");
    requireReadable(prim.indices, "index");
    if (primSkinned) {
        requireReadable(skin->inverse_bind_matrices, "inverse bind matrix");
    }
    // Per joint of the skin: jointWorld · IBM — what puts a vertex bound to that joint
    // where the file's nodes stand (the bind, see the skeleton above).
    static const std::vector<glm::mat4> kNoSkin;
    const std::vector<glm::mat4>&       skinMats = primSkinned ? skinMatricesOf(skin) : kNoSkin;
    // THE TRIANGLES FIRST: the indices as given, or sequential; strips and fans unrolled into a
    // triangle list. They say which of the accessors' vertices this primitive USES.
    std::vector<uint32_t> raw;
    if (prim.indices != nullptr) {
        raw.resize(prim.indices->count);
        if (cgltf_accessor_unpack_indices(prim.indices, raw.data(), sizeof(uint32_t), raw.size()) != raw.size()) {
            ++unreadable; // (index data that is not there, or sparse: zeros would be read)
            return;
        }
    } else {
        raw.resize(posAcc->count);
        for (std::size_t i = 0; i < raw.size(); ++i) {
            raw[i] = static_cast<uint32_t>(i);
        }
    }
    const auto valid = [&](uint32_t i) { return i < posAcc->count; };
    if (prim.type == cgltf_primitive_type_triangles) {
        out.indices.reserve(raw.size());
        for (std::size_t i = 0; i + 2 < raw.size(); i += 3) {
            if (valid(raw[i]) && valid(raw[i + 1]) && valid(raw[i + 2])) {
                out.indices.insert(out.indices.end(), {raw[i], raw[i + 1], raw[i + 2]});
            }
        }
    } else if (prim.type == cgltf_primitive_type_triangle_strip) {
        for (std::size_t i = 0; i + 2 < raw.size(); ++i) {
            const uint32_t a = raw[i], b = raw[i + 1], c = raw[i + 2];
            if (!valid(a) || !valid(b) || !valid(c)) {
                continue;
            }
            if (i % 2 == 0) {
                out.indices.insert(out.indices.end(), {a, b, c});
            } else {
                out.indices.insert(out.indices.end(), {b, a, c});
            }
        }
    } else {
        for (std::size_t i = 1; i + 1 < raw.size(); ++i) {
            if (valid(raw[0]) && valid(raw[i]) && valid(raw[i + 1])) {
                out.indices.insert(out.indices.end(), {raw[0], raw[i], raw[i + 1]});
            }
        }
    }
    if (out.indices.size() < 3) {
        return;
    }
    // ONLY THE VERTICES THE TRIANGLES NAME ARE READ. An exporter that keeps one vertex buffer a
    // mesh and gives each material a primitive with an index list of its own hands every
    // primitive the SAME accessors: read whole, each of a face's six primitives carried all its
    // ten thousand vertices — skinned, baked, uploaded, and counted six times over by whatever
    // measures the body by its skin. The kept vertices stay in the file's order (a primitive
    // that names every vertex of its accessors comes out exactly as it did), the indices follow.
    constexpr uint32_t    kUnused = 0xffffffffu;
    std::vector<uint32_t> newIndex(posAcc->count, kUnused);
    for (const uint32_t i : out.indices) {
        newIndex[i] = 0;
    }
    uint32_t usedCount = 0;
    for (uint32_t& slot : newIndex) {
        if (slot != kUnused) {
            slot = usedCount++;
        }
    }
    if (usedCount != posAcc->count) {
        for (uint32_t& i : out.indices) {
            i = newIndex[i];
        }
    }
    out.vertices.resize(usedCount);
    for (cgltf_size v = 0; v < posAcc->count; ++v) {
        if (newIndex[v] == kUnused) {
            continue;
        }
        Vertex& vert = out.vertices[newIndex[v]];
        float   p[3] = {0.0f, 0.0f, 0.0f};
        positions.read(v, p, 3);
        glm::vec3 pos(p[0], p[1], p[2]);
        glm::vec3 n(0.0f);
        if (normAcc != nullptr && v < normAcc->count) {
            float nn[3] = {0.0f, 0.0f, 0.0f};
            normals.read(v, nn, 3);
            n = glm::vec3(nn[0], nn[1], nn[2]);
        }
        vert.joints = glm::uvec4(rideBone);
        vert.weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
        glm::mat4 toWorld = nodeWorld;
        bool      blended = false;
        if (primSkinned && v < jointsAcc->count && v < weightsAcc->count) {
            cgltf_uint j[4] = {0, 0, 0, 0};
            float      w[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            skinJoints.read(v, j);
            skinWeights.read(v, w, 4);
            SkinInfluence infl[4];
            int           count = 0;
            for (int k = 0; k < 4; ++k) {
                if (w[k] <= 0.0f || j[k] >= skin->joints_count) {
                    continue;
                }
                const auto it = boneIndexOf.find(skin->joints[j[k]]);
                if (it == boneIndexOf.end()) {
                    continue;
                }
                infl[count++] = {it->second, w[k], static_cast<int>(j[k])};
            }
            if (count > 0) {
                // (the heaviest four, normalized — riggedskeleton.h — and their matrices blended)
                const int kept = normalizeInfluences(infl, count, vert.joints, vert.weights);
                glm::mat4 blend(0.0f);
                for (int k = 0; k < kept; ++k) {
                    blend += skinMats[static_cast<std::size_t>(infl[k].source)] * infl[k].weight;
                }
                toWorld = blend;
                blended = true;
            }
        }
        // (a skinned vertex through its joints' bind matrices, a rigid one through its
        // node's transform; a skinned mesh's vertex no joint weighs rides the mesh node)
        pos = glm::vec3(toWorld * glm::vec4(pos, 1.0f));
        n = (blended ? glm::inverseTranspose(glm::mat3(toWorld)) : nodeNormal) * n;
        const float len = glm::length(n);
        vert.pos = pos;
        vert.normal = len > 1e-12f ? n / len : glm::vec3(0.0f);
        if (uvAcc != nullptr && v < uvAcc->count) {
            float uv[2] = {0.0f, 0.0f};
            uvs.read(v, uv, 2);
            vert.uv = glm::vec2(uv[0], uv[1]); // (glTF's origin is the top-left, as the renderer's)
        } else {
            vert.uv = glm::vec2(0.0f);
        }
    }
    fillMissingNormals(out);
    model.meshes.push_back(std::move(out));
}

/// What follows the meshes: the file refused if it gave none, the unit rule, the step every
/// rigged reader ends with, the skinning mode.
ModelData GltfReader::finish() {
    if (model.meshes.empty()) {
        throw std::runtime_error(unreadable > 0 ? "glTF: the file's meshes carry no vertex or index data this reader can read (it is missing, or "
                                                  "compressed by an extension that is not decoded)"
                                                : "glTF: the file holds no triangle mesh");
    }
    if (unreadable > 0 && info != nullptr) {
        info->notes.push_back(std::to_string(unreadable) + " mesh part(s) without readable vertex or index data were left out");
    }

    // ---- UNITS: glTF is metres by definition, but an export in centimetres happens; a character
    // 20 m tall and more is one, and is brought down by a hundred (riggedimport.h).
    rescaleCentimetreRig(model, bones, info);

    // ---- FACING, CENTRE AND FLOOR, and the raw bones: the step every rigged reader shares.
    finishRiggedModel(model, bones, info);

    // glTF skins are linear blend skinning by definition.
    finishLinearSkinning(model, info, anySkinned, boneCount);
    return std::move(model);
}

} // namespace

ModelData GltfFigureImporter::load(const std::string& path, RiggedImportInfo* info) const {
    GltfReader reader(path, info);
    reader.open();
    reader.sceneTops();
    reader.buildSkeleton();
    reader.readMeshes();
    return reader.finish();
}

} // namespace pose
