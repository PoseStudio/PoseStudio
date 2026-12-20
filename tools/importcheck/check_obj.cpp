// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_obj.cpp
 * @brief The import check's group for the Wavefront OBJ reader (import/obj/objimporter.h): a
 *        cube with its MTL written here and read back, and the files the reader must refuse or
 *        repair.
 */

#include "checks.h"

#include "modeldata.h"
#include "objimporter.h"

#include <glm/glm.hpp>

#include <cmath>
#include <filesystem>
#include <string>

using namespace pose;

namespace importcheck {

namespace {

/// A unit cube's eight corners and six quads, with texture coordinates and (optionally) normals.
/// The first three faces use the material "painted", the last three "metal".
std::string cubeObj(bool withNormals, const char* mtl) {
    std::string s = std::string("mtllib ") + mtl + "\n";
    s += "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 0 0 1\nv 1 0 1\nv 1 1 1\nv 0 1 1\n";
    s += "vt 0 0\nvt 1 0\nvt 1 1\nvt 0.25 0.75\n";
    if (withNormals) {
        s += "vn 0 0 -1\nvn 0 0 1\nvn -1 0 0\nvn 1 0 0\nvn 0 -1 0\nvn 0 1 0\n";
    }
    const char* faces[6][4] = {{"1", "4", "3", "2"}, {"5", "6", "7", "8"}, {"1", "5", "8", "4"},
                               {"2", "3", "7", "6"}, {"1", "2", "6", "5"}, {"4", "8", "7", "3"}};
    for (int f = 0; f < 6; ++f) {
        if (f == 0) {
            s += "usemtl painted\n";
        } else if (f == 3) {
            s += "usemtl metal\n";
        }
        s += "f";
        for (int c = 0; c < 4; ++c) {
            s += std::string(" ") + faces[f][c] + "/" + std::to_string(c + 1);
            if (withNormals) {
                s += "/" + std::to_string(f + 1);
            }
        }
        s += "\n";
    }
    return s;
}

const MeshData* meshNamed(const ModelData& model, const char* name) {
    for (const MeshData& m : model.meshes) {
        if (m.name == name) {
            return &m;
        }
    }
    return nullptr;
}

bool unitNormals(const MeshData& mesh) {
    for (const Vertex& v : mesh.vertices) {
        const float len = glm::length(v.normal);
        if (!std::isfinite(len) || std::abs(len - 1.0f) > 1e-4f) {
            return false;
        }
    }
    return !mesh.vertices.empty();
}

void checkCube() {
    writeText("obj/cube.mtl", "newmtl painted\nKd 0.2 0.4 0.6\nPr 0.3\nPm 0.7\nKs 0.5 0.5 0.5\nNi 1.45\n"
                              "newmtl metal\nKd 0.8 0.8 0.8\nNs 250\nKe 2 1 0.5\nd 0.5\n");
    const std::string path = writeText("obj/cube.obj", cubeObj(true, "cube.mtl"));
    ModelData         model;
    try {
        model = ObjImporter().load(path);
    } catch (const std::exception& e) {
        fail("obj: a cube with its materials is read", e.what());
        return;
    }
    check(model.meshes.size() == 2 && model.bones.empty(), "obj: a cube of two materials is two zones and no skeleton");
    const MeshData* painted = meshNamed(model, "painted");
    const MeshData* metal = meshNamed(model, "metal");
    if (painted == nullptr || metal == nullptr) {
        fail("obj: the zones carry their materials' names", "a zone is missing");
        return;
    }
    check(painted->indices.size() == 18 && metal->indices.size() == 18, "obj: each zone has its three quads as six triangles");
    check(painted->vertices.size() == 12 && metal->vertices.size() == 12, "obj: a corner shared by faces of different normals is a vertex of each");
    check(!painted->normalsGenerated && unitNormals(*painted), "obj: the file's own normals are kept");
    checkNear(painted->baseColor.g, 0.4, 1e-6, "obj: Kd is the base color");
    checkNear(painted->roughness, 0.3, 1e-6, "obj: Pr is the roughness");
    checkNear(painted->metalness, 0.7, 1e-6, "obj: Pm is the metalness");
    checkNear(painted->specularWeight, 1.0, 1e-6, "obj: a Ks of 0.5 grey is the standard dielectric");
    checkNear(painted->ior, 1.45, 1e-6, "obj: Ni is the index of refraction");
    checkNear(metal->roughness, 0.5, 1e-6, "obj: without Pr, Ns gives the roughness (1 - sqrt(Ns / 1000))");
    check(metal->emissionColor == glm::vec3(1.0f, 0.5f, 0.25f) && metal->emission == 2.0f, "obj: Ke is a full-brightness color and a factor");
    checkNear(metal->opacity, 0.5, 1e-6, "obj: d is the opacity");
    // The fourth texture coordinate is (0.25, 0.75): the file's v runs up, the renderer's down.
    bool flipped = false;
    for (const Vertex& v : painted->vertices) {
        flipped = flipped || (std::abs(v.uv.x - 0.25f) < 1e-6f && std::abs(v.uv.y - 0.25f) < 1e-6f);
    }
    check(flipped, "obj: texture coordinates are turned over (v down)");
}

/// One quad with texture coordinates under the material "m" of the library @p mtl.
std::string quadObj(const char* mtl) {
    return std::string("mtllib ") + mtl + "\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\n"
                                         "usemtl m\nf 1/1/1 2/2/1 3/3/1 4/4/1\n";
}

bool sameFile(const std::string& path, const std::filesystem::path& want) {
    std::error_code ec;
    return !path.empty() && std::filesystem::equivalent(std::filesystem::path(path), want, ec);
}

void checkTextures() {
    // The maps an MTL names, as its author's machine had them: an absolute path that leads
    // nowhere here (the file lies beside the .obj), a quoted name with a space, a relative path
    // into a folder, and one that is nowhere.
    const std::filesystem::path dir = workFolder() / "obj" / "textured";
    writeBytes("obj/textured/skin.png", tinyPng());
    writeBytes("obj/textured/maps/rough one.png", tinyPng());
    writeBytes("obj/textured/deep/er/normal.png", tinyPng());
    writeText("obj/textured/quad.mtl", "newmtl m\nKd 0.2 0.4 0.6\nmap_Kd C:\\Users\\artist\\tex\\skin.png\nmap_Pr \"maps/rough one.png\"\n"
                                       "norm elsewhere/normal.png\nmap_Ks gone.png\n");
    try {
        const ModelData model = ObjImporter().load(writeText("obj/textured/quad.obj", quadObj("quad.mtl")));
        const MeshData& mesh = model.meshes.at(0);
        check(sameFile(mesh.diffuse.path, dir / "skin.png"), "obj: a map named by another machine's path is found by its file name beside the .obj");
        check(sameFile(mesh.roughnessMap.path, dir / "maps" / "rough one.png"), "obj: a quoted name with a space is found where the MTL says");
        check(sameFile(mesh.normal.path, dir / "deep" / "er" / "normal.png") && mesh.normalMode == 1, "obj: a map is found by its name under the .obj's folder");
        check(mesh.specMask.path.empty(), "obj: a map that is nowhere leaves its slot empty");
        check(model.notes.size() == 1 && model.notes[0] == "texture not found: gone.png", "obj: ... and the import says which");
        check(mesh.baseColor == glm::vec3(1.0f), "obj: under a base color map that is there, the base color is white (Kd does not dim the map)");
    } catch (const std::exception& e) {
        fail("obj: the maps an MTL names are found", e.what());
    }
    try {
        // map_Kd with no Kd at all: the parser's placeholder grey must not dim the map either.
        writeText("obj/textured/nokd.mtl", "newmtl m\nmap_Kd skin.png\n");
        const ModelData bare = ObjImporter().load(writeText("obj/textured/nokd.obj", quadObj("nokd.mtl")));
        check(bare.meshes.at(0).baseColor == glm::vec3(1.0f), "obj: ... nor does the parser's placeholder where the MTL has no Kd");
        // A map that is not there: the authored color is what the surface has left.
        writeText("obj/textured/lost.mtl", "newmtl m\nKd 0.2 0.4 0.6\nmap_Kd lost.png\n");
        const ModelData lost = ObjImporter().load(writeText("obj/textured/lost.obj", quadObj("lost.mtl")));
        check(lost.meshes.at(0).diffuse.path.empty() && std::abs(lost.meshes.at(0).baseColor.g - 0.4f) < 1e-6f,
              "obj: a base color map that is nowhere leaves Kd as the color");
    } catch (const std::exception& e) {
        fail("obj: the base color under a map", e.what());
    }
    try {
        // Maps named with no value beside them: a factor of one over the map — where the map is.
        writeText("obj/textured/mapsonly.mtl", "newmtl m\nKd 0.5 0.5 0.5\nmap_Pr skin.png\nmap_Pm skin.png\nmap_Ke skin.png\n");
        const MeshData there = ObjImporter().load(writeText("obj/textured/mapsonly.obj", quadObj("mapsonly.mtl"))).meshes.at(0);
        check(there.roughness == 1.0f && there.metalness == 1.0f && there.emission == 1.0f && there.emissionColor == glm::vec3(1.0f) &&
                  !there.roughnessMap.path.empty() && !there.metalnessMap.path.empty() && !there.emissionMap.path.empty(),
              "obj: a map named without a value is read under a factor of one");
        writeText("obj/textured/mapsgone.mtl", "newmtl m\nKd 0.5 0.5 0.5\nmap_Pr no1.png\nmap_Pm no2.png\nmap_Ke no3.png\n");
        const MeshData gone = ObjImporter().load(writeText("obj/textured/mapsgone.obj", quadObj("mapsgone.mtl"))).meshes.at(0);
        const MeshData plain;
        check(gone.roughness == plain.roughness && gone.metalness == plain.metalness && gone.emission == plain.emission,
              "obj: ... and one that is nowhere leaves the surface as if it were not named (not fully rough, fully metal and glowing)");
    } catch (const std::exception& e) {
        fail("obj: maps named without a value", e.what());
    }
}

void checkRepairsAndRefusals() {
    {
        const std::string path = writeText("obj/nonormals.obj", cubeObj(false, "cube.mtl"));
        try {
            const ModelData model = ObjImporter().load(path);
            bool            all = !model.meshes.empty();
            for (const MeshData& m : model.meshes) {
                all = all && m.normalsGenerated && unitNormals(m);
            }
            check(all, "obj: a file without normals gets them, and says they were generated");
        } catch (const std::exception& e) {
            fail("obj: a file without normals gets them, and says they were generated", e.what());
        }
    }
    {
        // One face with normals, one without: legal, and the second must not stay unlit.
        const std::string path = writeText("obj/mixed.obj", "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 0 0 1\nvn 0 0 1\n"
                                                            "f 1//1 2//1 3//1\nf 1 3 4\nf 1 4 5\n");
        try {
            const ModelData model = ObjImporter().load(path);
            check(model.meshes.size() == 1 && unitNormals(model.meshes[0]) && !model.meshes[0].normalsGenerated,
                  "obj: faces without normals among faces with them are given theirs");
        } catch (const std::exception& e) {
            fail("obj: faces without normals among faces with them are given theirs", e.what());
        }
    }
    {
        // A normal that is not a finite number is no normal. (Written as a program prints an
        // infinite float, `inf`; tinyobjloader 2.0 refuses a literal beyond a double's range —
        // below.)
        const std::string path = writeText("obj/badnormal.obj", "v 0 0 0\nv 1 0 0\nv 1 1 0\nvn inf 0 0\nvn 0 0 1\nf 1//1 2//2 3//2\n");
        try {
            const ModelData model = ObjImporter().load(path);
            check(model.meshes.size() == 1 && unitNormals(model.meshes[0]) && !model.meshes[0].normalsGenerated,
                  "obj: a normal that is not a finite number is replaced by its face's");
        } catch (const std::exception& e) {
            fail("obj: a normal that is not a finite number is replaced by its face's", e.what());
        }
    }
    {
        // An index past the vertex pool: the parser only warns.
        const std::string path = writeText("obj/badindex.obj", "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nf 1 2 3\nf 1 3 999\nf 1 3 4\n");
        try {
            const ModelData model = ObjImporter().load(path);
            check(model.meshes.size() == 1 && model.meshes[0].indices.size() == 6, "obj: a face that names a vertex the file has not got is skipped");
        } catch (const std::exception& e) {
            fail("obj: a face that names a vertex the file has not got is skipped", e.what());
        }
    }
    {
        // A coordinate written as an infinity (`inf`, as a program prints an infinite float).
        const std::string path = writeText("obj/infinite.obj", "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv inf 0 0\nf 1 2 3\nf 1 3 4\nf 1 2 5\n");
        try {
            const ModelData model = ObjImporter().load(path);
            bool            finite = model.meshes.size() == 1;
            for (const Vertex& v : finite ? model.meshes[0].vertices : std::vector<Vertex>()) {
                finite = finite && std::isfinite(v.pos.x) && std::isfinite(v.pos.y) && std::isfinite(v.pos.z);
            }
            check(finite && model.meshes[0].indices.size() == 6, "obj: a vertex at a position that is not a number goes with its triangle");
            check(model.notes.size() == 1 && model.notes[0].find("not a number") != std::string::npos, "obj: ... and the import says so");
        } catch (const std::exception& e) {
            fail("obj: a vertex at a position that is not a number goes with its triangle", e.what());
        }
    }
    // A NUMBER BEYOND EVEN A DOUBLE'S RANGE (1e999) refuses the file, naming its line: since
    // tinyobjloader 2.0 such a literal is a parse error where 2.0.0rc13 read it as an infinity.
    // No program writing floats produces one (an infinite float prints as `inf`, read above).
    checkRefused([] { ObjImporter().load(writeText("obj/beyond.obj", "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 1e999 0 0\nf 1 2 3\n")); },
                 "beyond.obj:5:", "obj: a number beyond any float's range refuses the file, naming its line");
    checkRefused([] { ObjImporter().load(writeText("obj/points.obj", "v 0 0 0\nv 1 0 0\nv 1 1 0\n")); }, "holds no faces",
                 "obj: a file of vertices alone is refused");
    checkRefused([] { ObjImporter().load(writeBytes("obj/zipped.obj", {0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x01, 0x02})); },
                 "gzip-compressed", "obj: a gzip stream under an .obj name is refused, by name");
    checkRefused([] { ObjImporter().load((workFolder() / "obj" / "not-there.obj").generic_string()); }, "Failed to load OBJ",
                 "obj: a file that is not there is refused");
}

} // namespace

void checkObj() {
    checkCube();
    checkTextures();
    checkRepairsAndRefusals();
}

} // namespace importcheck
