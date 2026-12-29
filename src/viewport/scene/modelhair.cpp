// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file modelhair.cpp
 * @brief THE HAIR, the Model's side: the hair zones found (card zones, or the zones the file's own
 *        chains of bones carry), the hair built and handed to the armature, the soft-body fields
 *        kept off it, each hair vertex bound. See modelhair.h.
 */

#include "modelhair.h"

#include "armature.h"
#include "envlever.h"
#include "hairropes.h"
#include "hairround.h"
#include "ikrig.h"
#include "modeldata.h"
#include "rigroles.h"
#include "softbodyfields.h" // dominantJointOf, SoftBodyField
#include "vertex.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <utility>

namespace pose {

namespace {

/// POSESTUDIO_NO_HAIR=1: no hair is built — every hair zone keeps the skin its file gave it, as
/// before the hair (the A/B).
const bool kNoHair = pose::envSet("POSESTUDIO_NO_HAIR");

/// One hair zone as the guide builder reads it: its places and texture coordinates, apart — and, for
/// a CHAIN zone, each vertex's four bones and their weights.
struct HairZoneIn {
    std::size_t             mesh = 0; ///< Its index in data.meshes.
    std::vector<glm::vec3>  positions;
    std::vector<glm::vec2>  uvs;
    std::vector<glm::uvec4> bones;
    std::vector<glm::vec4>  weights;
};

/// A vertex of a chain zone must be carried mostly by a chain's bones in this many vertices of a zone
/// at least, or the zone is no chain zone (a stray weight is no strand).
constexpr std::size_t kChainZoneLeast = 8;

/// POSESTUDIO_HAIR_NO_BONE_ROPES=1: no chain of a fitted hairstyle's own bones is read as a rope
/// (findHairRopes) — a braid is loose hair, as before the ropes (the A/B).
const bool kNoBoneRopes = pose::envSet("POSESTUDIO_HAIR_NO_BONE_ROPES");

/// Per bone of @p data, 1 where it is in a chain the file hangs from the head (ModelSpringChain::
/// fromHead): a bone of a strand of hair. With @p ropes false, a fitted hairstyle's ropes are left
/// out (the chains of a file whose chains ARE its hair alone).
std::vector<char> hairChainBonesOf(const ModelData& data, bool ropes = true) {
    std::vector<char> chainBone(data.bones.size(), 0);
    for (const ModelSpringChain& chain : data.springChains) {
        if (!chain.fromHead || (chain.rope && !ropes)) {
            continue;
        }
        for (const int b : chain.bones) {
            if (b >= 0 && static_cast<std::size_t>(b) < chainBone.size()) {
                chainBone[static_cast<std::size_t>(b)] = 1;
            }
        }
    }
    return chainBone;
}

} // namespace

std::vector<glm::vec3> headSkinOf(const ModelData& data, const std::vector<char>& hairZone, const IkRig& rig) {
    std::vector<glm::vec3> skin;
    const auto             isHeadPart = [&rig](int bone) { return rigRoleIsHeadSkin(rig.roles().tag(bone).role); };
    for (std::size_t m = 0; m < data.meshes.size(); ++m) {
        const MeshData& md = data.meshes[m];
        if (md.indices.empty() || hairZone[m] != 0 || md.opacity < 0.999f || md.hasOpacityMask) {
            continue;
        }
        for (const Vertex& v : md.vertices) {
            const int bone = dominantJointOf(v, data.bones.size());
            if (bone >= 0 && isHeadPart(bone)) {
                skin.push_back(v.pos);
            }
        }
    }
    return skin;
}

namespace {

/// The hair that RIDES THE HEAD — a lock held whole, the held part of a long one — handed to
/// @p armature as the head's flesh for the floor: lying down she rests on it
/// (IkRig::addFloorFlesh). The hair that hangs is no flesh of the body's.
void handFloorFlesh(const ModelData& data, const std::vector<HairZoneIn>& zones, const hair::Build& build, Armature& armature) {
    const hair::Sim&       sim = armature.hairSim();
    std::vector<glm::vec3> rides;
    for (std::size_t z = 0; z < zones.size() && z < build.bindings.size(); ++z) {
        const std::vector<Vertex>& vertices = data.meshes[zones[z].mesh].vertices;
        for (std::size_t v = 0; v < vertices.size() && v < build.bindings[z].size(); ++v) {
            const hair::Binding& b = build.bindings[z][v];
            bool                 rigid = b.joint[0] != -1; // (no binding: the vertex keeps its own skin, and is no hair the floor reads)
            for (int k = 0; k < hair::kBindSlots && rigid; ++k) {
                rigid = b.joint[k] < 0 || b.weight[k] <= 0.0f || sim.jointRigid(b.joint[k]);
            }
            if (rigid) {
                rides.push_back(vertices[v].pos);
            }
        }
    }
    if (!rides.empty()) {
        armature.setHairFloorFlesh(std::move(rides));
    }
}

} // namespace

std::vector<char> hairZonesOf(const ModelData& data) {
    std::vector<char> zone(data.meshes.size(), 0);
    if (kNoHair || data.bones.empty()) {
        return zone;
    }
    // CHAIN ZONES: where the file hangs strands from chains of bones of its own (a VRM avatar's
    // spring bones), the zones whose vertices those bones carry most — named for hair, or carried
    // by the chains for half their vertices or more (a zone of one strand). The file's chains are
    // its hair, and no zone of such a model is read as cards.
    // (A fitted hairstyle's ROPES are another matter: braids beside loose hair. Its zones are read
    // as ever — cards, or not — and the builder hangs what the ropes' bones carry from them:
    // buildHairOf, MeshIn::cardsToo.)
    const std::vector<char> chainBone = hairChainBonesOf(data, false);
    if (std::find(chainBone.begin(), chainBone.end(), 1) != chainBone.end()) {
        bool any = false;
        for (std::size_t m = 0; m < data.meshes.size(); ++m) {
            const MeshData& md = data.meshes[m];
            if (md.indices.empty()) {
                continue;
            }
            std::size_t carried = 0;
            for (const Vertex& v : md.vertices) {
                const int bone = dominantJointOf(v, data.bones.size());
                carried += bone >= 0 && chainBone[static_cast<std::size_t>(bone)] != 0 ? 1 : 0;
            }
            if (carried >= kChainZoneLeast && (hair::nameIsHair(md.name) || 2 * carried >= md.vertices.size())) {
                zone[m] = 2;
                any = true;
            }
        }
        if (any) {
            return zone;
        }
    }
    for (std::size_t m = 0; m < data.meshes.size(); ++m) {
        const MeshData& md = data.meshes[m];
        // (A zone of a hair wearable fitted onto the figure is hair whatever it is called: such a
        // file names its zones "Back1", "Bangs", "Cap".)
        const bool fitted = !md.wearable.empty();
        if (md.indices.empty() || (!fitted && !hair::nameIsHair(md.name))) {
            continue;
        }
        HairZoneIn z;
        z.positions.reserve(md.vertices.size());
        z.uvs.reserve(md.vertices.size());
        for (const Vertex& v : md.vertices) {
            z.positions.push_back(v.pos);
            z.uvs.push_back(v.uv);
        }
        zone[m] = hair::isCardZone({&z.positions, &z.uvs, &md.indices}) ? 1 : (fitted ? 3 : 0);
    }
    return zone;
}

namespace {

/// The vertex a rounded card gains (hair::RoundedVertex @p made, of the zone's @p vertices): its
/// place the curve's; its texture coordinate, normal and occlusion blended between the two vertices
/// it lies between; its skin their influences blended, the four heaviest kept and brought back to a
/// sum of one. Its tangent is the import's to make (computeTangents), its correctives the Model's.
Vertex roundedVertex(const std::vector<Vertex>& vertices, const hair::RoundedVertex& made) {
    const Vertex& a = vertices[made.from[1]];
    const Vertex& b = vertices[made.from[2]];
    const float   t = made.t;
    Vertex        v;
    v.pos = glm::vec3(0.0f);
    for (int k = 0; k < 4; ++k) {
        v.pos += made.weight[k] * vertices[made.from[k]].pos;
    }
    v.uv = glm::mix(a.uv, b.uv, t);
    const glm::vec3 normal = glm::mix(a.normal, b.normal, t);
    v.normal = glm::dot(normal, normal) > 1.0e-12f ? glm::normalize(normal) : a.normal;
    v.ao = glm::mix(a.ao, b.ao, t);
    // The skin: both vertices' influences, the same joint's summed.
    uint32_t joint[8];
    float    weight[8];
    int      used = 0;
    const auto add = [&](const Vertex& from, float share) {
        for (int k = 0; k < 4; ++k) {
            const float w = from.weights[k] * share;
            if (!(w > 0.0f)) {
                continue;
            }
            int at = 0;
            while (at < used && joint[at] != from.joints[k]) {
                ++at;
            }
            if (at == used) {
                joint[used] = from.joints[k];
                weight[used++] = 0.0f;
            }
            weight[at] += w;
        }
    };
    add(a, 1.0f - t);
    add(b, t);
    v.joints = glm::uvec4(0u);
    v.weights = glm::vec4(0.0f);
    float sum = 0.0f;
    for (int slot = 0; slot < 4 && used > 0; ++slot) {
        int heaviest = 0;
        for (int k = 1; k < used; ++k) {
            if (weight[k] > weight[heaviest]) {
                heaviest = k;
            }
        }
        v.joints[slot] = joint[heaviest];
        v.weights[slot] = weight[heaviest];
        sum += weight[heaviest];
        joint[heaviest] = joint[used - 1];
        weight[heaviest] = weight[used - 1];
        --used;
    }
    if (sum > 1.0e-9f) {
        v.weights /= sum;
    } else {
        v.joints = a.joints;
        v.weights = a.weights;
    }
    return v;
}

} // namespace

HairRoundReport roundHairCards(ModelData& data) {
    HairRoundReport         report;
    const std::vector<char> hairZone = hairZonesOf(data);
    // (The figure's size, as the rig will say it, is not known before the model exists: the cut's
    // one length — no piece shorter than a millimetre — is taken at the reference size.)
    for (std::size_t m = 0; m < data.meshes.size(); ++m) {
        MeshData& md = data.meshes[m];
        if (hairZone[m] != 1 || !md.fileVertices.empty()) {
            continue;
        }
        std::vector<glm::vec3> positions;
        std::vector<glm::vec2> uvs;
        positions.reserve(md.vertices.size());
        uvs.reserve(md.vertices.size());
        for (const Vertex& v : md.vertices) {
            positions.push_back(v.pos);
            uvs.push_back(v.uv);
        }
        hair::Rounded rounded = hair::roundCards({&positions, &uvs, &md.indices});
        ++report.zones;
        report.cards += rounded.cards;
        report.grids += rounded.grids;
        report.rounded += rounded.rounded;
        report.sharpestBefore = std::max(report.sharpestBefore, rounded.sharpestBefore);
        report.sharpestAfter = std::max(report.sharpestAfter, rounded.sharpestAfter);
        if (!rounded.changed()) {
            continue;
        }
        report.added += rounded.added.size();
        md.vertices.reserve(md.vertices.size() + rounded.added.size());
        const bool mapped = md.baseVertex.size() == md.vertices.size(); // (a native figure's zone: each vertex's cage vertex)
        for (const hair::RoundedVertex& made : rounded.added) {
            md.vertices.push_back(roundedVertex(md.vertices, made));
            md.between.push_back({made.from[1], made.from[2], made.t});
            if (mapped) {
                md.baseVertex.push_back(md.baseVertex[made.t < 0.5f ? made.from[1] : made.from[2]]);
            }
        }
        md.indices = std::move(rounded.indices);
    }
    if (report.added > 0) {
        // (No "sharpest turn" here: a hairstyle's sharpest is a card modelled folded back on itself,
        // which is left as it is — the same number before and after, and it said nothing.)
        std::fprintf(stderr, "[hair] rounded %d of %d cards in %d zone(s) (%d are regular grids): %zu vertices added where they turn\n",
                     report.rounded, report.cards, report.zones, report.grids, report.added);
    }
    return report;
}

std::vector<std::vector<hair::Binding>> buildHairOf(const ModelData& data, const std::vector<char>& hairZone, Armature& armature,
                                                    const std::vector<glm::vec3>* headSkin) {
    std::vector<std::vector<hair::Binding>> bindings(data.meshes.size());
    // A fitted hairstyle with ROPES (findHairRopes): every zone of it is handed over with its bones,
    // so that what a rope's bones carry hangs from the rope — a card zone's braid links (the zone is
    // read as cards too), a solid zone's hair tie.
    const bool ropes = std::any_of(data.springChains.begin(), data.springChains.end(),
                                   [](const ModelSpringChain& c) { return c.fromHead && c.rope && !c.bones.empty(); });
    // (Only CARD and CHAIN zones are built: a fitted wearable's zone that is no cards — code 3 —
    // keeps the skin it was imported with: its file's, or, for a cap on her skin, hers — THE COVER;
    // but for what a rope's bones carry of it.)
    // (And a fitted wearable's zone that is no cards is handed over all the same, but for a cap on
    // her skin: a BRAID modelled as a tube is read from its own shape, and a hair tie or a bead that
    // sits on hair that hangs rides it — hairbraids.cpp. What the builder binds nothing of keeps
    // its skin, as before.)
    const auto built = [&hairZone, &data](std::size_t m) {
        return hairZone[m] == 1 || hairZone[m] == 2 || (hairZone[m] == 3 && !data.meshes[m].coversSkin);
    };
    bool       anyBuilt = false;
    for (std::size_t m = 0; m < data.meshes.size() && m < hairZone.size(); ++m) {
        anyBuilt = anyBuilt || built(m);
    }
    if (!anyBuilt) {
        return bindings;
    }
    const IkRig* rig = armature.hairRig(); // (a hair attached to a figure: hers)
    const int    head = rig != nullptr ? rig->headNode() : -1;
    if (head < 0 || static_cast<std::size_t>(head) >= data.bones.size()) {
        return bindings;
    }
    hair::BuildInput in;
    in.headSkin = headSkin != nullptr ? *headSkin : headSkinOf(data, hairZone, *rig);
    if (in.headSkin.empty()) {
        return bindings;
    }
    in.headJoint = glm::vec3(data.bones[static_cast<std::size_t>(head)].bindGlobal[3]);
    in.sizeScale = rig->sizeScale();
    // The hair zones as the builder reads them (it holds pointers into these: reserved first).
    std::vector<HairZoneIn> zones;
    zones.reserve(data.meshes.size());
    for (std::size_t m = 0; m < data.meshes.size(); ++m) {
        if (!built(m)) {
            continue;
        }
        const MeshData& md = data.meshes[m];
        HairZoneIn&     z = zones.emplace_back();
        z.mesh = m;
        const bool chained = hairZone[m] == 2 || ropes;
        for (const Vertex& v : md.vertices) {
            z.positions.push_back(v.pos);
            z.uvs.push_back(v.uv);
            if (chained) {
                z.bones.push_back(v.joints);
                z.weights.push_back(v.weights);
            }
        }
        hair::MeshIn mesh{&z.positions, &z.uvs, &md.indices};
        if (chained) {
            mesh.bones = &z.bones;
            mesh.weights = &z.weights;
            mesh.cardsToo = hairZone[m] == 1;
        }
        in.meshes.push_back(mesh);
    }
    // The chains the chain zones hang from: each bone's joint where the bind has it, and the last
    // bone's tip where the file marked one.
    for (const ModelSpringChain& chain : data.springChains) {
        if (!chain.fromHead || chain.bones.empty()) {
            continue;
        }
        hair::ChainIn c;
        for (const int b : chain.bones) {
            if (b < 0 || static_cast<std::size_t>(b) >= data.bones.size()) {
                c.bones.clear();
                break;
            }
            c.bones.push_back(b);
            c.joints.push_back(glm::vec3(data.bones[static_cast<std::size_t>(b)].bindGlobal[3]));
        }
        if (c.bones.empty()) {
            continue;
        }
        const ModelBone& last = data.bones[static_cast<std::size_t>(c.bones.back())];
        if (last.hasTip) {
            c.joints.push_back(last.tip);
        }
        c.rope = chain.rope;
        const int above = data.bones[static_cast<std::size_t>(c.bones.front())].parent;
        c.above = above >= 0 && static_cast<std::size_t>(above) < data.bones.size()
                      ? glm::vec3(data.bones[static_cast<std::size_t>(above)].bindGlobal[3])
                      : in.headJoint;
        in.chains.push_back(std::move(c));
    }
    const hair::Build build = hair::buildGuides(in);
    for (std::size_t z = 0; z < zones.size() && z < build.bindings.size(); ++z) {
        bindings[zones[z].mesh] = build.bindings[z];
    }
    if (build.jointCount > 0) {
        armature.setHair(build.guides, build.jointCount);
    }
    armature.setHairReport(build.riders, build.solidRiders, build.strayVertices);
    handFloorFlesh(data, zones, build, armature);
    int freeGuides = 0;
    for (const hair::Guide& g : build.guides) {
        freeGuides += g.free() ? 1 : 0;
    }
    int ropeGuides = 0, ropeFree = 0;
    for (const hair::Guide& g : build.guides) {
        ropeGuides += g.rope ? 1 : 0;
        ropeFree += g.rope && g.free() ? 1 : 0;
    }
    if (ropeGuides > 0) {
        std::fprintf(stderr, "[hair] %zu zone(s), %d cards in %zu locks and %d rope(s): %d hang (%d of them ropes; %d joints, %d free nodes), %d ride the head; longest %.0f mm\n",
                     zones.size(), build.cards, build.guides.size() - static_cast<std::size_t>(ropeGuides), ropeGuides, freeGuides, ropeFree,
                     build.jointCount, build.freeNodes, build.heldGuides, static_cast<double>(build.longest * 1000.0f));
    } else if (build.chains > 0) {
        std::fprintf(stderr, "[hair] %zu zone(s) hang from %d of the file's chains: %d hang (%d joints, %d free nodes), %d ride the head; longest %.0f mm\n",
                     zones.size(), build.chains, freeGuides, build.jointCount, build.freeNodes, build.heldGuides,
                     static_cast<double>(build.longest * 1000.0f));
    } else {
        std::fprintf(stderr, "[hair] %zu zone(s), %d cards in %zu locks: %d hang (%d joints, %d free nodes), %d ride the head; longest %.0f mm\n",
                     zones.size(), build.cards, build.guides.size(), freeGuides, build.jointCount, build.freeNodes, build.heldGuides,
                     static_cast<double>(build.longest * 1000.0f));
    }
    if (build.tubeRopes > 0) {
        std::fprintf(stderr, "[hair] %d braid(s) read from their own shape (tubes): each hangs as a rope of its own\n", build.tubeRopes);
    }
    if (build.riders > 0 || build.solidRiders > 0) {
        std::fprintf(stderr, "[hair] %d card(s) and %d solid piece(s) ride the hair they sit on (flyaways, tufts, beads, ties)\n", build.riders,
                     build.solidRiders);
    }
    if (build.strayVertices > 0) {
        std::fprintf(stderr, "[hair] %d vertices far from the head hang from nothing: they ride the head, or keep the skin their file gave them\n",
                     build.strayVertices);
    }
    if (build.rootsOwn > 0) {
        std::fprintf(stderr, "[hair] %d cards rooted by their own ends against their zone's vote\n", build.rootsOwn);
    }
    return bindings;
}

int findHairRopes(ModelData& data, std::size_t hostBones, float sizeScale) {
    if (kNoHair || kNoBoneRopes || hostBones >= data.bones.size()) {
        return 0;
    }
    hair::RopeInput in;
    in.firstOwn = hostBones;
    in.sizeScale = sizeScale;
    for (const ModelBone& bone : data.bones) {
        in.parent.push_back(bone.parent);
        in.joint.push_back(glm::vec3(bone.bindGlobal[3]));
        in.name.push_back(bone.name);
    }
    // Every zone's places and skin (the test holds pointers into these: reserved first).
    struct Zone {
        std::vector<glm::vec3>  positions;
        std::vector<glm::uvec4> bones;
        std::vector<glm::vec4>  weights;
    };
    std::vector<Zone> zones;
    zones.reserve(data.meshes.size());
    for (const MeshData& md : data.meshes) {
        Zone& z = zones.emplace_back();
        for (const Vertex& v : md.vertices) {
            z.positions.push_back(v.pos);
            z.bones.push_back(v.joints);
            z.weights.push_back(v.weights);
        }
        hair::MeshIn mesh;
        mesh.positions = &z.positions;
        mesh.bones = &z.bones;
        mesh.weights = &z.weights;
        in.meshes.push_back(mesh);
        in.meshNames.push_back(md.name);
    }
    const std::vector<hair::RopeChain> ropes = hair::findRopeChains(in);
    float                              longest = 0.0f, widest = 0.0f;
    for (const hair::RopeChain& rope : ropes) {
        ModelSpringChain chain;
        chain.name = data.bones[static_cast<std::size_t>(rope.bones.front())].name;
        chain.bones = rope.bones;
        chain.fromHead = true;
        chain.rope = true;
        data.springChains.push_back(std::move(chain));
        longest = std::max(longest, rope.length);
        widest = std::max(widest, rope.radius);
    }
    if (!ropes.empty()) {
        std::fprintf(stderr, "[hair] %zu of the hairstyle's own chains of bones carry a braid: hung as ropes (the longest %.0f mm, the widest %.0f mm across)\n",
                     ropes.size(), static_cast<double>(longest * 1000.0f), static_cast<double>(2.0f * widest * 1000.0f));
    }
    return static_cast<int>(ropes.size());
}

void keepSoftFieldsOffHair(const ModelData& data, const std::vector<char>& hairZone, std::vector<SoftBodyField>& softFields) {
    uint32_t slot = 0; // (the fields' per-mesh lists count the non-empty meshes alone)
    for (std::size_t m = 0; m < data.meshes.size(); ++m) {
        if (data.meshes[m].indices.empty()) {
            continue;
        }
        if (hairZone[m] != 0) {
            for (SoftBodyField& field : softFields) {
                for (auto* perMesh : {&field.perMesh, &field.perMeshNormal, &field.perMeshOcclusion}) {
                    if (slot < perMesh->size()) {
                        (*perMesh)[slot].clear();
                    }
                }
            }
        }
        ++slot;
    }
}

MeshData boundToHair(const MeshData& md, const std::vector<hair::Binding>& bindings, std::size_t boneCount, int head) {
    MeshData out = md;
    for (std::size_t i = 0; i < out.vertices.size() && i < bindings.size(); ++i) {
        const hair::Binding& b = bindings[i];
        if (b.joint[0] == -1 || (b.joint[0] == hair::kBindToHead && head < 0)) {
            continue; // (keeps the skin its file gave it)
        }
        // Each used slot, in order, the next influence: a hair joint after the bones, or the head.
        glm::uvec4 joints(0u);
        glm::vec4  weights(0.0f);
        int        used = 0;
        for (int k = 0; k < hair::kBindSlots; ++k) {
            if (b.joint[k] >= 0) {
                joints[used] = static_cast<uint32_t>(boneCount) + static_cast<uint32_t>(b.joint[k]);
                weights[used++] = b.weight[k];
            } else if (b.joint[k] == hair::kBindToHead && head >= 0) {
                joints[used] = static_cast<uint32_t>(head);
                weights[used++] = b.weight[k];
            }
        }
        out.vertices[i].joints = joints;
        out.vertices[i].weights = weights;
    }
    if (!out.fileVertices.empty() && out.fileIndices.size() == out.indices.size()) {
        for (std::size_t c = 0; c < out.indices.size(); ++c) {
            const uint32_t from = out.indices[c], to = out.fileIndices[c];
            if (from < out.vertices.size() && to < out.fileVertices.size()) {
                out.fileVertices[to].joints = out.vertices[from].joints;
                out.fileVertices[to].weights = out.vertices[from].weights;
            }
        }
    }
    return out;
}

} // namespace pose
