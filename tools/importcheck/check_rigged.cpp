// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_rigged.cpp
 * @brief The import check's group for what the rigged readers share — the steps while a skeleton
 *        is read (import/rigged/riggedskeleton.h), the steps after (import/rigged/riggedimport.h),
 *        the search for a texture's file (import/texturefinder.h) — on skeletons and folders made
 *        here, and for the USD and the FBX reader on a text file each, written here.
 */

#include "checks.h"

#include "fbxfigureimporter.h"
#include "modeldata.h"
#include "riggedimport.h"
#include "riggedskeleton.h"
#include "texturefinder.h"
#include "usdfigureimporter.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

using namespace pose;

namespace importcheck {

namespace {

namespace fs = std::filesystem;

// ---- the steps while a skeleton is read ---------------------------------------------------------

void checkSkeletonSteps() {
    {
        SkinInfluence in[6] = {{10, 0.10f, 0}, {11, 0.30f, 1}, {12, 0.05f, 2}, {13, 0.20f, 3}, {14, 0.25f, 4}, {15, 0.02f, 5}};
        glm::uvec4    joints(99u);
        glm::vec4     weights(-1.0f);
        const int     kept = normalizeInfluences(in, 6, joints, weights);
        check(kept == 4 && joints == glm::uvec4(11u, 14u, 13u, 10u), "skeleton: of six influences the four heaviest are kept, heaviest first");
        checkNear(weights.x + weights.y + weights.z + weights.w, 1.0, 1e-6, "skeleton: ... their weights brought to a sum of one");
        checkNear(weights.x, 0.30 / 0.85, 1e-6, "skeleton: ... each in proportion");
        check(in[0].source == 1 && std::abs(in[0].weight - weights.x) < 1e-7f, "skeleton: ... and handed back in that order, for the bind matrices' blend");
        SkinInfluence one[1] = {{7, 0.4f, 0}};
        const int     single = normalizeInfluences(one, 1, joints, weights);
        check(single == 1 && joints == glm::uvec4(7u) && weights == glm::vec4(1.0f, 0.0f, 0.0f, 0.0f), "skeleton: one influence is the whole weight, its bone in every slot");
    }
    {
        // 0 > 1 > 2 > 3 (a chain whose last two carry no skin) and 0 > 4; 5 stands alone.
        SkeletonTree tree(6);
        tree.parent = {-1, 0, 1, 2, 0, -1};
        tree.children = {{1, 4}, {2}, {3}, {}, {}, {}};
        const std::vector<char> bound = {0, 1, 0, 0, 1, 1};
        std::vector<char>       wanted(6, 1);
        std::vector<char>       prunedLeaf;
        const int               pruned = pruneSkinlessLeaves(tree, bound, wanted, prunedLeaf);
        check(pruned == 2 && !wanted[3] && !wanted[2] && wanted[1] && wanted[0], "skeleton: skinless leaves are taken out, up the chain until a bone carries skin");
        check(prunedLeaf.size() == 6 && prunedLeaf[2] && prunedLeaf[3] && !prunedLeaf[1], "skeleton: ... and marked");
        const std::vector<int> tips = tipChildren(tree, wanted, prunedLeaf);
        check(tips[1] == 2 && tips[2] == -1 && tips[0] == -1, "skeleton: a bone's first pruned child marks its tip");
        std::vector<int> boneNodes, boneParent;
        orderSkeleton({5, 0}, tree, wanted, boneNodes, boneParent);
        check(boneNodes == std::vector<int>({0, 1, 4, 5}) && boneParent == std::vector<int>({-1, 0, 0, -1}),
              "skeleton: the bones come parents first, the tree with the most bones ahead of a lone one listed before it");
    }
}

// ---- the steps after reading --------------------------------------------------------------------

RawSkeletonBone rawBone(const char* name, int parent, float x, float y, float z) {
    RawSkeletonBone b;
    b.name = name;
    b.parent = parent;
    b.position = glm::vec3(x, y, z);
    return b;
}

/// A standing figure's skeleton facing +z with her left at +x, her soles at y = 0: hips, a spine
/// with a head and two hands out to the sides, two legs with a foot and a toe each.
std::vector<RawSkeletonBone> standingSkeleton() {
    return {rawBone("hips", -1, 0.0f, 1.0f, 0.0f),      rawBone("spine", 0, 0.0f, 1.3f, 0.0f),      rawBone("head", 1, 0.0f, 1.7f, 0.0f),
            rawBone("hand_l", 1, 0.7f, 1.4f, 0.0f),     rawBone("hand_r", 1, -0.7f, 1.4f, 0.0f),    rawBone("thigh_l", 0, 0.1f, 0.9f, 0.0f),
            rawBone("shin_l", 5, 0.1f, 0.5f, 0.0f),     rawBone("foot_l", 6, 0.1f, 0.08f, 0.0f),    rawBone("toe_l", 7, 0.1f, 0.02f, 0.12f),
            rawBone("thigh_r", 0, -0.1f, 0.9f, 0.0f),   rawBone("shin_r", 9, -0.1f, 0.5f, 0.0f),    rawBone("foot_r", 10, -0.1f, 0.08f, 0.0f),
            rawBone("toe_r", 11, -0.1f, 0.02f, 0.12f)};
}

/// A mesh that goes with it: a vertex at each bone, and two under the feet at y = 0.
ModelData bodyOf(const std::vector<RawSkeletonBone>& bones) {
    ModelData model;
    MeshData  mesh;
    for (const RawSkeletonBone& b : bones) {
        Vertex v{};
        v.pos = b.position;
        v.normal = glm::vec3(0.0f, 0.0f, 1.0f);
        mesh.vertices.push_back(v);
    }
    for (float x : {0.1f, -0.1f}) {
        Vertex v{};
        v.pos = glm::vec3(x, 0.0f, 0.0f);
        v.normal = glm::vec3(0.0f, 0.0f, 1.0f);
        mesh.vertices.push_back(v);
    }
    for (std::uint32_t i = 0; i + 2 < mesh.vertices.size(); ++i) {
        mesh.indices.insert(mesh.indices.end(), {i, i + 1, i + 2});
    }
    model.meshes.push_back(mesh);
    return model;
}

/// The figure turned about the vertical by @p degrees (positive: toward her left) and set down
/// somewhere else, as a file may have her.
void place(std::vector<RawSkeletonBone>& bones, ModelData& model, float degrees, const glm::vec3& offset) {
    const glm::mat3 turn(glm::rotate(glm::mat4(1.0f), glm::radians(degrees), glm::vec3(0.0f, 1.0f, 0.0f)));
    for (RawSkeletonBone& b : bones) {
        b.position = turn * b.position + offset;
        if (b.hasTip) {
            b.tip = turn * b.tip + offset;
        }
    }
    for (Vertex& v : model.meshes[0].vertices) {
        v.pos = turn * v.pos + offset;
        v.normal = turn * v.normal;
    }
}

glm::vec3 placeOf(const ModelData& model, const char* name) {
    for (const ModelBone& b : model.bones) {
        if (b.name == name) {
            return glm::vec3(b.bindGlobal[3]);
        }
    }
    return glm::vec3(std::numeric_limits<float>::quiet_NaN());
}

void checkFinish() {
    for (float degrees : {0.0f, 90.0f, 180.0f, -45.0f}) {
        std::vector<RawSkeletonBone> bones = standingSkeleton();
        ModelData                    model = bodyOf(bones);
        place(bones, model, degrees, glm::vec3(5.0f, 0.3f, -2.0f));
        RiggedImportInfo  info;
        const std::string label = "finish: a figure turned " + std::to_string(static_cast<int>(degrees)) + " degrees";
        try {
            finishRiggedModel(model, bones, &info);
        } catch (const std::exception& e) {
            fail(label + " is turned to face +z", e.what());
            continue;
        }
        const glm::vec3 toe = placeOf(model, "toe_l");
        const glm::vec3 foot = placeOf(model, "foot_l");
        check(toe.z - foot.z > 0.11f && std::abs(toe.x - foot.x) < 2e-3f, label + " is turned to face +z");
        check(placeOf(model, "thigh_l").x > 0.09f && placeOf(model, "thigh_r").x < -0.09f, label + " has her left at +x");
        const glm::vec3 hips = placeOf(model, "hips");
        check(std::abs(hips.x) < 1e-4f && std::abs(hips.z) < 1e-4f && std::abs(hips.y - 1.0f) < 1e-4f, label + " stands over the origin, at her own height");
        float lowest = 1e9f;
        for (const Vertex& v : model.meshes[0].vertices) {
            lowest = std::min(lowest, v.pos.y);
        }
        // (the turn applied, against the turn the figure was given: -180 and 180 are one turn)
        const float turnOff = std::abs(std::fmod(info.yawDegrees - degrees + 540.0f, 360.0f) - 180.0f);
        check(std::abs(lowest) < 1e-5f && turnOff < 0.6f && std::abs(info.heightMetres - 1.7f) < 1e-4f && info.bones == 13,
              label + " rests on the floor, and the summary says what was done");
    }
    {
        std::vector<RawSkeletonBone> bones = standingSkeleton();
        ModelData                    model = bodyOf(bones);
        bones[3].name = "arm"; // two bones of one name, and one of none
        bones[4].name = "arm";
        bones[2].name.clear();
        bones[1].tip = glm::vec3(0.0f, 1.5f, 0.0f);
        bones[1].hasTip = true;
        bones[1].roleHint = "spine1";
        finishRiggedModel(model, bones, nullptr);
        check(model.bones[3].name == "arm" && model.bones[4].name == "arm_2" && model.bones[2].name == "bone_2", "finish: the bones' names are made unique, a nameless one named by its place");
        check(model.bones[5].parent == 0 && model.bones[1].rotationOrder == "XYZ" && model.bones[1].hasTip && model.bones[1].roleHint == "spine1" &&
                  std::abs(model.bones[1].tip.y - 1.5f) < 1e-6f,
              "finish: a bone carries its parent, its tip and what the file said it is");
    }
    {
        // A nameless bone whose generated name ("bone_2": it is the third) a real bone already has.
        std::vector<RawSkeletonBone> bones = standingSkeleton();
        ModelData                    model = bodyOf(bones);
        bones[1].name = "bone_2";
        bones[2].name.clear();
        finishRiggedModel(model, bones, nullptr);
        check(model.bones[1].name == "bone_2" && model.bones[2].name == "bone_2_2", "finish: a nameless bone whose generated name is taken keeps that name, numbered");
    }
    for (float degrees : {0.0f, 180.0f}) {
        // A rig whose feet are ONE bone each, the toe-end markers left out as their tips: the
        // tips say where the toes point. (Without them the skeleton has no pair of low bones
        // and the facing was assumed: the figure turned half round stayed turned.)
        std::vector<RawSkeletonBone> all = standingSkeleton();
        std::vector<RawSkeletonBone> bones;
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (all[i].name == "toe_l" || all[i].name == "toe_r") {
                continue;
            }
            RawSkeletonBone b = all[i];
            if (b.parent > 8) {
                b.parent -= 1; // (toe_l, the ninth bone, is gone: the right leg's parents move up one)
            }
            if (b.name == "foot_l" || b.name == "foot_r") {
                b.tip = b.position + glm::vec3(0.0f, -0.06f, 0.12f);
                b.hasTip = true;
            }
            bones.push_back(b);
        }
        ModelData model = bodyOf(all);
        place(bones, model, degrees, glm::vec3(-3.0f, 0.0f, 1.0f));
        RiggedImportInfo info;
        finishRiggedModel(model, bones, &info);
        const std::string label = degrees == 0.0f ? "finish: a rig without toe bones facing +z" : "finish: a rig without toe bones facing -z";
        bool              assumed = false;
        for (const std::string& n : info.notes) {
            assumed = assumed || n.find("could not be read") != std::string::npos;
        }
        const ModelBone* foot = nullptr;
        for (const ModelBone& b : model.bones) {
            if (b.name == "foot_l") {
                foot = &b;
            }
        }
        check(foot != nullptr && foot->hasTip && foot->tip.z - foot->bindGlobal[3].z > 0.11f && foot->bindGlobal[3].x > 0.09f && !assumed,
              label + " is turned by its feet's tips (toes forward, her left at +x)");
    }
    checkRefused([] {
        std::vector<RawSkeletonBone> bones = standingSkeleton();
        ModelData                    model = bodyOf(bones);
        bones[6].position.y = std::numeric_limits<float>::quiet_NaN();
        finishRiggedModel(model, bones, nullptr);
    }, "not a number", "finish: a joint at a position that is not a number refuses the file");
    {
        std::vector<RawSkeletonBone> bones = standingSkeleton();
        ModelData                    model = bodyOf(bones);
        model.meshes[0].vertices[2].pos.x = std::numeric_limits<float>::infinity();
        RiggedImportInfo info;
        finishRiggedModel(model, bones, &info);
        bool finite = true;
        for (const Vertex& v : model.meshes[0].vertices) {
            finite = finite && std::isfinite(v.pos.x) && std::isfinite(v.pos.y) && std::isfinite(v.pos.z);
        }
        bool noted = false;
        for (const std::string& n : info.notes) {
            noted = noted || n.find("not a number") != std::string::npos;
        }
        check(finite && noted && model.meshes[0].vertices.size() == 14, "finish: a vertex at a position that is not a number is left out, with a note");
    }
    checkRefused([] {
        std::vector<RawSkeletonBone> bones = standingSkeleton();
        ModelData                    model = bodyOf(bones);
        for (Vertex& v : model.meshes[0].vertices) {
            v.pos.y = std::numeric_limits<float>::quiet_NaN();
        }
        finishRiggedModel(model, bones, nullptr);
    }, "no vertex of the file has a finite position", "finish: a file with no finite vertex at all is refused");
    {
        // The degenerate skeletons: one bone; every bone at one point; none.
        for (int kind = 0; kind < 3; ++kind) {
            std::vector<RawSkeletonBone> bones;
            if (kind == 0) {
                bones = {rawBone("only", -1, 1.0f, 2.0f, 3.0f)};
            } else if (kind == 1) {
                bones = {rawBone("a", -1, 1.0f, 1.0f, 1.0f), rawBone("b", 0, 1.0f, 1.0f, 1.0f), rawBone("c", 1, 1.0f, 1.0f, 1.0f), rawBone("d", 1, 1.0f, 1.0f, 1.0f)};
            }
            ModelData model = bodyOf(standingSkeleton());
            RiggedImportInfo info;
            finishRiggedModel(model, bones, &info);
            bool finite = model.bones.size() == bones.size();
            for (const ModelBone& b : model.bones) {
                finite = finite && std::isfinite(b.bindGlobal[3].x) && std::isfinite(b.bindGlobal[3].y) && std::isfinite(b.bindGlobal[3].z);
            }
            for (const Vertex& v : model.meshes[0].vertices) {
                finite = finite && std::isfinite(v.pos.x) && std::isfinite(v.pos.y) && std::isfinite(v.pos.z);
            }
            check(finite && info.yawDegrees == 0.0f,
                  kind == 0 ? "finish: a skeleton of one bone is finished without a facing" : kind == 1 ? "finish: ... as is one whose bones all stand at one point"
                                                                                                         : "finish: ... and a model with none (centred on its vertices)");
        }
    }
    {
        // The unit rule: three bones or more, over 20 m tall.
        std::vector<RawSkeletonBone> bones = standingSkeleton();
        ModelData                    model = bodyOf(bones);
        for (RawSkeletonBone& b : bones) {
            b.position *= 100.0f;
        }
        for (Vertex& v : model.meshes[0].vertices) {
            v.pos *= 100.0f;
        }
        RiggedImportInfo info;
        check(rescaleCentimetreRig(model, bones, &info) && std::abs(bones[2].position.y - 1.7f) < 1e-4f && std::abs(model.meshes[0].vertices[2].pos.y - 1.7f) < 1e-4f &&
                  info.notes.size() == 1,
              "units: a skeleton over 20 m tall is brought down by a hundred, with a note");
        check(!rescaleCentimetreRig(model, bones, &info) && info.notes.size() == 1, "units: ... and one of a person's height is left as it is");
        std::vector<RawSkeletonBone> none;
        ModelData                    scene = bodyOf(standingSkeleton());
        for (Vertex& v : scene.meshes[0].vertices) {
            v.pos *= 100.0f;
        }
        check(!rescaleCentimetreRig(scene, none, nullptr) && scene.meshes[0].vertices[2].pos.y > 100.0f, "units: a model without a skeleton is as large as it is");
        std::vector<RawSkeletonBone> two = {rawBone("a", -1, 0.0f, 0.0f, 0.0f), rawBone("b", 0, 0.0f, 500.0f, 0.0f)};
        check(!rescaleCentimetreRig(scene, two, nullptr), "units: ... and so is one with fewer than three bones");
    }
    {
        ModelData model = bodyOf(standingSkeleton());
        RiggedImportInfo info;
        finishLinearSkinning(model, &info, true, 13);
        check(model.meshes[0].linearSkinning && info.skinningMethod == "linear", "skinning: a skinned file is blended linearly");
        ModelData rigid = bodyOf(standingSkeleton());
        finishLinearSkinning(rigid, &info, false, 13);
        check(!rigid.meshes[0].linearSkinning && info.skinningMethod == "rigid", "skinning: a skeleton with nothing skinned to it is rigid");
        finishLinearSkinning(rigid, &info, false, 0);
        check(info.skinningMethod == "none", "skinning: a model without a skeleton has none");
    }
}

// ---- the texture finder -------------------------------------------------------------------------

void checkTextureFinder() {
    // work/finder/model/ is the model's folder.
    writeBytes("finder/model/beside.png", tinyPng());
    writeBytes("finder/model/textures/rel.png", tinyPng());
    writeBytes("finder/model/sub/deep/deep.png", tinyPng());
    writeBytes("finder/model/notes.txt", {1, 2, 3});
    writeBytes("finder/above.png", tinyPng());
    writeBytes("finder/shared/tex/up.png", tinyPng());
    const std::string absolute = writeBytes("elsewhere/abs.png", tinyPng());
    const fs::path    dir = workFolder() / "finder" / "model";
    const auto        sameFile = [](const TextureSource& source, const fs::path& want) {
        std::error_code ec;
        return !source.path.empty() && fs::equivalent(fs::path(source.path), want, ec);
    };
    TextureFinder       finder(dir);
    TextureSearchReport report;
    check(sameFile(finder.resolve({absolute}, &report, "abs"), workFolder() / "elsewhere" / "abs.png"), "textures: an absolute path that exists is taken as written");
    check(sameFile(finder.resolve({"textures/rel.png"}, &report, "rel"), dir / "textures" / "rel.png"), "textures: a relative path is tried against the model's folder");
    check(sameFile(finder.resolve({"above.png"}, &report, "above"), workFolder() / "finder" / "above.png"), "textures: ... and against the folder above it");
    check(sameFile(finder.resolve({"C:\\Users\\artist\\maps\\beside.png"}, &report, "beside"), dir / "beside.png"),
          "textures: another machine's path is found by its file name beside the model");
    check(sameFile(finder.resolve({"/gone/BESIDE.PNG"}, &report, "case"), dir / "beside.png"), "textures: ... whatever its case");
    check(sameFile(finder.resolve({"X:/gone/deep.png"}, &report, "deep"), dir / "sub" / "deep" / "deep.png"), "textures: ... or anywhere under the model's folder");
    check(sameFile(finder.resolve({"gone/up.png"}, &report, "up"), workFolder() / "finder" / "shared" / "tex" / "up.png"), "textures: ... or under the folder above");
    check(sameFile(finder.resolve({"", "nowhere.png", "beside.png"}, &report, "second"), dir / "beside.png"), "textures: the candidates are tried in order, empty ones passed over");
    check(report.externalTextures == 8 && report.missingTextures == 0 && report.notes.empty(), "textures: every file found is counted");
    check(finder.resolve({"gone.png"}, &report, "gone.png").empty() && finder.resolve({"gone.png"}, &report, "gone.png").empty(), "textures: a file that is nowhere is not found");
    check(report.missingTextures == 2 && report.notes.size() == 1 && report.notes[0] == "texture not found: gone.png", "textures: ... counted each time and noted once");
    check(finder.resolve({"notes.txt"}, &report, "notes").path.size() > 0, "textures: a file named as written is taken whatever its kind");
    check(finder.resolve({"elsewhere/notes.txt"}, &report, "notes2").empty(), "textures: ... but only pictures are found by name");
    {
        // A MODEL FILE MUST NOT MAKE THIS MACHINE CALL ON ANOTHER. A path on a share is not
        // opened (the address is one reserved for documentation: opened, the call would hang for
        // the connection's timeout — the clock is the witness that nothing was tried), yet its
        // file name is found beside the model like any other path that leads nowhere here.
        TextureFinder       careful(dir);
        TextureSearchReport safe;
        const auto          started = std::chrono::steady_clock::now();
        const bool          byName = sameFile(careful.resolve({"//203.0.113.7/maps/beside.png"}, &safe, "share"), dir / "beside.png") &&
                                     sameFile(careful.resolve({"\\\\203.0.113.7\\maps\\beside.png"}, &safe, "share2"), dir / "beside.png");
        const double        seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        check(byName && seconds < 5.0, "textures: a path on a network share is not opened, and its file name is found beside the model");
        // A path in the device namespace to a file that IS there (and that a plain absolute path
        // finds, above): not opened either.
        const std::string device = "\\\\?\\" + fs::path(absolute).make_preferred().string();
        std::error_code   ec;
        const bool        reachable = fs::is_regular_file(fs::path(device), ec); // (true on Windows: the check below is then a real one)
        check(careful.resolve({device}, &safe, "device").empty() && safe.missingTextures == 1,
              reachable ? "textures: a path in the device namespace is not opened (the file is there, and is not taken)"
                        : "textures: a path in the device namespace is not opened");
    }
    {
        TextureFinder       nowhere(workFolder() / "no-such-folder" / "deeper");
        TextureSearchReport none;
        check(nowhere.resolve({"beside.png"}, &none, "beside.png").empty() && none.missingTextures == 1, "textures: a model folder that is not there finds nothing, quietly");
        TextureFinder noReport(dir);
        check(sameFile(noReport.resolve({"beside.png"}, nullptr, "beside.png"), dir / "beside.png"), "textures: the search works without a report to write");
    }
}

// ---- the USD reader -----------------------------------------------------------------------------

void checkUsd() {
    // A stage in centimetres with z up: one square standing on the ground plane, a metre a side,
    // with a preview surface.
    const char* stage = "#usda 1.0\n"
                        "(\n    defaultPrim = \"Root\"\n    metersPerUnit = 0.01\n    upAxis = \"Z\"\n)\n\n"
                        "def Xform \"Root\"\n{\n"
                        "    def Mesh \"Panel\"\n    {\n"
                        "        int[] faceVertexCounts = [4]\n"
                        "        int[] faceVertexIndices = [0, 1, 2, 3]\n"
                        "        point3f[] points = [(0, 0, 0), (100, 0, 0), (100, 0, 100), (0, 0, 100)]\n"
                        "        normal3f[] normals = [(0, -1, 0), (0, -1, 0), (0, -1, 0), (0, -1, 0)] (\n            interpolation = \"vertex\"\n        )\n"
                        "        texCoord2f[] primvars:st = [(0, 0), (1, 0), (1, 1), (0, 1)] (\n            interpolation = \"vertex\"\n        )\n"
                        "        rel material:binding = </Root/Looks/Paint>\n"
                        "    }\n\n"
                        "    def Scope \"Looks\"\n    {\n"
                        "        def Material \"Paint\"\n        {\n"
                        "            token outputs:surface.connect = </Root/Looks/Paint/Shader.outputs:surface>\n\n"
                        "            def Shader \"Shader\"\n            {\n"
                        "                uniform token info:id = \"UsdPreviewSurface\"\n"
                        "                color3f inputs:diffuseColor = (0.2, 0.4, 0.6)\n"
                        "                float inputs:roughness = 0.3\n"
                        "                float inputs:metallic = 0.7\n"
                        "                token outputs:surface\n"
                        "            }\n        }\n    }\n}\n";
    try {
        RiggedImportInfo info;
        const ModelData  model = UsdFigureImporter().load(writeText("usd/panel.usda", stage), &info);
        check(model.meshes.size() == 1 && model.meshes[0].indices.size() == 6 && model.bones.empty(), "usd: a text stage with one square is two triangles, no skeleton");
        const MeshData& mesh = model.meshes.at(0);
        float           lowest = 1e9f, highest = -1e9f, widest = -1e9f, narrowest = 1e9f;
        for (const Vertex& v : mesh.vertices) {
            lowest = std::min(lowest, v.pos.y);
            highest = std::max(highest, v.pos.y);
            widest = std::max(widest, v.pos.x);
            narrowest = std::min(narrowest, v.pos.x);
        }
        check(std::abs(lowest) < 1e-5f && std::abs(highest - 1.0f) < 1e-4f && std::abs(widest - narrowest - 1.0f) < 1e-4f,
              "usd: centimetres become metres and z-up becomes y-up (the square stands a metre tall on the floor)");
        check(info.sourceAxes.find("up +Z") != std::string::npos && info.sourceAxes.find("0.01") != std::string::npos && info.skinningMethod == "none",
              "usd: the summary names the stage's axis and unit");
        check(glm::length(mesh.baseColor - glm::vec3(0.2f, 0.4f, 0.6f)) < 1e-5f && std::abs(mesh.roughness - 0.3f) < 1e-5f && std::abs(mesh.metalness - 0.7f) < 1e-5f,
              "usd: a preview surface's color, roughness and metalness are the material's");
        check(mesh.name == "Paint" || mesh.name.find("Paint") != std::string::npos, "usd: the zone carries its material's name");
    } catch (const std::exception& e) {
        fail("usd: a text stage with one square is two triangles, no skeleton", e.what());
    }
    // THE LEG of the glTF group as a skinned stage, in metres with y up: a skeleton of four joints
    // (the last an end marker that carries no weight) and a strip of six points bound to three.
    const char* identity3 = "(1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0), ";
    const auto  at = [&](const char* place) { return std::string("( ") + identity3 + "(" + place + ", 1) )"; };
    const std::string skinned =
        "#usda 1.0\n(\n    defaultPrim = \"Root\"\n    metersPerUnit = 1\n    upAxis = \"Y\"\n)\n\n"
        "def SkelRoot \"Root\" (\n    prepend apiSchemas = [\"SkelBindingAPI\"]\n)\n{\n"
        "    def Skeleton \"Skel\" (\n        prepend apiSchemas = [\"SkelBindingAPI\"]\n    )\n    {\n"
        "        uniform token[] joints = [\"pelvis\", \"pelvis/knee\", \"pelvis/other\", \"pelvis/knee/knee_end\"]\n"
        "        uniform matrix4d[] bindTransforms = [" + at("0, 1, 0") + ", " + at("0, 0.5, 0") + ", " + at("0.2, 0.5, 0") + ", " + at("0, 0, 0.1") + "]\n"
        "        uniform matrix4d[] restTransforms = [" + at("0, 1, 0") + ", " + at("0, -0.5, 0") + ", " + at("0.2, -0.5, 0") + ", " + at("0, -0.5, 0.1") + "]\n"
        "    }\n\n"
        "    def Mesh \"Body\" (\n        prepend apiSchemas = [\"SkelBindingAPI\"]\n    )\n    {\n"
        "        int[] faceVertexCounts = [4, 4]\n"
        "        int[] faceVertexIndices = [0, 2, 3, 1, 2, 4, 5, 3]\n"
        "        point3f[] points = [(-0.1, 1, 0), (0.1, 1, 0), (-0.1, 0.5, 0), (0.1, 0.5, 0), (-0.1, 0, 0), (0.1, 0, 0)]\n"
        "        int[] primvars:skel:jointIndices = [0, 0, 0, 0, 1, 0, 1, 0, 1, 2, 1, 2] (\n            elementSize = 2\n            interpolation = \"vertex\"\n        )\n"
        "        float[] primvars:skel:jointWeights = [1, 0, 1, 0, 1, 0, 1, 0, 0.75, 0.25, 0.75, 0.25] (\n            elementSize = 2\n            interpolation = \"vertex\"\n        )\n"
        "        matrix4d primvars:skel:geomBindTransform = ( (1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0), (0, 0, 0, 1) )\n"
        "        rel skel:skeleton = </Root/Skel>\n"
        "    }\n}\n";
    try {
        RiggedImportInfo info;
        const ModelData  model = UsdFigureImporter().load(writeText("usd/leg.usda", skinned), &info);
        check(model.meshes.size() == 1 && model.meshes[0].indices.size() == 12 && info.skinnedMeshes == 1 && info.skinningMethod == "linear",
              "usd: a skinned stage is read: two quads as four triangles, blended linearly");
        int pelvis = -1, knee = -1, other = -1;
        for (std::size_t i = 0; i < model.bones.size(); ++i) {
            const std::string& name = model.bones[i].name;
            if (name == "pelvis") {
                pelvis = static_cast<int>(i);
            } else if (name == "knee") {
                knee = static_cast<int>(i);
            } else if (name == "other") {
                other = static_cast<int>(i);
            }
        }
        const bool named = model.bones.size() == 3 && pelvis == 0 && knee > 0 && other > 0 && info.prunedLeaves == 1;
        check(named, "usd: its skeleton is the joints that carry skin, named by the last part of their paths (the end marker left out)");
        if (named) {
            const ModelBone& k = model.bones[static_cast<std::size_t>(knee)];
            check(k.parent == pelvis && glm::length(glm::vec3(k.bindGlobal[3]) - glm::vec3(0.0f, 0.5f, 0.0f)) < 1e-5f && k.hasTip &&
                      glm::length(k.tip - glm::vec3(0.0f, 0.0f, 0.1f)) < 1e-5f,
                  "usd: a bone stands at its bind transform, the end marker its parent's tip");
            bool floorBound = false;
            for (const Vertex& v : model.meshes[0].vertices) {
                if (std::abs(v.pos.y) < 1e-5f) {
                    floorBound = floorBound || (static_cast<int>(v.joints.x) == knee && static_cast<int>(v.joints.y) == other && std::abs(v.weights.x - 0.75f) < 1e-6f &&
                                                std::abs(v.weights.y - 0.25f) < 1e-6f);
                }
            }
            check(floorBound, "usd: a point carries its joints' weights, the heavier first");
        }
    } catch (const std::exception& e) {
        fail("usd: a skinned stage is read: two quads as four triangles, blended linearly", e.what());
    }
    checkRefused([] { UsdFigureImporter().load(writeText("usd/not.usda", "this is no stage\n"), nullptr); }, "USD:", "usd: a file that is no stage is refused");
    checkRefused([] { UsdFigureImporter().load(writeText("usd/empty.usda", "#usda 1.0\n\ndef Xform \"Root\"\n{\n}\n"), nullptr); }, "USD: the file holds no mesh",
                 "usd: a stage without a mesh is refused");
}

// ---- the FBX reader -----------------------------------------------------------------------------

/// A 4x4 matrix as an FBX text file writes one: the identity with a translation in its last row.
std::string fbxTranslation(float x, float y, float z) {
    char text[160];
    std::snprintf(text, sizeof(text), "1,0,0,0,0,1,0,0,0,0,1,0,%.9g,%.9g,%.9g,1", static_cast<double>(x), static_cast<double>(y), static_cast<double>(z));
    return text;
}

/// THE LEG of the glTF group as an FBX 7.4 text file, in metres with y up: a strip of six
/// vertices (two quads) skinned to "pelvis" (at height 1), "knee" (half way down) and "other"
/// (beside the knee) by three skin clusters, and "knee_end" under the knee — a bone no cluster
/// names: an exporter's end marker.
std::string legFbx() {
    struct Bone {
        const char* name;
        long long   id;
        long long   parent;
        glm::vec3   local;
        glm::vec3   world;
    };
    const Bone bones[4] = {{"pelvis", 2001, 0, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f)},
                           {"knee", 2002, 2001, glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(0.0f, 0.5f, 0.0f)},
                           {"other", 2003, 2001, glm::vec3(0.2f, -0.5f, 0.0f), glm::vec3(0.2f, 0.5f, 0.0f)},
                           {"knee_end", 2004, 2002, glm::vec3(0.0f, -0.5f, 0.1f), glm::vec3(0.0f, 0.0f, 0.1f)}};
    std::string s = "; FBX 7.4.0 project file\n"
                    "FBXHeaderExtension:  {\n\tFBXHeaderVersion: 1003\n\tFBXVersion: 7400\n}\n"
                    "GlobalSettings:  {\n\tVersion: 1000\n\tProperties70:  {\n"
                    "\t\tP: \"UpAxis\", \"int\", \"Integer\", \"\",1\n\t\tP: \"UpAxisSign\", \"int\", \"Integer\", \"\",1\n"
                    "\t\tP: \"FrontAxis\", \"int\", \"Integer\", \"\",2\n\t\tP: \"FrontAxisSign\", \"int\", \"Integer\", \"\",1\n"
                    "\t\tP: \"CoordAxis\", \"int\", \"Integer\", \"\",0\n\t\tP: \"CoordAxisSign\", \"int\", \"Integer\", \"\",1\n"
                    "\t\tP: \"UnitScaleFactor\", \"double\", \"Number\", \"\",100\n\t}\n}\n"
                    "Objects:  {\n"
                    "\tGeometry: 1000, \"Geometry::Skin\", \"Mesh\" {\n"
                    "\t\tVertices: *18 {\n\t\t\ta: -0.1,1,0,0.1,1,0,-0.1,0.5,0,0.1,0.5,0,-0.1,0,0,0.1,0,0\n\t\t}\n"
                    "\t\tPolygonVertexIndex: *8 {\n\t\t\ta: 0,2,3,-2,2,4,5,-4\n\t\t}\n"
                    "\t}\n"
                    "\tModel: 2000, \"Model::Body\", \"Mesh\" {\n\t\tVersion: 232\n\t}\n";
    for (const Bone& b : bones) {
        char line[512];
        std::snprintf(line, sizeof(line),
                      "\tNodeAttribute: %lld, \"NodeAttribute::%s\", \"LimbNode\" {\n\t\tTypeFlags: \"Skeleton\"\n\t}\n"
                      "\tModel: %lld, \"Model::%s\", \"LimbNode\" {\n\t\tVersion: 232\n\t\tProperties70:  {\n"
                      "\t\t\tP: \"Lcl Translation\", \"Lcl Translation\", \"\", \"A\",%.9g,%.9g,%.9g\n\t\t}\n\t}\n",
                      b.id + 1000, b.name, b.id, b.name, static_cast<double>(b.local.x), static_cast<double>(b.local.y), static_cast<double>(b.local.z));
        s += line;
    }
    s += "\tDeformer: 4000, \"Deformer::Skin\", \"Skin\" {\n\t\tVersion: 101\n\t}\n";
    // The clusters: which vertices a bone moves and by how much, the mesh's place in the bone's
    // frame at the bind (Transform) and the bone's place in the world then (TransformLink).
    const char* indexes[3] = {"*2 {\n\t\t\ta: 0,1\n\t\t}", "*4 {\n\t\t\ta: 2,3,4,5\n\t\t}", "*2 {\n\t\t\ta: 4,5\n\t\t}"};
    const char* weights[3] = {"*2 {\n\t\t\ta: 1,1\n\t\t}", "*4 {\n\t\t\ta: 1,1,0.75,0.75\n\t\t}", "*2 {\n\t\t\ta: 0.25,0.25\n\t\t}"};
    for (int c = 0; c < 3; ++c) {
        const glm::vec3& w = bones[c].world;
        s += "\tDeformer: " + std::to_string(4001 + c) + ", \"SubDeformer::" + bones[c].name + "\", \"Cluster\" {\n\t\tVersion: 100\n";
        s += std::string("\t\tIndexes: ") + indexes[c] + "\n\t\tWeights: " + weights[c] + "\n";
        s += "\t\tTransform: *16 {\n\t\t\ta: " + fbxTranslation(-w.x, -w.y, -w.z) + "\n\t\t}\n";
        s += "\t\tTransformLink: *16 {\n\t\t\ta: " + fbxTranslation(w.x, w.y, w.z) + "\n\t\t}\n\t}\n";
    }
    s += "}\nConnections:  {\n\tC: \"OO\",2000,0\n\tC: \"OO\",1000,2000\n\tC: \"OO\",4000,1000\n";
    for (const Bone& b : bones) {
        s += "\tC: \"OO\"," + std::to_string(b.id) + "," + std::to_string(b.parent) + "\n";
        s += "\tC: \"OO\"," + std::to_string(b.id + 1000) + "," + std::to_string(b.id) + "\n";
    }
    for (int c = 0; c < 3; ++c) {
        s += "\tC: \"OO\"," + std::to_string(4001 + c) + ",4000\n";
        s += "\tC: \"OO\"," + std::to_string(bones[c].id) + "," + std::to_string(4001 + c) + "\n";
    }
    s += "}\n";
    return s;
}

void checkFbx() {
    try {
        RiggedImportInfo info;
        const ModelData  model = FbxFigureImporter().load(writeText("fbx/leg.fbx", legFbx()), &info);
        check(model.meshes.size() == 1 && model.meshes[0].indices.size() == 12 && info.skinnedMeshes == 1, "fbx: a skinned leg written as an FBX text file is read: two quads, four triangles");
        check(model.bones.size() == 3 && info.prunedLeaves == 1 && model.bones[0].name == "pelvis" && model.bones[0].parent == -1 && model.bones[1].parent == 0 &&
                  model.bones[2].parent == 0,
              "fbx: its skeleton is the bones a skin cluster names, parents first (the end marker left out)");
        const ModelBone* knee = nullptr;
        int              kneeBone = -1, otherBone = -1;
        for (std::size_t i = 0; i < model.bones.size(); ++i) {
            if (model.bones[i].name == "knee") {
                knee = &model.bones[i];
                kneeBone = static_cast<int>(i);
            } else if (model.bones[i].name == "other") {
                otherBone = static_cast<int>(i);
            }
        }
        check(knee != nullptr && glm::length(glm::vec3(knee->bindGlobal[3]) - glm::vec3(0.0f, 0.5f, 0.0f)) < 1e-5f &&
                  glm::length(glm::vec3(model.bones[0].bindGlobal[3]) - glm::vec3(0.0f, 1.0f, 0.0f)) < 1e-5f,
              "fbx: a bone stands where its cluster's bind matrix puts it");
        check(knee != nullptr && knee->hasTip && glm::length(knee->tip - glm::vec3(0.0f, 0.0f, 0.1f)) < 1e-5f, "fbx: the end marker is its parent's tip");
        const MeshData& mesh = model.meshes.at(0);
        glm::vec3       lo(1e9f), hi(-1e9f);
        bool            pelvisBound = false, floorBound = false;
        for (const Vertex& v : mesh.vertices) {
            lo = glm::min(lo, v.pos);
            hi = glm::max(hi, v.pos);
            if (std::abs(v.pos.y - 1.0f) < 1e-5f) {
                pelvisBound = pelvisBound || (v.joints == glm::uvec4(0u) && v.weights == glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
            }
            if (std::abs(v.pos.y) < 1e-5f) {
                floorBound = floorBound || (static_cast<int>(v.joints.x) == kneeBone && static_cast<int>(v.joints.y) == otherBone &&
                                            std::abs(v.weights.x - 0.75f) < 1e-6f && std::abs(v.weights.y - 0.25f) < 1e-6f);
            }
        }
        check(glm::length(lo - glm::vec3(-0.1f, 0.0f, 0.0f)) < 1e-5f && glm::length(hi - glm::vec3(0.1f, 1.0f, 0.0f)) < 1e-5f && mesh.vertices.size() >= 6,
              "fbx: the vertices stand at their bind positions, in metres");
        check(pelvisBound && floorBound, "fbx: a vertex carries its clusters' weights, the heavier first");
        check(info.sourceAxes.find("up +Y") != std::string::npos && !info.skinningMethod.empty() && info.bones == 3, "fbx: the summary names the file's axes and its skinning");
    } catch (const std::exception& e) {
        fail("fbx: a skinned leg written as an FBX text file is read: two quads, four triangles", e.what());
    }
    checkRefused([] { FbxFigureImporter().load(writeText("fbx/not.fbx", "this is no FBX file\n"), nullptr); }, "FBX:", "fbx: a file that is no FBX is refused");
    checkRefused([] {
        std::string cut = legFbx();
        cut.resize(cut.size() / 3);
        FbxFigureImporter().load(writeText("fbx/cut.fbx", cut), nullptr);
    }, "FBX:", "fbx: a file cut short is refused");
}

} // namespace

void checkRigged() {
    checkSkeletonSteps();
    checkFinish();
    checkTextureFinder();
    checkUsd();
    checkFbx();
}

} // namespace importcheck
