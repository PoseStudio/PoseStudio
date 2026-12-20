// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_gltf.cpp
 * @brief The import check's group for the glTF reader (import/gltf/): a small skinned figure — a
 *        leg of four joints with a strip of skin — written here as glTF JSON with its buffer in a
 *        data URI (and once as a GLB container), read back vertex by vertex and bone by bone; and
 *        the same file with one field damaged at a time, each of which the reader must refuse
 *        with a message, or repair, and never read out of bounds.
 */

#include "checks.h"

#include "gltffigureimporter.h"
#include "modeldata.h"
#include "riggedimport.h"

#include <glm/glm.hpp>

#include <cmath>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

using namespace pose;

namespace importcheck {

namespace {

using Bytes = std::vector<std::uint8_t>;

// glTF's component types and what this file's helpers store with them.
constexpr int kUByte = 5121;
constexpr int kUShort = 5123;
constexpr int kUInt = 5125;
constexpr int kFloat = 5126;

/// A glTF file in the making: ONE binary buffer its accessors point into, the lists of its JSON
/// objects as text, and the hooks a damaged variant alters before the file is written.
struct GltfFile {
    Bytes                    buffer;
    std::vector<std::string> views;
    std::vector<std::string> accessors;
    std::string              nodes;     ///< the "nodes" array's content
    std::string              rest;      ///< further top-level members ("meshes": ..., "skins": ...), each ending in a comma
    std::string              asset = "\"asset\":{\"version\":\"2.0\"}";

    /// Appends @p bytes to the buffer (aligned to four) and returns the index of a view on them.
    int view(const Bytes& bytes) {
        while (buffer.size() % 4 != 0) {
            buffer.push_back(0);
        }
        views.push_back("{\"buffer\":0,\"byteOffset\":" + std::to_string(buffer.size()) + ",\"byteLength\":" + std::to_string(bytes.size()) + "}");
        buffer.insert(buffer.end(), bytes.begin(), bytes.end());
        return static_cast<int>(views.size()) - 1;
    }

    /// An accessor written out as given, and its index.
    int accessor(const std::string& json) {
        accessors.push_back(json);
        return static_cast<int>(accessors.size()) - 1;
    }

    /// An accessor of @p count elements of @p type over a new view of @p bytes.
    int accessor(const Bytes& bytes, int componentType, const char* type, std::size_t count) {
        return accessor("{\"bufferView\":" + std::to_string(view(bytes)) + ",\"componentType\":" + std::to_string(componentType) + ",\"count\":" +
                        std::to_string(count) + ",\"type\":\"" + type + "\"}");
    }

    int floats(const std::vector<float>& values, const char* type, int components) {
        Bytes bytes;
        for (float v : values) {
            putF32(bytes, v);
        }
        return accessor(bytes, kFloat, type, values.size() / static_cast<std::size_t>(components));
    }

    int ushorts(const std::vector<int>& values, const char* type, int components) {
        Bytes bytes;
        for (int v : values) {
            putU16(bytes, static_cast<std::uint16_t>(v));
        }
        return accessor(bytes, kUShort, type, values.size() / static_cast<std::size_t>(components));
    }

    int ubytes(const std::vector<int>& values, const char* type, int components) {
        Bytes bytes;
        for (int v : values) {
            putU8(bytes, static_cast<std::uint8_t>(v));
        }
        return accessor(bytes, kUByte, type, values.size() / static_cast<std::size_t>(components));
    }

    static std::string list(const std::vector<std::string>& items) {
        std::string out;
        for (std::size_t i = 0; i < items.size(); ++i) {
            out += (i > 0 ? "," : "") + items[i];
        }
        return out;
    }

    /// The JSON, the buffer as a data URI (or, for a GLB, with no URI: the container's binary chunk).
    std::string json(bool glb = false) const {
        std::string out = "{" + asset + "," + rest;
        out += "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[" + nodes + "],";
        out += "\"accessors\":[" + list(accessors) + "],\"bufferViews\":[" + list(views) + "],";
        out += "\"buffers\":[{\"byteLength\":" + std::to_string(buffer.size());
        if (!glb) {
            out += ",\"uri\":\"data:application/octet-stream;base64," + base64(buffer) + "\"";
        }
        out += "}]}";
        return out;
    }

    /// The file as a GLB container: the header, the JSON chunk (padded with spaces), the binary chunk.
    Bytes glb() const {
        std::string text = json(true);
        while (text.size() % 4 != 0) {
            text.push_back(' ');
        }
        Bytes bin = buffer;
        while (bin.size() % 4 != 0) {
            bin.push_back(0);
        }
        Bytes out;
        putU32(out, 0x46546c67u); // "glTF"
        putU32(out, 2);
        putU32(out, static_cast<std::uint32_t>(12 + 8 + text.size() + 8 + bin.size()));
        putU32(out, static_cast<std::uint32_t>(text.size()));
        putU32(out, 0x4e4f534au); // "JSON"
        out.insert(out.end(), text.begin(), text.end());
        putU32(out, static_cast<std::uint32_t>(bin.size()));
        putU32(out, 0x004e4942u); // "BIN"
        out.insert(out.end(), bin.begin(), bin.end());
        return out;
    }
};

std::string number(float v) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.9g", static_cast<double>(v));
    return text;
}

/// What a variant of the leg changes.
struct LegOptions {
    float       scale = 1.0f;               ///< every length of the file times this (a file in centimetres: 100)
    float       kneeAside = 0.0f;           ///< the knee's NODE moved this far along x, its inverse bind left: a file saved posed
    const char* inverseBindType = "MAT4";   ///< the inverse bind accessor's type
    std::string extensions;                 ///< a top-level "extensions": {...}, member, ending in a comma
    std::string material;                   ///< "materials" / "textures" / "images" members, each ending in a comma
    bool        selfAncestor = false;       ///< two further nodes that name each other as children, one of them a joint of the skin
    std::function<void(GltfFile&)> damage;  ///< run on the finished file, before it is written
};

/// THE LEG. Nodes: 0 "root" (the scene's top) > 1 "pelvis" at height 1 > 2 "knee" half way down
/// > 4 "knee_end" (a skinless end marker), and 3 "other" beside the knee; 5 "body" carries the
/// mesh and the skin. The skin's joints are nodes 1, 2, 3, 4 with inverse bind matrices that are
/// the inverses of where the joints stand, so the mesh's positions are the world's. The mesh: a
/// strip of six vertices down the leg — two at the pelvis, two at the knee, two at the floor
/// bound three quarters to the knee and a quarter to "other" — in four triangles.
/// Accessors: 0 positions, 1 normals, 2 texture coordinates, 3 joints, 4 weights, 5 indices,
/// 6 inverse bind matrices.
GltfFile leg(const LegOptions& o = LegOptions()) {
    const float s = o.scale;
    GltfFile    f;
    f.floats({-0.1f * s, 1.0f * s, 0.0f, 0.1f * s, 1.0f * s, 0.0f, -0.1f * s, 0.5f * s, 0.0f,
              0.1f * s, 0.5f * s, 0.0f, -0.1f * s, 0.0f, 0.0f, 0.1f * s, 0.0f, 0.0f}, "VEC3", 3);
    f.floats({0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1}, "VEC3", 3);
    f.floats({0, 0, 1, 0, 0, 0.5f, 1, 0.5f, 0, 1, 1, 1}, "VEC2", 2);
    f.ubytes({0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 2, 0, 0, 1, 2, 0, 0}, "VEC4", 4);
    f.floats({1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0.75f, 0.25f, 0, 0, 0.75f, 0.25f, 0, 0}, "VEC4", 4);
    f.ushorts({0, 2, 1, 1, 2, 3, 2, 4, 3, 3, 4, 5}, "SCALAR", 1);
    // The inverse binds, column-major: a translation by minus the joint's place.
    const glm::vec3    joints[4] = {glm::vec3(0.0f, 1.0f, 0.0f) * s, glm::vec3(0.0f, 0.5f, 0.0f) * s, glm::vec3(0.2f, 0.5f, 0.0f) * s,
                                    glm::vec3(0.0f, 0.0f, 0.1f) * s};
    std::vector<float> inverseBinds;
    for (const glm::vec3& j : joints) {
        const float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -j.x, -j.y, -j.z, 1};
        inverseBinds.insert(inverseBinds.end(), m, m + 16);
    }
    if (std::strcmp(o.inverseBindType, "MAT4") == 0) {
        f.floats(inverseBinds, "MAT4", 16);
    } else {
        f.floats(inverseBinds, o.inverseBindType, 4); // (sixteen "vectors": as many elements as a reader may ask for)
    }
    f.nodes = "{\"name\":\"root\",\"children\":[1,5]},"
              "{\"name\":\"pelvis\",\"translation\":[0," + number(1.0f * s) + ",0],\"children\":[2,3]},"
              "{\"name\":\"knee\",\"translation\":[" + number(o.kneeAside * s) + "," + number(-0.5f * s) + ",0],\"children\":[4]},"
              "{\"name\":\"other\",\"translation\":[" + number(0.2f * s) + "," + number(-0.5f * s) + ",0]},"
              "{\"name\":\"knee_end\",\"translation\":[0," + number(-0.5f * s) + "," + number(0.1f * s) + "]},"
              "{\"name\":\"body\",\"mesh\":0,\"skin\":0}";
    if (o.selfAncestor) {
        // (Each is the other's only parent, so the parser's one-parent rule passes them, and no
        // walk down from the scene meets them: only a walk UP from a joint does.)
        f.nodes += ",{\"name\":\"ring_a\",\"children\":[7]},{\"name\":\"ring_b\",\"children\":[6]}";
    }
    f.rest = o.extensions + o.material +
             "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2,\"JOINTS_0\":3,\"WEIGHTS_0\":4},\"indices\":5" +
             (o.material.empty() ? "" : ",\"material\":0") + "}]}],"
             "\"skins\":[{\"joints\":[1,2,3,4" + std::string(o.selfAncestor ? ",6" : "") + "],\"inverseBindMatrices\":6}],";
    if (o.damage) {
        o.damage(f);
    }
    return f;
}

/// Reads the leg written under @p name; a refusal fails the check @p what and returns false.
bool readLeg(const char* name, const GltfFile& file, ModelData& model, RiggedImportInfo& info, const std::string& what) {
    try {
        model = GltfFigureImporter().load(writeText(std::string("gltf/") + name, file.json()), &info);
        return true;
    } catch (const std::exception& e) {
        fail(what, e.what());
        return false;
    }
}

const ModelBone* boneNamed(const ModelData& model, const char* name) {
    for (const ModelBone& b : model.bones) {
        if (b.name == name) {
            return &b;
        }
    }
    return nullptr;
}

int boneIndex(const ModelData& model, const char* name) {
    for (std::size_t i = 0; i < model.bones.size(); ++i) {
        if (model.bones[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

glm::vec3 placeOf(const ModelBone& bone) {
    return glm::vec3(bone.bindGlobal[3]);
}

bool has(const std::vector<std::string>& notes, const char* words) {
    for (const std::string& n : notes) {
        if (n.find(words) != std::string::npos) {
            return true;
        }
    }
    return false;
}

void checkLeg() {
    ModelData        model;
    RiggedImportInfo info;
    if (!readLeg("leg.gltf", leg(), model, info, "gltf: a skinned leg is read")) {
        return;
    }
    check(model.meshes.size() == 1 && model.meshes[0].vertices.size() == 6 && model.meshes[0].indices.size() == 12, "gltf: a skinned leg is read: six vertices, four triangles");
    check(model.bones.size() == 4 && info.bones == 4 && info.prunedLeaves == 1 && info.skinnedMeshes == 1,
          "gltf: its skeleton is the joints that carry skin and their ancestors (the end marker left out)");
    const ModelBone* pelvis = boneNamed(model, "pelvis");
    const ModelBone* knee = boneNamed(model, "knee");
    if (pelvis == nullptr || knee == nullptr || boneNamed(model, "root") == nullptr || boneNamed(model, "other") == nullptr) {
        fail("gltf: the bones carry their nodes' names", "a bone is missing");
        return;
    }
    check(model.bones[0].name == "root" && model.bones[0].parent == -1 && pelvis->parent == 0 && knee->parent == boneIndex(model, "pelvis"),
          "gltf: the bones come parents first, each naming its parent");
    check(glm::length(placeOf(*pelvis) - glm::vec3(0.0f, 1.0f, 0.0f)) < 1e-6f && glm::length(placeOf(*knee) - glm::vec3(0.0f, 0.5f, 0.0f)) < 1e-6f,
          "gltf: a bone stands where its node stands");
    check(knee->hasTip && glm::length(knee->tip - glm::vec3(0.0f, 0.0f, 0.1f)) < 1e-6f && !pelvis->hasTip, "gltf: the end marker is its parent's tip");
    const MeshData& mesh = model.meshes[0];
    check(glm::length(mesh.vertices[0].pos - glm::vec3(-0.1f, 1.0f, 0.0f)) < 1e-6f && glm::length(mesh.vertices[5].pos - glm::vec3(0.1f, 0.0f, 0.0f)) < 1e-6f,
          "gltf: the vertices stand where the file's nodes put them");
    const unsigned kneeBone = static_cast<unsigned>(boneIndex(model, "knee"));
    const unsigned otherBone = static_cast<unsigned>(boneIndex(model, "other"));
    check(mesh.vertices[0].joints == glm::uvec4(static_cast<unsigned>(boneIndex(model, "pelvis"))) && mesh.vertices[0].weights == glm::vec4(1.0f, 0.0f, 0.0f, 0.0f),
          "gltf: a vertex bound to one joint names that bone in every slot");
    check(mesh.vertices[4].joints == glm::uvec4(kneeBone, otherBone, kneeBone, kneeBone) && mesh.vertices[4].weights == glm::vec4(0.75f, 0.25f, 0.0f, 0.0f),
          "gltf: a vertex of two joints carries both, the heavier first");
    check(mesh.linearSkinning && info.skinningMethod == "linear", "gltf: a skinned file is blended linearly");
    check(std::abs(mesh.vertices[2].uv.y - 0.5f) < 1e-6f && std::abs(mesh.vertices[2].normal.z - 1.0f) < 1e-6f && !mesh.normalsGenerated,
          "gltf: texture coordinates and normals as written");
    check(info.sourceAxes.find("glTF JSON") != std::string::npos && !has(info.notes, "centimetres"), "gltf: the summary says what was read");

    // The same leg with its knee's NODE moved aside and the inverse bind left where it was: the
    // skin goes with the node (the bind is the nodes as the file stands).
    LegOptions posed;
    posed.kneeAside = 0.3f;
    ModelData        moved;
    RiggedImportInfo movedInfo;
    if (readLeg("leg_posed.gltf", leg(posed), moved, movedInfo, "gltf: a file saved posed imports in that pose")) {
        const MeshData& m = moved.meshes[0];
        check(std::abs(m.vertices[2].pos.x - (-0.1f + 0.3f)) < 1e-6f && std::abs(m.vertices[0].pos.x + 0.1f) < 1e-6f,
              "gltf: a file saved posed imports in that pose (a vertex goes with its joint)");
        checkNear(m.vertices[4].pos.x, -0.1 + 0.75 * 0.3, 1e-6, "gltf: ... by its weights where it has two");
    }

    // The same file as a GLB container.
    try {
        RiggedImportInfo glbInfo;
        const ModelData  glb = GltfFigureImporter().load(writeBytes("gltf/leg.glb", leg().glb()), &glbInfo);
        check(glb.bones.size() == 4 && glb.meshes.size() == 1 && glb.meshes[0].vertices.size() == 6 && glbInfo.sourceAxes.find("GLB") != std::string::npos,
              "gltf: the same file as a GLB container reads the same");
    } catch (const std::exception& e) {
        fail("gltf: the same file as a GLB container reads the same", e.what());
    }

    // In centimetres: the unit rule.
    LegOptions centimetres;
    centimetres.scale = 100.0f;
    ModelData        large;
    RiggedImportInfo largeInfo;
    if (readLeg("leg_cm.gltf", leg(centimetres), large, largeInfo, "gltf: a skeleton over 20 m tall is read as centimetres")) {
        check(has(largeInfo.notes, "centimetres") && std::abs(largeInfo.heightMetres - 1.0f) < 1e-4f, "gltf: a skeleton over 20 m tall is read as centimetres");
    }
}

/// One mesh on one node, no skin: @p positions as triangles, a strip or a fan, with or without
/// an index list. (Accessor 0 the positions, 1 the indices where given.)
GltfFile plainMesh(const std::vector<float>& positions, int mode, const std::vector<int>& indices) {
    GltfFile f;
    f.floats(positions, "VEC3", 3);
    if (!indices.empty()) {
        f.ushorts(indices, "SCALAR", 1);
    }
    f.nodes = "{\"name\":\"thing\",\"mesh\":0}";
    f.rest = "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}" + std::string(indices.empty() ? "" : ",\"indices\":1") +
             ",\"mode\":" + std::to_string(mode) + "}]}],";
    return f;
}

const std::vector<float> kFivePoints = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, -1, 1, 0};

void checkStaticMeshes() {
    const auto indexCount = [](const char* name, const GltfFile& file, std::size_t& vertices) -> long long {
        RiggedImportInfo info;
        const ModelData  model = GltfFigureImporter().load(writeText(std::string("gltf/") + name, file.json()), &info);
        vertices = model.meshes.empty() ? 0 : model.meshes[0].vertices.size();
        return model.meshes.empty() ? -1 : static_cast<long long>(model.meshes[0].indices.size());
    };
    std::size_t vertices = 0;
    try {
        check(indexCount("strip.gltf", plainMesh(kFivePoints, 5, {}), vertices) == 9, "gltf: a triangle strip of five points is three triangles");
        check(indexCount("fan.gltf", plainMesh(kFivePoints, 6, {}), vertices) == 9, "gltf: a triangle fan of five points is three triangles");
        check(indexCount("badindex.gltf", plainMesh(kFivePoints, 4, {0, 1, 2, 0, 2, 9, 0, 2, 3}), vertices) == 6,
              "gltf: a triangle that names a vertex the file has not got is left out");
    } catch (const std::exception& e) {
        fail("gltf: strips, fans and a bad index", e.what());
    }
    try {
        // No normals in the file: generated, and flagged for the import's smoothing.
        RiggedImportInfo info;
        const ModelData  model = GltfFigureImporter().load(writeText("gltf/plain.gltf", plainMesh(kFivePoints, 4, {0, 1, 2, 0, 2, 3}).json()), &info);
        const MeshData&  mesh = model.meshes.at(0);
        check(mesh.normalsGenerated && std::abs(std::abs(mesh.vertices[0].normal.z) - 1.0f) < 1e-6f && model.bones.empty() && info.skinningMethod == "none",
              "gltf: a static mesh without normals gets them, and no skeleton");
        float lowest = 1e9f;
        for (const Vertex& v : mesh.vertices) {
            lowest = std::min(lowest, v.pos.y);
        }
        checkNear(lowest, 0.0, 1e-6, "gltf: the model stands on the floor");
    } catch (const std::exception& e) {
        fail("gltf: a static mesh without normals gets them, and no skeleton", e.what());
    }
    try {
        // Two primitives over ONE set of accessors, each with an index list of its own (how an
        // exporter gives the materials of one mesh their triangles): each keeps the vertices its
        // triangles name, in the file's order, and nothing of the other's.
        GltfFile f;
        f.floats({0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 5, 0, 0, 6, 0, 0, 6, 1, 0, 5, 1, 0}, "VEC3", 3);
        f.ushorts({0, 1, 2, 0, 2, 3}, "SCALAR", 1);
        f.ushorts({7, 4, 5, 7, 5, 6}, "SCALAR", 1);
        f.nodes = "{\"name\":\"thing\",\"mesh\":0}";
        f.rest = "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"indices\":1},{\"attributes\":{\"POSITION\":0},\"indices\":2}]}],";
        RiggedImportInfo info;
        const ModelData  model = GltfFigureImporter().load(writeText("gltf/shared_buffer.gltf", f.json()), &info);
        const bool       two = model.meshes.size() == 2 && model.meshes[0].vertices.size() == 4 && model.meshes[1].vertices.size() == 4;
        check(two, "gltf: primitives that share their accessors each keep the vertices their own triangles name");
        if (two) {
            const MeshData& second = model.meshes[1];
            // (file vertices 4 5 6 7 are now 0 1 2 3: the triangle 7 4 5 is 3 0 1)
            check(second.indices == std::vector<std::uint32_t>({3, 0, 1, 3, 1, 2}) && std::abs(second.vertices[1].pos.x - second.vertices[0].pos.x - 1.0f) < 1e-6f &&
                      std::abs(second.vertices[0].pos.x - model.meshes[0].vertices[0].pos.x - 5.0f) < 1e-6f,
                  "gltf: ... in the file's order, their triangles renumbered to match");
        }
    } catch (const std::exception& e) {
        fail("gltf: primitives that share their accessors each keep the vertices their own triangles name", e.what());
    }
    checkRefused([] {
        GltfFile f = plainMesh(kFivePoints, 0, {}); // points
        GltfFigureImporter().load(writeText("gltf/points.gltf", f.json()), nullptr);
    }, "no triangle mesh", "gltf: a file of points alone is refused");
}

void checkSparse() {
    // The positions as a SPARSE accessor: the base array holds the five points, and one sparse
    // element moves the third point up to y = 3.
    const auto sparseFile = [](int sparseIndex, const char* count) {
        GltfFile f = plainMesh(kFivePoints, 4, {0, 1, 2, 0, 2, 3});
        Bytes    indexBytes, valueBytes;
        putU16(indexBytes, static_cast<std::uint16_t>(sparseIndex));
        putF32(valueBytes, 1.0f);
        putF32(valueBytes, 3.0f);
        putF32(valueBytes, 0.0f);
        const int indexView = f.view(indexBytes);
        const int valueView = f.view(valueBytes);
        f.accessors[0] = "{\"bufferView\":0,\"componentType\":5126,\"count\":" + std::string(count) + ",\"type\":\"VEC3\",\"sparse\":{\"count\":1,"
                         "\"indices\":{\"bufferView\":" + std::to_string(indexView) + ",\"componentType\":5123},\"values\":{\"bufferView\":" +
                         std::to_string(valueView) + "}}}";
        return f;
    };
    try {
        RiggedImportInfo info;
        const ModelData  model = GltfFigureImporter().load(writeText("gltf/sparse.gltf", sparseFile(2, "5").json()), &info);
        float            highest = -1e9f;
        for (const Vertex& v : model.meshes.at(0).vertices) {
            highest = std::max(highest, v.pos.y);
        }
        checkNear(highest, 3.0, 1e-6, "gltf: a sparse accessor is read: its base array with the sparse elements put in");
    } catch (const std::exception& e) {
        fail("gltf: a sparse accessor is read: its base array with the sparse elements put in", e.what());
    }
    checkRefused([&] { GltfFigureImporter().load(writeText("gltf/sparse_past.gltf", sparseFile(7, "5").json()), nullptr); }, "sparse",
                 "gltf: a sparse element past the accessor's count is refused");
}

void checkDamaged() {
    checkRefused([] {
        LegOptions o;
        o.damage = [](GltfFile& f) { f.accessors[0] = "{\"bufferView\":0,\"componentType\":5126,\"count\":600,\"type\":\"VEC3\"}"; };
        GltfFigureImporter().load(writeText("gltf/past_buffer.gltf", leg(o).json()), nullptr);
    }, "reaches past the end of its buffer", "gltf: positions that reach past their buffer are refused");
    checkRefused([] {
        LegOptions o;
        o.damage = [](GltfFile& f) { f.accessors[5] = "{\"bufferView\":5,\"componentType\":5125,\"count\":12,\"type\":\"SCALAR\"}"; };
        GltfFigureImporter().load(writeText("gltf/index_past_buffer.gltf", leg(o).json()), nullptr);
    }, "reaches past the end of its buffer", "gltf: indices that reach past their buffer are refused");
    checkRefused([] {
        LegOptions o;
        o.selfAncestor = true;
        GltfFigureImporter().load(writeText("gltf/loop.gltf", leg(o).json()), nullptr);
    }, "its own ancestor", "gltf: a joint that is its own ancestor is refused");
    checkRefused([] {
        LegOptions o;
        o.extensions = "\"extensionsRequired\":[\"KHR_draco_mesh_compression\"],\"extensionsUsed\":[\"KHR_draco_mesh_compression\"],";
        GltfFigureImporter().load(writeText("gltf/draco.gltf", leg(o).json()), nullptr);
    }, "KHR_draco_mesh_compression", "gltf: a file that requires compressed meshes is refused, by the extension's name");
    checkRefused([] { GltfFigureImporter().load(writeText("gltf/not.gltf", "this is no glTF file"), nullptr); }, "glTF:", "gltf: a file that is no glTF is refused");
    checkRefused([] {
        std::string text = leg().json();
        text.resize(text.size() / 2);
        GltfFigureImporter().load(writeText("gltf/half.gltf", text), nullptr);
    }, "glTF:", "gltf: a file cut in half is refused");
    checkRefused([] {
        Bytes glb = leg().glb();
        glb.resize(glb.size() - 40);
        GltfFigureImporter().load(writeBytes("gltf/cut.glb", glb), nullptr);
    }, "glTF:", "gltf: a GLB container cut short is refused");
}

/// THE HOSTILE COUNTS: what a reader allocates is sized by an accessor's count, which is whatever
/// the JSON says. Each of these files must be refused BEFORE anything is allocated or unpacked by
/// it — the first one, read unguarded, writes twelve bytes far outside an eight-byte block.
void checkHostileCounts() {
    checkRefused([] {
        // A SPARSE position accessor with no base array (legal: "sparse over zeros") whose count
        // times three wraps a 64-bit size to 2, and one sparse element at index a million.
        GltfFile f = plainMesh(kFivePoints, 4, {0, 1, 2, 0, 2, 3});
        Bytes    indexBytes, valueBytes;
        putU32(indexBytes, 1000000u);
        putF32(valueBytes, 1.0f);
        putF32(valueBytes, 2.0f);
        putF32(valueBytes, 3.0f);
        const int indexView = f.view(indexBytes);
        const int valueView = f.view(valueBytes);
        f.accessors[0] = "{\"componentType\":5126,\"count\":6148914691236517206,\"type\":\"VEC3\",\"sparse\":{\"count\":1,"
                         "\"indices\":{\"bufferView\":" + std::to_string(indexView) + ",\"componentType\":" + std::to_string(kUInt) +
                         "},\"values\":{\"bufferView\":" + std::to_string(valueView) + "}}}";
        GltfFigureImporter().load(writeText("gltf/sparse_overflow.gltf", f.json()), nullptr);
    }, "more elements than this reader takes", "gltf: a sparse accessor whose count overflows its unpacked size is refused");
    checkRefused([] {
        // An index list with NO buffer view (all zeros, by the format's rule) and a count of three
        // thousand million: nothing in the file holds that count to a size.
        GltfFile f = plainMesh(kFivePoints, 4, {0, 1, 2, 0, 2, 3});
        f.accessors[1] = "{\"componentType\":5125,\"count\":3000000000,\"type\":\"SCALAR\"}";
        GltfFigureImporter().load(writeText("gltf/huge_count.gltf", f.json()), nullptr);
    }, "more elements than this reader takes", "gltf: a count with no data behind it is refused before it sizes an allocation");
    checkRefused([] {
        // A dense accessor of a component type the format has not got — an element size of zero,
        // which passes any bounds check — under a count of four thousand million.
        GltfFile f = plainMesh(kFivePoints, 4, {0, 1, 2, 0, 2, 3});
        f.accessors[0] = "{\"bufferView\":0,\"componentType\":9999,\"count\":4000000000,\"type\":\"VEC3\"}";
        GltfFigureImporter().load(writeText("gltf/zero_size_count.gltf", f.json()), nullptr);
    }, "no readable component type", "gltf: ... and so is one whose elements have no size");
    checkRefused([] {
        GltfFile f = plainMesh(kFivePoints, 4, {0, 1, 2, 0, 2, 3});
        f.accessors[0] = "{\"bufferView\":0,\"componentType\":9999,\"count\":5,\"type\":\"VEC3\"}";
        GltfFigureImporter().load(writeText("gltf/no_component_type.gltf", f.json()), nullptr);
    }, "no readable component type", "gltf: an accessor of a component type the format has not got is refused");
    checkRefused([] {
        // The same for an index list: sparse (the bounds check passes those over), and huge.
        GltfFile f = plainMesh(kFivePoints, 4, {0, 1, 2, 0, 2, 3});
        f.accessors[1] = "{\"componentType\":5125,\"count\":3000000000,\"type\":\"SCALAR\",\"sparse\":{\"count\":1,"
                         "\"indices\":{\"bufferView\":1,\"componentType\":5123},\"values\":{\"bufferView\":1}}}";
        GltfFigureImporter().load(writeText("gltf/huge_indices.gltf", f.json()), nullptr);
    }, "more elements than this reader takes", "gltf: ... and so is an index list of a count no mesh has");
    {
        // An inverse bind accessor that is no array of 4x4 matrices: cgltf's reader fills four of
        // a matrix's sixteen floats and reports success. Read as the identity (as a skin without
        // the accessor is), the skin stands where its JOINTS stand: the two vertices bound to the
        // pelvis (at height 1, their own height 1) come out a metre and a half over the two at
        // the floor (bound to joints at height one half) — not at whatever the stack held.
        LegOptions o;
        o.inverseBindType = "VEC4";
        ModelData        model;
        RiggedImportInfo info;
        if (readLeg("leg_vec4_inverse_bind.gltf", leg(o), model, info, "gltf: an inverse bind accessor that is no array of matrices reads as the identity")) {
            const MeshData& mesh = model.meshes[0];
            bool            finite = true;
            for (const Vertex& v : mesh.vertices) {
                finite = finite && std::isfinite(v.pos.x) && std::isfinite(v.pos.y) && std::isfinite(v.pos.z);
            }
            check(finite && std::abs(mesh.vertices[0].pos.y - mesh.vertices[4].pos.y - 1.5f) < 1e-5f &&
                      std::abs(mesh.vertices[4].pos.x - (-0.1f + 0.25f * 0.2f)) < 1e-5f,
                  "gltf: an inverse bind accessor that is no array of matrices reads as the identity");
        }
    }
}

void checkImagesAndAvatars() {
    // A material whose base color map is a data URI, and whose normal map is a file beside the model.
    writeBytes("gltf/maps/skin tone.png", tinyPng());
    LegOptions o;
    o.material = "\"materials\":[{\"name\":\"skin\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.5,0.25,0.125,1],\"baseColorTexture\":{\"index\":0},"
                 "\"roughnessFactor\":0.4,\"metallicFactor\":0.2},\"normalTexture\":{\"index\":1,\"scale\":2},\"emissiveFactor\":[1,0.5,0]}],"
                 "\"textures\":[{\"source\":0},{\"source\":1}],"
                 "\"images\":[{\"uri\":\"data:image/png;base64," + base64(tinyPng()) + "\"},{\"uri\":\"maps/skin%20tone.png\"}],";
    ModelData        model;
    RiggedImportInfo info;
    if (readLeg("leg_textured.gltf", leg(o), model, info, "gltf: a material with an embedded and a file texture is read")) {
        const MeshData& mesh = model.meshes[0];
        check(mesh.name == "skin" && mesh.diffuse.encoded && *mesh.diffuse.encoded == tinyPng() && info.embeddedTextures == 1, "gltf: an image in a data URI arrives whole, as bytes");
        check(mesh.baseColor == glm::vec3(1.0f), "gltf: under a base color map the base color is white (the map carries the color)");
        check(mesh.normal.path.find("skin tone.png") != std::string::npos && info.externalTextures == 1 && info.missingTextures == 0 && mesh.normalMode == 1,
              "gltf: an image by file name is found beside the model (its URI's %20 a space)");
        checkNear(mesh.roughness, 0.4, 1e-6, "gltf: the roughness factor");
        checkNear(mesh.metalness, 0.2, 1e-6, "gltf: the metallic factor");
        checkNear(mesh.normalStrength, 2.0, 1e-6, "gltf: the normal map's scale is its strength");
        check(mesh.emissionColor == glm::vec3(1.0f, 0.5f, 0.0f) && mesh.emission == 1.0f && info.materials == 1, "gltf: the emissive factor");
    }
    {
        LegOptions missing;
        missing.material = "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.5,0.25,0.125,1],\"baseColorTexture\":{\"index\":0}}}],"
                           "\"textures\":[{\"source\":0}],\"images\":[{\"uri\":\"nowhere/gone.png\"}],";
        ModelData        gone;
        RiggedImportInfo goneInfo;
        if (readLeg("leg_missing_map.gltf", leg(missing), gone, goneInfo, "gltf: a texture that is not there is reported, not fatal")) {
            check(gone.meshes[0].diffuse.empty() && goneInfo.missingTextures == 1 && has(goneInfo.notes, "texture not found: nowhere/gone.png"),
                  "gltf: a texture that is not there is reported, not fatal");
            checkNear(gone.meshes[0].baseColor.g, 0.25, 1e-6, "gltf: ... and the material keeps its base color factor");
        }
    }
    // The two generations of a VRM avatar's humanoid map: the mapped bones take the rig standard's names.
    const char* maps[2] = {
        "\"extensions\":{\"VRM\":{\"meta\":{\"title\":\"Sample\"},\"humanoid\":{\"humanBones\":[{\"bone\":\"hips\",\"node\":1},{\"bone\":\"leftUpperLeg\",\"node\":2}]}}},",
        "\"extensions\":{\"VRMC_vrm\":{\"meta\":{\"name\":\"Sample\"},\"humanoid\":{\"humanBones\":{\"hips\":{\"node\":1},\"leftUpperLeg\":{\"node\":2}}}}},"};
    for (int generation = 0; generation < 2; ++generation) {
        const std::string label = generation == 0 ? "gltf: a VRM 0.x humanoid map" : "gltf: a VRM 1.0 humanoid map";
        LegOptions        avatar;
        avatar.extensions = maps[generation];
        ModelData        named;
        RiggedImportInfo namedInfo;
        if (readLeg(generation == 0 ? "avatar0.vrm" : "avatar1.vrm", leg(avatar), named, namedInfo, label + " names its bones")) {
            const ModelBone* hips = boneNamed(named, "hips");
            const ModelBone* thigh = boneNamed(named, "thigh_l");
            check(hips != nullptr && thigh != nullptr && hips->roleHint == "hips" && thigh->roleHint == "thigh_l" && namedInfo.roleHints.size() == 2,
                  label + " names its bones");
            check(namedInfo.avatar.find(generation == 0 ? "VRM 0.x" : "VRM 1.0") == 0 && namedInfo.avatar.find("Sample") != std::string::npos,
                  label + " is announced with the avatar's title");
        }
    }
}

} // namespace

void checkGltf() {
    checkLeg();
    checkStaticMeshes();
    checkSparse();
    checkDamaged();
    checkHostileCounts();
    checkImagesAndAvatars();
}

} // namespace importcheck
