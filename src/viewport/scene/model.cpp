// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file model.cpp
 * @brief Model construction (the armature and its rig, the soft-body and corrective fields, the
 *        upload, the zones' classes for the cartoon renderer, the descriptors), the per-frame
 *        pose and material uploads, the record paths, and the bounds and picking / grounding
 *        queries. See model.h.
 *
 * The rest of the class is in its other translation units: modelmaterials.cpp (the Materials
 * tab's side: the zones' materials, texture slots, overlays and smoothing, and the cartoon
 * maps' binding), modelbake.cpp (bakePosedMesh) and foldcontactfields.cpp (foldOverlap). What
 * the constructor only CALLS lives beside it: zoneclass.h (what each zone is to the cartoon
 * renderer, by its name), softbodyfields.h (the body mesh sample and the soft-body delta
 * fields), foldcontactfields.h (the fold contacts' bake), modelhair.h (THE HAIR: the card zones
 * found, the hair built and handed to the armature, each hair vertex bound to its joints).
 */

#include "model.h"

#include "aobaker.h" // THE SHADE OF WHAT IS FITTED ONTO HER: a wearable's caster, her skin's openness to it

#include "splatcloud.h"
#include "splatimporter.h"

#include "descriptorutil.h"
#include "ikrig.h"
#include "modeldata.h"
#include "modelhair.h" // THE HAIR, the Model's side: the card zones, the hair built, each hair vertex bound
#include "ray.h"
#include "softbodyfields.h" // bodyMeshOf, softBodyFieldsOf: the armature's per-vertex import data
#include "textureuploadcache.h"
#include "vertex.h"
#include "vulkancommands.h"
#include "vulkancontext.h"
#include "vulkanimage.h"

#include "envlever.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace pose {

namespace {

/// POSESTUDIO_IMPORT_TRACE=1: how long each step of a model's build took ("[import-time]" lines, a
/// step each, from the constructor's start) — what to read when an import is slow.
const bool kImportTrace = envSet("POSESTUDIO_IMPORT_TRACE");

/// The build's stopwatch: lap(step) prints the time since the last lap (kImportTrace only).
struct BuildClock {
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    void lap(const char* step) {
        if (!kImportTrace) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        std::fprintf(stderr, "[import-time] %-26s %9.1f ms\n", step, std::chrono::duration<double, std::milli>(now - last).count());
        last = now;
    }
};

/// The importer's bones as the armature takes them. Bind transforms are translation-only, so
/// each bone's local rest offset is the difference of the global rest positions.
std::vector<ArmatureBone> armatureBonesOf(const ModelData& data) {
    std::vector<ArmatureBone> armatureBones(data.bones.size());
    for (std::size_t i = 0; i < data.bones.size(); ++i) {
        const ModelBone& src = data.bones[i];
        ArmatureBone& dst = armatureBones[i];
        dst.name = src.name;
        dst.parent = src.parent;
        const glm::vec3 parentGlobal =
            (src.parent >= 0 && src.parent < static_cast<int>(data.bones.size()))
                ? glm::vec3(data.bones[static_cast<std::size_t>(src.parent)].bindGlobal[3])
                : glm::vec3(0.0f);
        dst.localBindTranslation = glm::vec3(src.bindGlobal[3]) - parentGlobal;
        dst.orientation = src.orientation;
        dst.rotationOrder = src.rotationOrder;
        dst.rotationMin = src.rotationMin;
        dst.rotationMax = src.rotationMax;
        dst.rotationLimited = src.rotationLimited;
        dst.drivenBy = src.drivenBy;
        dst.driveFactor = src.driveFactor;
        dst.roleHint = src.roleHint;
    }
    return armatureBones;
}

/// POSESTUDIO_DUMP_MESHES=<path>: every mesh as imported (its name, opacity, mask, vertices with
/// their skin, triangles) and the bones with their bind places and the standard's roles — a
/// binary file the hair prototype (and anything else that studies imported geometry) reads.
void dumpMeshes(const char* path, const ModelData& data, const IkRig* rig) {
    std::FILE* f = std::fopen(path, "wb");
    if (f == nullptr) {
        return;
    }
    const auto u32 = [f](std::uint32_t v) { std::fwrite(&v, 4, 1, f); };
    const auto str = [f, &u32](const std::string& s) {
        u32(static_cast<std::uint32_t>(s.size()));
        std::fwrite(s.data(), 1, s.size(), f);
    };
    std::fwrite("PSMD", 1, 4, f);
    u32(1);
    u32(static_cast<std::uint32_t>(data.bones.size()));
    for (std::size_t i = 0; i < data.bones.size(); ++i) {
        const ModelBone& b = data.bones[i];
        str(b.name);
        const std::int32_t parent = b.parent;
        std::fwrite(&parent, 4, 1, f);
        const glm::vec3 p(b.bindGlobal[3]);
        std::fwrite(&p, 4, 3, f);
        const RigRoleTag tag = rig != nullptr ? rig->roles().tag(static_cast<int>(i)) : RigRoleTag{};
        const unsigned char t[3] = {static_cast<unsigned char>(tag.role), static_cast<unsigned char>(tag.side), tag.index};
        std::fwrite(t, 1, 3, f);
    }
    u32(static_cast<std::uint32_t>(data.meshes.size()));
    for (const MeshData& m : data.meshes) {
        str(m.name);
        std::fwrite(&m.opacity, 4, 1, f);
        const unsigned char mask = m.hasOpacityMask ? 1 : 0;
        std::fwrite(&mask, 1, 1, f);
        u32(static_cast<std::uint32_t>(m.vertices.size()));
        for (const Vertex& v : m.vertices) {
            std::fwrite(&v.pos, 4, 3, f);
            std::fwrite(&v.normal, 4, 3, f);
            std::fwrite(&v.uv, 4, 2, f);
            std::fwrite(&v.joints, 4, 4, f);
            std::fwrite(&v.weights, 4, 4, f);
        }
        u32(static_cast<std::uint32_t>(m.indices.size()));
        std::fwrite(m.indices.data(), 4, m.indices.size(), f);
    }
    std::fclose(f);
}

} // namespace

Model::Model(VulkanContext& context, const ModelData& data, VkDescriptorSetLayout materialSetLayout,
             VkDescriptorSetLayout poseSetLayout, const VulkanTexture& fallbackDiffuse,
             const VulkanTexture& fallbackNormal, Model* attachTo)
    : m_fitBasis(data.fitBasis), m_backdrop(data.backdrop), m_floorLift(data.floorLift) {
    // THE ORDER IS LOAD-BEARING. Each step needs the ones before it:
    //   1. the bounds and the descriptor pool (sized by the non-empty meshes);
    //   2. the armature, its body mesh sample, its rig and its soft-body setup — before the
    //      meshes, because
    //   3. the soft-body fields (the fold contacts' among them, which are SOLVED here, on the
    //      skin posed at each sample angle) and the pose correctives are resolved into
    //      per-vertex ranges that ride in the vertex data as it uploads;
    //   4. the meshes (and the CPU surface beside them) and the corrective buffers, in ONE
    //      upload batch, submitted once;
    //   5. the mesh partition, then the per-frame pose + material buffers and their sets, which
    //      bind the correctives' buffers and are sized by the meshes.
    uint32_t meshCount = 0;
    for (const MeshData& meshData : data.meshes) {
        if (!meshData.indices.empty()) {
            ++meshCount;
        }
    }
    if (meshCount == 0) {
        // Nothing to draw; no pool/sets needed. The armature is built all the same — static:
        // the identity joint and the model transform — so that no Model exists with an unbuilt
        // one (armature.h's one contract). Scene::addModel does not keep such a model.
        m_armature.build({});
        return;
    }

    // Compute a local-space AABB over every (non-empty) mesh's vertices for mouse picking.
    glm::vec3 lo(std::numeric_limits<float>::max());
    glm::vec3 hi(std::numeric_limits<float>::lowest());
    for (const MeshData& meshData : data.meshes) {
        if (meshData.indices.empty()) {
            continue;
        }
        for (const Vertex& vertex : meshData.vertices) {
            lo = glm::min(lo, vertex.pos);
            hi = glm::max(hi, vertex.pos);
        }
    }
    if (lo.x <= hi.x) { // at least one vertex seen
        m_boundsMin = lo;
        m_boundsMax = hi;
        m_hasBounds = true;
    }

    // Descriptors from this model's pool: one set-1 per mesh (its kMaterialBindingCount samplers)
    // + one set-2 pose set per frame slot (joints + corrective weights + deltas + the materials).
    const VkDevice device = context.device();
    m_descriptorPool = createDescriptorPool(
        device,
        {poolSize(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, meshCount * kMaterialBindingCount),
         poolSize(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kMaxFramesInFlight * 5)},
        meshCount + kMaxFramesInFlight);

    // One upload batch for the whole model: every mesh's vertex/index buffers and texture record
    // into it, and it's submitted exactly once below — collapsing what used to be ~3 blocking
    // submits per mesh (the dominant cost of importing a model with many material groups) into a
    // single GPU round-trip. Trade-off: all staging buffers are held until that submit completes,
    // so peak staging memory is the sum across meshes rather than one-at-a-time.
    ImmediateBatch batch(context);
    // Meshes sharing a DecodedImage (zones sampling the same atlas file) share one VulkanTexture
    // through this cache — one staging upload + mip chain per unique image instead of per mesh.
    TextureUploadCache uploads;
    m_meshes.reserve(meshCount);
    const bool skinned = !data.bones.empty();
    // The armature — the runtime skeleton + pose (see armature.h) — built from the model's bones
    // (empty for a static model: one identity joint) BEFORE the meshes upload: the soft-body delta
    // fields it lays over the skin (the buttocks, armaturebuttocks.cpp) ride in the vertex data
    // as the pose correctives' ranges do, and they need the rig's roles and the body mesh sample.
    for (const MeshData& mesh : data.meshes) {
        m_linearSkinning = m_linearSkinning || mesh.linearSkinning; // (an FBX importer sets it on every mesh)
    }
    BuildClock clock;
    m_armature.build(armatureBonesOf(data));
    clock.lap("armature");
    // AN ATTACHED MODEL (a hair fitted onto a figure: model.h): its armature FOLLOWS hers — the
    // first bones, those whose names are hers in her order, are hers (FigureFitBasis made them so)
    // — and it skins as she does. It builds no rig, body mesh, soft body, fold contacts or dent of
    // its own: they are hers.
    const bool attached = attachTo != nullptr && attachTo->isFigure() && skinned;
    // (Should the rest of this construction throw — the device out of memory at the upload — no
    // destructor of this Model runs to take it off her list: this does, unless told the model stands.)
    struct OffHerListIfUnwound {
        Model* self = nullptr;
        Model* host = nullptr;
        ~OffHerListIfUnwound() {
            if (host != nullptr) {
                std::vector<Model*>& list = host->m_attachments;
                list.erase(std::remove(list.begin(), list.end(), self), list.end());
            }
        }
    } unwound;
    if (attached) {
        const Armature& host = attachTo->m_armature;
        std::size_t     shared = 0;
        while (shared < m_armature.boneCount() && shared < host.boneCount() && m_armature.boneName(shared) == host.boneName(shared)) {
            ++shared;
        }
        // (Its skin is weighted to HER joints by her indices — FigureImporter::loadWearable builds
        // it on her skeleton, her bones first and in her order. A model whose bones are not that is
        // no wearable of hers: following her it would be skinned to other bones than it names.)
        if (shared < host.boneCount()) {
            throw std::runtime_error("the model's skeleton does not begin with the figure's own (" + std::to_string(shared) + " of her " +
                                     std::to_string(host.boneCount()) + " bones)");
        }
        m_attachedTo = attachTo;
        m_attached = true;
        attachTo->m_attachments.push_back(this);
        unwound.self = this;
        unwound.host = attachTo;
        m_armature.follow(attachTo->m_armature, shared);
        m_linearSkinning = attachTo->m_linearSkinning;
        std::fprintf(stderr, "[hair] attached to a figure: %zu of its %zu bones are hers\n", shared, m_armature.boneCount());
    }
    // THE HAIR (hair.h): the zones that are hair (cards, or the file's own chains') are found first — they are no skin of the
    // body's, so neither the body mesh sample (the self-collision volumes, the skin shell the hair
    // itself keeps out of) nor the breasts' dent nor the soft body's fields read them.
    const std::vector<char> hairZone = skinned ? hairZonesOf(data) : std::vector<char>(data.meshes.size(), 0);
    const bool              anyHair = std::any_of(hairZone.begin(), hairZone.end(), [](char z) { return z != 0; });
    clock.lap("hair zones");
    const bool figure = skinned && !attached; // (what only a figure of her own builds: her rig, her soft body)
    if (figure) {
        std::vector<BodyMeshPoint> bodyMesh = bodyMeshOf(data, anyHair ? &hairZone : nullptr);
        if (!bodyMesh.empty()) {
            m_armature.setBodyMesh(std::move(bodyMesh));
        }
    }
    clock.lap("body mesh sample");
    if (!attached) {
        m_armature.prepareIkRig(); // (the rig and the standard's roles exist from the import on)
    }
    clock.lap("rig (with the skin shell)");
    // THE SHADE IT CASTS ON HER (refreshAttachmentOcclusion): how open her skin under it is to the
    // light it blocks — worked out now, while its decoded masks are at hand; Scene::addModel
    // applies it once the model is in the scene.
    if (attached) {
        m_shadeOnFigure = attachTo->shadeOf(data);
        clock.lap("its shade on her");
    }
    if (const char* dumpPath = std::getenv("POSESTUDIO_DUMP_MESHES"); dumpPath != nullptr && !attached) {
        dumpMeshes(dumpPath, data, m_armature.ikRig());
    }
    // THE HEAD'S SKIN the hair grows from and lies on: a figure's own (kept where a hair can be fitted
    // onto her later: FigureFitBasis) — or, for an attached hair, hers.
    const std::vector<glm::vec3>* headSkin = nullptr;
    if (attached) {
        headSkin = &attachTo->m_headSkin;
    } else if (figure && m_armature.ikRig() != nullptr && (anyHair || m_fitBasis)) {
        m_headSkin = headSkinOf(data, hairZone, *m_armature.ikRig());
        headSkin = &m_headSkin;
    }
    // ... and built, hung from the rig's head: its joints after the bones (the armature's), and
    // each hair vertex bound to them (boundToHair, as the meshes upload below).
    const std::vector<std::vector<hair::Binding>> hairBindings =
        anyHair ? buildHairOf(data, hairZone, m_armature, headSkin) : std::vector<std::vector<hair::Binding>>(data.meshes.size());
    const int hairHead = m_armature.hairRig() != nullptr ? m_armature.hairRig()->headNode() : -1;
    if (!m_fitBasis) {
        std::vector<glm::vec3>().swap(m_headSkin); // (no hair will be fitted onto her: not kept)
    }
    clock.lap("hair built");
    if (figure) {
        m_armature.setupSoftBodyFields();
    }
    clock.lap("soft-body setup");
    // (The viewport window ticks the soft body on after a drag: armature.h. POSESTUDIO_SOFTBODY_TAIL_IN_DRAG=1
    // is the A/B — the drag ticks it to rest and snaps it there at its end, a press cutting it short.)
    static const bool kTailInDrag = std::getenv("POSESTUDIO_SOFTBODY_TAIL_IN_DRAG") != nullptr;
    m_armature.setSoftBodyTailOutside(!kTailInDrag);
    // Debug hook: POSESTUDIO_DUMP_SKELETON=<path> dumps the imported skeleton (one bone per
    // line) so the IK harness (tools/ikharness/) can run its drag-loop tests against REAL figure
    // rigs instead of synthetic approximations. No-op unless the environment variable is set.
    if (const char* dumpPath = std::getenv("POSESTUDIO_DUMP_SKELETON");
        dumpPath != nullptr && figure) {
        m_armature.dump(dumpPath);
    }

    // The soft-body delta fields the armature lays over the skin (softBodyFieldsOf) ...
    std::vector<SoftBodyField> softFields =
        figure ? softBodyFieldsOf(data, m_armature, meshCount) : std::vector<SoftBodyField>();
    // ... and FOLD CONTACT's: each knee and elbow folded through its angles and the two skins'
    // contact solved at each (foldcontactfields.cpp). It poses the armature while it works and
    // leaves it at the bind.
    clock.lap("soft-body fields");
    if (figure) {
        bakeFoldContactFields(data, m_armature, meshCount, m_linearSkinning, softFields, m_foldRegions);
    }
    clock.lap("fold contacts");
    // (No soft-body field reaches a hair zone: its vertices hang from the hair's own joints.)
    if (anyHair) {
        keepSoftFieldsOffHair(data, hairZone, softFields);
    }
    // Pose correctives (and the soft-body fields) resolve BEFORE the meshes upload: each touched
    // vertex's packed range into the GPU delta table rides in its vertex data (see Mesh's
    // correctiveRanges parameter).
    std::vector<std::vector<uint32_t>> perMeshRanges; // parallel to m_meshes; empty = untouched mesh
    std::vector<CorrectiveEntry>       correctiveEntries;
    // ... and THE DENT's vertices (breastdent.h): one entry each, its slot of the dent buffer.
    if (figure) {
        m_breastDent.build(data, m_armature, meshCount, anyHair ? &hairZone : nullptr);
    }
    clock.lap("breast dent");
    if (!data.correctives.empty() || !softFields.empty() || !m_breastDent.empty()) {
        m_correctives.build(data, perMeshRanges, correctiveEntries, softFields, m_breastDent.empty() ? nullptr : &m_breastDent.vertexSlots());
    }
    clock.lap("corrective table");
    if (!m_breastDent.empty() && m_correctives.dentEntriesWritten() == 0) {
        m_breastDent = BreastDent(); // (no vertex carries a slot — the table was given up: a dent drawn nowhere is no dent)
    }
    m_armature.setBreastDentDrawn(!m_breastDent.empty()); // (the contact leaves a share of a press to the dent only where it is drawn)
    // Ground samples: the skinning inputs groundGap() needs to find the posed lowest point (the
    // GPU buffers are device-local and unreadable), and the SURFACE a click is on (pickSurface).
    // Reserved once, summed across meshes (see GroundSampler::reserve). A STATIC model keeps its
    // samples too — a click on a prop names its material zone for the Materials tab — unless it
    // is huge: past the cap its box alone is pickable, as before (a click's convenience is not
    // worth doubling a million-triangle scan's memory).
    constexpr std::size_t kStaticPickTriangleCap = 1000000;
    std::size_t totalVerts = 0;
    std::size_t totalTris = 0;
    for (const MeshData& meshData : data.meshes) {
        if (!meshData.indices.empty()) {
            totalVerts += meshData.vertices.size();
            if (meshData.opacity >= 0.999f && !meshData.hasOpacityMask) {
                totalTris += meshData.indices.size() / 3; // (the pickable surface: Model::pickSurface)
            }
        }
    }
    const bool sampled = skinned || totalTris <= kStaticPickTriangleCap;
    if (sampled) {
        m_ground.reserve(totalVerts, totalTris);
    }
    for (std::size_t m = 0; m < data.meshes.size(); ++m) {
        if (data.meshes[m].indices.empty()) {
            continue;
        }
        // (A hair zone's vertices bound to the hair: a copy of the zone, as it uploads and as the
        // ground sampler poses it.)
        MeshData        rebound;
        const bool      toHair = !hairBindings[m].empty();
        if (toHair) {
            rebound = boundToHair(data.meshes[m], hairBindings[m], data.bones.size(), hairHead);
        }
        const MeshData& meshData = toHair ? rebound : data.meshes[m];
        const std::size_t mi = m_meshes.size();
        const std::vector<uint32_t>* ranges =
            (mi < perMeshRanges.size() && !perMeshRanges[mi].empty()) ? &perMeshRanges[mi] : nullptr;
        m_meshes.emplace_back(context, meshData, materialSetLayout, m_descriptorPool.get(),
                              fallbackDiffuse, fallbackNormal, uploads, batch, ranges, static_cast<uint32_t>(mi));
        if (hairZone[m] != 0 && std::getenv("POSESTUDIO_HAIR_LIT_AS_SKIN") == nullptr) {
            m_meshes.back().setHair(true); // (no rim on hair, its glints bounded: Mesh::isHair)
        }
        if (sampled) {
            // (Opaque skin only is pickable: a click on the eye's clear shells is a click on the eye.)
            m_ground.add(meshData.vertices, meshData.indices, meshData.opacity >= 0.999f && !meshData.hasOpacityMask,
                         static_cast<int>(mi));
        }
    }
    m_correctives.createBuffers(context, std::move(correctiveEntries), batch, m_breastDent.slotCount());
    clock.lap("meshes recorded");
    batch.submitAndWait();
    clock.lap("upload submitted");

    // WHAT EACH ZONE IS TO THE CARTOON RENDERER — an eyeball's surface and its part, a feature
    // a drawing outlines, lashes, a brow, an eye's dressing — by the rig's Eye role and the
    // zone's name (zoneclass.h has the rules): each zone by itself first, then the rules that
    // take the whole model, then the meshes are told.
    const IkRig* rig = m_armature.hairRig(); // (an attached model's: her rig, whose bones its first are)
    // (WHERE a zone is can only be asked of a rig that knows its head: a static model has no
    // bones to say, and on a skeleton whose head the standard's roles did not find every zone
    // would read "not on the head" — there the names decide alone, as for a static model.)
    const bool rigKnowsHead = skinned && rig != nullptr && rig->roles().find(RigRole::Head) >= 0;
    std::vector<zoneclass::ZoneClass> zones;
    zones.reserve(m_meshes.size());
    for (const Mesh& mesh : m_meshes) {
        const int     joint = static_cast<int>(mesh.dominantJoint());
        const bool    hairJoint = skinned && joint >= static_cast<int>(data.bones.size()) &&
                               joint < static_cast<int>(m_armature.jointCount()); // (THE HAIR's joints hang from the head)
        const RigRole role = hairJoint ? RigRole::Head
                             : (skinned && rig != nullptr && joint < static_cast<int>(data.bones.size())) ? rig->roles().tag(joint).role
                                                                                                         : RigRole::None;
        const bool ridesEyeBone = role == RigRole::Eye;
        const bool onHead = !rigKnowsHead || role == RigRole::Eye || role == RigRole::Head || role == RigRole::Face || role == RigRole::Jaw;
        zoneclass::ZoneSurface surface;
        surface.transparent = mesh.isTransparent();
        surface.hasOpacityMask = mesh.hasOpacityMask();
        surface.transmissive = mesh.isTransmissive();
        surface.opacity = mesh.material().opacity;
        zones.push_back(zoneclass::classifyZone(mesh.name(), ridesEyeBone, onHead, surface));
    }
    zoneclass::settleModelZones(zones);
    for (std::size_t i = 0; i < m_meshes.size(); ++i) {
        Mesh& mesh = m_meshes[i];
        mesh.setZoneClass(zones[i]);
        // POSESTUDIO_TOON_TRACE=1: what the cartoon renderer takes each zone for.
        if (std::getenv("POSESTUDIO_TOON_TRACE")) {
            static const char* const kParts[] = {"", "the-white ", "the-iris ", "the-pupil "};
            std::fprintf(stderr, "[toon] zone '%s': %s%s%s%s%s%s%s%s%s opacity %.2f\n", mesh.name().c_str(),
                         mesh.isEyeSurface() ? "eye " : "", kParts[std::clamp(mesh.eyePart(), 0, 3)], mesh.isOutlinedZone() ? "outlined " : "",
                         mesh.isLashZone() ? "lashes " : "", mesh.isBrowZone() ? "brow " : "", mesh.isEyeDressing() ? "eye-dressing " : "",
                         mesh.isCutoutCard() ? "cut-card " : "", mesh.isTransmissive() ? "transmissive " : "",
                         mesh.isTransparent() ? "see-through" : "solid", static_cast<double>(mesh.material().opacity));
        }
    }

    // Partition the meshes for the record paths (m_meshes is complete and never reallocates
    // again, so the pointers stay valid).
    repartitionMeshes();
    if (attached) {
        // What the import's bake was made for (occlusionStale) — or that it made none: a model
        // past the import bake's size limit is baked after it is shown (beginOcclusionBake).
        m_occlusionBakedFor = data.occlusionBaked ? occlusionKey() : std::string("(not baked)");
    }
    m_jointCount = m_armature.jointCount();

    createPoseBuffers(context, poseSetLayout);
    if (attached) {
        m_armature.reposeHair(); // (an attached hair comes to rest in her pose as it comes)
    }
    unwound.host = nullptr; // (the model stands: ~Model takes it off her list when it goes)
}

void Model::createPoseBuffers(VulkanContext& context, VkDescriptorSetLayout poseSetLayout) {
    const VkDevice device = context.device();
    // Host-mapped storage buffers of skinning DUAL QUATERNIONS (2 vec4 per joint — see
    // Armature::skinDualQuats) — ONE PER FRAME IN FLIGHT (a single shared buffer raced the GPU
    // and tore skinned frames). Each frame slot gets its own buffer + set-2 descriptor;
    // uploadJointsIfDirty() fills the current slot's buffer at record time, when that slot's
    // fence guarantees the GPU is done with it.
    // (TWICE the joints: the second half carries, per joint, whether its flesh is lit with the
    // selection — see m_highlightUploaded; mesh.vert reads the joint count off the buffer's length.)
    allocateDescriptorSets(device, m_descriptorPool.get(), poseSetLayout, kMaxFramesInFlight,
                           m_jointSets.data());
    const VkDeviceSize jointBytes = m_jointCount * 4 * sizeof(glm::vec4);
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        const auto slot = static_cast<std::size_t>(f);
        m_jointBuffers[slot] =
            VulkanBuffer(context, jointBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                         VMA_MEMORY_USAGE_AUTO,
                         VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                             VMA_ALLOCATION_CREATE_MAPPED_BIT);
        // THE MATERIAL BUFFER (2026-11-09): every mesh's MaterialGpu, one host-mapped buffer per
        // frame slot like the joints' (a material edit rewrites the slot's entries at record time,
        // behind that slot's fence), bound as binding 3 of the same set.
        const VkDeviceSize materialBytes = static_cast<VkDeviceSize>(m_meshes.size()) * sizeof(MaterialGpu);
        m_materialBuffers[slot] =
            VulkanBuffer(context, materialBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                         VMA_MEMORY_USAGE_AUTO,
                         VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                             VMA_ALLOCATION_CREATE_MAPPED_BIT);
        // Set 2 for this slot: 0 = joints, 1 = corrective weights, 2 = the shared delta table,
        // 3 = the materials, 4 = the dent's values (breastdent.h).
        const VkDescriptorBufferInfo infos[5] = {
            bufferInfo(m_jointBuffers[slot].handle(), jointBytes),
            bufferInfo(m_correctives.weightBuffer(static_cast<uint32_t>(f))),
            bufferInfo(m_correctives.deltaBuffer()),
            bufferInfo(m_materialBuffers[slot].handle(), materialBytes),
            bufferInfo(m_correctives.dentBuffer(static_cast<uint32_t>(f))),
        };
        writeBufferDescriptors(device, m_jointSets[slot], 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                               infos, 5);
    }
}

void Model::uploadMaterialsIfDirty(uint32_t frameIndex) {
    if (frameIndex >= static_cast<uint32_t>(kMaxFramesInFlight) || m_meshes.empty()) {
        return;
    }
    // (revision + 1, so a never-written slot — 0 — is behind the first revision, 0.)
    if (m_materialUploaded[frameIndex] == m_materialRevision + 1) {
        return;
    }
    auto* dst = static_cast<MaterialGpu*>(m_materialBuffers[frameIndex].mappedData());
    if (dst == nullptr) {
        return;
    }
    for (std::size_t i = 0; i < m_meshes.size(); ++i) {
        dst[i] = m_meshes[i].gpu();
    }
    m_materialUploaded[frameIndex] = m_materialRevision + 1;
}

Model::Model(VulkanContext& context, const SplatData& data, VkDescriptorSetLayout splatSetLayout) {
    // A splat scene: the cloud in place of meshes, the bounds its centres', a static armature
    // (no bones: the identity joint and the model transform).
    m_splats = std::make_unique<SplatCloud>(context, data, splatSetLayout);
    if (m_splats->count() > 0) {
        m_boundsMin = m_splats->boundsMin();
        m_boundsMax = m_splats->boundsMax();
        m_hasBounds = true;
    }
    m_armature.build({});
}

Model::Model(NullObject) {
    // A null: nothing to draw. Its box is what a click and Frame Selected read; a static
    // armature carries its transform, as a splat scene's does.
    m_null = true;
    m_boundsMin = glm::vec3(-kNullHalfSize);
    m_boundsMax = glm::vec3(kNullHalfSize);
    m_hasBounds = true;
    m_armature.build({});
}

// The pool frees every set it issued; the meshes (textures + buffers) and the pose buffers are
// freed as members before it (reverse declaration order). The device is idle by the time a
// Model dies (Scene waits before tearing models down), so nothing in flight references them.
// THE LINKS of an attached model go both ways here (the armatures' link goes with the armatures:
// ~Armature): it leaves her list, and a figure's attached models are attached to no one.
Model::~Model() {
    if (m_attachedTo != nullptr) {
        std::vector<Model*>& list = m_attachedTo->m_attachments;
        list.erase(std::remove(list.begin(), list.end(), this), list.end());
    }
    for (Model* attachedModel : m_attachments) {
        attachedModel->m_attachedTo = nullptr;
    }
}

void Model::updateBreastDent() {
    if (m_breastDent.empty()) {
        return;
    }
    m_correctives.evaluateIfMoved(m_armature); // (the drawn skin it reads has the corrective weights of the pose in it)
    if (m_breastDent.update(m_meshes, m_correctives, m_armature, m_linearSkinning, m_correctives.dentValues())) {
        m_correctives.dentChanged();
    }
}

void Model::uploadJointsIfDirty(uint32_t frameIndex) {
    updateBreastDent();                                  // (THE DENT: read when the pose has moved)
    m_correctives.uploadIfDirty(frameIndex, m_armature); // the pose's other per-frame data
    const std::vector<glm::vec4>& quats = m_armature.skinDualQuats();
    if (quats.empty() || frameIndex >= static_cast<uint32_t>(kMaxFramesInFlight)) {
        return;
    }
    auto* dst = static_cast<glm::vec4*>(m_jointBuffers[frameIndex].mappedData());
    if (dst == nullptr) {
        return;
    }
    // The buffer's second half: which joints' flesh is lit WITH the selection (the face rig under
    // a selected head) — per slot, when the selection has changed since the slot was written.
    // ... and, in the same entries' .z, which joints' flesh THE HOVER HIGHLIGHT lights (the joint
    // under the pointer, its twin and what lights with it: Armature::hoveredWith), with entry 0's
    // .w saying whether any does — the vertex stage reads the four flags of a vertex only then.
    const int           hover = m_armature.hoverBone();
    const std::uint64_t selectionKey = (static_cast<std::uint64_t>(m_armature.groupVersion()) << 32) |
                                       (static_cast<std::uint64_t>(static_cast<std::uint32_t>(hover + 2) & 0xffffu) << 16) |
                                       (static_cast<std::uint32_t>(m_armature.highlightBone() + 2) & 0xffffu);
    if (m_highlightUploaded[frameIndex] != selectionKey) {
        glm::vec4* lit = dst + std::size_t{2} * m_jointCount;
        for (uint32_t j = 0; j < m_jointCount; ++j) {
            lit[std::size_t{2} * j] = glm::vec4(m_armature.highlightedWithSelection(static_cast<int>(j)) ? 1.0f : 0.0f, 0.0f,
                                                hover >= 0 && m_armature.hoveredWith(static_cast<int>(j)) ? 1.0f : 0.0f, 0.0f);
            lit[std::size_t{2} * j + 1] = glm::vec4(0.0f);
        }
        // ... and, in entry 0's .y, whether this model's skin blends LINEARLY (skinning.glsl).
        if (m_jointCount > 0) {
            lit[0].y = m_linearSkinning ? 1.0f : 0.0f;
            lit[0].w = hover >= 0 ? 1.0f : 0.0f;
        }
        m_highlightUploaded[frameIndex] = selectionKey;
    }
    if (m_jointUploaded[frameIndex] == m_armature.skinVersion()) {
        return;
    }
    const std::size_t bytes =
        std::min(quats.size(), std::size_t{2} * m_jointCount) * sizeof(glm::vec4);
    std::memcpy(dst, quats.data(), bytes);
    m_jointUploaded[frameIndex] = m_armature.skinVersion();
    m_armature.noteHairDrawn(); // (THE HAIR: what a frame drew is where its next step goes on from)
}

void Model::applyPose(const std::vector<std::pair<std::string, glm::vec3>>& pose) {
    m_armature.applyPose(pose);
    refreshCorrectives(); // the restored pose's corrective weights
}

void Model::setTransform(const glm::mat4& transform) {
    m_armature.setTransform(transform);
}

void Model::bindPose(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t setIndex,
                     uint32_t frameIndex) {
    // A model whose meshes were all index-empty never created its pool/pose sets (the
    // constructor early-returns) — binding the VK_NULL_HANDLE set would be invalid Vulkan usage.
    if (m_meshes.empty()) {
        return;
    }
    uploadJointsIfDirty(frameIndex);
    uploadMaterialsIfDirty(frameIndex); // (the materials ride the same set: binding 3)
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, setIndex, 1,
                            &m_jointSets[frameIndex], 0, nullptr);
}

void Model::recordShaded(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex,
                         MeshDrawKind kind, MeshFilter filter, bool highlight) {
    if (m_meshes.empty() || m_hiddenNow) { // (hidden in the Scene panel: drawn in no pass)
        return;
    }
    // Set 2 = this frame slot's pose data (shared by all this model's meshes), uploaded first if
    // the slot hasn't seen the pose (a no-op when the shadow pass already did this frame).
    bindPose(cmd, layout, 2, frameIndex);
    const glm::mat4& transform = m_armature.transform();
    const int selected = highlight ? m_armature.highlightBone() : -1;
    const int twin = highlight ? m_armature.selectedHighlightTwin() : -1;
    if (filter == MeshFilter::Opaque) {
        for (const Mesh* mesh : m_opaqueMeshes) {
            mesh->record(cmd, layout, transform, kind, selected, twin);
        }
    } else {
        for (const Mesh& mesh : m_meshes) { // every mesh: cards and shells are geometry too
            mesh.record(cmd, layout, transform, kind, selected, twin);
        }
    }
}

void Model::recordPositionOnly(VkCommandBuffer cmd, VkPipelineLayout layout,
                               const glm::mat4& viewProj, uint32_t frameIndex, MeshFilter filter) {
    if (m_meshes.empty() || m_hiddenNow) {
        return;
    }
    // The position-only pipelines' only set (index 0) is the pose layout — the same set object
    // the main pass binds at index 2 (set compatibility is by layout, not index), so a posed
    // figure casts its posed shadow / traces its posed silhouette. The shadow pass runs first in
    // the frame, so it typically performs the frame slot's pose upload.
    bindPose(cmd, layout, 0, frameIndex);
    ShadowPushConstants push{};
    push.viewProj = viewProj;
    push.model = m_armature.transform();
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
    if (filter == MeshFilter::Opaque) {
        for (const Mesh* mesh : m_opaqueMeshes) {
            mesh->recordDepth(cmd);
        }
    } else {
        for (const Mesh& mesh : m_meshes) {
            if (filter == MeshFilter::All || !mesh.hasOpacityMask()) {
                mesh.recordDepth(cmd);
            }
        }
    }
}

void Model::recordOpaque(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex, bool highlight) {
    recordShaded(cmd, layout, frameIndex, MeshDrawKind::Opaque, MeshFilter::Opaque, highlight);
}

std::vector<glm::vec3> Model::opaqueBindTriangles(std::vector<glm::vec3>* outward) const {
    std::size_t corners = 0;
    for (const Mesh& mesh : m_meshes) {
        if (!mesh.isTransparent()) {
            corners += mesh.cpuIndices().size() / 3 * 3;
        }
    }
    std::vector<glm::vec3> out;
    out.reserve(corners);
    if (outward != nullptr) {
        outward->clear();
        outward->reserve(corners / 3);
    }
    for (const Mesh& mesh : m_meshes) {
        if (mesh.isTransparent()) {
            continue;
        }
        const std::vector<Vertex>&   vertices = mesh.cpuVertices();
        const std::vector<uint32_t>& indices = mesh.cpuIndices();
        for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
            if (indices[i] < vertices.size() && indices[i + 1] < vertices.size() && indices[i + 2] < vertices.size()) {
                const Vertex& a = vertices[indices[i]];
                const Vertex& b = vertices[indices[i + 1]];
                const Vertex& c = vertices[indices[i + 2]];
                out.push_back(a.pos);
                out.push_back(b.pos);
                out.push_back(c.pos);
                if (outward != nullptr) {
                    const glm::vec3 n = a.normal + b.normal + c.normal;
                    const float     length = glm::length(n);
                    outward->push_back(length > 1e-6f ? n / length : glm::vec3(0.0f)); // (corners that cancel: no side is out)
                }
            }
        }
    }
    return out;
}

namespace {

/// The share of @p v's skin weight on the bones @p rides marks (refreshAttachmentOcclusion).
float rideShare(const Vertex& v, const std::vector<char>& rides) {
    float share = 0.0f;
    for (int k = 0; k < 4; ++k) {
        const uint32_t joint = v.joints[k];
        if (joint < rides.size() && rides[joint] != 0) {
            share += v.weights[k];
        }
    }
    return std::clamp(share, 0.0f, 1.0f);
}

} // namespace

std::vector<char> Model::bonesRidingHead() {
    const std::size_t count = m_armature.boneCount();
    if (count == 0 || m_attached) {
        return {};
    }
    m_armature.prepareIkRig();
    const IkRig* rig = m_armature.ikRig();
    const int    head = rig != nullptr ? rig->headNode() : -1;
    if (head < 0 || static_cast<std::size_t>(head) >= count) {
        return {};
    }
    std::vector<char> rides(count, 0);
    for (std::size_t b = 0; b < count; ++b) {
        for (int p = static_cast<int>(b); p >= 0; p = m_armature.boneParent(static_cast<std::size_t>(p))) {
            if (p == head) {
                rides[b] = 1;
                break;
            }
        }
    }
    // The neck chain: from the head's parent up to the neck's base, where that base is above it.
    const int neck = rig->neckBase();
    bool      neckAbove = false;
    for (int p = m_armature.boneParent(static_cast<std::size_t>(head)); p >= 0; p = m_armature.boneParent(static_cast<std::size_t>(p))) {
        if (p == neck) {
            neckAbove = true;
            break;
        }
    }
    for (int p = m_armature.boneParent(static_cast<std::size_t>(head)); neckAbove && p >= 0;
         p = m_armature.boneParent(static_cast<std::size_t>(p))) {
        rides[static_cast<std::size_t>(p)] = 1;
        if (p == neck) {
            break;
        }
    }
    return rides;
}

std::uint64_t Model::nextSerial() {
    static std::atomic<std::uint64_t> last{0};
    return ++last;
}

Model::ShadeProbe Model::shadeProbe() {
    ShadeProbe              probe;
    const std::vector<char> rides = bonesRidingHead();
    if (m_attached || rides.empty()) {
        return probe;
    }
    // Her vertices that ride the head at all, every mesh of hers together (one pass across the cores).
    probe.vertexCounts.resize(m_meshes.size());
    probe.revisions.resize(m_meshes.size());
    for (std::size_t m = 0; m < m_meshes.size(); ++m) {
        const std::vector<Vertex>& vertices = m_meshes[m].cpuVertices();
        probe.vertexCounts[m] = vertices.size();
        probe.revisions[m] = m_meshes[m].geometryRevision();
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            if (rideShare(vertices[i], rides) > 0.0f) {
                probe.refs.emplace_back(static_cast<uint32_t>(m), static_cast<uint32_t>(i));
                probe.positions.push_back(vertices[i].pos);
                probe.normals.push_back(vertices[i].normal);
            }
        }
    }
    // Her points WELDED by position — a seam's two vertices, a zone's border with the next, are
    // one point of the skin (shadeOpenness smooths over them).
    const auto keyOf = [](const glm::vec3& p) {
        std::array<uint32_t, 3> key{};
        for (int c = 0; c < 3; ++c) {
            const float value = p[c] == 0.0f ? 0.0f : p[c]; // (-0 is +0: one place)
            std::memcpy(&key[static_cast<std::size_t>(c)], &value, sizeof(float));
        }
        return key;
    };
    struct KeyHash {
        std::size_t operator()(const std::array<uint32_t, 3>& k) const {
            return (static_cast<std::size_t>(k[0]) * 73856093u) ^ (static_cast<std::size_t>(k[1]) * 19349663u) ^
                   (static_cast<std::size_t>(k[2]) * 83492791u);
        }
    };
    const auto& refs = probe.refs;
    std::unordered_map<std::array<uint32_t, 3>, uint32_t, KeyHash> pointOf;
    pointOf.reserve(refs.size());
    probe.point.resize(refs.size());
    for (std::size_t k = 0; k < refs.size(); ++k) {
        probe.point[k] = pointOf.emplace(keyOf(probe.positions[k]), static_cast<uint32_t>(pointOf.size())).first->second;
    }
    probe.points = pointOf.size();
    // The edges between her points, from every mesh's triangles (both ends riding the head).
    std::vector<std::vector<int32_t>> candidateOf(m_meshes.size());
    for (std::size_t k = 0; k < refs.size(); ++k) {
        std::vector<int32_t>& its = candidateOf[refs[k].first];
        if (its.empty()) {
            its.assign(m_meshes[refs[k].first].cpuVertices().size(), -1);
        }
        its[refs[k].second] = static_cast<int32_t>(k);
    }
    std::vector<std::pair<uint32_t, uint32_t>>& edges = probe.edges;
    for (std::size_t m = 0; m < m_meshes.size(); ++m) {
        if (candidateOf[m].empty()) {
            continue;
        }
        const std::vector<uint32_t>& indices = m_meshes[m].cpuIndices();
        for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
            for (int e = 0; e < 3; ++e) {
                const uint32_t a = indices[i + static_cast<std::size_t>(e)];
                const uint32_t b = indices[i + static_cast<std::size_t>((e + 1) % 3)];
                if (a >= candidateOf[m].size() || b >= candidateOf[m].size() || candidateOf[m][a] < 0 || candidateOf[m][b] < 0) {
                    continue;
                }
                const uint32_t pa = probe.point[static_cast<std::size_t>(candidateOf[m][a])];
                const uint32_t pb = probe.point[static_cast<std::size_t>(candidateOf[m][b])];
                if (pa != pb) {
                    edges.emplace_back(std::min(pa, pb), std::max(pa, pb));
                }
            }
        }
    }
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    return probe;
}

std::vector<float> Model::shadeOpenness(const ShadeProbe& probe, const ModelData& wearable, std::size_t mostTriangles) {
    static const bool off = envSet("POSESTUDIO_HAIR_NO_SKIN_SHADE");
    if (off || probe.refs.empty()) {
        return {};
    }
    const std::shared_ptr<const AoCaster> caster = makeAoCaster(wearable, mostTriangles);
    if (caster == nullptr) {
        return {};
    }
    std::vector<float> open = aoOpenness(*caster, probe.positions, probe.normals);

    // SMOOTHED OVER HER SKIN: 32 rays a point through a head of strands and gaps leave each point
    // a few hundredths off (aoOpenness turns every point's rays apart, so the error is each
    // point's own), and a shade under hair is soft. Each welded point takes half of its
    // neighbours' mean, kSmoothPasses times (about a centimetre and a half on a figure's
    // subdivided head).
    constexpr int      kSmoothPasses = 16;
    const std::size_t  points = probe.points;
    std::vector<float> value(points, 0.0f);
    std::vector<float> weight(points, 0.0f);
    for (std::size_t k = 0; k < probe.refs.size(); ++k) {
        value[probe.point[k]] += open[k];
        weight[probe.point[k]] += 1.0f;
    }
    for (std::size_t p = 0; p < points; ++p) {
        value[p] /= std::max(weight[p], 1.0f);
    }
    std::vector<float> next(points);
    std::vector<float> sum(points);
    std::vector<float> count(points);
    for (int pass = 0; pass < kSmoothPasses; ++pass) {
        std::fill(sum.begin(), sum.end(), 0.0f);
        std::fill(count.begin(), count.end(), 0.0f);
        for (const auto& [a, b] : probe.edges) {
            sum[a] += value[b];
            count[a] += 1.0f;
            sum[b] += value[a];
            count[b] += 1.0f;
        }
        for (std::size_t p = 0; p < points; ++p) {
            next[p] = count[p] > 0.0f ? 0.5f * value[p] + 0.5f * sum[p] / count[p] : value[p];
        }
        value.swap(next);
    }
    for (std::size_t k = 0; k < probe.refs.size(); ++k) {
        open[k] = value[probe.point[k]];
    }
    return open;
}

Model::ShadeOnFigure Model::shadeFrom(const ShadeProbe& probe, const std::vector<float>& open) const {
    ShadeOnFigure shade;
    if (open.size() != probe.refs.size() || open.empty() || probe.vertexCounts.size() != m_meshes.size()) {
        return shade;
    }
    shade.open.resize(m_meshes.size());
    shade.revision.resize(m_meshes.size(), 0);
    for (std::size_t k = 0; k < probe.refs.size(); ++k) {
        const std::size_t m = probe.refs[k].first;
        if (m_meshes[m].cpuVertices().size() != probe.vertexCounts[m] || m_meshes[m].geometryRevision() != probe.revisions[m]) {
            continue; // (her mesh's geometry was replaced since the probe was taken: the smoothing)
        }
        std::vector<float>& its = shade.open[m];
        if (its.empty()) {
            its.assign(probe.vertexCounts[m], 1.0f);
            shade.revision[m] = probe.revisions[m];
        }
        its[probe.refs[k].second] = open[k];
    }
    return shade;
}

Model::ShadeOnFigure Model::shadeOf(const ModelData& wearable) {
    static const bool off = envSet("POSESTUDIO_HAIR_NO_SKIN_SHADE");
    if (off || m_attached) {
        return {};
    }
    const auto               started = std::chrono::steady_clock::now();
    const ShadeProbe         probe = shadeProbe();
    const std::vector<float> open = shadeOpenness(probe, wearable, kAoMostTriangles);
    if (open.empty()) {
        return {};
    }
    double sum = 0.0;
    for (const float value : open) {
        sum += value;
    }
    std::fprintf(stderr, "[hair] its shade on her: %zu of her vertices ride the head, mean openness %.2f (%.0f ms)\n", open.size(),
                 sum / static_cast<double>(open.size()),
                 std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
    return shadeFrom(probe, open);
}

std::string Model::occlusionKey() const {
    std::string key;
    for (const Mesh& mesh : m_meshes) {
        const MaterialParams& p = mesh.material();
        const bool            transmits = p.transmissionEnabled && p.transmission > 0.5f;
        if (p.opacity >= 0.999f && !mesh.hasOpacityMask() && !transmits) {
            key += "S;"; // (solid: it blocks light whole)
        } else if (mesh.hasOpacityMask() && !mesh.softMask() && p.opacity >= 0.5f && !transmits) {
            // A card: which mask, and where the zone reads it. The mask by its file where it has
            // one (the same file chosen again is the same mask), else by the image itself.
            std::string mask = mesh.slotPath(MaterialMap::Opacity);
            if (mask.empty()) {
                const auto image = mesh.slotImage(MaterialMap::Opacity);
                mask = "@" + std::to_string(reinterpret_cast<std::uintptr_t>(image ? image.get() : mesh.slotImage(MaterialMap::BaseColor).get()));
            }
            const bool tiled = p.tilingEnabled;
            key += "C" + mask + "|" + std::to_string(tiled ? p.uvTiling.x : 1.0f) + "," + std::to_string(tiled ? p.uvTiling.y : 1.0f) + "," +
                   std::to_string(tiled ? p.uvOffset.x : 0.0f) + "," + std::to_string(tiled ? p.uvOffset.y : 0.0f) + "," +
                   std::to_string(tiled ? p.uvRotation : 0.0f) + ";";
        } else {
            key += "R;"; // (it only receives)
        }
    }
    return key;
}

bool Model::occlusionStale() const {
    static const bool off = envSet("POSESTUDIO_HAIR_NO_REBAKE");
    return m_attached && m_attachedTo != nullptr && !off && occlusionKey() != m_occlusionBakedFor;
}

/// One occlusion bake of an attached model, from the snapshot to the result (Model::beginOcclusionBake).
struct ModelOcclusionBake {
    // WHAT THE RAYS READ (beginOcclusionBake, the GUI thread):
    std::uint64_t                serial = 0;    // the model it was taken of (Model::serial)
    std::string                  key;           // ... and what its meshes blocked light with then
    ModelData                    data;          // its meshes as the bake reads a model (aobaker.h)
    std::vector<DecodedImagePtr> opacityPlain;  // per mesh: a card's Opacity slot image (its red is the mask), or null
    std::vector<glm::vec3>       hers;          // her opaque triangles at bind, and which way each faces out
    std::vector<glm::vec3>       outward;
    Model::ShadeProbe            probe;         // her skin that rides the head
    // WHAT THEY FOUND (runOcclusionBake, any thread): data.meshes[].vertices[].ao, and
    std::vector<float>           open;          // ... each probe's openness under this model
    bool                         cancelled = false;
    double                       milliseconds = 0.0;
};

std::shared_ptr<Model::OcclusionBake> Model::beginOcclusionBake() const {
    if (!m_attached || m_attachedTo == nullptr) {
        return nullptr;
    }
    auto bake = std::make_shared<OcclusionBake>();
    bake->serial = m_serial;
    bake->key = occlusionKey();
    // The meshes as the bake reads a model (aobaker.h): geometry, what each blocks light with,
    // and a card's mask — the Opacity slot's image (handed on as it is: runOcclusionBake writes
    // its red into the alpha the bake reads), or, for a cut-out that came in the base color's
    // own alpha, that image.
    ModelData& data = bake->data;
    data.meshes.resize(m_meshes.size());
    bake->opacityPlain.resize(m_meshes.size());
    for (std::size_t m = 0; m < m_meshes.size(); ++m) {
        const Mesh&           mesh = m_meshes[m];
        const MaterialParams& p = mesh.material();
        MeshData&             out = data.meshes[m];
        out.name = mesh.name();
        out.vertices = mesh.cpuVertices();
        out.indices = mesh.cpuIndices();
        out.opacity = p.opacity;
        out.transmission = p.transmissionEnabled ? p.transmission : 0.0f;
        out.hasOpacityMask = mesh.hasOpacityMask(); // (a gradient's too: it then blocks nothing, having no image below)
        if (p.tilingEnabled) {
            out.uvTiling = p.uvTiling;
            out.uvOffset = p.uvOffset;
            out.uvRotation = glm::radians(p.uvRotation);
        }
        if (!mesh.hasOpacityMask() || mesh.softMask()) {
            continue;
        }
        bake->opacityPlain[m] = mesh.slotImage(MaterialMap::Opacity);
        if (!bake->opacityPlain[m]) {
            out.diffuseImage = mesh.slotImage(MaterialMap::BaseColor);
        }
    }
    bake->hers = m_attachedTo->opaqueBindTriangles(&bake->outward);
    bake->probe = m_attachedTo->shadeProbe();
    return bake;
}

void Model::runOcclusionBake(OcclusionBake& bake, const std::atomic<bool>* cancel) {
    const auto started = std::chrono::steady_clock::now();
    // Each card's mask in the ALPHA of its `diffuseImage`, once per image.
    std::unordered_map<const DecodedImage*, DecodedImagePtr> masks;
    for (std::size_t m = 0; m < bake.data.meshes.size(); ++m) {
        const DecodedImagePtr& plain = bake.opacityPlain[m];
        if (!plain) {
            continue;
        }
        DecodedImagePtr& mask = masks[plain.get()];
        if (!mask && plain->width > 0 && plain->height > 0 &&
            plain->pixels.size() >= static_cast<std::size_t>(plain->width) * plain->height * 4u) {
            auto image = std::make_shared<DecodedImage>();
            image->width = plain->width;
            image->height = plain->height;
            image->pixels.assign(static_cast<std::size_t>(plain->width) * plain->height * 4u, 255);
            for (std::size_t i = 0, n = static_cast<std::size_t>(plain->width) * plain->height; i < n; ++i) {
                image->pixels[i * 4 + 3] = plain->pixels[i * 4];
            }
            mask = std::move(image);
        }
        bake.data.meshes[m].diffuseImage = mask;
    }
    const auto stopped = [cancel] { return cancel != nullptr && cancel->load(std::memory_order_relaxed); };
    bakeVertexAO(bake.data, bake.hers, bake.outward, kAoMostWearableTriangles, cancel);
    if (!stopped()) {
        bake.open = shadeOpenness(bake.probe, bake.data, kAoMostWearableTriangles);
    }
    bake.cancelled = stopped();
    bake.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
}

bool Model::occlusionBakeCurrent(const OcclusionBake& bake) const {
    return m_attached && m_attachedTo != nullptr && bake.serial == m_serial && bake.key == occlusionKey();
}

bool Model::applyOcclusionBake(const OcclusionBake& bake) {
    if (bake.cancelled || !occlusionBakeCurrent(bake) || bake.data.meshes.size() != m_meshes.size()) {
        return false;
    }
    for (std::size_t m = 0; m < m_meshes.size(); ++m) {
        if (bake.data.meshes[m].vertices.size() != m_meshes[m].cpuVertices().size()) {
            return false; // (its geometry was replaced since: the smoothing — the key will ask again)
        }
    }
    // (Baked or not — a model the bake passes over even at the wearable's limit — this is what
    // there is for these cut-outs: it is not asked for again until they change.)
    m_occlusionBakedFor = bake.key;
    if (!bake.data.occlusionBaked) {
        return false;
    }
    for (std::size_t m = 0; m < m_meshes.size(); ++m) {
        std::vector<float> occlusion(bake.data.meshes[m].vertices.size());
        for (std::size_t i = 0; i < occlusion.size(); ++i) {
            occlusion[i] = bake.data.meshes[m].vertices[i].ao;
        }
        m_meshes[m].setBakedOcclusion(occlusion);
    }
    m_shadeOnFigure = m_attachedTo->shadeFrom(bake.probe, bake.open);
    m_attachedTo->refreshAttachmentOcclusion();
    std::fprintf(stderr, "[hair] its occlusion made for its cut-outs as they stand (%.0f ms)\n", bake.milliseconds);
    return true;
}

bool Model::rebakeOcclusion() {
    const std::shared_ptr<OcclusionBake> bake = beginOcclusionBake();
    if (!bake) {
        return false;
    }
    runOcclusionBake(*bake);
    return applyOcclusionBake(*bake);
}

void Model::refreshAttachmentOcclusion() {
    const std::vector<char> rides = bonesRidingHead();
    for (std::size_t m = 0; m < m_meshes.size(); ++m) {
        Mesh&                      mesh = m_meshes[m];
        const std::vector<Vertex>& vertices = mesh.cpuVertices();
        std::vector<float>         open;
        for (const Model* attached : m_attachments) {
            const ShadeOnFigure& its = attached->m_shadeOnFigure;
            if (m >= its.open.size() || its.open[m].size() != vertices.size() || its.revision[m] != mesh.geometryRevision()) {
                continue; // (it does not reach this mesh — or was made for a geometry of it since replaced)
            }
            if (open.empty()) {
                open = its.open[m];
            } else {
                for (std::size_t i = 0; i < open.size(); ++i) {
                    open[i] *= its.open[m][i];
                }
            }
        }
        std::vector<float> factor;
        if (!open.empty() && !rides.empty()) {
            factor.resize(vertices.size());
            bool any = false;
            for (std::size_t i = 0; i < vertices.size(); ++i) {
                factor[i] = 1.0f - rideShare(vertices[i], rides) * (1.0f - open[i]);
                any = any || factor[i] < 0.9995f;
            }
            if (!any) {
                factor.clear();
            }
        }
        mesh.setOcclusionFactor(std::move(factor));
    }
}

void Model::recordCutoutCards(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex, CardCut rule,
                              bool highlight, bool skipEyeDressing) {
    if (m_hiddenNow) {
        return;
    }
    bool bound = false;
    const int selected = highlight ? m_armature.highlightBone() : -1;
    const int twin = highlight ? m_armature.selectedHighlightTwin() : -1;
    for (const Mesh* mesh : m_transparentMeshes) {
        if (!mesh->isCutCard(rule) || (skipEyeDressing && mesh->isEyeDressing())) {
            continue;
        }
        if (!bound) {
            bindPose(cmd, layout, 2, frameIndex);
            bound = true;
        }
        // (An OPAQUE draw to the shader: the cut is the cutout variant's own.)
        mesh->record(cmd, layout, m_armature.transform(), MeshDrawKind::Opaque, selected, twin);
    }
}

void Model::recordWire(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex) {
    recordShaded(cmd, layout, frameIndex, MeshDrawKind::Wire, MeshFilter::All);
}

void Model::recordDepthFill(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex) {
    recordShaded(cmd, layout, frameIndex, MeshDrawKind::DepthOnly, MeshFilter::Opaque);
}

void Model::recordDepthCutout(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex, bool fine) {
    if (m_transparentMeshes.empty() || m_hiddenNow) {
        return;
    }
    bindPose(cmd, layout, 2, frameIndex);
    const glm::mat4& transform = m_armature.transform();
    const MeshDrawKind kind = fine ? MeshDrawKind::DepthCutoutFine : MeshDrawKind::DepthCutout;
    for (const Mesh* mesh : m_transparentMeshes) {
        mesh->record(cmd, layout, transform, kind, -1, -1); // (no joint highlight in a depth draw)
    }
}

void Model::recordShadow(VkCommandBuffer cmd, VkPipelineLayout layout,
                         const glm::mat4& lightViewProj, uint32_t frameIndex) {
    // No alpha in this pipeline — cards/shells would cast solid shadows, so only the opaque
    // meshes (the cut cards cast through recordShadowCards).
    recordPositionOnly(cmd, layout, lightViewProj, frameIndex, MeshFilter::Opaque);
}

void Model::recordShadowCards(VkCommandBuffer cmd, VkPipelineLayout layout,
                              const glm::mat4& lightViewProj, uint32_t frameIndex) {
    if (m_hiddenNow) {
        return;
    }
    bool      bound = false;
    glm::mat4 toLight(1.0f);
    for (const Mesh* mesh : m_transparentMeshes) {
        if (!mesh->isCutCard(CardCut::Photoreal)) {
            continue;
        }
        if (!bound) {
            bindPose(cmd, layout, 2, frameIndex);
            toLight = lightViewProj * m_armature.transform();
            bound = true;
        }
        mesh->record(cmd, layout, toLight, MeshDrawKind::Opaque, -1, -1); // (no joint highlight in a depth draw)
    }
}

void Model::recordSilhouette(VkCommandBuffer cmd, VkPipelineLayout layout,
                             const glm::mat4& viewProj, uint32_t frameIndex) {
    // A cutout card's real shape lives in a map this pass can't read, so those are left out;
    // translucent shells keep their silhouette.
    recordPositionOnly(cmd, layout, viewProj, frameIndex, MeshFilter::NotMasked);
}

void Model::recordMaskedSilhouette(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex) {
    if (m_hiddenNow) {
        return;
    }
    bool              bound = false;
    const glm::mat4& transform = m_armature.transform();
    for (const Mesh& mesh : m_meshes) {
        if (!mesh.hasOpacityMask()) {
            continue;
        }
        if (!bound) {
            bindPose(cmd, layout, 2, frameIndex);
            bound = true;
        }
        mesh.record(cmd, layout, transform, MeshDrawKind::DepthCutout, -1, -1); // (no joint highlight in the mask)
    }
}

glm::vec3 Model::posedCentroid(const Mesh& mesh) const {
    glm::vec3 local = mesh.centroid();
    if (m_armature.hasSkeleton()) {
        const std::size_t joint = mesh.dominantJoint();
        if (joint < m_armature.jointCount()) {
            local = glm::vec3(m_armature.jointSkinTransform(joint) * glm::vec4(local, 1.0f)); // (a bone's, or THE HAIR's)
        }
    }
    return glm::vec3(m_armature.transform() * glm::vec4(local, 1.0f));
}

bool Model::worldBounds(glm::vec3& outMin, glm::vec3& outMax) const {
    if (m_attached) {
        glm::mat4 boxToWorld = m_armature.transform();
        const int root = m_armature.figureRoot(); // (hers)
        if (root >= 0 && static_cast<std::size_t>(root) < m_armature.boneCount()) {
            const auto r = static_cast<std::size_t>(root);
            boxToWorld = boxToWorld * (m_armature.poseGlobal(r) * m_armature.inverseBind(r));
        }
        return boxThrough(boxToWorld, outMin, outMax);
    }
    return boundsThrough(m_armature.transform(), outMin, outMax);
}

bool Model::boxThrough(const glm::mat4& boxToWorld, glm::vec3& outMin, glm::vec3& outMax) const {
    if (!m_hasBounds) {
        return false;
    }
    // (Its joints are hers, and its box goes where she goes; what hangs from the head swings out of
    // it by a little, so a margin.)
    constexpr float kHairReach = 0.10f;
    outMin = glm::vec3(std::numeric_limits<float>::max());
    outMax = glm::vec3(std::numeric_limits<float>::lowest());
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 corner((i & 1) ? m_boundsMax.x : m_boundsMin.x, (i & 2) ? m_boundsMax.y : m_boundsMin.y,
                               (i & 4) ? m_boundsMax.z : m_boundsMin.z);
        const glm::vec3 world = glm::vec3(boxToWorld * glm::vec4(corner, 1.0f));
        outMin = glm::min(outMin, world);
        outMax = glm::max(outMax, world);
    }
    outMin -= glm::vec3(kHairReach);
    outMax += glm::vec3(kHairReach);
    return true;
}

bool Model::posedBounds(glm::vec3& outMin, glm::vec3& outMax) const {
    // WHERE THE FIGURE IS: her bind box goes with her HIPS. A figure's place is her root's pose
    // translation (the Ctrl figure move, the Ground button, a hip walk, the Properties tab's
    // Figure group) and her heading its rotation — the model transform of a figure stays the
    // identity — so a bind box taken through the model transform alone stays where she was
    // IMPORTED: moved three metres, her "bounds" spanned both places, and a light added or
    // aimed at her pointed between them, Frame Selected framed the gap. The root's skin
    // transform (poseGlobal · inverseBind) is exactly the identity while the root is at bind,
    // so an unmoved figure's box is worldBounds' to the bit.
    glm::mat4 boxToWorld = m_armature.transform();
    if (m_armature.hasSkeleton()) {
        const int root = m_armature.figureRoot();
        if (root >= 0 && static_cast<std::size_t>(root) < m_armature.boneCount()) {
            const auto r = static_cast<std::size_t>(root);
            boxToWorld = boxToWorld * (m_armature.poseGlobal(r) * m_armature.inverseBind(r));
        }
    }
    if (m_attached) {
        return boxThrough(boxToWorld, outMin, outMax); // (an attached model's joints are hers: its own box alone)
    }
    return boundsThrough(boxToWorld, outMin, outMax);
}

bool Model::boundsThrough(const glm::mat4& boxToWorld, glm::vec3& outMin, glm::vec3& outMax) const {
    if (!m_hasBounds) {
        return false;
    }
    // Transform all 8 local AABB corners (the transform may rotate; min/max of the corners is the
    // tight world AABB of the local box).
    outMin = glm::vec3(std::numeric_limits<float>::max());
    outMax = glm::vec3(std::numeric_limits<float>::lowest());
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 corner((i & 1) ? m_boundsMax.x : m_boundsMin.x,
                               (i & 2) ? m_boundsMax.y : m_boundsMin.y,
                               (i & 4) ? m_boundsMax.z : m_boundsMin.z);
        const glm::vec3 world = glm::vec3(boxToWorld * glm::vec4(corner, 1.0f));
        outMin = glm::min(outMin, world);
        outMax = glm::max(outMax, world);
    }
    // A POSED figure can leave its bind-pose box (a forward lean carries the head well outside
    // it), and the shadow frustum is fitted from these bounds — geometry crossing the fitted
    // map's edge showed as transient dark bands/streaks while posing. Union in the posed bone
    // positions, padded by a flesh margin (the skin extends past the joints — the skull above
    // the head joint, toes past the toe joints). Static models are exact via the box alone.
    if (m_armature.hasSkeleton()) {
        constexpr float kFleshMargin = 0.25f;
        glm::vec3 boneMin;
        glm::vec3 boneMax;
        jointWorldBox(boneMin, boneMax);
        outMin = glm::min(outMin, boneMin - glm::vec3(kFleshMargin));
        outMax = glm::max(outMax, boneMax + glm::vec3(kFleshMargin));
    }
    return true;
}

void Model::jointWorldBox(glm::vec3& lo, glm::vec3& hi) const {
    lo = glm::vec3(std::numeric_limits<float>::max());
    hi = glm::vec3(std::numeric_limits<float>::lowest());

    // THE BONES THAT DO NOT HANG FROM THE FIGURE'S ROOT GO WITH IT. A figure's place is her
    // root's pose translation (posedBounds), and a real skeleton has bones the root does not
    // carry: the figure node above the hips, standing at the origin, and a merged follower's
    // scene node beside them. They stay where she was IMPORTED when she is moved in her pose,
    // and counted as they stand they kept every box built from the joints spanning both places
    // — a light added after a three-metre move was still aimed half way between the two, and
    // the box a click is tested against still covered the empty spot. They are taken through
    // the root's own motion (its skin transform), as the bind box is. While the root is at its
    // bind place that motion is exactly the identity and every bone is read as it stands.
    const int       root = m_armature.figureRoot();
    const bool      haveRoot = root >= 0 && static_cast<std::size_t>(root) < m_armature.boneCount();
    const glm::mat4 rootMotion = haveRoot ? m_armature.poseGlobal(static_cast<std::size_t>(root)) *
                                                m_armature.inverseBind(static_cast<std::size_t>(root))
                                          : glm::mat4(1.0f);
    const bool      rootMoved = haveRoot && rootMotion != glm::mat4(1.0f);
    const glm::mat4 carried = rootMoved ? m_armature.transform() * rootMotion : glm::mat4(1.0f);
    const auto      hangsFromRoot = [&](std::size_t bone) {
        int node = static_cast<int>(bone);
        for (std::size_t guard = 0; node >= 0 && guard <= m_armature.boneCount(); ++guard) {
            if (node == root) {
                return true;
            }
            node = m_armature.boneParent(static_cast<std::size_t>(node));
        }
        return false;
    };

    for (std::size_t i = 0; i < m_armature.boneCount(); ++i) {
        glm::vec3 p = m_armature.boneWorldPosition(i);
        if (rootMoved && !hangsFromRoot(i)) {
            // (Its place in the model's own space — the pose matrix's translation — carried.)
            p = glm::vec3(carried * glm::vec4(glm::vec3(m_armature.poseGlobal(i)[3]), 1.0f));
        }
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
}

bool Model::eyeInsideSplatBox(const Ray& ray) const {
    glm::vec3 lo, hi;
    return m_splats && worldBounds(lo, hi) && glm::all(glm::greaterThanEqual(ray.origin, lo)) &&
           glm::all(glm::lessThanEqual(ray.origin, hi));
}

bool Model::intersectRay(const Ray& ray, float& tOut) const {
    if (!m_hasBounds || m_hiddenViewport) { // (hidden in the Scene panel: no click finds it)
        return false;
    }
    if (m_attached) {
        // An ATTACHED model's box is its own, where she has carried it (worldBounds) — her joints'
        // box would be hers, and a click beside her would find her hair as readily as her.
        glm::vec3 lo;
        glm::vec3 hi;
        return worldBounds(lo, hi) && rayHitsBox(ray.origin, ray.direction, lo, hi, tOut);
    }
    if (m_armature.hasSkeleton()) {
        // A POSED figure is picked against the world-space box of its live joints plus a flesh
        // margin, not its bind box: full-body IK walks and crouches move the whole figure
        // through the hip's pose translation, so after a walk the mesh sat far outside the
        // bind bounds — a right-click on the character found its joints (those are picked by
        // live position) but not the model, and the context menu lost its Delete entry.
        constexpr float kFleshMargin = 0.16f; // metres: the torso's depth around the spine
        glm::vec3 lo;
        glm::vec3 hi;
        jointWorldBox(lo, hi);
        lo -= glm::vec3(kFleshMargin);
        hi += glm::vec3(kFleshMargin);
        return rayHitsBox(ray.origin, ray.direction, lo, hi, tOut);
    }
    // A splat scene is an environment the camera usually stands INSIDE: from within its box
    // no click is on it (what the user means is the figure in it), so it neither steals the
    // selection nor the context menu.
    if (eyeInsideSplatBox(ray)) {
        return false;
    }
    // Transform the ray into local space so we can slab-test the AABB directly (equivalent to an
    // oriented-box test in world space, but cheaper). The transform is affine, so the ray
    // parameter t is preserved — the t we find is the same world-space distance for every model.
    const glm::mat4 inv = glm::inverse(m_armature.transform());
    const glm::vec3 o = glm::vec3(inv * glm::vec4(ray.origin, 1.0f));
    const glm::vec3 d = glm::vec3(inv * glm::vec4(ray.direction, 0.0f));
    return rayHitsBox(o, d, m_boundsMin, m_boundsMax, tOut);
}

std::size_t Model::approximateGpuBytes() const {
    // Each DISTINCT image the zones hold (the zones of one map share it) with its mip chain, and
    // every zone's vertices and indices; a splat scene by its splats (their covariances, their
    // harmonics, an order a frame in flight).
    std::size_t                              bytes = 0;
    std::unordered_map<const DecodedImage*, bool> seen;
    for (const Mesh& mesh : m_meshes) {
        bytes += mesh.cpuVertices().size() * sizeof(Vertex) + mesh.cpuIndices().size() * sizeof(uint32_t);
        for (int map = 0; map < kMaterialMapCount; ++map) {
            const std::shared_ptr<const DecodedImage> image = mesh.slotImage(static_cast<MaterialMap>(map));
            if (image && seen.emplace(image.get(), true).second) {
                bytes += image->pixels.size() + image->pixels.size() / 3;
            }
        }
    }
    if (m_splats) {
        bytes += m_splats->count() * 160;
    }
    return bytes;
}

bool Model::posedDimensions(const glm::vec3 axes[3], float out[3]) const {
    DimensionsCache& cache = m_dimensionsCache;
    const bool same = cache.filled && cache.skinVersion == m_armature.skinVersion() && cache.transform == transform() &&
                      cache.axes[0] == axes[0] && cache.axes[1] == axes[1] && cache.axes[2] == axes[2];
    if (!same) {
        std::vector<char> skip(m_meshes.size(), 0);
        for (std::size_t i = 0; i < m_meshes.size(); ++i) {
            skip[i] = m_meshes[i].isHair() ? 1 : 0;
        }
        cache.ok = m_ground.posedExtents(m_armature, axes, skip, cache.size);
        cache.filled = true;
        cache.skinVersion = m_armature.skinVersion();
        cache.transform = transform();
        for (int a = 0; a < 3; ++a) {
            cache.axes[a] = axes[a];
        }
    }
    for (int a = 0; a < 3; ++a) {
        out[a] = cache.size[a];
    }
    return cache.ok;
}

float Model::standingHeight() const {
    if (m_standingHeight >= 0.0f) {
        return m_standingHeight * m_armature.modelScale();
    }
    // The bind pose's mesh, the hair left out: a figure is imported standing, soles on the floor
    // (FIGURES STAND ON THE FLOOR), so this is her height as a tape measure reads it.
    float lo = std::numeric_limits<float>::max();
    float hi = std::numeric_limits<float>::lowest();
    for (const auto& mesh : m_meshes) {
        if (mesh.isHair()) {
            continue;
        }
        for (const Vertex& v : mesh.cpuVertices()) {
            lo = std::min(lo, v.pos.y);
            hi = std::max(hi, v.pos.y);
        }
    }
    // (Kept unscaled, and read at the figure's Scale as it stands now: a Scale changes it.)
    m_standingHeight = hi >= lo ? (hi - lo) : 0.0f;
    return m_standingHeight * m_armature.modelScale();
}

bool Model::setFigureScale(float scale) {
    const int root = m_armature.figureRoot();
    if (root < 0) {
        return false;
    }
    // The pivot: across the floor, where she has been moved to (between her soles as imported,
    // carried by her pose translation: scaled about it, her place rows do not change — about her
    // hips' place they moved by the hips' own offset from that point); in height her lowest
    // point (GroundSampler): her soles stay where they stand — on the floor, or on a box.
    glm::vec3 pivot = m_armature.figurePlaceWorld();
    float     lowest = 0.0f;
    if (m_ground.lowestY(m_armature, m_boundsMin, m_boundsMax, m_hasBounds, lowest)) {
        pivot.y = lowest;
    }
    if (!m_armature.setFigureScale(scale, pivot)) {
        return false;
    }
    // What moves in model space (the soft body's springs, the hair) is the unscaled figure's; a
    // Scale that also shifted her in model space (she stood off the origin) is a pose that ARRIVED.
    m_armature.settleSoftBody();
    m_armature.reposeHair();
    return true;
}

bool Model::groundGap(float& lowestY) const {
    if (m_null) {
        // A null stands on the floor with its ORIGIN on it, not its click box's underside.
        lowestY = m_armature.transform()[3].y;
        return true;
    }
    if (!m_ground.lowestY(m_armature, m_boundsMin, m_boundsMax, m_hasBounds, lowestY)) {
        return false;
    }
    lowestY -= m_floorLift; // (a made floor lies a hair over the grid, and is grounded there)
    return true;
}

bool Model::hairLowestY(float& lowestY) const {
    return m_ground.hairLowestY(m_armature, lowestY);
}

bool Model::pickSurface(const Ray& ray, float& tOut, glm::vec3& hitWorld, int& bone, int* mesh) const {
    return !m_hiddenViewport && m_ground.pickSurface(m_armature, ray, tOut, hitWorld, bone, mesh);
}

bool Model::pickSurfaceSpan(const Ray& ray, float& tIn, float& tOut, int& bone, int* exitBone) const {
    return !m_hiddenViewport && m_ground.pickSurfaceSpan(m_armature, ray, tIn, tOut, bone, exitBone);
}

bool Model::pickExact(const Ray& ray, ModelHit& hit) const {
    hit = ModelHit{};
    const float length = glm::length(ray.direction);
    if (length < 1.0e-9f || m_hiddenViewport) {
        return false;
    }
    if (m_null) {
        // A null has no surface: the cursor is on it where it is on the box about its origin.
        // It hides nothing behind it (tSolid stays at "nothing does"), so a joint behind its
        // marker is still a joint's click.
        float t = 0.0f;
        if (!intersectRay(ray, t)) {
            return false;
        }
        hit.t = t * length; // (intersectRay's parameter is along the ray as given; t here is along its unit direction)
        return true;
    }
    if (m_splats) {
        // (From inside its box a splat scene is the place the user stands in: see intersectRay.)
        if (eyeInsideSplatBox(ray)) {
            return false;
        }
        // The ray in the cloud's own frame; the unit world direction is taken through the inverse
        // transform as it is, so the parameter stays the world's distance.
        const glm::mat4 inverse = glm::inverse(m_armature.transform());
        const glm::vec3 origin = glm::vec3(inverse * glm::vec4(ray.origin, 1.0f));
        const glm::vec3 direction = glm::vec3(inverse * glm::vec4(ray.direction / length, 0.0f));
        float           opacity = 0.0f;
        if (!m_splats->pick(origin, direction, hit.t, opacity)) {
            return false;
        }
        hit.faint = opacity < 0.5f;
        if (!hit.faint) {
            hit.tSolid = hit.t; // (where the opacity reaches a half: the capture is what is seen from there on)
        }
        return true;
    }
    // Which meshes are see-through as their materials stand NOW (a zone made translucent on the
    // Materials tab hides nothing behind it, whatever it was at import).
    std::vector<char> seeThrough(m_meshes.size(), 0);
    for (std::size_t i = 0; i < m_meshes.size(); ++i) {
        seeThrough[i] = m_meshes[i].isTransparent() ? 1 : 0;
    }
    return m_ground.pickAnySurface(m_armature, ray, seeThrough, hit.t, hit.tSolid, &hit.mesh);
}

} // namespace pose
