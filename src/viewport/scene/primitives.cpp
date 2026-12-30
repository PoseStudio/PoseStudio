// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

/**
 * @file primitives.cpp
 * @brief The primitives' shapes (primitives.h has what each is and what every one promises).
 *
 * HOW A SHAPE IS MADE. Every shape is a few PATCHES, each a grid of points given by a function of
 * two numbers (a wall, a cap's fan, a tube, a quarter of a cove): Shape::patch walks the grid,
 * writes a vertex a point — its place, its normal, its texture coordinate — and two triangles a
 * cell. Two rules are the builder's, so that no shape has to remember them:
 *   - A TRIANGLE IS WOUND BY ITS NORMALS: its corners are put in the order whose face normal
 *     agrees with the normals of its vertices (the mesh shader lights a face by the side it is
 *     seen from; a triangle wound against its normals would be lit inside out).
 *   - A TRIANGLE WITH NO AREA IS LEFT OUT (a grid's cells at a pole or an apex collapse to one).
 * Where two patches meet, their points coincide and carry the same normal, so the surface is
 * smooth across the join though the vertices are each patch's own (a texture coordinate may
 * differ there).
 */

#include "primitives.h"

#include <glm/gtc/constants.hpp>

#include <cmath>
#include <functional>

namespace pose {

namespace {

constexpr float kPi = glm::pi<float>();
constexpr float kHalfPi = glm::half_pi<float>();

struct KindRow {
    PrimitiveKind kind;
    const char*   name;
    const char*   key;
};

constexpr KindRow kKinds[kPrimitiveKindCount] = {
    {PrimitiveKind::Cube, "Cube", "cube"},
    {PrimitiveKind::Wedge, "Wedge", "wedge"},
    {PrimitiveKind::Sphere, "Sphere", "sphere"},
    {PrimitiveKind::Cylinder, "Cylinder", "cylinder"},
    {PrimitiveKind::Cone, "Cone", "cone"},
    {PrimitiveKind::Torus, "Torus", "torus"},
    {PrimitiveKind::Capsule, "Capsule", "capsule"},
    {PrimitiveKind::Plane, "Plane", "plane"},
    {PrimitiveKind::Cyclorama1, "Cyclorama", "cyclorama1"},
    {PrimitiveKind::Cyclorama2, "Cyclorama", "cyclorama2"},
};

constexpr const char* kPrimitivePrefix = "primitive:";

const KindRow& rowOf(PrimitiveKind kind) {
    for (const KindRow& row : kKinds) {
        if (row.kind == kind) {
            return row;
        }
    }
    return kKinds[0];
}

std::string lowered(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return text;
}

/// The angle of the share @p s of a whole turn — and of NO turn at its end, so that a patch that
/// goes all the way round ends on the very points it began with (to the bit, not to a rounding).
float turnOf(float s) { return s >= 1.0f ? 0.0f : s * 2.0f * kPi; }

/// (cos, sin) of the share @p t of a QUARTER turn, exact at both ends for the same reason.
glm::vec2 quarterOf(float t) {
    if (t <= 0.0f) {
        return {1.0f, 0.0f};
    }
    if (t >= 1.0f) {
        return {0.0f, 1.0f};
    }
    return {std::cos(kHalfPi * t), std::sin(kHalfPi * t)};
}

/// One point of a patch.
struct Point {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv{0.0f};
};

/// The shape being made: its vertices and triangles, and the builder's two rules (the file
/// comment).
struct Shape {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;

    uint32_t add(const Point& p) {
        Vertex v;
        v.pos = p.pos;
        const float length = glm::length(p.normal);
        v.normal = length > 1.0e-12f ? p.normal / length : glm::vec3(0.0f, 1.0f, 0.0f);
        v.uv = glm::clamp(p.uv, glm::vec2(0.0f), glm::vec2(1.0f));
        vertices.push_back(v);
        return static_cast<uint32_t>(vertices.size() - 1);
    }

    void triangle(uint32_t a, uint32_t b, uint32_t c) {
        const glm::vec3 face = glm::cross(vertices[b].pos - vertices[a].pos, vertices[c].pos - vertices[a].pos);
        if (glm::dot(face, face) < 1.0e-18f) {
            return; // no area: a grid's cell at a pole
        }
        const glm::vec3 meant = vertices[a].normal + vertices[b].normal + vertices[c].normal;
        if (glm::dot(face, meant) < 0.0f) {
            std::swap(b, c);
        }
        indices.insert(indices.end(), {a, b, c});
    }

    /// A grid of (@p nu + 1) x (@p nv + 1) points, @p at(s, t) with s and t from 0 to 1.
    void patch(int nu, int nv, const std::function<Point(float, float)>& at) {
        const uint32_t first = static_cast<uint32_t>(vertices.size());
        for (int j = 0; j <= nv; ++j) {
            for (int i = 0; i <= nu; ++i) {
                add(at(static_cast<float>(i) / static_cast<float>(nu), static_cast<float>(j) / static_cast<float>(nv)));
            }
        }
        const uint32_t row = static_cast<uint32_t>(nu + 1);
        for (int j = 0; j < nv; ++j) {
            for (int i = 0; i < nu; ++i) {
                const uint32_t a = first + static_cast<uint32_t>(j) * row + static_cast<uint32_t>(i);
                const uint32_t b = a + 1;
                const uint32_t c = a + row;
                const uint32_t d = c + 1;
                triangle(a, b, d);
                triangle(a, d, c);
            }
        }
    }

    /// A flat four-cornered face (one cell), its corners given round it; the normal is @p normal
    /// and the texture runs u from @p a to @p b, v from @p a to @p d.
    void face(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, const glm::vec3& normal) {
        patch(1, 1, [&](float s, float t) {
            Point p;
            p.pos = glm::mix(glm::mix(a, b, s), glm::mix(d, c, s), t);
            p.normal = normal;
            p.uv = {s, t};
            return p;
        });
    }

    /// A flat three-cornered face.
    void corner(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& normal, const glm::vec2& ua,
                const glm::vec2& ub, const glm::vec2& uc) {
        const uint32_t ia = add({a, normal, ua});
        const uint32_t ib = add({b, normal, ub});
        const uint32_t ic = add({c, normal, uc});
        triangle(ia, ib, ic);
    }

    /// A round flat cap of radius @p radius at height @p y, facing up (@p up > 0) or down.
    void cap(float radius, float y, float up, int segments) {
        const glm::vec3 normal(0.0f, up, 0.0f);
        patch(segments, 1, [&](float s, float t) {
            const float angle = turnOf(s);
            Point       p;
            p.pos = {std::cos(angle) * radius * t, y, std::sin(angle) * radius * t};
            p.normal = normal;
            p.uv = {0.5f + 0.5f * std::cos(angle) * t, 0.5f + 0.5f * std::sin(angle) * t};
            return p;
        });
    }
};

void makeCube(Shape& shape) {
    const float h = 0.5f;
    // Each face: its four corners round it, seen from outside with the texture upright.
    shape.face({-h, 1, h}, {h, 1, h}, {h, 0, h}, {-h, 0, h}, {0, 0, 1});      // front
    shape.face({h, 1, -h}, {-h, 1, -h}, {-h, 0, -h}, {h, 0, -h}, {0, 0, -1}); // back
    shape.face({h, 1, h}, {h, 1, -h}, {h, 0, -h}, {h, 0, h}, {1, 0, 0});      // her left (+x)
    shape.face({-h, 1, -h}, {-h, 1, h}, {-h, 0, h}, {-h, 0, -h}, {-1, 0, 0}); // her right
    shape.face({-h, 1, -h}, {h, 1, -h}, {h, 1, h}, {-h, 1, h}, {0, 1, 0});    // top
    shape.face({-h, 0, h}, {h, 0, h}, {h, 0, -h}, {-h, 0, -h}, {0, -1, 0});   // bottom
}

void makeWedge(Shape& shape) {
    const float     h = 0.5f;
    const glm::vec3 slope = glm::normalize(glm::vec3(0.0f, 1.0f, 1.0f));
    shape.face({-h, 1, -h}, {h, 1, -h}, {h, 0, h}, {-h, 0, h}, slope);        // the slope
    shape.face({h, 1, -h}, {-h, 1, -h}, {-h, 0, -h}, {h, 0, -h}, {0, 0, -1}); // the upright back
    shape.face({-h, 0, h}, {h, 0, h}, {h, 0, -h}, {-h, 0, -h}, {0, -1, 0});   // bottom
    shape.corner({h, 0, h}, {h, 0, -h}, {h, 1, -h}, {1, 0, 0}, {0, 1}, {1, 1}, {1, 0});       // sides
    shape.corner({-h, 0, -h}, {-h, 0, h}, {-h, 1, -h}, {-1, 0, 0}, {0, 1}, {1, 1}, {0, 0});
}

void makeSphere(Shape& shape) {
    const float radius = 0.5f;
    shape.patch(64, 32, [&](float s, float t) {
        const float around = turnOf(s);
        const float down = t * kPi; // from the top pole
        glm::vec3   out(std::sin(down) * std::cos(around), std::cos(down), std::sin(down) * std::sin(around));
        if (t <= 0.0f || t >= 1.0f) {
            out = {0.0f, t <= 0.0f ? 1.0f : -1.0f, 0.0f}; // a pole is one point
        }
        Point p;
        p.pos = glm::vec3(0.0f, radius, 0.0f) + out * radius;
        p.normal = out;
        p.uv = {s, t};
        return p;
    });
}

void makeCylinder(Shape& shape) {
    const float radius = 0.5f;
    const int   segments = 64;
    shape.patch(segments, 1, [&](float s, float t) {
        const float     around = turnOf(s);
        const glm::vec3 out(std::cos(around), 0.0f, std::sin(around));
        Point           p;
        p.pos = out * radius + glm::vec3(0.0f, 1.0f - t, 0.0f);
        p.normal = out;
        p.uv = {s, t};
        return p;
    });
    shape.cap(radius, 1.0f, 1.0f, segments);
    shape.cap(radius, 0.0f, -1.0f, segments);
}

void makeCone(Shape& shape) {
    const float radius = 0.5f;
    const float height = 1.0f;
    const int   segments = 64;
    shape.patch(segments, 8, [&](float s, float t) {
        const float around = turnOf(s);
        Point       p;
        p.pos = {std::cos(around) * radius * t, height * (1.0f - t), std::sin(around) * radius * t};
        // A cone's side leans out by its slope: the same normal all the way down a line of it.
        p.normal = {std::cos(around) * height, radius, std::sin(around) * height};
        p.uv = {s, t};
        return p;
    });
    shape.cap(radius, 0.0f, -1.0f, segments);
}

void makeTorus(Shape& shape) {
    const float tube = 0.125f;  // the tube's radius
    const float ring = 0.375f;  // from the middle to the tube's middle: 1 across in all
    shape.patch(64, 32, [&](float s, float t) {
        const float     around = turnOf(s);
        const float     about = turnOf(t);
        const glm::vec3 spoke(std::cos(around), 0.0f, std::sin(around));
        const glm::vec3 out = spoke * std::cos(about) + glm::vec3(0.0f, std::sin(about), 0.0f);
        Point           p;
        p.pos = spoke * ring + out * tube + glm::vec3(0.0f, tube, 0.0f);
        p.normal = out;
        p.uv = {s, t};
        return p;
    });
}

void makeCapsule(Shape& shape) {
    const float radius = 0.25f;
    const float straight = 0.5f; // the cylinder between the two half spheres
    const float quarter = kHalfPi * radius;
    const float length = 2.0f * quarter + straight; // the profile's length, top pole to bottom pole
    const int   segments = 48;
    const auto  ring = [&](float s, float fromEquator, float up, float centreY, float along) {
        // A point of a half sphere: the share @p fromEquator of a quarter turn off the equator,
        // upward (@p up > 0) or downward, about (0, centreY, 0).
        const float     around = turnOf(s);
        const glm::vec2 q = quarterOf(fromEquator);
        const glm::vec3 out(q.x * std::cos(around), q.y * up, q.x * std::sin(around));
        Point           p;
        p.pos = glm::vec3(0.0f, centreY, 0.0f) + out * radius;
        p.normal = out;
        p.uv = {s, along / length};
        return p;
    };
    shape.patch(segments, 12, [&](float s, float t) { // the top half sphere, pole to equator
        return ring(s, 1.0f - t, 1.0f, radius + straight, quarter * t);
    });
    shape.patch(segments, 1, [&](float s, float t) { // the cylinder
        const float     around = turnOf(s);
        const glm::vec3 out(std::cos(around), 0.0f, std::sin(around));
        Point           p;
        p.pos = out * radius + glm::vec3(0.0f, radius + straight * (1.0f - t), 0.0f);
        p.normal = out;
        p.uv = {s, (quarter + straight * t) / length};
        return p;
    });
    shape.patch(segments, 12, [&](float s, float t) { // the bottom half sphere, equator to pole
        return ring(s, t, -1.0f, radius, quarter + straight + quarter * t);
    });
}

void makePlane(Shape& shape) {
    const float h = 1.0f;
    const float y = kPrimitiveFloorLift;
    shape.face({-h, y, -h}, {h, y, -h}, {h, y, h}, {-h, y, h}, {0, 1, 0});
}

/// A CYCLORAMA (primitives.h): the floor, the back wall, the cove between them — and with
/// @p sideWall the wall at x = left, its two coves and the corner's eighth of a sphere.
///
/// With a side wall the surface is the room's inside corner ROUNDED BY ONE RADIUS: every point
/// of it stands that radius from the corner of a smaller, sharp-cornered room (the "core", its
/// corner at `core`) — straight out from a face of the core (the floor and the two walls), from
/// an edge (a quarter of a tube: a cove), or from its corner (an eighth of a sphere).
void makeCyclorama(Shape& shape, bool sideWall) {
    // Eighteen metres wide — wide enough that a picture taken from a three-quarter view of a
    // figure at the origin shows no end of the wall (at 8 m and at 12 m the Home view's picture
    // did: looked at) — the wall three metres behind her; with a side wall, that wall four
    // metres to her right (the viewer's left) and the floor running on fourteen to her left.
    const float left = sideWall ? -4.0f : -9.0f;
    const float right = left + 18.0f;
    const float back = -3.0f;
    const float front = 6.0f;
    const float top = 6.0f;
    const float radius = 1.2f;
    const float lift = kPrimitiveFloorLift;
    const int   arc = 24; // the cells along a quarter turn
    const glm::vec3 core(sideWall ? left + radius : left, radius, back + radius);

    // The texture: u across the width; v along the way from the wall's top, down the wall, round
    // the cove and out along the floor to its front edge (so a picture hung on it reads upright).
    const float coveLength = kHalfPi * radius;
    const float wallLength = top - radius;
    const float floorLength = front - core.z;
    const float profile = wallLength + coveLength + floorLength;
    const auto  uOf = [&](float x) { return (x - left) / (right - left); };
    const auto  lifted = [&](Point p) {
        p.pos.y += lift;
        return p;
    };

    // (Each flat piece is placed by the core and the radius, as the coves are: where two pieces
    // meet their points are the same numbers.)
    const float floorY = core.y - radius;
    const float backZ = core.z - radius;
    const float sideX = core.x - radius;

    // The floor, the cove into the back wall, the back wall: from the core's corner to the right.
    shape.patch(8, 8, [&](float s, float t) {
        Point p;
        p.pos = {glm::mix(core.x, right, s), floorY, glm::mix(core.z, front, t)};
        p.normal = {0, 1, 0};
        p.uv = {uOf(p.pos.x), (wallLength + coveLength + floorLength * t) / profile};
        return lifted(p);
    });
    shape.patch(8, arc, [&](float s, float t) {
        const glm::vec2 q = quarterOf(t); // from the wall (t = 0) down round to the floor
        Point           p;
        p.normal = {0.0f, q.y, q.x};
        p.pos = glm::vec3(glm::mix(core.x, right, s), core.y, core.z) - p.normal * radius;
        p.uv = {uOf(p.pos.x), (wallLength + coveLength * t) / profile};
        return lifted(p);
    });
    shape.patch(8, 8, [&](float s, float t) {
        Point p;
        p.pos = {glm::mix(core.x, right, s), glm::mix(top, core.y, t), backZ};
        p.normal = {0, 0, 1};
        p.uv = {uOf(p.pos.x), wallLength * t / profile};
        return lifted(p);
    });
    if (!sideWall) {
        return;
    }

    // The side wall and its coves take their texture from the same picture: u along the depth
    // (the back at 0), v down the wall and out along the floor as above.
    const auto uSide = [&](float z) { return (z - back) / (front - back); };
    shape.patch(8, 8, [&](float s, float t) { // the side wall
        Point p;
        p.pos = {sideX, glm::mix(top, core.y, t), glm::mix(core.z, front, s)};
        p.normal = {1, 0, 0};
        p.uv = {uSide(p.pos.z), wallLength * t / profile};
        return lifted(p);
    });
    shape.patch(8, arc, [&](float s, float t) { // the cove from the side wall into the floor
        const glm::vec2 q = quarterOf(t);
        Point           p;
        p.normal = {q.x, q.y, 0.0f};
        p.pos = glm::vec3(core.x, core.y, glm::mix(core.z, front, s)) - p.normal * radius;
        p.uv = {uSide(p.pos.z), (wallLength + coveLength * t) / profile};
        return lifted(p);
    });
    shape.patch(arc, 8, [&](float s, float t) { // the upright cove between the two walls
        const glm::vec2 q = quarterOf(s); // from the side wall (s = 0) round to the back wall
        Point           p;
        p.normal = {q.x, 0.0f, q.y};
        p.pos = glm::vec3(core.x, glm::mix(top, core.y, t), core.z) - p.normal * radius;
        p.uv = {uOf(p.pos.x), wallLength * t / profile};
        return lifted(p);
    });
    shape.patch(arc, arc, [&](float s, float t) { // the corner: an eighth of a sphere
        const glm::vec2 round = quarterOf(s);     // from the side wall round to the back wall
        const glm::vec2 down = quarterOf(t);      // from the walls' height down to the floor
        Point           p;
        p.normal = {down.x * round.x, down.y, down.x * round.y};
        p.pos = core - p.normal * radius;
        p.uv = {uOf(p.pos.x), (wallLength + coveLength * t) / profile};
        return lifted(p);
    });
}

} // namespace

const char* primitiveName(PrimitiveKind kind) { return rowOf(kind).name; }

const char* primitiveKey(PrimitiveKind kind) { return rowOf(kind).key; }

bool primitiveFromKey(const std::string& key, PrimitiveKind& kind) {
    const std::string wanted = lowered(key);
    for (const KindRow& row : kKinds) {
        if (wanted == row.key) {
            kind = row.kind;
            return true;
        }
    }
    return false;
}

std::string primitiveSource(PrimitiveKind kind) { return std::string(kPrimitivePrefix) + primitiveKey(kind); }

bool primitiveFromSource(const std::string& source, PrimitiveKind& kind) {
    const std::string prefix(kPrimitivePrefix);
    return source.compare(0, prefix.size(), prefix) == 0 && primitiveFromKey(source.substr(prefix.size()), kind);
}

bool isGeneratedSource(const std::string& source) {
    PrimitiveKind kind = PrimitiveKind::Cube;
    return source == kNullSource || primitiveFromSource(source, kind);
}

ModelData makePrimitive(PrimitiveKind kind) {
    Shape shape;
    switch (kind) {
    case PrimitiveKind::Cube: makeCube(shape); break;
    case PrimitiveKind::Wedge: makeWedge(shape); break;
    case PrimitiveKind::Sphere: makeSphere(shape); break;
    case PrimitiveKind::Cylinder: makeCylinder(shape); break;
    case PrimitiveKind::Cone: makeCone(shape); break;
    case PrimitiveKind::Torus: makeTorus(shape); break;
    case PrimitiveKind::Capsule: makeCapsule(shape); break;
    case PrimitiveKind::Plane: makePlane(shape); break;
    case PrimitiveKind::Cyclorama1: makeCyclorama(shape, false); break;
    case PrimitiveKind::Cyclorama2: makeCyclorama(shape, true); break;
    }
    MeshData mesh;
    mesh.vertices = std::move(shape.vertices);
    mesh.indices = std::move(shape.indices);
    mesh.name = primitiveName(kind);
    // A plain matte surface: no skin-like wrap (the material's default translucency is a skin's).
    mesh.roughness = 0.5f;
    mesh.lobe1Roughness = 0.5f;
    mesh.lobe2Roughness = 0.5f;
    mesh.translucencyWeight = 0.0f;
    if (kind == PrimitiveKind::Cyclorama1 || kind == PrimitiveKind::Cyclorama2) {
        mesh.baseColor = glm::vec3(0.8f); // a studio's white, where a solid is the default grey
    }
    ModelData model;
    // A CYCLORAMA IS A BACKDROP: the key light's shadow map is fitted round what stands in it,
    // not round its eight metres (ModelData::backdrop).
    model.backdrop = kind == PrimitiveKind::Cyclorama1 || kind == PrimitiveKind::Cyclorama2;
    // A made FLOOR lies a hair over the grid's plane and is grounded there (ModelData::floorLift).
    if (model.backdrop || kind == PrimitiveKind::Plane) {
        model.floorLift = kPrimitiveFloorLift;
    }
    model.meshes.push_back(std::move(mesh));
    return model;
}

} // namespace pose
