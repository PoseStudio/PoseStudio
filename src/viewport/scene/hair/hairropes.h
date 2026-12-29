// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairropes.h
 * @brief THE HAIR, ROPES: which of a fitted hairstyle's own chains of bones carry a BRAID — hair
 *        bound into one body that hangs as a rope does. Qt-free (std + GLM); hair.h is the map.
 *
 * WHY. A braid is not loose hair. Most are modelled as a string of short LINKS — strips a few
 * centimetres long, one after the other down the braid — or as a woven tube, with a tie and a tuft
 * at the end. None of that grows from the scalp, and read as loose hair it fell apart: a link is a
 * lock shorter than a hand, which "rides the head" (short hair is the head's), so with her head
 * bowed the links stayed behind in the air in the row they were modelled in, half a metre from
 * the head they were riding.
 *
 * WHAT TELLS A BRAID. A hairstyle made to be fitted carries bones of its own beside the figure's.
 * Most are posing handles: one to four bones a section, each carrying a broad sheet of hair (read
 * on a library: 5 to 12 cm about the bones' line). A braid's are different: a chain of bones down
 * the braid, and everything they carry lies in a THIN TUBE about that chain. findRopeChains reads
 * exactly that — each unbranched chain of the hair's own bones, the vertices its bones carry
 * most, and how far those stand from the chain's line:
 *
 *   - three bones or more, at least kRopeLeastLength long, carrying kRopeLeastVertices or more;
 *   - nine tenths of what it carries within kRopeThin of its line — or, where a bone of the chain
 *     or the zone it carries most is NAMED for a braid (nameIsBraid), within kRopeThinNamed: a
 *     thick plait is as wide as a loose pigtail, and only its name says which it is;
 *   - at least kRopeSlender times as long as that radius.
 *
 * The caller (scene/modelhair.cpp's findHairRopes) hands each rope to the builder as a chain the
 * hair hangs from (hairchains.cpp: a guide along the chain, and every vertex its bones carry bound
 * to it where it lies — so the braid moves as one body and keeps its shape), marked Guide::rope.
 */

#ifndef HAIRROPES_H
#define HAIRROPES_H

#include "hairbuild.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace pose::hair {

/// What findRopeChains reads of a fitted hairstyle (bind space; the model's own).
struct RopeInput {
    std::vector<int>         parent;       ///< Per bone: its parent's index, or -1.
    std::vector<glm::vec3>   joint;        ///< Per bone: where its joint lies.
    std::vector<std::string> name;         ///< Per bone.
    std::size_t              firstOwn = 0; ///< The bones before this one are the figure's; from it on, the hair's own.
    /// Every zone of the hairstyle: its places, and per vertex its four bones and their weights
    /// (uvs and indices are not read), with the zone's name beside it.
    std::vector<MeshIn>      meshes;
    std::vector<std::string> meshNames;
    float                    sizeScale = 1.0f; ///< The figure's size against the reference.
};

/// One chain of the hair's own bones that carries a rope.
struct RopeChain {
    std::vector<int> bones;         ///< Root first: each the parent of the next.
    float            length = 0.0f; ///< Along its joints, and on to where its last bone's vertices reach (m).
    float            radius = 0.0f; ///< Nine tenths of what it carries lie within this of its line (m).
    int              vertices = 0;  ///< The vertices its bones carry most.
    bool             named = false; ///< A bone of it, or the zone it carries most, is named for a braid.
};

/// The chains of @p in's own bones that carry ROPES (the file comment's test), in the order of
/// their first bones. POSESTUDIO_HAIR_ROPE_TRACE=1 prints every chain read and why it is or is no rope.
std::vector<RopeChain> findRopeChains(const RopeInput& in);

} // namespace pose::hair

#endif // HAIRROPES_H
