// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_groundsampler.cpp
 * @brief The guard of the CPU surface (src/viewport/scene/groundsampler.h): where a model's skin
 *        IS in its current pose, as the Ground button's scan and a click's casts read it.
 *
 * The GroundSampler is the application's one CPU copy of a model's surface: it skins every
 * vertex with the armature's live pose and answers three questions — how high the lowest point
 * stands (the Ground button), what a ray meets first on the pickable skin and which joint and
 * zone that is (a click), and what it meets first counting the see-through meshes too (which
 * MODEL a click is on). Nothing draws its answers, so a mistake in it shows only as a figure
 * that will not drop to the floor or a click that takes the wrong thing.
 *
 * On a skeleton and a few triangles made here: a static model through its transform; a skinned
 * one at bind, posed and moved; the casts' nearest hit, joint and zone; opaque against
 * see-through; a pose change seen by the next cast (the posed surface is kept per pose). And
 * the case this tool was made with: A VERTEX NO JOINT WEIGHS — the native skin reader gives
 * all-zero weights to a vertex no joint's map lists — which the shaders leave at its bind
 * position (cpuskinning.h's blend, checked here beside it) and the CPU surface summed to the
 * origin: the floor's own height, so a lifted figure read "already on the floor".
 *
 * It compiles scene/groundsampler.cpp and links the Armature the application links
 * (posestudio_ik); the Vulkan HEADERS only (the vertex layout names them) — no Qt, no device.
 * CTest: ground-sampler-check. Exit code = number of failed checks (never 0 when none ran).
 */

#include "armature.h"
#include "cpuskinning.h"
#include "groundsampler.h"
#include "ray.h"
#include "vertex.h"

#include "checktool.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

using pose::Armature;
using pose::ArmatureBone;
using pose::GroundSampler;
using pose::Ray;
using pose::Vertex;

namespace {

using checktool::check;

bool about(float a, float b, float tolerance = 1.0e-4f) { return std::abs(a - b) <= tolerance; }
bool about(const glm::vec3& a, const glm::vec3& b, float tolerance = 1.0e-4f) {
    return about(a.x, b.x, tolerance) && about(a.y, b.y, tolerance) && about(a.z, b.z, tolerance);
}

/// A vertex at @p pos following @p joint alone — or NO joint (@p weight 0).
Vertex vertexAt(const glm::vec3& pos, unsigned joint, float weight = 1.0f) {
    Vertex v;
    v.pos = pos;
    v.normal = glm::vec3(0.0f, 0.0f, 1.0f);
    v.uv = glm::vec2(0.0f);
    v.joints = glm::uvec4(joint);
    v.weights = glm::vec4(weight, 0.0f, 0.0f, 0.0f);
    return v;
}

/// A quad in the plane z = @p z facing +z: x from @p x0 to @p x1, y from @p y0 to @p y1.
void addQuad(std::vector<Vertex>& vertices, std::vector<uint32_t>& indices, float x0, float x1, float y0, float y1, float z, unsigned joint,
             float weight = 1.0f) {
    const uint32_t base = static_cast<uint32_t>(vertices.size());
    vertices.push_back(vertexAt({x0, y0, z}, joint, weight));
    vertices.push_back(vertexAt({x1, y0, z}, joint, weight));
    vertices.push_back(vertexAt({x1, y1, z}, joint, weight));
    vertices.push_back(vertexAt({x0, y1, z}, joint, weight));
    for (const uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) {
        indices.push_back(base + i);
    }
}

/// A ray from in front of the model (+z) straight back at (@p x, @p y).
Ray rayAt(float x, float y) { return Ray{glm::vec3(x, y, 5.0f), glm::vec3(0.0f, 0.0f, -1.0f)}; }

constexpr unsigned kFigure = 0; ///< The figure node at the origin.
constexpr unsigned kHip = 1;    ///< A metre up.
constexpr unsigned kArm = 2;    ///< Out to the side of the hip, 20 cm up.

/// A three-bone skeleton: the figure node, a hip a metre up, an arm beside it.
std::vector<ArmatureBone> skeleton() {
    std::vector<ArmatureBone> bones(3);
    bones[kFigure].name = "Figure";
    bones[kHip].name = "hip";
    bones[kHip].parent = static_cast<int>(kFigure);
    bones[kHip].localBindTranslation = glm::vec3(0.0f, 1.0f, 0.0f);
    bones[kArm].name = "arm";
    bones[kArm].parent = static_cast<int>(kHip);
    bones[kArm].localBindTranslation = glm::vec3(0.3f, 0.2f, 0.0f);
    return bones;
}

void checkStaticModel() {
    // No skeleton: the samples go through the model transform alone.
    Armature armature;
    GroundSampler sampler;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    addQuad(vertices, indices, -0.5f, 0.5f, 0.2f, 0.8f, 0.0f, 0);
    sampler.reserve(vertices.size(), indices.size() / 3);
    sampler.add(vertices, indices, /*pickable=*/true, /*mesh=*/3);

    float     t = 0.0f;
    glm::vec3 hit(0.0f);
    int       bone = 7;
    int       zone = -1;
    check(sampler.pickSurface(armature, rayAt(0.1f, 0.5f), t, hit, bone, &zone) && about(t, 5.0f) && about(hit, {0.1f, 0.5f, 0.0f}),
          "static: a ray meets the surface where it is");
    check(bone == -1 && zone == 3, "static: the hit names no joint, and the zone it was added as");
    check(!sampler.pickSurface(armature, rayAt(0.9f, 0.5f), t, hit, bone, &zone), "static: a ray beside it misses");

    armature.setTransform(glm::translate(glm::mat4(1.0f), glm::vec3(2.0f, 0.3f, 0.0f)));
    check(sampler.pickSurface(armature, rayAt(2.1f, 0.8f), t, hit, bone, &zone) && about(hit, {2.1f, 0.8f, 0.0f}) &&
              !sampler.pickSurface(armature, rayAt(0.1f, 0.5f), t, hit, bone, &zone),
          "static: moved by its transform, it is met where it stands now and not where it stood");

    float lowest = 0.0f;
    check(sampler.lowestY(armature, {-0.5f, 0.2f, 0.0f}, {0.5f, 0.8f, 0.0f}, true, lowest) && about(lowest, 0.5f),
          "static: the lowest point is its box's floor through the transform");
    check(!sampler.lowestY(armature, glm::vec3(0.0f), glm::vec3(0.0f), false, lowest), "static: without a box there is nothing to ground");
}

void checkSkinnedModel() {
    Armature armature;
    armature.build(skeleton());
    GroundSampler sampler;
    std::vector<Vertex> body;
    std::vector<uint32_t> bodyIndices;
    addQuad(body, bodyIndices, -0.2f, 0.2f, 0.9f, 1.4f, 0.0f, kHip); // the trunk
    addQuad(body, bodyIndices, 0.3f, 0.5f, 1.2f, 1.7f, 0.0f, kArm);  // the arm, standing up from its joint
    std::vector<Vertex> shell;
    std::vector<uint32_t> shellIndices;
    addQuad(shell, shellIndices, -0.2f, 0.2f, 0.9f, 1.4f, 0.1f, kHip); // a see-through shell in front of the trunk
    sampler.reserve(body.size() + shell.size(), (bodyIndices.size() + shellIndices.size()) / 3);
    sampler.add(body, bodyIndices, /*pickable=*/true, /*mesh=*/0);
    sampler.add(shell, shellIndices, /*pickable=*/false, /*mesh=*/1);

    float     t = 0.0f;
    glm::vec3 hit(0.0f);
    int       bone = -1;
    int       zone = -1;
    float     lowest = 0.0f;
    check(sampler.lowestY(armature, glm::vec3(0.0f), glm::vec3(0.0f), false, lowest) && about(lowest, 0.9f), "skinned at bind: the lowest point");
    check(sampler.pickSurface(armature, rayAt(0.0f, 1.0f), t, hit, bone, &zone) && about(hit, {0.0f, 1.0f, 0.0f}) && bone == static_cast<int>(kHip) &&
              zone == 0,
          "skinned at bind: a click on the trunk is on the trunk's skin, joint and zone (the shell in front is not pickable)");
    check(sampler.pickSurface(armature, rayAt(0.4f, 1.5f), t, hit, bone, &zone) && bone == static_cast<int>(kArm),
          "skinned at bind: a click on the arm names the arm's joint");

    // Which MODEL a click is on counts the see-through meshes, and tells them from the opaque.
    float any = 0.0f;
    float opaque = 0.0f;
    const std::vector<char> shellIsSeeThrough = {0, 1};
    check(sampler.pickAnySurface(armature, rayAt(0.0f, 1.0f), shellIsSeeThrough, any, opaque) && about(any, 4.9f) && about(opaque, 5.0f),
          "any surface: the shell is met first, the opaque skin behind it second");
    check(sampler.pickAnySurface(armature, rayAt(0.4f, 1.5f), shellIsSeeThrough, any, opaque) && about(any, 5.0f) && about(opaque, 5.0f),
          "any surface: where there is no shell both are the skin");
    const std::vector<char> shellMadeOpaque = {0, 0};
    check(sampler.pickAnySurface(armature, rayAt(0.0f, 1.0f), shellMadeOpaque, any, opaque) && about(any, 4.9f) && about(opaque, 4.9f),
          "any surface: a shell whose material is opaque NOW hides what is behind it");
    const std::vector<char> skinMadeSeeThrough = {1, 1};
    check(sampler.pickAnySurface(armature, rayAt(0.0f, 1.0f), skinMadeSeeThrough, any, opaque) && about(any, 4.9f) &&
              opaque == std::numeric_limits<float>::max(),
          "any surface: with every mesh see-through nothing opaque is met");
    check(!sampler.pickAnySurface(armature, rayAt(3.0f, 1.0f), shellIsSeeThrough, any, opaque), "any surface: a ray beside the model misses");

    // A POSE CHANGE is seen by the next cast and the next ground scan (the posed surface is kept
    // per pose): the arm turned a quarter turn about its joint lies out to the side.
    check(armature.setBoneRotation("arm", glm::vec3(0.0f, 0.0f, -90.0f)), "the arm is posed");
    check(!sampler.pickSurface(armature, rayAt(0.4f, 1.6f), t, hit, bone, &zone), "posed: the arm is no longer where it stood");
    check(sampler.pickSurface(armature, rayAt(0.6f, 1.15f), t, hit, bone, &zone) && bone == static_cast<int>(kArm),
          "posed: ... and is met where it lies now");
    check(armature.setBoneRotation("arm", glm::vec3(0.0f, 0.0f, 180.0f)) && sampler.lowestY(armature, glm::vec3(0.0f), glm::vec3(0.0f), false, lowest) &&
              about(lowest, 0.7f),
          "posed: an arm hanging down is the lowest point");

    // MOVED by the model transform, the whole surface moves.
    armature.setBoneRotation("arm", glm::vec3(0.0f));
    armature.setTransform(glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.25f, 0.0f)));
    check(sampler.lowestY(armature, glm::vec3(0.0f), glm::vec3(0.0f), false, lowest) && about(lowest, 1.15f), "moved: the lowest point goes with the model");
}

void checkUnweighedVertices() {
    // A skinned figure standing a metre over the floor (a figure lifted, to the ground scan)
    // with a patch NO JOINT WEIGHS: low, beside her.
    Armature armature;
    armature.build(skeleton());
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    addQuad(vertices, indices, -0.2f, 0.2f, 0.9f, 1.4f, 0.0f, kHip);
    addQuad(vertices, indices, 0.7f, 0.9f, 0.4f, 0.6f, 0.0f, kHip, /*weight=*/0.0f);
    GroundSampler sampler;
    sampler.reserve(vertices.size(), indices.size() / 3);
    sampler.add(vertices, indices, /*pickable=*/true, /*mesh=*/0);

    // What the SHADERS do with such a vertex, in any pose: the blend of no joint leaves it at
    // bind (cpuskinning.h is skinning.glsl's arithmetic).
    armature.setBoneRotation("hip", glm::vec3(0.0f, 0.0f, 40.0f));
    glm::vec4 real(0.0f);
    glm::vec4 dual(0.0f);
    pose::cpuskin::blendDualQuat(vertices[4], armature.skinDualQuats(), armature.jointCount(), real, dual);
    check(about(pose::cpuskin::dualQuatTransform(real, dual, vertices[4].pos), vertices[4].pos), "a vertex no joint weighs is drawn at its bind position");
    pose::cpuskin::blendDualQuat(vertices[0], armature.skinDualQuats(), armature.jointCount(), real, dual);
    check(!about(pose::cpuskin::dualQuatTransform(real, dual, vertices[0].pos), vertices[0].pos, 0.01f), "... while a weighed one moves with its joint");
    armature.setBoneRotation("hip", glm::vec3(0.0f));

    float lowest = 0.0f;
    check(sampler.lowestY(armature, glm::vec3(0.0f), glm::vec3(0.0f), false, lowest) && about(lowest, 0.9f),
          "the ground scan reads the figure's own lowest point: not the origin, not the patch that does not move with her");

    // The MODEL is clicked where the patch is drawn (pickAnySurface: which model the cursor is
    // on). The JOINT pick has no joint to name there and answers false, as it always has
    // (pickSurface: a skinned model's hit names the joint that weighs most on it).
    float                   any = 0.0f;
    float                   opaque = 0.0f;
    const std::vector<char> noneSeeThrough = {0};
    check(sampler.pickAnySurface(armature, rayAt(0.8f, 0.5f), noneSeeThrough, any, opaque) && about(any, 5.0f) && about(opaque, 5.0f),
          "a click meets the patch where it is drawn");
    float     t = 0.0f;
    glm::vec3 hit(0.0f);
    int       bone = -1;
    check(!sampler.pickSurface(armature, rayAt(0.8f, 0.5f), t, hit, bone) && sampler.pickSurface(armature, rayAt(0.0f, 1.0f), t, hit, bone) &&
              bone == static_cast<int>(kHip),
          "... the joint pick names no joint for it, and the trunk's for the trunk");

    // Through the model transform it moves as everything drawn does.
    armature.setTransform(glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.5f, 0.0f)));
    check(sampler.pickAnySurface(armature, rayAt(0.8f, 1.0f), noneSeeThrough, any, opaque) && about(any, 5.0f) &&
              !sampler.pickAnySurface(armature, rayAt(0.8f, 0.5f), noneSeeThrough, any, opaque) &&
              sampler.lowestY(armature, glm::vec3(0.0f), glm::vec3(0.0f), false, lowest) && about(lowest, 1.4f),
          "moved by the model transform, the patch and the lowest point both go along");

    // A model of nothing but such vertices stands where they do.
    Armature other;
    other.build(skeleton());
    std::vector<Vertex> loose;
    std::vector<uint32_t> looseIndices;
    addQuad(loose, looseIndices, -0.1f, 0.1f, 0.3f, 0.5f, 0.0f, kHip, /*weight=*/0.0f);
    GroundSampler looseSampler;
    looseSampler.reserve(loose.size(), looseIndices.size() / 3);
    looseSampler.add(loose, looseIndices, /*pickable=*/true, /*mesh=*/0);
    check(looseSampler.lowestY(other, glm::vec3(0.0f), glm::vec3(0.0f), false, lowest) && about(lowest, 0.3f) &&
              looseSampler.pickAnySurface(other, rayAt(0.0f, 0.4f), noneSeeThrough, any, opaque) && about(any, 5.0f),
          "a model of unweighed vertices alone is grounded and clicked where it is drawn");
}

/// The same quad seen from BEHIND: facing -z (the far side of a limb).
void addBackQuad(std::vector<Vertex>& vertices, std::vector<uint32_t>& indices, float x0, float x1, float y0, float y1, float z, unsigned joint) {
    const uint32_t base = static_cast<uint32_t>(vertices.size());
    vertices.push_back(vertexAt({x0, y0, z}, joint));
    vertices.push_back(vertexAt({x1, y0, z}, joint));
    vertices.push_back(vertexAt({x1, y1, z}, joint));
    vertices.push_back(vertexAt({x0, y1, z}, joint));
    for (const uint32_t i : {0u, 2u, 1u, 0u, 3u, 2u}) {
        indices.push_back(base + i);
    }
}

void checkSurfaceSpan() {
    // HOW DEEP the body is under the cursor (pickSurfaceSpan: where a joined pin's point goes —
    // the middle of a wrist, not its skin): an arm 10 cm thick in front of a trunk 20 cm thick.
    Armature armature;
    armature.build(skeleton());
    std::vector<Vertex>   body;
    std::vector<uint32_t> indices;
    addQuad(body, indices, 0.3f, 0.5f, 1.2f, 1.7f, 0.05f, kArm);      // the arm's near skin
    addBackQuad(body, indices, 0.3f, 0.5f, 1.2f, 1.7f, -0.05f, kArm); // ... and its far skin
    addQuad(body, indices, -0.6f, 0.6f, 0.9f, 1.8f, -0.4f, kHip);     // the trunk behind it
    addBackQuad(body, indices, -0.6f, 0.6f, 0.9f, 1.8f, -0.6f, kHip);
    GroundSampler sampler;
    sampler.reserve(body.size(), indices.size() / 3);
    sampler.add(body, indices, /*pickable=*/true, /*mesh=*/0);

    float tIn = 0.0f;
    float tOut = 0.0f;
    int   bone = -1;
    check(sampler.pickSurfaceSpan(armature, rayAt(0.4f, 1.5f), tIn, tOut, bone) && about(tIn, 4.95f) && about(tOut, 5.05f) &&
              bone == static_cast<int>(kArm),
          "span: through the arm, the ray leaves the ARM — not the trunk behind it");
    check(sampler.pickSurfaceSpan(armature, rayAt(0.0f, 1.0f), tIn, tOut, bone) && about(tIn, 5.4f) && about(tOut, 5.6f) &&
              bone == static_cast<int>(kHip),
          "span: beside the arm, the trunk's own depth");
    check(!sampler.pickSurfaceSpan(armature, rayAt(3.0f, 1.0f), tIn, tOut, bone), "span: a ray beside the model misses");

    // A SLEEVE round the arm (a second skin outside the first): out of the arm is out of the sleeve.
    std::vector<Vertex>   dressed = body;
    std::vector<uint32_t> dressedIndices = indices;
    addQuad(dressed, dressedIndices, 0.3f, 0.5f, 1.2f, 1.7f, 0.07f, kArm);
    addBackQuad(dressed, dressedIndices, 0.3f, 0.5f, 1.2f, 1.7f, -0.07f, kArm);
    GroundSampler clothed;
    clothed.reserve(dressed.size(), dressedIndices.size() / 3);
    clothed.add(dressed, dressedIndices, /*pickable=*/true, /*mesh=*/0);
    check(clothed.pickSurfaceSpan(armature, rayAt(0.4f, 1.5f), tIn, tOut, bone) && about(tIn, 4.93f) && about(tOut, 5.07f),
          "span: through a sleeve and the arm inside it, the ray leaves at the sleeve's far side");

    // A model wound the OTHER way round reads the same (the entry says which way is in).
    std::vector<Vertex>   inside;
    std::vector<uint32_t> insideIndices;
    addBackQuad(inside, insideIndices, 0.3f, 0.5f, 1.2f, 1.7f, 0.05f, kArm);
    addQuad(inside, insideIndices, 0.3f, 0.5f, 1.2f, 1.7f, -0.05f, kArm);
    GroundSampler turned;
    turned.reserve(inside.size(), insideIndices.size() / 3);
    turned.add(inside, insideIndices, /*pickable=*/true, /*mesh=*/0);
    check(turned.pickSurfaceSpan(armature, rayAt(0.4f, 1.5f), tIn, tOut, bone) && about(tIn, 4.95f) && about(tOut, 5.05f),
          "span: a mesh wound the other way round has the same depth");

    // WHOSE skin the ray leaves by: the same part's for a limb seen from the side — and another's
    // where the ray runs along a limb, in through the hand and out by the elbow.
    int exitBone = -1;
    check(sampler.pickSurfaceSpan(armature, rayAt(0.4f, 1.5f), tIn, tOut, bone, &exitBone) && bone == static_cast<int>(kArm) &&
              exitBone == static_cast<int>(kArm),
          "span: through the arm from the side, the ray leaves by the arm's own skin");
    std::vector<Vertex>   along;
    std::vector<uint32_t> alongIndices;
    addQuad(along, alongIndices, 0.3f, 0.5f, 1.2f, 1.7f, 0.05f, kArm);      // in through the arm's skin
    addBackQuad(along, alongIndices, 0.3f, 0.5f, 1.2f, 1.7f, -0.25f, kHip); // ... out through the hip's
    GroundSampler lengthwise;
    lengthwise.reserve(along.size(), alongIndices.size() / 3);
    lengthwise.add(along, alongIndices, /*pickable=*/true, /*mesh=*/0);
    check(lengthwise.pickSurfaceSpan(armature, rayAt(0.4f, 1.5f), tIn, tOut, bone, &exitBone) && about(tOut - tIn, 0.3f) &&
              bone == static_cast<int>(kArm) && exitBone == static_cast<int>(kHip),
          "span: in by one part's skin and out by another's, each is named");

    // A single SHEET has no far side: no depth is known, and the exit is the entry.
    std::vector<Vertex>   sheet;
    std::vector<uint32_t> sheetIndices;
    addQuad(sheet, sheetIndices, 0.3f, 0.5f, 1.2f, 1.7f, 0.0f, kArm);
    GroundSampler flat;
    flat.reserve(sheet.size(), sheetIndices.size() / 3);
    flat.add(sheet, sheetIndices, /*pickable=*/true, /*mesh=*/0);
    check(flat.pickSurfaceSpan(armature, rayAt(0.4f, 1.5f), tIn, tOut, bone) && about(tIn, 5.0f) && tOut == tIn,
          "span: a single sheet has no depth");
}

/// What the tool says of itself: for --help, and for an argument it does not know.
const char* const kUsage =
    "usage: PoseStudioGroundSamplerCheck    the checks of a model's surface on the CPU (CTest ground-sampler-check); it takes no arguments\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {}, kUsage); code >= 0) {
        return code;
    }
    checkStaticModel();
    checkSkinnedModel();
    checkUnweighedVertices();
    checkSurfaceSpan();
    return checktool::finish();
}
