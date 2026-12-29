// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairbuild.h
 * @brief THE HAIR, WHAT IS BUILT (hair.h has the map and the steps in words): a figure's hair
 *        cards read, grouped into locks, a GUIDE chain per lock, and where each vertex of a card
 *        goes — or, for hair a file hangs from chains of bones of its own (a VRM avatar's spring
 *        bones), a guide per chain and its vertices bound by the weights the file gave the chain's
 *        bones — made once, at import, by buildGuides. Qt-free (std + GLM).
 *
 * Read by the Model (scene/modelhair.cpp: which zones are hair, the build, the vertices bound),
 * by the Armature (the guides it simulates: hairsim.h) and by the check (tools/hair).
 */

#ifndef HAIRBUILD_H
#define HAIRBUILD_H

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace pose::hair {

// --- What reads as hair (haircards.cpp) ---------------------------------------------------------

/// Whether a zone's NAME reads as hair: one of its words (split at anything that is not a letter,
/// and where a lower-case letter meets an upper-case one) is a word for hair, and none is a word
/// for what lies beside it (eyelashes, eyebrows, the scalp, a beard).
bool nameIsHair(const std::string& name);
/// Whether a name reads as something worn IN the hair, not a hairstyle: one of its words is a clip,
/// a band, a pin, a tie, a comb ("Hair Clip", "Hairband", "Hair Sticks"). Such a thing goes on
/// BESIDE the hairstyle a figure wears; read as a hairstyle, it took her hair off in its place.
bool nameIsHairAccessory(const std::string& name);
/// Whether a name reads as a BRAID — hair bound into a rope: one of its words is a braid, a plait or
/// a dreadlock ("braid1-07", "Left Plait", "Dreads"). What hairropes.h reads of a chain of bones.
bool nameIsBraid(const std::string& name);

/// One hair zone as the builder reads it (bind space; the model's own).
struct MeshIn {
    const std::vector<glm::vec3>*     positions = nullptr;
    const std::vector<glm::vec2>*     uvs = nullptr;
    const std::vector<std::uint32_t>* indices = nullptr;
    /// A CHAIN ZONE (hair a file hangs from chains of bones of its own: BuildInput::chains): per
    /// vertex the four bones the file weighted it to, and their weights. Null for a CARD zone.
    const std::vector<glm::uvec4>*    bones = nullptr;
    const std::vector<glm::vec4>*     weights = nullptr;
    /// With bones given: false — a chain zone, never read as cards; true — a zone of a hairstyle
    /// that has ROPES (hairropes.h) beside its loose hair: it IS read as cards, and the cards a
    /// chain's bones carry (a braid's links), with whatever of the zone is no card, hang from that
    /// chain while the other cards are grouped into locks as ever.
    bool                              cardsToo = false;
};

/// Whether a zone is made of CARDS: eight strips or more (connected pieces longer than they are
/// wide along the texture's v), holding at least half its vertices. A solid hair shell is not:
/// it keeps its own skin, and is skin the body's collision reads.
bool isCardZone(const MeshIn& mesh);

// --- What buildGuides reads and makes (hairbuild.cpp) -------------------------------------------

/// One CHAIN of bones a file hangs hair from (a VRM avatar's spring bones: ModelSpringChain).
struct ChainIn {
    std::vector<int>       bones;  ///< The model's bones, root first: each the parent of the next.
    /// Where each bone's joint lies (bind space), root first — and, when the file marked where the
    /// last bone ends, that tip after them (then one more than the bones).
    std::vector<glm::vec3> joints;
    glm::vec3              above{0.0f}; ///< The joint of the bone the root hangs from (the way a chain of one bone points).
    /// A ROPE (hairropes.h: a braid's chain): its guide is Guide::rope — the hair on it keeps the
    /// rope's own thickness from the body.
    bool                   rope = false;
};

/// What buildGuides reads.
struct BuildInput {
    std::vector<MeshIn>    meshes;
    std::vector<ChainIn>   chains;      ///< The chains the chain zones hang from (empty: cards alone).
    std::vector<glm::vec3> headSkin;    ///< The head's skin (bind space): its points, scalp and face.
    glm::vec3              headJoint{0.0f};
    float                  sizeScale = 1.0f; ///< The figure's size against the reference.
};

/// The fixed directions a node's spread is kept along (the faces, edges and corners of a cube).
constexpr int kSpreadDirections = 26;

/// One guide chain: nodes root first, a node every `spacing` metres along the lock.
struct Guide {
    std::vector<glm::vec3> rest;  ///< The nodes as modelled (bind space).
    std::vector<float>     held;  ///< Per node: 1 = rides the head rigidly, 0 = free; never rises along the chain.
    std::vector<int>       cards; ///< The cards of this lock (their index in buildGuides' numbering of the cards read).
    float                  spacing = 0.02f;
    int                    firstJoint = -1; ///< Segment 0's hair joint, or -1: a guide held whole needs none.
    /// Per node: where its cards stand ACROSS the lock (bind space, from the centreline at their
    /// own place along it), as the extreme offsets along kSpreadDirections fixed directions — the
    /// cross-section a lock lies flat by (Sim's Section), and what keeps the lock's cards, not only
    /// its centreline, off the floor (Sim::cardReach).
    std::vector<std::vector<glm::vec3>> spread;
    /// A ROPE: a braid, a plait, a dreadlock — hair bound into one body that hangs as a rope does.
    /// Every vertex on it stands rigidly round the guide, so its nodes keep the rope's own radius
    /// from the body (Armature::setHair), where a lock's keep a centimetre at most.
    bool                   rope = false;
    bool                   free() const { return firstJoint >= 0; }
};

/// A Binding's joint that names THE HEAD itself: the vertex rides the head rigidly (a lock held
/// whole — short hair is the head's, whatever bones the file weighted it to).
constexpr std::int32_t kBindToHead = -2;

/// The most joints one vertex of a hair zone hangs from: a card's three (its segment, the one
/// before and the one after — the head in place of a segment before the first), a chain's vertex up
/// to four (its segment and a neighbour, a second chain's share, and the head's share the file gave
/// it).
constexpr int kBindSlots = 4;

/// Where one vertex of a hair zone goes: up to kBindSlots joints and their weights. Slot 0 of -1
/// means none — the vertex keeps the skin its file gave it; an unused slot is -1 with weight 0.
struct Binding {
    std::int32_t joint[kBindSlots] = {-1, -1, -1, -1}; ///< Hair joints (0-based), kBindToHead, or -1.
    float        weight[kBindSlots] = {0.0f, 0.0f, 0.0f, 0.0f};
};

/// The built hair.
struct Build {
    std::vector<Guide>                guides;
    int                               jointCount = 0; ///< Hair joints in all (segments of free guides).
    std::vector<std::vector<Binding>> bindings;       ///< Per mesh of the input, per vertex.
    // The report (the import's log line and the scripts' metrics).
    int              cards = 0;
    int              tubeRopes = 0;   ///< Ropes read from the hair's own shape (hairbraids.cpp: braids modelled as tubes).
    int              riders = 0;      ///< Cards that ride a guide that hangs where they lie (flyaways, tufts, beads read as cards).
    int              solidRiders = 0; ///< Solid pieces that ride one (hair ties, beads).
    /// STRAY hair: the vertices handed in that stand more than 10 cm (times the figure's size) from
    /// the head's skin and hang from NOTHING — they ride the head, or keep the skin their file gave
    /// them. What a braid that falls apart is made of: its links left in the air as the head turns.
    int              strayVertices = 0;
    int              chains = 0;      ///< Chains made into guides (BuildInput::chains that were long enough).
    int              freeNodes = 0;
    int              heldGuides = 0;  ///< Guides held whole (no joints).
    float            longest = 0.0f;  ///< The longest guide (m).
    std::vector<int> rootAtMin;       ///< Per mesh: 1 = its cards' roots are at the low v, 0 = at the high v, -1 = no cards.
    int              rootsOwn = 0;    ///< Cards whose own two ends chose the other root than their zone's vote.
};

/// Builds the guides of @p in's hair zones (hair.h's steps 1-5): its card zones' locks and its
/// chain zones' chains. Never throws for a mesh it cannot read: such a zone binds nothing and keeps
/// its own skin.
Build buildGuides(const BuildInput& in);

} // namespace pose::hair

#endif // HAIRBUILD_H
