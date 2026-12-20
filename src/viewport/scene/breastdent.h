// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file breastdent.h
 * @brief THE DENT (2026-12-05): where a limb presses a breast, the breast's DRAWN skin is read
 *        against the limb's own skin, the skin under the limb is pushed in to lie on it, and the
 *        skin about it follows in a smooth rim — an impression of the hand, the finger, the
 *        forearm — drawn through the corrective blend (CorrectiveKind::Dent).
 *
 * WHY A DENT, AND WHY HERE. A breast under a limb was moved out of the way and squashed as a
 * whole (armaturebreastcontact.cpp, armaturebreastsquash.cpp) — one mass, one strain: nothing in
 * it could take the SHAPE of what pressed on it, and a fingertip was simply let sink in. The dent
 * is the local half of a soft body's answer: computed on the skin as it is drawn — the breast's
 * vertices, posed by the same arithmetic as the vertex stage (cpuskinning.h with the corrective
 * deltas: the mass's move, the squash, everything but the dent) — against the limbs' skin as posed
 * (the skin shell's fields, a finger as a capsule: Armature::breastDentSkins). So NOTHING DENTS
 * THAT IS NOT TOUCHED: a vertex moves only where a limb's skin reaches it, or in the rim about
 * such a place.
 *
 * THE READING, per breast, when the pose has moved (Model::uploadJointsIfDirty, and on demand for
 * a render's bake and the scripts' metrics):
 *   1. the breast's points posed (its render vertices welded by place: a UV seam's two copies are
 *      one point and move as one);
 *   2. each point's distance from the limbs' skin — the TRUE contact on the drawn skin (the
 *      reading's `gap`: the scripts' `breastgapl` / `breastgapr`);
 *   3. where a point stands in a limb, how far IN it must go to be off it, walked along its own
 *      inward normal (the skin is pushed straight in until the limb is behind it) — never further
 *      than the skin there can dent (its share of the breast's change of shape × the breast's
 *      deepest dent: Armature::breastDentMost); a point that going in does not take off the limb
 *      (a limb behind the skin, or one that meets it at a grazing angle) is not walked;
 *   4. THE RIM: no point of the dent stands deeper than its neighbours allow at kRimSlope (a cone
 *      laid out over the skin's own graph from the contact), then a few passes of smoothing that
 *      never lift a point off the limb — skin is a membrane, and is drawn down about a press;
 *      THE FLOW: skin beside a limb that presses the breast from BELOW, within reach of it, is drawn
 *      onto it — a heavy breast settles over the hand or the arm that holds it up rather than
 *      standing off it — spreading from where the limb touches over the skin (never a patch that
 *      merely comes near the limb elsewhere), the more the fuller the breast; and what a limb
 *      still stands in the skin AS DENTED, at every point it
 *      reached, is `through`;
 *   5. the normals turned as the dented surface turns (the rotation of each point's face-normal
 *      sum, before and after, applied to its drawn normal: no seam where the dent ends);
 *   6. the displacement and the normal taken back to the bind through the point's own skinning,
 *      which is what a corrective's delta is.
 * How much of a press a breast takes up by denting rather than moving is the Armature's
 * (breastDentShare: more the fuller it is); the contact moves the mass by the rest and leaves the
 * limb in the breast by the share — no more than half the deepest dent, and nothing of a limb
 * gone deep into the breast's body (armaturebreastcontact.cpp, kDentRoomShare) — and the dent
 * takes it up where it lies. From BELOW, on a large breast, its share is kDentUnderShare (0.3) and
 * the mass is LIFTED (the lift round of 2026-12-06: "a large breast held up from below will lift"),
 * the skin flowing over what holds it up (the flow, breastdent.cpp). Only where a Model draws the
 * dent (Armature::setBreastDentDrawn: where the corrective set carries its entries).
 *
 * POSESTUDIO_BREAST_NO_DENT=1 is the A/B (armaturebreastdent.cpp); POSESTUDIO_BREAST_DENT_TRACE=1
 * prints each reading that dents (points, the near parts, the gap, the deepest dent, what is left
 * through, the time it took); POSESTUDIO_BREAST_DENT_DUMP=<prefix> writes the last reading's
 * points; levers POSESTUDIO_BREAST_DENT_RIM (the rim's slope), POSESTUDIO_BREAST_DENT_SMOOTH (its
 * passes), POSESTUDIO_BREAST_DENT_SWELL / _SWELL_SLOPE (a ring about the press, off by default),
 * POSESTUDIO_BREAST_DENT_GAP (m: how far off the limb the dented skin lies); the flow's
 * POSESTUDIO_BREAST_NO_FLOW (the A/B), POSESTUDIO_BREAST_FLOW_REACH / _HOLD / _ABOVE / _SMOOTH /
 * _SEED / _SPREAD / _SPREAD_HOLD / _FULL_FROM / _FULL.
 * Qt-free (std + GLM).
 */

#ifndef BREASTDENT_H
#define BREASTDENT_H

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace pose {

class Armature;
class CorrectiveSet;
class Mesh;
struct ModelData;

class BreastDent {
public:
    /// Finds each breast's render vertices — those its skin takes the breast's change of shape by
    /// (Armature::breastSquashFieldAt) — welds them into points by place, and lays out their
    /// neighbours and triangles. At import, before the meshes upload: each vertex's slot rides in
    /// the vertex data as one corrective entry (vertexSlots()). @p armature has its breasts set up.
    /// A zone @p skipMesh marks (indexed as data.meshes: THE HAIR's card zones) has none.
    void build(const ModelData& data, const Armature& armature, uint32_t meshCount, const std::vector<char>* skipMesh = nullptr);
    bool     empty() const { return m_slotCount == 0; }
    uint32_t slotCount() const { return m_slotCount; }
    /// Per non-empty mesh (the Model's order): each dentable vertex with its slot.
    const std::vector<std::vector<std::pair<uint32_t, uint32_t>>>& vertexSlots() const { return m_vertexSlots; }

    /// THE READING (the file comment): when @p armature's pose has moved since the last one (or
    /// the points were found again: remap), the breasts' drawn skin is read against the limbs', and
    /// @p values (two vec4 a slot) are written. True when a value changed. @p correctives' weights
    /// must be current for the pose (CorrectiveSet::evaluateIfMoved). Hands @p armature what it read
    /// (setBreastDentReading).
    bool update(const std::vector<Mesh>& meshes, const CorrectiveSet& correctives, Armature& armature, bool linearSkinning,
                std::vector<glm::vec4>& values);

    /// THE POINTS FOUND AGAIN after a mesh's vertex list was rebuilt (Smooth by Angle on the
    /// Materials tab: Model::applySmoothing). A point names a render vertex by its index, and a
    /// rebuilt list orders, splits and merges vertices anew; each vertex still carries its slot (its
    /// corrective range is copied with it, byte for byte), so every point is given the first vertex
    /// found carrying its slot. A slot no vertex carries any more leaves its side unread (update
    /// guards every index too). The next update reads afresh.
    void remap(const std::vector<Mesh>& meshes, const CorrectiveSet& correctives);

private:
    struct Point {
        uint32_t mesh = 0;   ///< (the Model's non-empty mesh index)
        uint32_t vertex = 0; ///< A render vertex at the point (they all share its place and its slot).
        float    soft = 0.0f; ///< How much of the breast's dent the skin here takes (0 .. 1).
    };
    struct Side {
        std::vector<Point>      points;
        uint32_t                firstSlot = 0;
        std::vector<uint32_t>   nbrStart, nbr;   ///< Each point's neighbours (CSR).
        std::vector<glm::uvec3> tris;            ///< Triangles of three of its points.
        std::vector<uint32_t>   triStart, triOf; ///< Each point's triangles (CSR into tris).
        bool                    dented = false;  ///< The last reading wrote something not zero.
        bool                    lost = false;    ///< A point's slot is carried by no vertex any more (remap): the side is left unread.
        /// Each point's ALLOWANCES (CSR): a limb's part its skin sits against at bind (the bone)
        /// and how much nearer it may be read than it is — the sculpt is never dented.
        std::vector<uint32_t>              allowStart;
        std::vector<std::pair<int, float>> allow;
        /// (POSESTUDIO_BREAST_DENT_MOTION's: each point's place, dent and last steps at the last
        /// reading — how the drawn skin moves from one reading to the next.)
        std::vector<glm::vec3> motionAt, motionMove, motionAtStep, motionMoveStep;
    };
    Side                                                     m_sides[2];
    uint32_t                                                 m_slotCount = 0;
    std::vector<std::vector<std::pair<uint32_t, uint32_t>>> m_vertexSlots;
    std::uint64_t                                            m_skinVersion = ~std::uint64_t{0};
};

} // namespace pose

#endif // BREASTDENT_H
