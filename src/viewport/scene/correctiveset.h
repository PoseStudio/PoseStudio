// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file correctiveset.h
 * @brief A model's pose correctives (joint-driven corrective morphs) as the GPU blends
 *        them: the resolved driver formulas, the static per-vertex delta table, and the per-frame
 *        weight buffers.
 *
 * Correctives fix the mesh crumpling ("candy-wrapper") at deep elbow/knee/shoulder/hip bends.
 * Each one is a sparse displacement field over the base cage plus a driver formula in joint-angle
 * terms. They are blended ON THE GPU, live: at construction every corrective's base-vertex deltas
 * are mapped through each mesh's baseVertex array onto the render vertices (a seam vertex feeds
 * several) into ONE static device-local delta table per model (set 2 binding 2), and each touched
 * vertex carries its packed run (Vertex::correctiveRange, stamped into the upload copy). The
 * per-frame WEIGHTS ride a host-mapped storage buffer PER FRAME IN FLIGHT (set 2 binding 1, the
 * joint-buffer scheme) — re-evaluated at record time whenever the pose moved (Armature::skinVersion)
 * and copied into the current frame slot when it is behind the weight version. A weight change
 * costs a few hundred bytes per frame, never a geometry re-upload, so the correctives track a drag
 * continuously. (This replaced a CPU re-morph that could only afford to run once a drag ENDED —
 * the figure visibly deformed uncorrected through every drag and snapped right at mouse-up.)
 * A model without correctives keeps 16-byte zero placeholders bound so its set 2 stays complete.
 * Qt-free (Vulkan + std + GLM).
 */

#ifndef CORRECTIVESET_H
#define CORRECTIVESET_H

#include "modeldata.h"    // CorrectiveFormula (the driver-formula IR the importer produced)
#include "softbodyfields.h" // SoftBodyField: a soft-body delta field, blended as a corrective is
#include "vulkanbuffer.h"
#include "vulkancommon.h" // kMaxFramesInFlight

#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pose {

class Armature;
class ImmediateBatch;
class VulkanContext;

/// One (corrective, delta) entry of the GPU delta buffer — the vertex shaders'
/// CorrectiveDelta (std430: uint + 3 floats, 16 bytes). Entries are grouped per render
/// vertex; Vertex::correctiveRange addresses a vertex's run.
///
/// WHAT THE DELTA IS rides the top two bits of `corrective` (CorrectiveKind; correctives.glsl
/// reads the same): a displacement of the bind POSITION — every pose corrective's, and every
/// soft-body field's own — or, for a field that also says how its moved skin is to be LIT (a
/// fold's contact: foldcontact.h), a delta of the bind NORMAL, or an OCCLUSION in `delta.x`. The
/// low bits are the index either way: the three kinds of one field share its weight.
struct CorrectiveEntry {
    uint32_t  corrective; ///< Index into the set's correctives / the weights buffer, under the kind (correctiveIndex, correctiveKind).
    glm::vec3 delta;      ///< At weight 1: a bind-space displacement (model units), a bind-space normal delta, or (x) an occlusion 0..1.
};
static_assert(sizeof(CorrectiveEntry) == 16, "must match the shaders' CorrectiveDelta");

/// What a delta entry changes (the top two bits of CorrectiveEntry::corrective). A DENT entry
/// (2026-12-05: a limb pressing a breast, breastdent.h) is no delta of its own: its index is a
/// SLOT of the model's dent buffer (set 2 binding 4: two vec4 a slot, a bind-space displacement
/// and a bind-space normal delta, rewritten whenever the pose moves), and it has no weight.
enum class CorrectiveKind : uint32_t { Position = 0, Normal = 1, Occlusion = 2, Dent = 3 };
constexpr uint32_t kCorrectiveKindShift = 30;
constexpr uint32_t kCorrectiveIndexMask = (uint32_t{1} << kCorrectiveKindShift) - 1;
inline uint32_t       correctiveIndex(uint32_t packed) { return packed & kCorrectiveIndexMask; }
inline CorrectiveKind correctiveKind(uint32_t packed) { return static_cast<CorrectiveKind>(packed >> kCorrectiveKindShift); }

/// applyCorrectives (shaders/include/correctives.glsl) FOR ONE VERTEX, ON THE CPU: the bind
/// position @p bindPos plus the weighted POSITION deltas of the vertex's packed run @p range
/// (Vertex::correctiveRange: first entry << 8 | count) into the delta table @p entries, each at
/// its corrective's weight in @p weights — summed in the table's order, as the vertex stage sums
/// them. With @p normalDelta the run's NORMAL deltas are summed into it likewise (the caller
/// normalizes bind normal + delta where it is not zero, as mesh.vert does); without it they are
/// passed over. The occlusion entries are the viewport's alone. An entry or a weight past its
/// table is passed over. A DENT entry reads its slot of @p dent (two vec4 a slot: the position's
/// delta, then the normal's) where one is given, and is passed over where none is — the dent is
/// computed from the skin WITHOUT it (breastdent.cpp). Used by Model::bakePosedMesh (a render's
/// geometry), the dent's own reading of the drawn skin and the fold contact's bake
/// (foldcontactfields.cpp): change it with the shader.
inline glm::vec3 correctedBind(const glm::vec3& bindPos, uint32_t range, const std::vector<CorrectiveEntry>& entries,
                               const std::vector<float>& weights, glm::vec3* normalDelta = nullptr,
                               const std::vector<glm::vec4>* dent = nullptr) {
    glm::vec3      bind = bindPos;
    const uint32_t count = range & 0xFFu;
    const uint32_t first = range >> 8;
    for (uint32_t k = 0; k < count; ++k) {
        const std::size_t e = static_cast<std::size_t>(first) + k;
        if (e >= entries.size()) {
            break;
        }
        const uint32_t index = correctiveIndex(entries[e].corrective);
        if (correctiveKind(entries[e].corrective) == CorrectiveKind::Dent) {
            const std::size_t slot = std::size_t{2} * index;
            if (dent != nullptr && slot + 1 < dent->size()) {
                bind += glm::vec3((*dent)[slot]);
                if (normalDelta != nullptr) {
                    *normalDelta += glm::vec3((*dent)[slot + 1]);
                }
            }
            continue;
        }
        if (index >= weights.size()) {
            continue;
        }
        switch (correctiveKind(entries[e].corrective)) {
            case CorrectiveKind::Dent:
                break;
            case CorrectiveKind::Position:
                bind += weights[index] * entries[e].delta;
                break;
            case CorrectiveKind::Normal:
                if (normalDelta != nullptr) {
                    *normalDelta += weights[index] * entries[e].delta;
                }
                break;
            case CorrectiveKind::Occlusion:
                break;
        }
    }
    return bind;
}

class CorrectiveSet {
public:
    /// Resolves the model's correctives for the GPU: keeps each one's driver formulas (bone
    /// names pre-resolved to indices) and maps every base-vertex delta through each mesh's
    /// baseVertex array onto the render vertices (a seam vertex feeds several), producing the
    /// flat, per-vertex-grouped @p entries and, per non-empty mesh, the packed range each of its
    /// vertices carries (@p perMeshRanges — parallel to the meshes the Model builds next; an
    /// untouched mesh's vector stays empty). Runs once at construction, BEFORE the meshes
    /// upload, because the ranges ride in the vertex data.
    /// @p dentSlots (optional, per non-empty mesh): the render vertices a DENT may move, each with
    /// its slot of the dent buffer (breastdent.h) — one entry of kind Dent each, after the fields'.
    void build(const ModelData& data, std::vector<std::vector<uint32_t>>& perMeshRanges,
               std::vector<CorrectiveEntry>& entries, const std::vector<SoftBodyField>& softFields = {},
               const std::vector<std::vector<std::pair<uint32_t, uint32_t>>>* dentSlots = nullptr);

    /// Creates the GPU side: the static delta table from @p entries (device-local, riding
    /// @p batch — or a 16-byte zero placeholder when empty) and the per-frame-slot weight
    /// buffers (one float per corrective, 16-byte minimum, zero-filled — a fresh model renders
    /// uncorrected until its first evaluation at record time). Always call it, correctives or
    /// not: the placeholders keep the model's set 2 complete. The table is TAKEN (move it in):
    /// the set keeps it as the CPU copy entries() hands a render engine's bake.
    /// @p dentSlots: how many slots the DENT buffers hold (breastdent.h; 0 = a 32-byte zero
    /// placeholder per frame slot, so set 2 binding 4 is always bound).
    void createBuffers(VulkanContext& context, std::vector<CorrectiveEntry> entries, ImmediateBatch& batch, uint32_t dentSlots = 0);

    /// THE DENT (breastdent.h): two vec4 a slot — a bind-space displacement, a bind-space normal
    /// delta — as last computed. The writer calls dentChanged() after writing them; the frame
    /// slots that have not seen the new values are written at their next record (uploadIfDirty).
    std::vector<glm::vec4>&       dentValues() { return m_dent; }
    const std::vector<glm::vec4>& dentValues() const { return m_dent; }
    void                          dentChanged() { ++m_dentVersion; }
    /// How many Dent entries build() wrote: none when the table was given up (kMaxEntries) — the
    /// dent is then drawn nowhere and the Model drops it.
    std::size_t                   dentEntriesWritten() const { return m_dentEntriesWritten; }
    /// Frame slot @p frameIndex's dent buffer (set 2 binding 4).
    VkBuffer dentBuffer(uint32_t frameIndex) const { return m_dentBuffers[frameIndex].handle(); }

    /// THE BLEND ON THE CPU (Model::bakePosedMesh — a render engine's geometry): the delta table
    /// as the vertex stage reads it (Vertex::correctiveRange addresses a vertex's run) and the
    /// weights as last evaluated (evaluateIfMoved() first for the pose as it stands).
    const std::vector<CorrectiveEntry>& entries() const { return m_entries; }
    const std::vector<float>&           weights() const { return m_weight; }
    /// Re-evaluates the weights if @p armature's pose moved since they were last evaluated
    /// (Armature::skinVersion is the pose's change counter) — the test every recorded frame
    /// makes (uploadIfDirty), for a reader of weights() that records none: a capture bakes its
    /// meshes one by one, the first call evaluates and the rest find the weights current.
    void evaluateIfMoved(const Armature& armature);
    /// The delta table (set 2 binding 2) and frame slot @p frameIndex's weight buffer (binding 1).
    VkBuffer deltaBuffer() const { return m_deltaBuffer.handle(); }
    VkBuffer weightBuffer(uint32_t frameIndex) const { return m_weightBuffers[frameIndex].handle(); }

    /// Writes the current weights into frame slot @p frameIndex's buffer if that slot hasn't
    /// seen the current weight version — re-evaluating them first when @p armature's pose moved
    /// since the last evaluation (Armature::skinVersion is the pose's change counter). No-op
    /// without correctives.
    void uploadIfDirty(uint32_t frameIndex, const Armature& armature);

    /// Re-evaluates the weights against @p armature's current pose now (the GPU blend picks
    /// them up at the next recorded frame) and, with POSESTUDIO_DUMP_CORRECTIVES set, prints the
    /// active ones. No-op without correctives. The correctives no longer NEED this to show:
    /// every recorded frame re-evaluates them from the live pose (uploadIfDirty), so they track
    /// a drag continuously — this is the explicit "pose settled" hook (Scene::finalizePose,
    /// Model::applyPose): cheap, and where the dump lives.
    void refresh(const Armature& armature);

private:
    // One pose corrective resolved for this model: its driver formulas in joint-angle terms (the
    // deltas themselves live in the GPU delta buffer). opBone[f][k] is the pre-resolved bone
    // index of sumFormulas[f].ops[k] (a PushRotation); -1 for other ops / unknown bones.
    struct RuntimeCorrective {
        std::string                    id; // corrective morph id (diagnostics)
        std::vector<CorrectiveFormula> sumFormulas;
        std::vector<std::vector<int>>  opBone;
        float                          gateScale = 1.0f;
        bool                           clamped = false; // clamp the driven weight to [min,max]
        float                          clampMin = 0.0f;
        float                          clampMax = 1.0f;
        int                            softIndex = -1; ///< A soft-body field's weight index (Armature::softBodyWeight); -1 for a pose corrective.
    };

    /// Evaluates one corrective's blend weight from the pose (Σ sumFormulas × gateScale).
    float evalWeight(std::size_t correctiveIndex, const Armature& armature) const;
    /// Re-evaluates every corrective's weight from the pose; returns whether any moved (past a
    /// 1e-4 threshold, or back to exactly zero) and, if so, bumps m_version so the frame slots
    /// re-upload.
    bool evaluateWeights(const Armature& armature);

    std::vector<RuntimeCorrective>                m_correctives;
    std::vector<float>                            m_weight; // current weight per corrective
    std::vector<CorrectiveEntry>                  m_entries; // the delta table's CPU copy (see entries())
    std::size_t                                   m_dentEntriesWritten = 0; // (dentEntriesWritten)
    VulkanBuffer                                  m_deltaBuffer;
    std::array<VulkanBuffer, kMaxFramesInFlight>  m_weightBuffers;
    std::array<std::uint64_t, kMaxFramesInFlight> m_uploaded{}; // weight version per slot
    std::uint64_t                                 m_version = 1;
    std::uint64_t                                 m_evalSkinVersion = ~std::uint64_t{0};
    // THE DENT's values (2 vec4 a slot), its per-frame-slot buffers and their versions.
    std::vector<glm::vec4>                        m_dent;
    std::array<VulkanBuffer, kMaxFramesInFlight>  m_dentBuffers;
    std::array<std::uint64_t, kMaxFramesInFlight> m_dentUploaded{};
    std::uint64_t                                 m_dentVersion = 1;
};

} // namespace pose

#endif // CORRECTIVESET_H
