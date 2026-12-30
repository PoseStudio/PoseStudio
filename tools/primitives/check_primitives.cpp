// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file check_primitives.cpp
 * @brief The guard of THE PRIMITIVES (scene/primitives.h): what the Create menu's shapes promise.
 *
 * Every shape: finite points, unit normals, texture coordinates within 0..1, no triangle without
 * an area, every triangle wound to agree with its normals. A CLOSED shape (cube, wedge, sphere,
 * cylinder, cone, torus, capsule): closed — every edge shared by exactly two triangles, by
 * position — its normals pointing OUT (the volume its triangles enclose is positive, and is the
 * shape's own), standing on the floor at its stated size. An OPEN one (plane, cycloramas): its
 * only open edges are its outer rim, it faces up and into the room, it lies a hair over the
 * floor. A smooth shape is smooth where its patches meet (two vertices at one place carry one
 * normal). And the names: a kind's key and its source text lead back to the kind.
 *
 * scene/primitives.cpp alone: std + GLM; no Qt, no device.
 */

#include "primitives.h"

#include "checktool.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using checktool::check;
using checktool::nearly;
using checktool::note;
using checktool::section;
using pose::PrimitiveKind;

const PrimitiveKind kAll[] = {PrimitiveKind::Cube,    PrimitiveKind::Wedge,   PrimitiveKind::Sphere,     PrimitiveKind::Cylinder,
                              PrimitiveKind::Cone,    PrimitiveKind::Torus,   PrimitiveKind::Capsule,    PrimitiveKind::Plane,
                              PrimitiveKind::Cyclorama1, PrimitiveKind::Cyclorama2};

bool isClosed(PrimitiveKind kind) {
    return kind != PrimitiveKind::Plane && kind != PrimitiveKind::Cyclorama1 && kind != PrimitiveKind::Cyclorama2;
}

/// Whether two vertices at one place must carry one normal (a shape with no hard edge).
bool isSmooth(PrimitiveKind kind) {
    return kind == PrimitiveKind::Sphere || kind == PrimitiveKind::Torus || kind == PrimitiveKind::Capsule ||
           kind == PrimitiveKind::Cyclorama1 || kind == PrimitiveKind::Cyclorama2;
}

/// A place to a hundredth of a millimetre: two vertices there are one point.
using Place = std::tuple<long long, long long, long long>;

Place placeOf(const glm::vec3& p) {
    const auto q = [](float v) { return static_cast<long long>(std::llround(static_cast<double>(v) * 1.0e5)); };
    return {q(p.x), q(p.y), q(p.z)};
}

std::string named(PrimitiveKind kind, const char* what) { return std::string(pose::primitiveKey(kind)) + ": " + what; }

struct Measured {
    glm::vec3 lo{0.0f};
    glm::vec3 hi{0.0f};
    double    volume = 0.0;
};

/// The checks every shape passes; returns its bounds and the volume its triangles enclose.
Measured checkShape(PrimitiveKind kind) {
    const pose::ModelData model = pose::makePrimitive(kind);
    Measured              out;
    if (!check(model.meshes.size() == 1, named(kind, "is one mesh").c_str())) {
        return out;
    }
    const pose::MeshData&             mesh = model.meshes[0];
    const std::vector<pose::Vertex>&  v = mesh.vertices;
    const std::vector<std::uint32_t>& idx = mesh.indices;
    check(mesh.name == pose::primitiveName(kind) && mesh.translucencyWeight == 0.0f && mesh.opacity == 1.0f,
          named(kind, "is named after its kind, opaque and matte").c_str());
    const bool cyclorama = kind == PrimitiveKind::Cyclorama1 || kind == PrimitiveKind::Cyclorama2;
    // A cyclorama is a studio's white; every other shape the default mid grey of a new model.
    check(cyclorama ? mesh.baseColor == glm::vec3(0.8f) : mesh.baseColor == pose::MeshData().baseColor,
          named(kind, cyclorama ? "is a studio's white" : "is the default grey").c_str());
    check(model.bones.empty() && model.backdrop == cyclorama,
          named(kind, "has no skeleton, and is a backdrop only if it is a cyclorama").c_str());
    const bool floor = cyclorama || kind == pose::PrimitiveKind::Plane;
    check(model.floorLift == (floor ? pose::kPrimitiveFloorLift : 0.0f),
          named(kind, "says how far over the floor it is meant to lie: a hair for a made floor, nothing otherwise").c_str());

    bool inRange = !v.empty() && !idx.empty() && idx.size() % 3 == 0;
    for (const std::uint32_t i : idx) {
        inRange = inRange && i < v.size();
    }
    if (!check(inRange, named(kind, "has triangles whose corners are its vertices").c_str())) {
        return out;
    }

    bool finite = true;
    bool unit = true;
    bool uvs = true;
    out.lo = glm::vec3(1.0e9f);
    out.hi = glm::vec3(-1.0e9f);
    for (const pose::Vertex& p : v) {
        finite = finite && std::isfinite(p.pos.x) && std::isfinite(p.pos.y) && std::isfinite(p.pos.z);
        unit = unit && std::abs(glm::length(p.normal) - 1.0f) < 1.0e-4f;
        uvs = uvs && p.uv.x >= 0.0f && p.uv.x <= 1.0f && p.uv.y >= 0.0f && p.uv.y <= 1.0f;
        out.lo = glm::min(out.lo, p.pos);
        out.hi = glm::max(out.hi, p.pos);
    }
    check(finite, named(kind, "every point is a place").c_str());
    check(unit, named(kind, "every normal is a unit long").c_str());
    check(uvs, named(kind, "every texture coordinate lies within the picture").c_str());

    // Triangles: an area each, wound as their normals say; the edges counted by place.
    std::map<std::pair<Place, Place>, int> edges;
    int                                    flat = 0;
    int                                    against = 0;
    float                                  leastAgreement = 1.0f;
    for (std::size_t t = 0; t + 2 < idx.size(); t += 3) {
        const pose::Vertex& a = v[idx[t]];
        const pose::Vertex& b = v[idx[t + 1]];
        const pose::Vertex& c = v[idx[t + 2]];
        const glm::vec3     face = glm::cross(b.pos - a.pos, c.pos - a.pos);
        const float         area = glm::length(face);
        if (area < 1.0e-9f) {
            ++flat;
            continue;
        }
        const glm::vec3 unitFace = face / area;
        for (const pose::Vertex* corner : {&a, &b, &c}) {
            const float agreement = glm::dot(unitFace, corner->normal);
            leastAgreement = std::min(leastAgreement, agreement);
            if (agreement <= 0.0f) {
                ++against;
            }
        }
        out.volume += static_cast<double>(glm::dot(a.pos, glm::cross(b.pos, c.pos))) / 6.0;
        const Place places[3] = {placeOf(a.pos), placeOf(b.pos), placeOf(c.pos)};
        for (int e = 0; e < 3; ++e) {
            const Place& from = places[e];
            const Place& to = places[(e + 1) % 3];
            ++edges[from < to ? std::make_pair(from, to) : std::make_pair(to, from)];
        }
    }
    check(flat == 0, named(kind, "has no triangle without an area").c_str());
    check(against == 0, named(kind, "every triangle is wound the way its normals face").c_str(),
          ("least agreement " + std::to_string(leastAgreement)).c_str());

    int open = 0;
    int crowded = 0;
    int offRim = 0;
    for (const auto& [edge, count] : edges) {
        if (count > 2) {
            ++crowded;
        }
        if (count != 1) {
            continue;
        }
        ++open;
        // An open edge of an open shape lies on its rim: both ends at one of the bounds.
        const auto onRim = [&](const Place& p) {
            const Place lo = placeOf(out.lo);
            const Place hi = placeOf(out.hi);
            const bool  flatShape = kind == PrimitiveKind::Plane;
            return std::get<0>(p) == std::get<0>(hi) || std::get<2>(p) == std::get<2>(hi) ||
                   (!flatShape && std::get<1>(p) == std::get<1>(hi)) ||
                   ((flatShape || kind == PrimitiveKind::Cyclorama1) && std::get<0>(p) == std::get<0>(lo)) ||
                   (flatShape && std::get<2>(p) == std::get<2>(lo));
        };
        if (!onRim(edge.first) || !onRim(edge.second)) {
            ++offRim;
        }
    }
    check(crowded == 0, named(kind, "no edge is shared by more than two triangles").c_str());
    if (isClosed(kind)) {
        check(open == 0, named(kind, "is closed: every edge is shared by two triangles").c_str(),
              (std::to_string(open) + " open edges").c_str());
        check(out.volume > 0.0, named(kind, "its normals point out of it").c_str());
    } else {
        check(open > 0 && offRim == 0, named(kind, "is open at its rim alone: its pieces meet with no gap").c_str(),
              (std::to_string(offRim) + " open edges off the rim").c_str());
    }

    if (isSmooth(kind)) {
        // Where two vertices stand at one place they carry one normal: no crease at a join.
        std::map<Place, glm::vec3> normalAt;
        float                      worst = 1.0f;
        for (const pose::Vertex& p : v) {
            const auto [it, added] = normalAt.emplace(placeOf(p.pos), p.normal);
            if (!added) {
                worst = std::min(worst, glm::dot(it->second, p.normal));
            }
        }
        check(worst > 0.9999f, named(kind, "is smooth where its pieces meet").c_str(),
              ("least agreement of two normals at one place " + std::to_string(worst)).c_str());
    }
    return out;
}

bool sized(const Measured& m, const glm::vec3& lo, const glm::vec3& hi, float tolerance = 1.0e-4f) {
    return glm::all(glm::lessThan(glm::abs(m.lo - lo), glm::vec3(tolerance))) &&
           glm::all(glm::lessThan(glm::abs(m.hi - hi), glm::vec3(tolerance)));
}

void checkShapes() {
    section("the shapes");
    const double pi = glm::pi<double>();
    const float  lift = pose::kPrimitiveFloorLift;
    {
        const Measured m = checkShape(PrimitiveKind::Cube);
        check(sized(m, {-0.5f, 0.0f, -0.5f}, {0.5f, 1.0f, 0.5f}) && nearly(m.volume, 1.0, 1.0e-4), "cube: a metre each way, on the floor");
    }
    {
        const Measured m = checkShape(PrimitiveKind::Wedge);
        check(sized(m, {-0.5f, 0.0f, -0.5f}, {0.5f, 1.0f, 0.5f}) && nearly(m.volume, 0.5, 1.0e-4), "wedge: half a cube, on the floor");
        // Its high side is at the back: the slope falls toward the front.
        const pose::ModelData wedge = pose::makePrimitive(PrimitiveKind::Wedge);
        bool                  highAtBack = true;
        for (const pose::Vertex& p : wedge.meshes[0].vertices) {
            highAtBack = highAtBack && (p.pos.y < 0.5f || p.pos.z < 0.0f);
        }
        check(highAtBack, "wedge: its upright face is at the back");
    }
    {
        const Measured m = checkShape(PrimitiveKind::Sphere);
        check(sized(m, {-0.5f, 0.0f, -0.5f}, {0.5f, 1.0f, 0.5f}, 1.0e-3f) && nearly(m.volume, pi / 6.0, 0.004),
              "sphere: a metre across, on the floor");
    }
    {
        const Measured m = checkShape(PrimitiveKind::Cylinder);
        check(sized(m, {-0.5f, 0.0f, -0.5f}, {0.5f, 1.0f, 0.5f}, 1.0e-3f) && nearly(m.volume, pi / 4.0, 0.004),
              "cylinder: a metre across and high, on the floor");
    }
    {
        const Measured m = checkShape(PrimitiveKind::Cone);
        check(sized(m, {-0.5f, 0.0f, -0.5f}, {0.5f, 1.0f, 0.5f}, 1.0e-3f) && nearly(m.volume, pi / 12.0, 0.002),
              "cone: a metre across and high, on the floor");
    }
    {
        const Measured m = checkShape(PrimitiveKind::Torus);
        check(sized(m, {-0.5f, 0.0f, -0.5f}, {0.5f, 0.25f, 0.5f}, 1.0e-3f) && nearly(m.volume, 2.0 * pi * pi * 0.375 * 0.125 * 0.125, 0.002),
              "torus: a metre across, lying flat on the floor");
    }
    {
        const Measured m = checkShape(PrimitiveKind::Capsule);
        check(sized(m, {-0.25f, 0.0f, -0.25f}, {0.25f, 1.0f, 0.25f}, 1.0e-3f) &&
                  nearly(m.volume, pi * 0.0625 * 0.5 + 4.0 / 3.0 * pi * 0.015625, 0.002),
              "capsule: half a metre across, a metre high, standing on the floor");
    }
    {
        const Measured m = checkShape(PrimitiveKind::Plane);
        check(sized(m, {-1.0f, lift, -1.0f}, {1.0f, lift, 1.0f}), "plane: two metres square, a hair over the floor");
        const pose::ModelData plane = pose::makePrimitive(PrimitiveKind::Plane);
        check(plane.meshes[0].vertices[0].normal.y > 0.999f, "plane: faces up");
    }
    for (const PrimitiveKind kind : {PrimitiveKind::Cyclorama1, PrimitiveKind::Cyclorama2}) {
        const Measured m = checkShape(kind);
        const float left = kind == PrimitiveKind::Cyclorama2 ? -4.0f : -9.0f;
        check(sized(m, {left, lift, -3.0f}, {left + 18.0f, 6.0f + lift, 6.0f}, 1.0e-4f),
              named(kind, "eighteen metres wide, a wall 6 m high three metres behind the origin, a hair over the floor").c_str());
        const pose::ModelData cyc = pose::makePrimitive(kind);
        bool                  intoTheRoom = true;
        bool                  floorUnderOrigin = false;
        bool                  sideWall = false;
        for (const pose::Vertex& p : cyc.meshes[0].vertices) {
            intoTheRoom = intoTheRoom && p.normal.y > -1.0e-4f && p.normal.z > -1.0e-4f && p.normal.x > -1.0e-4f;
            floorUnderOrigin = floorUnderOrigin || (p.normal.y > 0.999f && std::abs(p.pos.y - lift) < 1.0e-5f && p.pos.z > 0.0f);
            sideWall = sideWall || (p.normal.x > 0.999f && p.pos.y > 2.0f);
        }
        check(intoTheRoom, named(kind, "every part of it faces up or into the room").c_str());
        check(floorUnderOrigin, named(kind, "has a flat floor in front of the origin").c_str());
        check(sideWall == (kind == PrimitiveKind::Cyclorama2), named(kind, "has a side wall only with two walls").c_str());
    }
}

void checkNames() {
    section("the names");
    bool keys = true;
    bool sources = true;
    for (const PrimitiveKind kind : kAll) {
        PrimitiveKind back = PrimitiveKind::Cube;
        keys = keys && pose::primitiveFromKey(pose::primitiveKey(kind), back) && back == kind;
        PrimitiveKind fromSource = PrimitiveKind::Cube;
        sources = sources && pose::primitiveFromSource(pose::primitiveSource(kind), fromSource) && fromSource == kind &&
                  pose::isGeneratedSource(pose::primitiveSource(kind));
    }
    check(keys, "every kind's key names that kind");
    check(sources, "every kind's source text names that kind, and is no file");
    PrimitiveKind kind = PrimitiveKind::Cube;
    check(pose::primitiveFromKey("TORUS", kind) && kind == PrimitiveKind::Torus, "a key is read in any case");
    check(!pose::primitiveFromKey("teapot", kind) && !pose::primitiveFromSource("primitive:teapot", kind) &&
              !pose::primitiveFromSource("cube", kind),
          "a word that names no kind names none");
    check(pose::primitiveSource(PrimitiveKind::Cyclorama2) == "primitive:cyclorama2", "a source text is `primitive:` and the key");
    check(pose::isGeneratedSource(pose::kNullSource), "a null's source is no file either");
    check(!pose::isGeneratedSource("C:/models/cube.obj") && !pose::isGeneratedSource("") && !pose::isGeneratedSource("primitive:"),
          "a file's path, and nothing, are not generated sources");
    check(std::string(pose::primitiveName(PrimitiveKind::Sphere)) == "Sphere" &&
              std::string(pose::primitiveName(PrimitiveKind::Cyclorama1)) == std::string(pose::primitiveName(PrimitiveKind::Cyclorama2)),
          "a new one is called by its kind (both cycloramas: Cyclorama)");
}

const char* const kUsage =
    "usage: PoseStudioPrimitiveCheck    the checks of the Create menu's primitives: their shapes and their names\n"
    "                                   (CTest primitive-check); it takes no arguments\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {}, kUsage); code >= 0) {
        return code;
    }
    checkShapes();
    checkNames();
    return checktool::finish();
}
