// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file breastdent.cpp
 * @brief THE DENT: a limb's impression in a breast's drawn skin. See breastdent.h.
 */

#include "breastdent.h"

#include "armature.h"
#include "correctiveset.h"
#include "cpuskinning.h" // skinVertex, quatRotate: the vertex stage on the CPU
#include "envlever.h"
#include "mesh.h"
#include "modeldata.h"
#include "skinshell.h" // (the motion trace's probe of a part's field)
#include "armaturesoftbodyshared.h" // kLargeBreastFrom / kLargeBreastFull
#include "smoothstep.h"     // smooth01
#include "softbodyfields.h" // dominantJointOf

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <queue>
#include <string>
#include <unordered_map>

namespace pose {

namespace {

const bool kTrace = envSet("POSESTUDIO_BREAST_DENT_TRACE");
/// POSESTUDIO_BREAST_DENT_DUMP=<prefix>: every reading that dents writes <prefix>.l.txt / .r.txt —
/// per point its place, normal, how far a limb asked and how far it went, its softness.
const char* const kDumpPrefix = std::getenv("POSESTUDIO_BREAST_DENT_DUMP");
/// POSESTUDIO_BREAST_DENT_MOTION=1: at every reading, how the drawn skin moved since the last —
/// the posed skin's own step (the mass, the squash) and the dent's and the flow's — the most any
/// point went, and how many points went back on their last step (a twitch).
const bool kMotionTrace = envSet("POSESTUDIO_BREAST_DENT_MOTION");
constexpr float kBackFrom = 0.0003f; ///< (the motion trace: a step under this is no step, m)
/// THE RIM's slope: the dent may be no deeper at a point than a neighbour's depth less this much
/// a unit of the skin between them — a press of a centimetre draws the skin down over two about
/// it, a soft bowl, and the fingers of a hand still leave furrows of their own. Chosen by looking,
/// with the arm made invisible (scratch shots of 2026-12-05): at 0.9 a fingertip left a small
/// sharp dimple that read as a nipple; at 0.3 and four passes a palm's edge left a dip with no
/// shape; 0.5 and three passes is a pressed groove with soft sides.
const float kRimSlope = envNonEmptyOr("POSESTUDIO_BREAST_DENT_RIM", 0.5f);
/// ... then this many passes of smoothing round the rim's edges (never lifting a point off a limb).
const int kSmoothPasses = static_cast<int>(envNonEmptyOr("POSESTUDIO_BREAST_DENT_SMOOTH", 3.0f));
/// THE SWELL about a press (breastdent.h, step 4), OFF by default: this share of the excess of a
/// wider cone (this slope) over the dent's — a ring about the press. Looked at, a ring tight about
/// a fingertip's dimple read as a nipple and about a palm's edge as a crease; the breast's flesh
/// goes somewhere as a whole (the squash's swell: armaturebreastsquash.cpp). The lever is kept for
/// the look of flesh between the fingers of a grip, which is the round's open item.
const float kSwell = envNonEmptyOr("POSESTUDIO_BREAST_DENT_SWELL", 0.0f);
const float kSwellSlope = envNonEmptyOr("POSESTUDIO_BREAST_DENT_SWELL_SLOPE", 0.4f);
/// THE FLOW (step 4, after the rim): skin within this share of the deepest dent of a limb that
/// PRESSES on the breast from BELOW is drawn onto it — wholly within kFlowHold of that reach, none
/// at its end; by how far the limb is below the skin (the way to it from kFlowBelowFrom to
/// kFlowBelowFull of straight down; kFlowAbove of it for a limb beside or above: none — let a share
/// in, and skin flowed toward an upper arm beside the breast and drew a line across it). The flesh
/// falls onto what holds it up. Smoothed over the skin by kFlowSmoothPasses. A part presses by how far it stands in
/// the breast's drawn skin (kFlowEngage) — never before it touches;
/// the flow spreads from where it touches, over the skin (kFlowSpreadHold, kFlowSpreadGone), and by
/// the breast's fullness (kFlowFullFrom, kFlowFullFull).
/// POSESTUDIO_BREAST_NO_FLOW=1 is the A/B.
const bool      kNoFlow = envSet("POSESTUDIO_BREAST_NO_FLOW");
const float     kFlowBandShare = envNonEmptyOr("POSESTUDIO_BREAST_FLOW_REACH", 1.5f);
const float     kFlowHold = envNonEmptyOr("POSESTUDIO_BREAST_FLOW_HOLD", 0.4f);
const float     kFlowAbove = envNonEmptyOr("POSESTUDIO_BREAST_FLOW_ABOVE", 0.0f);
constexpr float kFlowBelowFrom = 0.1f;
constexpr float kFlowBelowFull = 0.7f;
const int       kFlowSmoothPasses = static_cast<int>(envNonEmptyOr("POSESTUDIO_BREAST_FLOW_SMOOTH", 3.0f));
constexpr float kFlowPushedMm = 1.0f; // (POSESTUDIO_BREAST_DENT_SWITCHES' threshold)
/// ... THE SEED GAP GROWS WITH THE PUSH, in proportion, to its whole at this push (mm): a ramp of
/// a millimetre and a half (the first cut's) swept the gap from 13 to 32 mm in two frames as a
/// forearm first lifted a full breast, and skin 28 mm from it was drawn 11 mm onto it in one frame
/// and let go the next — the twitch the user saw "when lifted from below" (2026-12-06). The push
/// grows as the follower leads it (THE PUSH FOLLOWS), so the gap does too.
/// POSESTUDIO_BREAST_FLOW_PUSHED_FULL is the lever (1.5 is about the first cut's).
const float kFlowPushedFullMm = envNonEmptyOr("POSESTUDIO_BREAST_FLOW_PUSHED_FULL", 12.0f);
/// ... a pushed breast's part presses within this share of the reach (the push's bookkeeping may
/// leave the drawn skin a few millimetres off the limb that moves it: the gap is closed by the flow).
/// (POSESTUDIO_BREAST_FLOW_AT_A_DISTANCE's alone, with the two above: kFlowEngage.)
const float kFlowSeedShare = envNonEmptyOr("POSESTUDIO_BREAST_FLOW_SEED", 0.8f);
/// THE FLOW COMES ONLY FROM A LIMB PRESSED INTO THE BREAST (2026-12-06; the user, with a forearm
/// held under a full breast and its underside drawn down into a point toward it: "when the arm or
/// hand comes near the breast the breast gets attracted to the object like a magnet. That should
/// not happen at all"): a part PRESSES by how far its skin stands in the breast's drawn skin —
/// nothing until it touches, the whole of it from this much of press (m), by degrees between. It
/// was a reach: a part within a seed gap and a ramp beyond it of the skin pressed — 16 mm on the
/// fullest test bust with nothing pushed, 30 and more once anything had pushed the breast (the seed
/// gap grew with the push, to close a gap the push's bookkeeping could leave) — and the skin within
/// the flow's band of such a part was drawn all the way down onto it: an arm 21 mm under the drawn
/// skin had it pulled 13 mm toward itself. POSESTUDIO_BREAST_FLOW_AT_A_DISTANCE=1 is the A/B.
const float kFlowEngage = envNonEmptyOr("POSESTUDIO_BREAST_FLOW_ENGAGE", 0.005f);
const bool  kFlowAtADistance = envSet("POSESTUDIO_BREAST_FLOW_AT_A_DISTANCE");
/// The flow SPREADS from where a pressing part touches the skin, over the skin: wholly within
/// kFlowSpreadHold of the reach (along the skin), none from kFlowSpreadGone of it.
const float kFlowSpreadHold = envNonEmptyOr("POSESTUDIO_BREAST_FLOW_SPREAD_HOLD", 0.5f);
const float kFlowSpreadGone = envNonEmptyOr("POSESTUDIO_BREAST_FLOW_SPREAD", 1.6f);
/// ... and by the breast's fullness (the user: "on large and very large breasts"): none under
/// kFlowFullFrom, wholly from kFlowFullFull — the under rule's range (armaturebreastcontact.cpp).
const float kFlowFullFrom = envNonEmptyOr("POSESTUDIO_BREAST_FLOW_FULL_FROM", kLargeBreastFrom);
const float kFlowFullFull = envNonEmptyOr("POSESTUDIO_BREAST_FLOW_FULL", kLargeBreastFull);
/// (The flow's direction: the part's distance read either side of the point, this far (m); and the
/// skin is drawn only where the limb is in front of it, its normal at least this far toward it.)
constexpr float kFlowProbe = 0.0005f;
/// ... read over this much each way (m), wider than a field's cell: within a cell its slope is one
/// number, and read over half a millimetre the way to the limb turned at every cell's edge.
constexpr float kFlowProbeWide = 0.004f;
constexpr float kFlowFacing = 0.2f;
/// ... the facing taken over this band about it, and the seed gap over a ramp beyond it (a share of
/// the seed gap, at least the least, m): a point on the ramp starts as far along the skin as it is
/// up the ramp, the flow's whole reach at its end. Each by degrees (THE FLOW HOLDS STILL, below).
constexpr float kFlowFacingBand = 0.15f;
constexpr float kFlowSeedRampShare = 0.5f;
constexpr float kFlowSeedRampLeast = 0.002f;
/// ... and with the flow from real contact only, the seeds' ramp beyond the lie-off is this share
/// of the flow's band (m: 0.25 of 40 mm on the fullest test bust): a point near the contact's edge
/// starts the further along the skin the further it stands off the pressing limb. At the least
/// ramp (2 mm, which the magnet round of 2026-12-06 left) a point went from no seed to a seed in
/// the few ticks a slowly rising hand took to cross 2 mm, the skin it drew was handed 13 mm of
/// `along` a tick, and the flow it drew went 2-5 mm a frame — THE FLOW HOLDS STILL again. No magnet
/// can come of it: a seed draws nothing unless a part PRESSES (kFlowEngage).
const float kFlowSeedRampNear = envNonEmptyOr("POSESTUDIO_BREAST_FLOW_SEED_RAMP", 0.25f);
/// A SEED IS A POINT THE LIMB TOUCHES, whatever the limb's press elsewhere: a part that presses
/// at all seeds the points it touches in full from this much of press (m) — the part's press only
/// GATES the seeding, and scales the pull (kFlowEngage, pullTo). The seed's strength was the part's
/// press, a smoothstep of its single deepest point over 5 mm; a thumb 1-2 mm in the breast moved
/// its deepest point by a millimetre from frame to frame, its seeds started 10-20 mm further or
/// nearer along the skin, and the flow drawn from them went 5 mm a frame (2026-12-06, the slow lift
/// under the fullest test bust). POSESTUDIO_BREAST_FLOW_SEEDS_BY_PRESS=1 is the A/B.
const float kFlowSeedEngage = envNonEmptyOr("POSESTUDIO_BREAST_FLOW_SEED_ENGAGE", 0.001f);
const bool  kFlowSeedsByPress = envSet("POSESTUDIO_BREAST_FLOW_SEEDS_BY_PRESS");
/// The dented skin lies this far off the limb's skin (m): never in the same place (no flicker).
const float kLieOff = envNonEmptyOr("POSESTUDIO_BREAST_DENT_GAP", 0.0006f);
/// A vertex whose skin takes less than this of the breast's change of shape is not the breast's.
constexpr float kLeastShare = 0.04f;
/// ... and from this share up its skin dents in full (the breast's body; toward the edge of its
/// patch the skin is the chest wall's, and dents the less).
constexpr float kSoftFullShare = 0.55f;
/// A point and a limb's part that are this near at BIND (m) sit against each other as sculpted
/// (the side of a breast and the upper arm in the armpit): the part's skin is that much further
/// off for that point (an allowance), so the sculpt itself is never dented.
constexpr float kBindTouch = 0.003f;
/// The walk in along a point's inward normal: at most this many steps, never shorter than this (m).
constexpr int   kMarchSteps = 40;
constexpr float kLeastStep = 0.0002f;
/// A limb presses a point from OUTSIDE where a step this long (m) in along the point's inward
/// normal takes the skin at least this share of the step further from the limb's skin.
constexpr float kInwardProbe = 0.001f;
constexpr float kInwardRise = 0.3f;
/// ... and, NOT AS A SWITCH, over this band about it: a point is walked in by the share its
/// rise has of the band (smoothstep), so a limb meeting the skin at a grazing angle presses it in
/// by less and less — as a switch, a point that went from "not pressed" to "pressed" between
/// two frames jumped by its whole depth, up to 12 mm (the user, 2026-12-06: "weird twitching
/// still when lifted from below"; POSESTUDIO_BREAST_DENT_SWITCHES=1 is the A/B).
constexpr float kInwardRiseBand = 0.15f;
/// The walk in goes no further than this many times how deep the limb stands in the skin: where
/// a limb meets the skin at a grazing angle the walk out along the skin's normal is its depth over
/// the angle's sine, and the slope that says so is read off a field that is linear cell by cell —
/// a point 5 mm inside a forearm was walked 13.5 mm in one frame and 6.1 the next (the twitch).
const float kWalkMostOfDepth = envNonEmptyOr("POSESTUDIO_BREAST_DENT_WALK_MOST", 1.6f);
/// ... and the slope is read over this much of the walk (m): more than a field's cell.
constexpr float kInwardProbeWide = 0.004f;
const bool      kSwitches = envSet("POSESTUDIO_BREAST_DENT_SWITCHES");
const bool      kPartNearestOnly = envSet("POSESTUDIO_BREAST_DENT_PART_NEAREST_ONLY"); // (a part presses only where it is the nearest: step 3's A/B)
/// A part is looked at for a breast whose posed box it comes within this of, past its reach and
/// the deepest dent (m).
constexpr float kNearPad = 0.01f;
/// Under this (m) a point is not dented, and its values are zero.
constexpr float kNoDent = 1.0e-6f;

struct PlaceKey {
    long long x, y, z;
    bool operator==(const PlaceKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct PlaceHash {
    std::size_t operator()(const PlaceKey& k) const {
        std::size_t h = static_cast<std::size_t>(k.x) * 73856093u;
        h ^= static_cast<std::size_t>(k.y) * 19349663u + (h << 6) + (h >> 2);
        h ^= static_cast<std::size_t>(k.z) * 83492791u + (h << 6) + (h >> 2);
        return h;
    }
};
/// A place to the nearest hundredth of a millimetre: a seam's two copies of a vertex are one point.
PlaceKey placeOf(const glm::vec3& p) {
    return {std::llround(static_cast<double>(p.x) * 1.0e5), std::llround(static_cast<double>(p.y) * 1.0e5),
            std::llround(static_cast<double>(p.z) * 1.0e5)};
}


} // namespace

void BreastDent::build(const ModelData& data, const Armature& armature, uint32_t meshCount, const std::vector<char>* skipMesh) {
    m_vertexSlots.assign(meshCount, {});
    m_slotCount = 0;
    for (Side& side : m_sides) {
        side = Side();
    }
    std::unordered_map<PlaceKey, uint32_t, PlaceHash> placed[2];
    std::vector<std::vector<int>>                     pointOf[2];
    pointOf[0].resize(meshCount);
    pointOf[1].resize(meshCount);
    uint32_t k = 0;
    for (std::size_t m = 0; m < data.meshes.size(); ++m) {
        const MeshData& md = data.meshes[m];
        if (md.indices.empty()) {
            continue;
        }
        if (k >= meshCount) {
            break;
        }
        pointOf[0][k].assign(md.vertices.size(), -1);
        pointOf[1][k].assign(md.vertices.size(), -1);
        const bool skipped = skipMesh != nullptr && m < skipMesh->size() && (*skipMesh)[m] != 0;
        for (uint32_t lv = 0; lv < md.vertices.size() && !skipped; ++lv) {
            const Vertex& v = md.vertices[lv];
            const int     bone = dominantJointOf(v, data.bones.size()); // (softbodyfields.h: the squash's own reading)
            float         best = 0.0f;
            int           which = -1;
            for (int s = 0; s < 2; ++s) {
                glm::vec3   lever(0.0f);
                float       normalShare = 0.0f;
                const float share = armature.breastSquashFieldAt(s, v.pos, v.joints, v.weights, bone, lever, normalShare);
                if (share > best) {
                    best = share;
                    which = s;
                }
            }
            if (which < 0 || best < kLeastShare) {
                continue;
            }
            Side& side = m_sides[which];
            const auto [it, inserted] = placed[which].try_emplace(placeOf(v.pos), static_cast<uint32_t>(side.points.size()));
            const float soft = smooth01(kLeastShare, kSoftFullShare, best);
            if (inserted) {
                side.points.push_back({k, lv, soft});
            } else {
                Point& p = side.points[it->second];
                p.soft = std::max(p.soft, soft);
            }
            pointOf[which][k][lv] = static_cast<int>(it->second);
        }
        ++k;
    }
    // The neighbours and the triangles, off the meshes' own triangles.
    std::vector<std::pair<uint32_t, uint32_t>> edges[2];
    k = 0;
    for (const MeshData& md : data.meshes) {
        if (md.indices.empty()) {
            continue;
        }
        if (k >= meshCount) {
            break;
        }
        for (std::size_t t = 0; t + 2 < md.indices.size(); t += 3) {
            for (int s = 0; s < 2; ++s) {
                const std::vector<int>& of = pointOf[s][k];
                if (md.indices[t] >= of.size() || md.indices[t + 1] >= of.size() || md.indices[t + 2] >= of.size()) {
                    continue; // (an index past the mesh's vertices: a damaged mesh's triangle is no neighbour)
                }
                const int               a = of[md.indices[t]], b = of[md.indices[t + 1]], c = of[md.indices[t + 2]];
                const int               corner[3] = {a, b, c};
                for (int e = 0; e < 3; ++e) {
                    const int p = corner[e], q = corner[(e + 1) % 3];
                    if (p >= 0 && q >= 0 && p != q) {
                        edges[s].push_back({static_cast<uint32_t>(std::min(p, q)), static_cast<uint32_t>(std::max(p, q))});
                    }
                }
                if (a >= 0 && b >= 0 && c >= 0 && a != b && b != c && a != c) {
                    m_sides[s].tris.push_back(glm::uvec3(static_cast<uint32_t>(a), static_cast<uint32_t>(b), static_cast<uint32_t>(c)));
                }
            }
        }
        ++k;
    }
    for (int s = 0; s < 2; ++s) {
        Side&             side = m_sides[s];
        const std::size_t n = side.points.size();
        std::sort(edges[s].begin(), edges[s].end());
        edges[s].erase(std::unique(edges[s].begin(), edges[s].end()), edges[s].end());
        side.nbrStart.assign(n + 1, 0);
        for (const auto& [a, b] : edges[s]) {
            ++side.nbrStart[a + 1];
            ++side.nbrStart[b + 1];
        }
        for (std::size_t i = 1; i <= n; ++i) {
            side.nbrStart[i] += side.nbrStart[i - 1];
        }
        side.nbr.assign(side.nbrStart[n], 0);
        std::vector<uint32_t> cursor(side.nbrStart.begin(), side.nbrStart.end() - 1);
        for (const auto& [a, b] : edges[s]) {
            side.nbr[cursor[a]++] = b;
            side.nbr[cursor[b]++] = a;
        }
        side.triStart.assign(n + 1, 0);
        for (const glm::uvec3& t : side.tris) {
            ++side.triStart[t.x + 1];
            ++side.triStart[t.y + 1];
            ++side.triStart[t.z + 1];
        }
        for (std::size_t i = 1; i <= n; ++i) {
            side.triStart[i] += side.triStart[i - 1];
        }
        side.triOf.assign(side.triStart[n], 0);
        std::vector<uint32_t> triCursor(side.triStart.begin(), side.triStart.end() - 1);
        for (uint32_t t = 0; t < side.tris.size(); ++t) {
            side.triOf[triCursor[side.tris[t].x]++] = t;
            side.triOf[triCursor[side.tris[t].y]++] = t;
            side.triOf[triCursor[side.tris[t].z]++] = t;
        }
        side.firstSlot = m_slotCount;
        m_slotCount += static_cast<uint32_t>(n);
    }
    for (int s = 0; s < 2; ++s) {
        for (uint32_t mk = 0; mk < meshCount; ++mk) {
            const std::vector<int>& of = pointOf[s][mk];
            for (uint32_t lv = 0; lv < of.size(); ++lv) {
                if (of[lv] >= 0) {
                    m_vertexSlots[mk].push_back({lv, m_sides[s].firstSlot + static_cast<uint32_t>(of[lv])});
                }
            }
        }
    }
    for (std::vector<std::pair<uint32_t, uint32_t>>& slots : m_vertexSlots) {
        std::sort(slots.begin(), slots.end());
    }
    // THE SCULPT IS NEVER DENTED: a point that sits against a limb's skin AT BIND (the side of a
    // breast and the upper arm in the armpit) is allowed that much of it for good.
    std::vector<Armature::DentSkin> skins;
    armature.breastDentSkins(skins, true);
    for (int s = 0; s < 2; ++s) {
        Side& side = m_sides[s];
        side.allowStart.assign(side.points.size() + 1, 0);
        side.allow.clear();
        std::vector<const MeshData*> meshes;
        for (const MeshData& md : data.meshes) {
            if (!md.indices.empty()) {
                meshes.push_back(&md);
            }
        }
        for (std::size_t i = 0; i < side.points.size(); ++i) {
            const Point&     pt = side.points[i];
            const glm::vec3& at = meshes[pt.mesh]->vertices[pt.vertex].pos;
            for (std::size_t j = 0; j < skins.size(); ++j) {
                const Armature::DentSkin& part = skins[j];
                if (glm::length(at - part.centre) > part.reach + kBindTouch) {
                    continue;
                }
                const float d = part.distance(at);
                if (d < kBindTouch) {
                    side.allow.push_back({part.bone, kBindTouch - d});
                }
            }
            side.allowStart[i + 1] = static_cast<uint32_t>(side.allow.size());
        }
    }
    if (kTrace) {
        std::fprintf(stderr, "[breast-dent] built: %zu + %zu points (%u slots), %zu + %zu triangles; %zu + %zu sculpted against a limb\n",
                     m_sides[0].points.size(), m_sides[1].points.size(), m_slotCount, m_sides[0].tris.size(), m_sides[1].tris.size(),
                     m_sides[0].allow.size(), m_sides[1].allow.size());
    }
}

void BreastDent::remap(const std::vector<Mesh>& meshes, const CorrectiveSet& correctives) {
    if (m_slotCount == 0) {
        return;
    }
    const std::vector<CorrectiveEntry>& entries = correctives.entries();
    std::vector<uint8_t>                found(m_slotCount, 0);
    std::vector<std::pair<uint32_t, uint32_t>> where(m_slotCount); // (each slot's first (mesh, vertex))
    for (std::size_t m = 0; m < meshes.size(); ++m) {
        const std::vector<Vertex>& vertices = meshes[m].cpuVertices();
        for (std::size_t v = 0; v < vertices.size(); ++v) {
            const uint32_t range = vertices[v].correctiveRange;
            const uint32_t first = range >> 8, count = range & 0xffu;
            for (uint32_t e = first; e < first + count && e < entries.size(); ++e) {
                if (correctiveKind(entries[e].corrective) != CorrectiveKind::Dent) {
                    continue;
                }
                const uint32_t slot = correctiveIndex(entries[e].corrective);
                if (slot < m_slotCount && found[slot] == 0) {
                    found[slot] = 1;
                    where[slot] = {static_cast<uint32_t>(m), static_cast<uint32_t>(v)};
                }
                break; // (a vertex carries one slot)
            }
        }
    }
    for (Side& side : m_sides) {
        side.lost = false;
        for (std::size_t i = 0; i < side.points.size(); ++i) {
            const uint32_t slot = side.firstSlot + static_cast<uint32_t>(i);
            if (slot < m_slotCount && found[slot] != 0) {
                side.points[i].mesh = where[slot].first;
                side.points[i].vertex = where[slot].second;
            } else {
                side.lost = true;
            }
        }
    }
    m_skinVersion = ~std::uint64_t{0}; // (read afresh at the next update)
}

bool BreastDent::update(const std::vector<Mesh>& meshes, const CorrectiveSet& correctives, Armature& armature, bool linearSkinning,
                        std::vector<glm::vec4>& values) {
    if (m_slotCount == 0 || values.size() < std::size_t{2} * m_slotCount) {
        return false;
    }
    if (armature.skinVersion() == m_skinVersion) {
        return false;
    }
    m_skinVersion = armature.skinVersion();
    const auto started = std::chrono::steady_clock::now();
    bool       changed = false;
    thread_local std::vector<Armature::DentSkin> skins;
    armature.breastDentSkins(skins);
    const std::vector<CorrectiveEntry>& entries = correctives.entries();
    const std::vector<float>&           weights = correctives.weights();
    const std::vector<glm::vec4>&       dq = armature.skinDualQuats();
    const std::size_t                   jointCount = dq.size() / 2;
    for (int s = 0; s < 2; ++s) {
        Side&             side = m_sides[s];
        const std::size_t n = side.points.size();
        if (n == 0) {
            continue;
        }
        const auto clear = [&]() {
            if (side.dented) {
                std::fill(values.begin() + static_cast<std::ptrdiff_t>(2 * side.firstSlot),
                          values.begin() + static_cast<std::ptrdiff_t>(2 * (side.firstSlot + n)), glm::vec4(0.0f));
                side.dented = false;
                changed = true;
            }
        };
        // (Every point's vertex where it says: remap finds them again after a mesh's vertex list is
        // rebuilt; an index past its mesh is never read.)
        bool inRange = !side.lost;
        for (std::size_t i = 0; i < n && inRange; ++i) {
            const Point& pt = side.points[i];
            inRange = pt.mesh < meshes.size() && pt.vertex < meshes[pt.mesh].cpuVertices().size();
        }
        const float most = armature.breastDentMost(s);
        if (skins.empty() || most <= 0.0f || jointCount == 0 || !inRange) {
            clear();
            armature.setBreastDentReading(s, 1.0e9f, 0.0f, 0.0f);
            continue;
        }
        // 1. THE DRAWN SKIN: every point posed as the vertex stage poses it, the dent left out.
        thread_local std::vector<glm::vec3> at, normal, bindSum;
        thread_local std::vector<glm::vec4> real;
        thread_local std::vector<glm::mat3> linear;
        at.resize(n);
        normal.resize(n);
        bindSum.resize(n);
        real.resize(n);
        linear.resize(linearSkinning ? n : 0);
        glm::vec3 lo(1.0e9f), hi(-1.0e9f);
        for (std::size_t i = 0; i < n; ++i) {
            const Point&  pt = side.points[i];
            const Vertex& in = meshes[pt.mesh].cpuVertices()[pt.vertex];
            glm::vec3     normalDelta(0.0f);
            const glm::vec3 bind = correctedBind(in.pos, in.correctiveRange, entries, weights, &normalDelta);
            glm::vec3       bindNormal = in.normal;
            if (normalDelta != glm::vec3(0.0f)) {
                bindNormal = glm::normalize(in.normal + normalDelta);
            }
            const cpuskin::SkinnedVertex skinned = cpuskin::skinVertex(in, bind, bindNormal, dq, jointCount, linearSkinning);
            at[i] = skinned.position;
            const float length = glm::length(skinned.normal);
            normal[i] = length > 1.0e-12f ? skinned.normal / length : glm::vec3(0.0f, 0.0f, 1.0f);
            bindSum[i] = in.normal + normalDelta;
            real[i] = skinned.real;
            if (linearSkinning) {
                linear[i] = cpuskin::linearSkinMatrix(in, dq, jointCount);
            }
            lo = glm::min(lo, at[i]);
            hi = glm::max(hi, at[i]);
        }
        // (The motion trace: what the drawn skin did since the last reading — and which point's
        // dent stepped most, for the trace at the end.)
        std::size_t motionWorst = n;
        const auto  motion = [&](const auto& moveAt) {
            if (!kMotionTrace) {
                return;
            }
            const bool fresh = side.motionAt.size() != n;
            side.motionAt.resize(n);
            side.motionMove.resize(n);
            side.motionAtStep.resize(n, glm::vec3(0.0f));
            side.motionMoveStep.resize(n, glm::vec3(0.0f));
            // (In the chest's frame: the body's own motion — the trunk under an IK drag — is no
            // twitch of the breast.)
            const int       chest = armature.breastChestBone(s);
            const glm::mat4 toChest = chest >= 0 ? glm::inverse(armature.poseGlobal(static_cast<std::size_t>(chest))) : glm::mat4(1.0f);
            float atMost = 0.0f, moveMost = 0.0f, drawnMost = 0.0f;
            int   atBack = 0, moveBack = 0, drawnBack = 0;
            const auto back = [&](const glm::vec3& step, const glm::vec3& last) {
                return glm::length(step) > kBackFrom && glm::length(last) > kBackFrom && glm::dot(step, last) < 0.0f;
            };
            for (std::size_t i = 0; i < n; ++i) {
                const glm::vec3 move = glm::mat3(toChest) * moveAt(i);
                const glm::vec3 here = glm::vec3(toChest * glm::vec4(at[i], 1.0f));
                if (!fresh) {
                    const glm::vec3 atStep = here - side.motionAt[i];
                    const glm::vec3 moveStep = move - side.motionMove[i];
                    atMost = std::max(atMost, glm::length(atStep));
                    if (glm::length(moveStep) > moveMost) {
                        moveMost = glm::length(moveStep);
                        motionWorst = i;
                    }
                    drawnMost = std::max(drawnMost, glm::length(atStep + moveStep));
                    atBack += back(atStep, side.motionAtStep[i]) ? 1 : 0;
                    moveBack += back(moveStep, side.motionMoveStep[i]) ? 1 : 0;
                    drawnBack += back(atStep + moveStep, side.motionAtStep[i] + side.motionMoveStep[i]) ? 1 : 0;
                    side.motionAtStep[i] = atStep;
                    side.motionMoveStep[i] = moveStep;
                }
                side.motionAt[i] = here;
                side.motionMove[i] = move;
            }
            std::fprintf(stderr, "[breast-motion] %s: drawn %.2f mm (%d back), posed %.2f mm (%d back), dent %.2f mm (%d back)\n", s == 0 ? "L" : "R",
                         drawnMost * 1000.0f, drawnBack, atMost * 1000.0f, atBack, moveMost * 1000.0f, moveBack);
        };
        const auto noMove = [](std::size_t) { return glm::vec3(0.0f); };
        // 2. THE PARTS NEAR IT: what could reach its skin within the deepest dent.
        thread_local std::vector<int> near;
        near.clear();
        for (std::size_t j = 0; j < skins.size(); ++j) {
            const Armature::DentSkin& part = skins[j];
            const glm::vec3           out = glm::max(glm::max(lo - part.centre, part.centre - hi), glm::vec3(0.0f));
            const float               r = part.reach + most + kNearPad;
            if (glm::dot(out, out) <= r * r) {
                near.push_back(static_cast<int>(j));
            }
        }
        if (near.empty()) {
            clear();
            motion(noMove);
            armature.setBreastDentReading(s, 1.0e9f, 0.0f, 0.0f);
            continue;
        }
        // (A point's distance from one part's skin, less what it was allowed at bind.)
        const auto partDistance = [&](std::size_t i, int j, const glm::vec3& p) {
            const Armature::DentSkin& part = skins[static_cast<std::size_t>(j)];
            float                     d = part.distance(p);
            for (uint32_t a = side.allowStart[i]; a < side.allowStart[i + 1]; ++a) {
                if (side.allow[a].first == part.bone) {
                    d += side.allow[a].second;
                }
            }
            return d;
        };
        // (... and from the limbs' skin: the nearest part's — which, in @p which.)
        const auto nearestAt = [&](std::size_t i, const glm::vec3& p, int* which) {
            float best = 1.0e9f;
            for (const int j : near) {
                const Armature::DentSkin& part = skins[static_cast<std::size_t>(j)];
                const float               apart = glm::length(p - part.centre) - part.reach;
                if (apart > best || apart > most + kNearPad) {
                    continue;
                }
                const float d = partDistance(i, j, p);
                if (d < best) {
                    best = d;
                    if (which != nullptr) {
                        *which = j;
                    }
                }
            }
            return best;
        };
        const auto distanceAt = [&](std::size_t i, const glm::vec3& p) { return nearestAt(i, p, nullptr); };
        // 3. HOW FAR IN each point must go to be off the limbs (walked along its inward normal).
        thread_local std::vector<float>    need, depth, cap, next;
        thread_local std::vector<uint32_t> inside; // (the points a limb's skin reaches: what is left through is read at them, after the dent)
        need.assign(n, 0.0f);
        inside.clear();
        cap.resize(n);
        float gap = 1.0e9f, through = 0.0f;
        int   gapPart = -1; // (the trace's: which part comes nearest)
        const float walkMost = 2.0f * most;
        bool        any = false;
        // (How near each part comes to the breast's skin: which of them PRESS on it, and where —
        // THE FLOW, below.)
        thread_local std::vector<float> partNearest, d0At;
        thread_local std::vector<int>   whichAt;
        partNearest.assign(skins.size(), 1.0e9f);
        d0At.assign(n, 1.0e9f);
        whichAt.assign(n, -1);
        for (std::size_t i = 0; i < n; ++i) {
            cap[i] = side.points[i].soft * most;
            int         which = -1;
            const float d0 = nearestAt(i, at[i], &which);
            d0At[i] = d0;
            whichAt[i] = which;
            if (d0 < gap) {
                gap = d0;
                gapPart = which;
            }
            if (which >= 0 && side.points[i].soft > 0.0f) {
                partNearest[static_cast<std::size_t>(which)] = std::min(partNearest[static_cast<std::size_t>(which)], d0);
            }
            if (d0 >= kLieOff || side.points[i].soft <= 0.0f) {
                continue;
            }
            if (!kPartNearestOnly) {
                // (... and every OTHER part that touches here too: a part another is deeper than at
                // every point it touches — the palm under the fingers, the wrist beside the forearm
                // — pressed none, and as "nearest" changed hands from one reading to the next its
                // flow came and went. Only presses count, so only parts within kLieOff are read.
                // POSESTUDIO_BREAST_DENT_PART_NEAREST_ONLY=1 is the A/B.)
                for (const int j : near) {
                    if (j == which) {
                        continue;
                    }
                    const Armature::DentSkin& part = skins[static_cast<std::size_t>(j)];
                    if (glm::length(at[i] - part.centre) - part.reach >= kLieOff) {
                        continue;
                    }
                    float& nearest = partNearest[static_cast<std::size_t>(j)];
                    nearest = std::min(nearest, partDistance(i, j, at[i]));
                }
            }
            inside.push_back(static_cast<uint32_t>(i));
            // (A limb is pressed INTO the breast only where going in takes the skin off it: one
            // that lies BEHIND the skin — between the breast and the chest wall, or a part whose
            // skin the breast's own overlaps along the chest — has no outside to press from, and
            // walked in on it the skin would only go deeper. It is left as it stands.)
            const float probe = kSwitches ? kInwardProbe : kInwardProbeWide;
            const float rise = (distanceAt(i, at[i] - normal[i] * probe) - d0) / probe;
            const float walked = kSwitches ? (rise < kInwardRise ? 0.0f : 1.0f) : glm::smoothstep(kInwardRise - kInwardRiseBand, kInwardRise + kInwardRiseBand, rise);
            if (walked <= 0.0f) {
                continue;
            }
            float t = 0.0f;
            for (int step = 0; step < kMarchSteps; ++step) {
                const float d = step == 0 ? d0 : distanceAt(i, at[i] - normal[i] * t);
                if (d >= kLieOff) {
                    break;
                }
                t += std::max(kLieOff - d, kLeastStep);
                if (t >= walkMost) {
                    t = walkMost;
                    break;
                }
            }
            if (!kSwitches) {
                t = std::min(t, kWalkMostOfDepth * (kLieOff - d0));
            }
            need[i] = walked * std::min(t, cap[i]);
            any = any || need[i] > kNoDent;
        }
        // THE FLOW's parts (below): those that PRESS on this breast — a part whose skin stands in
        // its drawn skin, by how far (kFlowEngage). Never a part that only comes near: nothing flows
        // toward a limb that is not touching (it did, to a reach of 16-30 mm: the user's magnet,
        // 2026-12-06; POSESTUDIO_BREAST_FLOW_AT_A_DISTANCE=1 is that reach). And the fuller the
        // breast the more it flows (kFlowFullFrom … kFlowFullFull of fullness): a firm one keeps
        // its shape about what holds it up.
        const float band = kFlowBandShare * most;
        // (Each by degrees, never as a switch — THE FLOW HOLDS STILL: as switches, the seeds came
        // and went between two frames of a slow lift and the skin they drew went 5-16 mm with them,
        // back and forth on most frames.)
        // (Since 2026-12-06 a part presses only as far as it stands IN the drawn skin — kFlowEngage:
        // the seed gap is the lie-off and the seed ramp the least, the points it actually touches.)
        const bool  distant = kSwitches || kFlowAtADistance;
        const float pushMm = armature.breastContactPushMm(s);
        const float pushedBy = kSwitches ? (pushMm > kFlowPushedMm ? 1.0f : 0.0f) : glm::clamp(pushMm / std::max(kFlowPushedFullMm, 0.1f), 0.0f, 1.0f);
        const float seedGap = distant ? glm::mix(kLieOff, std::max(kLieOff, kFlowSeedShare * band), pushedBy) : kLieOff;
        const float seedRamp = kSwitches ? 0.0f : distant ? std::max(kFlowSeedRampLeast, kFlowSeedRampShare * kFlowSeedShare * band) : std::max(kFlowSeedRampLeast, kFlowSeedRampNear * band);
        const float flowShare = glm::smoothstep(kFlowFullFrom, kFlowFullFull, armature.breastFullnessOf(s));
        thread_local std::vector<float> presses; // (how much each part presses: by how far it stands in the drawn skin)
        presses.assign(skins.size(), 0.0f);
        bool flows = false;
        if (!kNoFlow && band > 0.0f && flowShare > 0.0f) {
            for (std::size_t j = 0; j < skins.size(); ++j) {
                const float by = kSwitches ? (partNearest[j] < seedGap ? 1.0f : 0.0f)
                                 : distant ? 1.0f - glm::smoothstep(seedGap, seedGap + seedRamp, partNearest[j])
                                           : glm::smoothstep(0.0f, std::max(kFlowEngage, 1.0e-4f), kLieOff - partNearest[j]);
                if (by > 0.0f) {
                    presses[j] = by;
                    flows = true;
                }
            }
        }
        if (!any && !flows) {
            clear();
            motion(noMove);
            for (const uint32_t i : inside) {
                through = std::max(through, -distanceAt(i, at[i]));
            }
            armature.setBreastDentReading(s, gap, 0.0f, through);
            if (const char* dump = kDumpPrefix) {
                // (... and with nothing dented: where the drawn skin is, for a reading of where a
                // limb is against it.)
                if (std::FILE* f = std::fopen((std::string(dump) + (s == 0 ? ".l.txt" : ".r.txt")).c_str(), "w")) {
                    for (std::size_t i = 0; i < n; ++i) {
                        std::fprintf(f, "%.5f %.5f %.5f %.4f %.4f %.4f %.5f %.5f %.3f\n", at[i].x, at[i].y, at[i].z, normal[i].x, normal[i].y, normal[i].z, 0.0f, 0.0f,
                                     side.points[i].soft);
                    }
                    std::fclose(f);
                }
            }
            continue;
        }
        // 4. THE RIM: a cone over the skin's own graph from every pressed point — no point deeper
        // than a neighbour's depth less @p slope a unit of the skin between them (and, @p capped,
        // than the skin there can dent).
        const auto cone = [&](std::vector<float>& field, float slope, bool capped) {
            field = need;
            std::priority_queue<std::pair<float, uint32_t>> open;
            for (std::size_t i = 0; i < n; ++i) {
                if (field[i] > kNoDent) {
                    open.push({field[i], static_cast<uint32_t>(i)});
                }
            }
            while (!open.empty()) {
                const auto [h, i] = open.top();
                open.pop();
                if (h < field[i]) {
                    continue;
                }
                for (uint32_t e = side.nbrStart[i]; e < side.nbrStart[i + 1]; ++e) {
                    const uint32_t j = side.nbr[e];
                    float          c = h - slope * glm::length(at[i] - at[j]);
                    if (capped) {
                        c = std::min(c, cap[j]);
                    }
                    if (c > field[j] + 1.0e-7f) {
                        field[j] = c;
                        open.push({c, j});
                    }
                }
            }
        };
        cone(depth, kRimSlope, true);
        // THE SWELL: what is pressed in goes somewhere — the flesh about a press rises a little
        // (the skin between two fingers stands up between them; a forearm lying on a breast has a
        // roll of it along each side). A ring, read off a WIDER cone from the same presses: its
        // excess over the dent's, kSwell of it, peaking where the dent ends and gone where the wide
        // cone is — never shallower than a limb asks where one presses.
        if (kSwell > 0.0f) {
            cone(next, kSwellSlope, false);
            for (std::size_t i = 0; i < n; ++i) {
                depth[i] = std::max(need[i], depth[i] - kSwell * (next[i] - depth[i]));
            }
        }
        // ... and passes of smoothing that round its edges, never lifting a point off a limb nor
        // taking it past what the skin there can dent.
        const auto moved = [&](float h) { return std::abs(h) > kNoDent; };
        for (int pass = 0; pass < kSmoothPasses; ++pass) {
            next = depth;
            for (std::size_t i = 0; i < n; ++i) {
                const uint32_t first = side.nbrStart[i], last = side.nbrStart[i + 1];
                if (last == first) {
                    continue;
                }
                float sum = 0.0f;
                bool  touched = moved(depth[i]);
                for (uint32_t e = first; e < last; ++e) {
                    sum += depth[side.nbr[e]];
                    touched = touched || moved(depth[side.nbr[e]]);
                }
                if (!touched) {
                    continue;
                }
                const float mean = sum / static_cast<float>(last - first);
                next[i] = std::min(std::max(need[i], 0.5f * depth[i] + 0.5f * mean), cap[i]);
            }
            depth.swap(next);
        }
        // (The swell never rises INTO a limb: a point that would comes up only as far as the limb's
        // skin less the lie-off, or not at all.)
        for (std::size_t i = 0; i < n; ++i) {
            if (depth[i] < -kNoDent) {
                const float d = distanceAt(i, at[i] - normal[i] * depth[i]);
                if (d < kLieOff) {
                    depth[i] = std::min(0.0f, depth[i] + (kLieOff - d));
                }
            }
        }
        // THE FLOW (2026-12-06; the user, with a full breast lifted on a hand: "the deformation still
        // has a small gap between the breast and hand ... a hand or arm coming up from underneath
        // should cause the breast to sort of flow over the hand"): soft flesh beside a limb that
        // presses on it is not held off it — it settles onto it, a heavy breast over the hand that
        // holds it up. The skin near a PRESSING part (`presses`), facing it, within `band` of its
        // skin, is drawn toward it: all the way to the lie-off near the limb (within kFlowHold of
        // the band), less and less beyond, to nothing at the band — the more readily the more the
        // limb is BELOW it (the flesh falls onto a support; it is held to a limb above or beside it
        // by kFlowAbove); then smoothed over the skin, and never drawn into a limb.
        thread_local std::vector<glm::vec3> pull, pullNext;
        thread_local std::vector<float>     along; // (how far over the skin each point lies from where a pressing part touches it)
        thread_local std::vector<uint32_t>  alongFrom; // (the trace's: the seed each point's `along` is measured from)
        thread_local std::vector<float>     seedStart; // (the trace's: where each seed starts, or -1)
        pull.assign(n, glm::vec3(0.0f));
        float flowMost = 0.0f;
        if (flows) {
            // THE FLOW SPREADS FROM THE CONTACT, OVER THE SKIN: skin a part touches (or, pushed,
            // all but touches) settles onto it, and the skin beside that less and less the further
            // it lies from it along the skin — never a patch of skin that merely comes near the limb
            // somewhere else (read by its distance to the limb alone, the underside's curve away
            // from a forearm was drawn down onto it in a notch with a crease above it).
            along.assign(n, 1.0e9f);
            alongFrom.assign(n, 0xffffffffu);
            seedStart.assign(n, -1.0f);
            const float spreadGone = kFlowSpreadGone * band;
            std::priority_queue<std::pair<float, uint32_t>> open; // (by -distance: the nearest first)
            for (std::size_t i = 0; i < n; ++i) {
                const int which = whichAt[i];
                if (side.points[i].soft <= 0.0f) {
                    continue;
                }
                if (kSwitches) {
                    if (which < 0 || presses[static_cast<std::size_t>(which)] <= 0.0f) {
                        continue;
                    }
                    if (d0At[i] < seedGap || depth[i] > kNoDent) {
                        along[i] = 0.0f;
                        open.push({0.0f, static_cast<uint32_t>(i)});
                    }
                    continue;
                }
                // (A point beyond the seed gap starts that much further along — at the ramp's end as
                // far as the flow reaches, where it counts for nothing — so the flow comes and goes
                // with the limb's nearness, never at a line. A dented point by where the dent took it:
                // seeded outright, the rim's every point was a seed at distance 0 by a hair of depth,
                // and the skin's distance from the contact jumped 15-20 mm between frames.)
                // EVERY PART THAT PRESSES counts, by how much it presses (`presses`): tied to the
                // point's nearest part alone, a point between the forearm and the hand was a seed or
                // none as the nearer of the two changed from frame to frame.
                const glm::vec3 there = at[i] - normal[i] * depth[i];
                float           seeded = 0.0f;
                for (const int j : near) {
                    // (By the part's touch, not its press: kFlowSeedEngage.)
                    const float by = (kFlowSeedsByPress || distant)
                                         ? presses[static_cast<std::size_t>(j)]
                                         : (presses[static_cast<std::size_t>(j)] > 0.0f
                                                ? glm::smoothstep(0.0f, std::max(kFlowSeedEngage, 1.0e-4f), kLieOff - partNearest[static_cast<std::size_t>(j)])
                                                : 0.0f);
                    if (by <= seeded) {
                        continue;
                    }
                    const float beyond = std::max(0.0f, partDistance(i, j, there) - seedGap);
                    if (beyond < seedRamp) {
                        seeded = std::max(seeded, by * (1.0f - beyond / seedRamp));
                    }
                }
                if (seeded > 0.0f) {
                    const float start = spreadGone * (1.0f - seeded);
                    seedStart[i] = start;
                    if (start < along[i]) {
                        along[i] = start;
                        alongFrom[i] = static_cast<uint32_t>(i);
                        open.push({-start, static_cast<uint32_t>(i)});
                    }
                }
            }
            while (!open.empty()) {
                const auto [negative, i] = open.top();
                open.pop();
                if (-negative > along[i]) {
                    continue;
                }
                for (uint32_t e = side.nbrStart[i]; e < side.nbrStart[i + 1]; ++e) {
                    const uint32_t j = side.nbr[e];
                    const float    c = along[i] + glm::length(at[i] - at[j]);
                    if (c < along[j] && c < spreadGone) {
                        along[j] = c;
                        alongFrom[j] = alongFrom[i];
                        open.push({-c, j});
                    }
                }
            }
            const glm::vec3 down(0.0f, -1.0f, 0.0f);
            for (std::size_t i = 0; i < n; ++i) {
                if (side.points[i].soft <= 0.0f || (kSwitches && depth[i] > kNoDent) || along[i] >= spreadGone) {
                    continue; // (a dented point lies on the limb already; one far from the contact stays)
                }
                const glm::vec3 p = at[i] - normal[i] * depth[i];
                const float     spread = 1.0f - glm::smoothstep(kFlowSpreadHold * band, spreadGone, along[i]);
                // (Toward each part that presses, by how far it is, how it faces the skin, how far
                // below, and how much it presses — the parts' pulls blended by their sizes, so that
                // where two are about as near the pull turns from one to the other by degrees.)
                const auto pullTo = [&](int j, glm::vec3& toward) -> float {
                    const float d = partDistance(i, j, p);
                    if (d <= kLieOff || d >= band) {
                        return 0.0f;
                    }
                    glm::vec3 grad(0.0f);
                    for (int k = 0; k < 3; ++k) {
                        glm::vec3 h(0.0f);
                        h[k] = kFlowProbeWide;
                        grad[k] = partDistance(i, j, p + h) - partDistance(i, j, p - h);
                    }
                    const float gl = glm::length(grad);
                    if (gl < 1.0e-9f) {
                        return 0.0f;
                    }
                    toward = -grad / gl;
                    const float facing = glm::smoothstep(kFlowFacing - kFlowFacingBand, kFlowFacing + kFlowFacingBand, glm::dot(normal[i], toward));
                    const float below = glm::mix(kFlowAbove, 1.0f, glm::smoothstep(kFlowBelowFrom, kFlowBelowFull, glm::dot(toward, down)));
                    return (d - kLieOff) * (1.0f - glm::smoothstep(kFlowHold * band, band, d)) * facing * below * presses[static_cast<std::size_t>(j)];
                };
                if (!kSwitches) {
                    glm::vec3 sum(0.0f);
                    float     weight = 0.0f;
                    for (const int j : near) {
                        glm::vec3   toward(0.0f);
                        const float a = presses[static_cast<std::size_t>(j)] > 0.0f ? pullTo(j, toward) : 0.0f;
                        if (a > 0.0f) {
                            sum += toward * (a * a);
                            weight += a;
                        }
                    }
                    if (weight > 0.0f) {
                        pull[i] = sum / weight * (spread * flowShare * side.points[i].soft);
                    }
                    continue;
                }
                int             which = -1;
                const float     d = nearestAt(i, p, &which);
                if (which < 0 || presses[static_cast<std::size_t>(which)] <= 0.0f || d <= kLieOff || d >= band) {
                    continue;
                }
                glm::vec3 grad(0.0f);
                for (int k = 0; k < 3; ++k) {
                    glm::vec3 h(0.0f);
                    h[k] = kFlowProbe;
                    grad[k] = partDistance(i, which, p + h) - partDistance(i, which, p - h);
                }
                const float gl = glm::length(grad);
                if (gl < 1.0e-9f) {
                    continue;
                }
                const glm::vec3 toward = -grad / gl;
                const float facing = kSwitches ? (glm::dot(normal[i], toward) < kFlowFacing ? 0.0f : 1.0f)
                                               : glm::smoothstep(kFlowFacing - kFlowFacingBand, kFlowFacing + kFlowFacingBand, glm::dot(normal[i], toward));
                if (facing <= 0.0f) {
                    continue; // (the limb is not in front of this skin: nothing to settle onto)
                }
                const float amount = (d - kLieOff) * (1.0f - glm::smoothstep(kFlowHold * band, band, d)) *
                                     (1.0f - glm::smoothstep(kFlowSpreadHold * band, spreadGone, along[i])) * flowShare;
                const float below = glm::mix(kFlowAbove, 1.0f, glm::smoothstep(kFlowBelowFrom, kFlowBelowFull, glm::dot(toward, down)));
                pull[i] = toward * (amount * side.points[i].soft * below * facing * presses[static_cast<std::size_t>(which)]);
            }
            const auto pulled = [&](std::size_t i) { return glm::dot(pull[i], pull[i]) > kNoDent * kNoDent; };
            for (int pass = 0; pass < kFlowSmoothPasses; ++pass) {
                pullNext = pull;
                for (std::size_t i = 0; i < n; ++i) {
                    const uint32_t first = side.nbrStart[i], last = side.nbrStart[i + 1];
                    if (last == first) {
                        continue;
                    }
                    glm::vec3 sum(0.0f);
                    bool      touched = pulled(i);
                    for (uint32_t e = first; e < last; ++e) {
                        sum += pull[side.nbr[e]];
                        touched = touched || pulled(side.nbr[e]);
                    }
                    if (touched && side.points[i].soft > 0.0f) {
                        pullNext[i] = 0.5f * pull[i] + 0.5f * sum / static_cast<float>(last - first);
                    }
                }
                pull.swap(pullNext);
            }
            // (... never into a limb: a point the smoothing took in comes back out along its pull.)
            for (std::size_t i = 0; i < n; ++i) {
                if (!pulled(i)) {
                    continue;
                }
                const glm::vec3 p = at[i] - normal[i] * depth[i];
                float           scale = 1.0f;
                if (kSwitches) {
                    for (int step = 0; step < 6 && distanceAt(i, p + pull[i] * scale) < kLieOff; ++step) {
                        scale *= 0.5f;
                    }
                    if (distanceAt(i, p + pull[i] * scale) < kLieOff) {
                        scale = 0.0f;
                    }
                } else if (distanceAt(i, p + pull[i]) < kLieOff) {
                    // (The most of the pull that keeps it off the limb, found by halving the
                    // interval: halved as steps it went 1, 1/2, 1/4 … from frame to frame.)
                    float keep = 0.0f, over = 1.0f;
                    for (int step = 0; step < 10; ++step) {
                        const float mid = 0.5f * (keep + over);
                        (distanceAt(i, p + pull[i] * mid) < kLieOff ? over : keep) = mid;
                    }
                    scale = keep;
                }
                pull[i] *= scale;
                flowMost = std::max(flowMost, glm::length(pull[i]));
            }
        }
        const auto moveOf = [&](std::size_t i) { return pull[i] - normal[i] * depth[i]; };
        // WHAT IS LEFT THROUGH: at every point a limb's skin reached, how deep it still stands in
        // the skin as dented — read after the rim, which also takes down the points the walk left
        // alone (a limb that meets the skin at a grazing angle, at a press's edge: going straight
        // in does not take the skin off it, its neighbours' dent does).
        for (const uint32_t i : inside) {
            through = std::max(through, -distanceAt(i, at[i] + moveOf(i)));
        }
        // 5. THE NORMALS turn as the dented surface turns; 6. both taken back to the bind.
        float deepest = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            deepest = std::max(deepest, depth[i]);
        }
        const auto faceSum = [&](std::size_t i, bool dented) {
            glm::vec3 sum(0.0f);
            for (uint32_t e = side.triStart[i]; e < side.triStart[i + 1]; ++e) {
                const glm::uvec3& t = side.tris[side.triOf[e]];
                const glm::vec3   a = dented ? at[t.x] + moveOf(t.x) : at[t.x];
                const glm::vec3   b = dented ? at[t.y] + moveOf(t.y) : at[t.y];
                const glm::vec3   c = dented ? at[t.z] + moveOf(t.z) : at[t.z];
                sum += glm::cross(b - a, c - a);
            }
            return sum;
        };
        bool       wrote = false;
        bool       differs = false; // (a value written that is not the one there: only then is the buffer uploaded again)
        const auto shifted = [&](std::size_t i) { return moved(depth[i]) || glm::dot(pull[i], pull[i]) > kNoDent * kNoDent; };
        for (std::size_t i = 0; i < n; ++i) {
            bool near2 = shifted(i);
            for (uint32_t e = side.nbrStart[i]; e < side.nbrStart[i + 1] && !near2; ++e) {
                near2 = shifted(side.nbr[e]);
            }
            glm::vec4& posOut = values[2 * (side.firstSlot + i)];
            glm::vec4& nrmOut = values[2 * (side.firstSlot + i) + 1];
            if (!near2) {
                if (posOut != glm::vec4(0.0f) || nrmOut != glm::vec4(0.0f)) {
                    posOut = nrmOut = glm::vec4(0.0f);
                    differs = true;
                }
                continue;
            }
            const glm::vec3 move = moveOf(i);
            glm::vec3       turned = normal[i];
            const glm::vec3 before = faceSum(i, false), after = faceSum(i, true);
            const float     lb = glm::length(before), la = glm::length(after);
            if (lb > 1.0e-14f && la > 1.0e-14f) {
                // (The least rotation taking the one onto the other — Rodrigues with k = a x b:
                // v' = v c + k x v + k (k . v) / (1 + c) — applied to the drawn normal.)
                const glm::vec3 a = before / lb, b = after / la;
                const glm::vec3 k = glm::cross(a, b);
                const float     c = glm::dot(a, b);
                if (c > -0.99f) {
                    const glm::vec3& v = normal[i];
                    turned = glm::normalize(v * c + glm::cross(k, v) + k * (glm::dot(k, v) / (1.0f + c)));
                }
            }
            glm::vec3 bindMove(0.0f), bindNormal(0.0f);
            if (linearSkinning) {
                // (A blend of joints that cancels — a vertex weighted across a fold turned right
                // over — has no inverse: such a point takes its dent as it is.)
                const glm::mat3 back = std::abs(glm::determinant(linear[i])) > 1.0e-6f ? glm::inverse(linear[i]) : glm::mat3(1.0f);
                bindMove = back * move;
                bindNormal = back * turned;
            } else {
                const glm::vec4 conj(-real[i].x, -real[i].y, -real[i].z, real[i].w);
                bindMove = cpuskin::quatRotate(conj, move);
                bindNormal = cpuskin::quatRotate(conj, turned);
            }
            const float bl = glm::length(bindNormal);
            const float sl = glm::length(bindSum[i]);
            // (The shader normalizes bind normal + every delta: this delta makes that sum the
            // turned normal's direction at the length of the sum it is added to.)
            const glm::vec3 normalDelta = bl > 1.0e-12f ? bindNormal * (sl / bl) - bindSum[i] : glm::vec3(0.0f);
            const glm::vec4 newPos(bindMove, 0.0f), newNrm(normalDelta, 0.0f);
            if (newPos != posOut || newNrm != nrmOut) {
                posOut = newPos;
                nrmOut = newNrm;
                differs = true;
            }
            wrote = true;
        }
        side.dented = wrote;
        changed = changed || differs;
        motion([&](std::size_t i) {
            bool near2 = shifted(i);
            for (uint32_t e = side.nbrStart[i]; e < side.nbrStart[i + 1] && !near2; ++e) {
                near2 = shifted(side.nbr[e]);
            }
            return near2 ? moveOf(i) : glm::vec3(0.0f);
        });
        if (kMotionTrace && motionWorst < n) {
            const std::size_t i = motionWorst;
            std::fprintf(stderr, "[breast-motion]   worst point %zu: d0 %.2f mm, need %.2f, depth %.2f, pull %.2f mm, along %.1f mm, soft %.2f\n", i,
                         1000.0f * d0At[i], 1000.0f * need[i], 1000.0f * depth[i], 1000.0f * glm::length(pull[i]),
                         flows && i < along.size() ? 1000.0f * along[i] : -1.0f, side.points[i].soft);
        }
        if (static const char* watch = std::getenv("POSESTUDIO_BREAST_DENT_WATCH"); kMotionTrace && watch != nullptr && s == 0) {
            const std::size_t i = static_cast<std::size_t>(std::atoi(watch));
            if (const char* comma = std::strchr(watch, ','); comma != nullptr && flows) {
                const std::size_t k = static_cast<std::size_t>(std::atoi(comma + 1));
                if (k < n) {
                    std::fprintf(stderr, "[breast-watch]   also %zu: d0 %.2f depth %.2f need %.2f seedStart %.1f along %.1f dented-distance %.2f\n", k, 1000.0f * d0At[k], 1000.0f * depth[k], 1000.0f * need[k], 1000.0f * seedStart[k], 1000.0f * along[k], 1000.0f * distanceAt(k, at[k] - normal[k] * depth[k]));
                    // (Each near part's reading along the point's normal, -6 .. +6 mm: the field's profile across the skin.)
                    for (const int j : near) {
                        std::fprintf(stderr, "[breast-watch]     %-14s", armature.boneName(static_cast<std::size_t>(skins[static_cast<std::size_t>(j)].bone)).c_str());
                        for (int step = -6; step <= 6; step += 2) {
                            std::fprintf(stderr, " %7.2f", 1000.0f * partDistance(k, j, at[k] - normal[k] * (0.001f * static_cast<float>(step))));
                        }
                        const Armature::DentSkin& part = skins[static_cast<std::size_t>(j)];
                        if (part.field != nullptr) {
                            const glm::vec3 local = part.toBone * (at[k] - part.joint);
                            float           raw = -1.0f, sd = 0.0f, validity = -1.0f, slope = 0.0f;
                            glm::vec3       grad(0.0f);
                            const bool      inGrid = part.field->distanceAt(local, raw);
                            const bool      sampled = part.field->sample(local, sd, grad, validity, slope);
                            std::fprintf(stderr, "   | grid %d raw %.2f sampled %d validity %.2f outside the box %.2f", inGrid ? 1 : 0, 1000.0f * raw, sampled ? 1 : 0,
                                         validity, 1000.0f * part.field->outsideBy(local));
                        }
                        std::fprintf(stderr, "\n");
                    }
                }
            }
            if (i < n) {
                float pressSum = 0.0f;
                int   seeds = 0;
                for (std::size_t k = 0; k < skins.size(); ++k) {
                    pressSum += presses[k];
                }
                for (std::size_t k = 0; flows && k < n; ++k) {
                    seeds += along[k] < 0.5f * kFlowSpreadGone * band ? 1 : 0;
                }
                if (flows && alongFrom[i] < n) {
                    const std::size_t k = alongFrom[i];
                    std::fprintf(stderr, "[breast-watch]   from seed %zu: along %.1f d0 %.2f depth %.2f need %.2f dented-distance %.2f\n", k, 1000.0f * along[k], 1000.0f * d0At[k],
                                 1000.0f * depth[k], 1000.0f * need[k], 1000.0f * distanceAt(k, at[k] - normal[k] * depth[k]));
                }
                std::fprintf(stderr, "[breast-watch] %zu: d0 %.2f depth %.2f along %.1f pull %.2f | seedGap %.2f ramp %.2f presses %.2f seeds %d flows %d\n", i, 1000.0f * d0At[i],
                             1000.0f * depth[i], flows ? 1000.0f * along[i] : -1.0f, 1000.0f * glm::length(pull[i]), 1000.0f * seedGap, 1000.0f * seedRamp, pressSum,
                             seeds, flows ? 1 : 0);
                if (whichAt[i] >= 0) {
                    const Armature::DentSkin& part = skins[static_cast<std::size_t>(whichAt[i])];
                    const int                 chest = armature.breastChestBone(s);
                    const glm::mat4           toChest = chest >= 0 ? glm::inverse(armature.poseGlobal(static_cast<std::size_t>(chest))) : glm::mat4(1.0f);
                    const glm::vec3           joint = glm::vec3(toChest * glm::vec4(part.joint, 1.0f));
                    const glm::vec3           here = glm::vec3(toChest * glm::vec4(at[i], 1.0f));
                    std::fprintf(stderr, "[breast-watch]   nearest part %s (%s): joint %.1f %.1f %.1f, point %.1f %.1f %.1f mm (chest frame), parts near %zu\n",
                                 armature.boneName(static_cast<std::size_t>(part.bone)).c_str(), part.field != nullptr ? "field" : "finger", 1000.0f * joint.x,
                                 1000.0f * joint.y, 1000.0f * joint.z, 1000.0f * here.x, 1000.0f * here.y, 1000.0f * here.z, near.size());
                }
            }
        }
        armature.setBreastDentReading(s, gap, deepest, through);
        if (const char* dump = kDumpPrefix) {
            // (The diagnosis: every point of the last reading that dents — place, normal, how far
            // the limb asked, how far it went — for a plot of the dent's shape.)
            if (std::FILE* f = std::fopen((std::string(dump) + (s == 0 ? ".l.txt" : ".r.txt")).c_str(), "w")) {
                for (std::size_t i = 0; i < n; ++i) {
                    std::fprintf(f, "%.5f %.5f %.5f %.4f %.4f %.4f %.5f %.5f %.3f\n", at[i].x, at[i].y, at[i].z, normal[i].x, normal[i].y, normal[i].z,
                                 need[i], depth[i], side.points[i].soft);
                }
                std::fclose(f);
            }
        }
        if (kTrace) {
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            std::fprintf(stderr, "[breast-dent] %s: %zu points, %zu parts near; gap %.1f mm, dent %.1f mm (most %.1f), flow %.1f mm, %.1f mm left through; nearest %s; %.2f ms\n",
                         s == 0 ? "L" : "R", n, near.size(), gap * 1000.0f, deepest * 1000.0f, most * 1000.0f, flowMost * 1000.0f, through * 1000.0f,
                         gapPart >= 0 ? armature.boneName(static_cast<std::size_t>(skins[static_cast<std::size_t>(gapPart)].bone)).c_str() : "-", ms);
        }
    }
    return changed;
}

} // namespace pose
