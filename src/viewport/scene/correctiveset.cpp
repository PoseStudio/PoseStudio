// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file correctiveset.cpp
 * @brief Corrective resolution, weight evaluation, and the per-frame weight upload. See
 *        correctiveset.h.
 */

#include "correctiveset.h"

#include "armature.h"
#include "knotspline.h" // evalKnotSpline: a driver formula's spline (util/)
#include "vulkancommands.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <utility>

namespace pose {

namespace {

// In the engine's float, two knots closer than this in x are one place (the earlier one's value).
constexpr float kCoincidentKnots = 1e-6f;

// Evaluates a corrective driver spline at @p x (util/knotspline.h has the arithmetic, shared with
// the import's morph walk so that a control and a corrective written alike come out alike): a
// Catmull-Rom Hermite through the (ascending-in-x) knots, clamped flat outside the knot range and
// — within each segment — clamped to that segment's endpoint values so the smoothing can never
// overshoot into a wrong-signed correction. A driver written as spline_linear (@p linear:
// CorrectiveOp::linear) runs in straight segments between the knots instead: read as the smooth
// spline, a two-knot ramp bowed by up to a twentieth of its height.
float evalSpline(const std::vector<CorrectiveKnot>& knots, float x, bool linear) {
    return evalKnotSpline(knots, x, linear ? KnotInterpolation::Linear : KnotInterpolation::Smooth, kCoincidentKnots);
}

} // namespace

void CorrectiveSet::build(const ModelData& data, std::vector<std::vector<uint32_t>>& perMeshRanges,
                          std::vector<CorrectiveEntry>& entries, const std::vector<SoftBodyField>& softFields,
                          const std::vector<std::vector<std::pair<uint32_t, uint32_t>>>* dentSlots) {
    m_dentEntriesWritten = 0;
    // Bone names -> indices, resolved once (the armature is built from data.bones in this same
    // order, so these ARE the runtime bone indices the pose is read by).
    std::unordered_map<std::string, int> boneOf;
    boneOf.reserve(data.bones.size());
    for (std::size_t i = 0; i < data.bones.size(); ++i) {
        boneOf.emplace(data.bones[i].name, static_cast<int>(i));
    }

    // The non-empty meshes, in the order the Model builds them (= its mesh order).
    std::vector<const MeshData*> meshes;
    meshes.reserve(data.meshes.size());
    uint32_t baseCount = 0;
    for (const MeshData& md : data.meshes) {
        if (md.indices.empty()) {
            continue;
        }
        meshes.push_back(&md);
        for (const uint32_t b : md.baseVertex) {
            baseCount = std::max(baseCount, b + 1);
        }
    }
    const std::size_t meshCount = meshes.size();
    perMeshRanges.assign(meshCount, {});
    entries.clear();

    // Invert each mesh's baseVertex array: base vertex -> the render (mesh, local) vertices it
    // fed. A base vertex on a UV/zone seam feeds several render vertices (possibly across
    // meshes), so a corrective's single delta must reach all of them. Dense CSR over the (small)
    // base cage: one counting pass, one fill pass.
    std::vector<uint32_t> fanStart(static_cast<std::size_t>(baseCount) + 1, 0);
    for (const MeshData* md : meshes) {
        for (const uint32_t b : md->baseVertex) {
            ++fanStart[b + 1];
        }
    }
    for (std::size_t i = 1; i < fanStart.size(); ++i) {
        fanStart[i] += fanStart[i - 1];
    }
    std::vector<std::pair<uint32_t, uint32_t>> fan(fanStart.back()); // (mesh, local vertex)
    {
        std::vector<uint32_t> cursor(fanStart.begin(), fanStart.end() - 1);
        for (uint32_t k = 0; k < meshCount; ++k) {
            const std::vector<uint32_t>& bidx = meshes[k]->baseVertex;
            for (uint32_t lv = 0; lv < bidx.size(); ++lv) {
                fan[cursor[bidx[lv]]++] = {k, lv};
            }
        }
    }

    // Pass 1: how many correctives touch each render vertex, and which correctives land on any
    // rendered geometry at all (those are the ones kept — the GPU index is the compacted one).
    std::vector<std::vector<uint32_t>> count(meshCount);
    for (uint32_t k = 0; k < meshCount; ++k) {
        count[k].assign(meshes[k]->vertices.size(), 0);
    }
    std::vector<int> compactIndex(data.correctives.size(), -1);
    std::size_t total = 0;
    for (std::size_t ci = 0; ci < data.correctives.size(); ++ci) {
        bool landed = false;
        for (const auto& [baseIdx, delta] : data.correctives[ci].deltas) {
            if (baseIdx >= baseCount) {
                continue; // targets a vertex not present in any rendered mesh
            }
            for (uint32_t f = fanStart[baseIdx]; f < fanStart[baseIdx + 1]; ++f) {
                const auto [k, lv] = fan[f];
                ++count[k][lv];
                ++total;
                landed = true;
            }
        }
        if (landed) {
            compactIndex[ci] = static_cast<int>(m_correctives.size());
            RuntimeCorrective rc;
            const PoseCorrective& pc = data.correctives[ci];
            rc.id = pc.id;
            rc.sumFormulas = pc.sumFormulas;
            rc.gateScale = pc.gateScale;
            rc.clamped = pc.clamped;
            rc.clampMin = pc.clampMin;
            rc.clampMax = pc.clampMax;
            rc.opBone.resize(rc.sumFormulas.size());
            for (std::size_t f = 0; f < rc.sumFormulas.size(); ++f) {
                const std::vector<CorrectiveOp>& ops = rc.sumFormulas[f].ops;
                rc.opBone[f].assign(ops.size(), -1);
                for (std::size_t k = 0; k < ops.size(); ++k) {
                    if (ops[k].kind == CorrectiveOp::Kind::PushRotation) {
                        const auto it = boneOf.find(ops[k].bone);
                        rc.opBone[f][k] = it == boneOf.end() ? -1 : it->second;
                    }
                }
            }
            m_correctives.push_back(std::move(rc));
        }
    }
    // The SOFT-BODY FIELDS join the table as correctives of their own, after the pose
    // correctives (their deltas are per render vertex already; their weights come from the
    // armature's soft body, not the pose).
    // (A field's three lists — its displacements, and for a field that says how its moved skin is
    // lit, its normal deltas and its occlusion — are entries of ONE corrective: one weight.)
    using FieldList = std::vector<std::vector<std::pair<uint32_t, glm::vec3>>>;
    const auto fieldLists = [](const SoftBodyField& sf) {
        return std::array<std::pair<const FieldList*, CorrectiveKind>, 3>{{{&sf.perMesh, CorrectiveKind::Position},
                                                                          {&sf.perMeshNormal, CorrectiveKind::Normal},
                                                                          {&sf.perMeshOcclusion, CorrectiveKind::Occlusion}}};
    };
    std::vector<int> softCompact(softFields.size(), -1);
    for (std::size_t si = 0; si < softFields.size(); ++si) {
        const SoftBodyField& sf = softFields[si];
        bool                 landed = false;
        for (const auto& [list, kind] : fieldLists(sf)) {
            (void)kind;
            for (uint32_t k = 0; k < meshCount && k < list->size(); ++k) {
                for (const auto& [lv, delta] : (*list)[k]) {
                    if (lv < count[k].size()) {
                        ++count[k][lv];
                        ++total;
                        landed = true;
                    }
                }
            }
        }
        if (landed) {
            softCompact[si] = static_cast<int>(m_correctives.size());
            RuntimeCorrective rc;
            rc.id = sf.id;
            rc.softIndex = sf.softIndex;
            m_correctives.push_back(std::move(rc));
        }
    }
    // THE DENT's entries (breastdent.h): one a vertex it may move, after every field's — no
    // corrective of their own (their index is the vertex's slot of the dent buffer).
    bool anyDent = false;
    if (dentSlots != nullptr) {
        for (uint32_t k = 0; k < meshCount && k < dentSlots->size(); ++k) {
            for (const auto& [lv, slot] : (*dentSlots)[k]) {
                (void)slot;
                if (lv < count[k].size()) {
                    ++count[k][lv];
                    ++total;
                    anyDent = true;
                }
            }
        }
    }
    m_weight.assign(m_correctives.size(), 0.0f);
    if (m_correctives.empty() && !anyDent) {
        return;
    }

    // The packed range is (first entry << 8) | count: 24 bits of entry offset, 8 of count. Cap
    // the total at the guaranteed storage-buffer range (2^23 entries × 16 B = 128 MB) — a real
    // figure lands around a million — and a vertex's run at 255 (its later correctives are
    // dropped; no authored content approaches this).
    constexpr std::size_t kMaxEntries = std::size_t{1} << 23;
    constexpr uint32_t    kMaxPerVertex = 255;
    if (total > kMaxEntries) {
        std::fprintf(stderr,
                     "[correctives] %zu delta entries exceed the GPU table limit (%zu); "
                     "pose correctives disabled for this model\n",
                     total, kMaxEntries);
        m_correctives.clear();
        m_weight.clear();
        perMeshRanges.assign(meshCount, {});
        return;
    }

    // Prefix the runs into the flat table and stamp each touched vertex's packed range.
    std::vector<std::vector<uint32_t>> start(meshCount);
    std::size_t running = 0;
    bool capped = false;
    for (uint32_t k = 0; k < meshCount; ++k) {
        const std::vector<uint32_t>& cnt = count[k];
        start[k].assign(cnt.size(), 0);
        bool touched = false;
        for (std::size_t lv = 0; lv < cnt.size(); ++lv) {
            if (cnt[lv] == 0) {
                continue;
            }
            touched = true;
            const uint32_t n = std::min(cnt[lv], kMaxPerVertex);
            capped = capped || n != cnt[lv];
            start[k][lv] = static_cast<uint32_t>(running);
            running += n;
        }
        if (touched) {
            perMeshRanges[k].assign(cnt.size(), 0);
            for (std::size_t lv = 0; lv < cnt.size(); ++lv) {
                if (cnt[lv] != 0) {
                    perMeshRanges[k][lv] = (start[k][lv] << 8) | std::min(cnt[lv], kMaxPerVertex);
                }
            }
        }
    }
    if (capped) {
        std::fprintf(stderr, "[correctives] a vertex is touched by more than %u correctives; "
                             "the extra ones are dropped for it\n", kMaxPerVertex);
    }

    // Pass 2: fill the table, each vertex's run in corrective order.
    entries.resize(running);
    std::vector<std::vector<uint32_t>> filled(meshCount);
    for (uint32_t k = 0; k < meshCount; ++k) {
        filled[k].assign(count[k].size(), 0);
    }
    for (std::size_t ci = 0; ci < data.correctives.size(); ++ci) {
        if (compactIndex[ci] < 0) {
            continue;
        }
        const auto gpuIndex = static_cast<uint32_t>(compactIndex[ci]);
        for (const auto& [baseIdx, delta] : data.correctives[ci].deltas) {
            if (baseIdx >= baseCount) {
                continue;
            }
            for (uint32_t f = fanStart[baseIdx]; f < fanStart[baseIdx + 1]; ++f) {
                const auto [k, lv] = fan[f];
                if (filled[k][lv] >= kMaxPerVertex) {
                    continue;
                }
                entries[start[k][lv] + filled[k][lv]++] = {gpuIndex, delta};
            }
        }
    }
    for (std::size_t si = 0; si < softFields.size(); ++si) {
        if (softCompact[si] < 0) {
            continue;
        }
        const auto gpuIndex = static_cast<uint32_t>(softCompact[si]);
        for (const auto& [list, kind] : fieldLists(softFields[si])) {
            const uint32_t packed = gpuIndex | (static_cast<uint32_t>(kind) << kCorrectiveKindShift);
            for (uint32_t k = 0; k < meshCount && k < list->size(); ++k) {
                for (const auto& [lv, delta] : (*list)[k]) {
                    if (lv >= count[k].size() || filled[k][lv] >= kMaxPerVertex) {
                        continue;
                    }
                    entries[start[k][lv] + filled[k][lv]++] = {packed, delta};
                }
            }
        }
    }
    if (dentSlots != nullptr) {
        for (uint32_t k = 0; k < meshCount && k < dentSlots->size(); ++k) {
            for (const auto& [lv, slot] : (*dentSlots)[k]) {
                if (lv >= count[k].size() || filled[k][lv] >= kMaxPerVertex) {
                    continue;
                }
                const uint32_t packed = (slot & kCorrectiveIndexMask) | (static_cast<uint32_t>(CorrectiveKind::Dent) << kCorrectiveKindShift);
                entries[start[k][lv] + filled[k][lv]++] = {packed, glm::vec3(0.0f)};
                ++m_dentEntriesWritten;
            }
        }
    }
    if (std::getenv("POSESTUDIO_DUMP_CORRECTIVES") != nullptr) {
        std::fprintf(stderr, "[correctives] %zu correctives -> %zu GPU delta entries (%.1f MB)\n",
                     m_correctives.size(), entries.size(),
                     static_cast<double>(entries.size() * sizeof(CorrectiveEntry)) / (1024.0 * 1024.0));
    }
}

void CorrectiveSet::createBuffers(VulkanContext& context, std::vector<CorrectiveEntry> entries, ImmediateBatch& batch, uint32_t dentSlots) {
    // THE DENT's buffers (breastdent.h): two vec4 a slot, per frame slot, zero until the first
    // contact — host-mapped and rewritten in place by uploadIfDirty.
    m_dent.assign(std::size_t{2} * dentSlots, glm::vec4(0.0f));
    const VkDeviceSize dentBytes = std::max<VkDeviceSize>(32, sizeof(glm::vec4) * m_dent.size());
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        m_dentBuffers[static_cast<std::size_t>(f)] = makeZeroedHostStorageBuffer(context, dentBytes);
        m_dentUploaded[static_cast<std::size_t>(f)] = m_dentVersion; // (zero, as made)
    }
    // The corrective delta table: one static device-local buffer for the whole model (the vertex
    // shaders index it through each vertex's range), riding the same upload batch as the meshes;
    // a 16-byte zero placeholder keeps set 2 complete for a model without correctives.
    m_entries = std::move(entries); // (kept: the CPU blend of a render engine's geometry reads the table)
    if (!m_entries.empty()) {
        m_deltaBuffer = createDeviceLocalBuffer(context, m_entries.data(),
                                                sizeof(CorrectiveEntry) * m_entries.size(),
                                                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, batch);
    } else {
        m_deltaBuffer = makeZeroedHostStorageBuffer(context, sizeof(CorrectiveEntry));
    }
    // The weight buffers ride the per-frame-slot scheme of the joint buffers: one float per
    // corrective (16-byte minimum, zero-filled — a fresh model renders uncorrected until its
    // first evaluation at record time), host-mapped and rewritten in place by uploadIfDirty.
    const VkDeviceSize weightBytes = std::max<VkDeviceSize>(16, sizeof(float) * m_correctives.size());
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        m_weightBuffers[static_cast<std::size_t>(f)] = makeZeroedHostStorageBuffer(context, weightBytes);
    }
}

float CorrectiveSet::evalWeight(std::size_t correctiveIndex, const Armature& armature) const {
    if (m_correctives[correctiveIndex].softIndex >= 0) {
        return armature.softBodyWeight(m_correctives[correctiveIndex].softIndex); // (a soft-body field: the mass's displacement)
    }
    const RuntimeCorrective& rc = m_correctives[correctiveIndex];
    float sum = 0.0f;
    // A fixed-capacity stack: the authored formulas are push/push/spline/mult shapes of depth
    // <= 4, and this runs for every corrective on every pose change (each 60 Hz drag tick), so a
    // heap-allocated stack would cost ~100 mallocs per tick. Pushes past the capacity are dropped
    // (a malformed formula degrades, never overruns).
    constexpr std::size_t kStackCapacity = 16;
    std::array<float, kStackCapacity> st{};
    for (std::size_t fi = 0; fi < rc.sumFormulas.size(); ++fi) {
        const CorrectiveFormula& f = rc.sumFormulas[fi];
        std::size_t depth = 0;
        const auto push = [&](float v) {
            if (depth < kStackCapacity) {
                st[depth++] = v;
            }
        };
        for (std::size_t oi = 0; oi < f.ops.size(); ++oi) {
            const CorrectiveOp& op = f.ops[oi];
            switch (op.kind) {
                case CorrectiveOp::Kind::PushRotation: {
                    float angle = 0.0f;
                    const int bone = rc.opBone[fi][oi];
                    if (bone >= 0) {
                        angle = armature.boneEuler(static_cast<std::size_t>(bone))[op.axis];
                    }
                    push(angle);
                    break;
                }
                case CorrectiveOp::Kind::PushConst:
                    push(op.value);
                    break;
                case CorrectiveOp::Kind::Spline: {
                    const float d = depth == 0 ? 0.0f : st[depth - 1];
                    if (depth > 0) {
                        --depth;
                    }
                    push(evalSpline(op.knots, d, op.linear));
                    break;
                }
                case CorrectiveOp::Kind::Mult:
                    if (depth >= 2) {
                        const float b = st[depth - 1];
                        --depth;
                        st[depth - 1] *= b;
                    }
                    break;
                case CorrectiveOp::Kind::Add:
                    if (depth >= 2) {
                        const float b = st[depth - 1];
                        --depth;
                        st[depth - 1] += b;
                    }
                    break;
            }
        }
        sum += depth == 0 ? 0.0f : st[depth - 1];
    }
    const float w = sum * rc.gateScale;
    // The channel clamp is part of the authored driver (see PoseCorrective::clamped): linear ramp
    // drivers rely on it to switch off outside their intended range — a knee-EXTENSION flexion
    // (rotation/x × -1/11) must stay 0 through the 155° of flexion, not run to -14.
    return rc.clamped ? glm::clamp(w, rc.clampMin, rc.clampMax) : w;
}

bool CorrectiveSet::evaluateWeights(const Armature& armature) {
    bool changed = false;
    for (std::size_t i = 0; i < m_correctives.size(); ++i) {
        const float w = evalWeight(i, armature);
        // Only commit a move past the threshold, so the stored weight is always exactly what the
        // GPU has (sub-threshold drift accumulates until it trips, never silently diverges) —
        // AND a weight that is back at exactly zero, whatever is stored: the threshold was chosen
        // for a pose corrective's unitless weight, but a soft-body field's weight is a
        // displacement in METRES (a tenth of a millimetre, then), and a field that has settled
        // must leave the skin ON its sculpt, not up to that far off it by whichever path led
        // there. The same for a pose corrective whose driver has gone back to rest.
        if (std::fabs(w - m_weight[i]) > 1e-4f || (w == 0.0f && m_weight[i] != 0.0f)) {
            m_weight[i] = w;
            changed = true;
        }
    }
    if (changed) {
        ++m_version;
    }
    return changed;
}

void CorrectiveSet::evaluateIfMoved(const Armature& armature) {
    // The pose moved since the weights were last evaluated (any posing path — a drag tick, a
    // dial turn, an IK settle, a pose load — bumps the armature's skin version).
    if (!m_correctives.empty() && m_evalSkinVersion != armature.skinVersion()) {
        evaluateWeights(armature);
        m_evalSkinVersion = armature.skinVersion();
    }
}

void CorrectiveSet::uploadIfDirty(uint32_t frameIndex, const Armature& armature) {
    if (frameIndex >= static_cast<uint32_t>(kMaxFramesInFlight)) {
        return;
    }
    // (The dent's values: written by their owner before this — Model::uploadJointsIfDirty.)
    if (!m_dent.empty() && m_dentUploaded[frameIndex] != m_dentVersion) {
        if (auto* dst = static_cast<glm::vec4*>(m_dentBuffers[frameIndex].mappedData())) {
            std::memcpy(dst, m_dent.data(), sizeof(glm::vec4) * m_dent.size());
            m_dentUploaded[frameIndex] = m_dentVersion;
        }
    }
    if (m_correctives.empty()) {
        return;
    }
    evaluateIfMoved(armature);
    if (m_uploaded[frameIndex] == m_version) {
        return;
    }
    auto* dst = static_cast<float*>(m_weightBuffers[frameIndex].mappedData());
    if (dst == nullptr) {
        return;
    }
    std::memcpy(dst, m_weight.data(), sizeof(float) * m_weight.size());
    m_uploaded[frameIndex] = m_version;
}

void CorrectiveSet::refresh(const Armature& armature) {
    if (m_correctives.empty()) {
        return;
    }
    evaluateWeights(armature);
    m_evalSkinVersion = armature.skinVersion();
    // Diagnostic hook: POSESTUDIO_DUMP_CORRECTIVES=1 prints every corrective whose weight is
    // non-zero when a pose settles — which correctives fire, and how hard. No-op unless set.
    static const bool dump = std::getenv("POSESTUDIO_DUMP_CORRECTIVES") != nullptr;
    if (dump) {
        std::fprintf(stderr, "[correctives] active after pose change:\n");
        for (std::size_t i = 0; i < m_correctives.size(); ++i) {
            if (std::fabs(m_weight[i]) >= 1e-4f) {
                std::fprintf(stderr, "  %-48s w=%.3f\n", m_correctives[i].id.c_str(), m_weight[i]);
            }
        }
        std::fflush(stderr);
    }
}

} // namespace pose
