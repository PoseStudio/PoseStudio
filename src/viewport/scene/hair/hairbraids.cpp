// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairbraids.cpp
 * @brief THE HAIR, BRAIDS READ FROM THEIR OWN SHAPE, AND WHAT RIDES THE HAIR (hair.h's steps 1b
 *        and 6; the declarations are hairbuild_detail.h's). Qt-free (std + GLM).
 *
 * WHY. Hair that hangs is hung from the head: a lock's root rides the head, a lock shorter than a
 * hand's width rides it whole, and a piece of a hairstyle that is no card keeps the skin its file
 * gave it. All three are right for hair that GROWS FROM THE SCALP and wrong for what does not:
 *
 *   - A BRAID modelled as a TUBE — one round, slender piece, or a string of them end to end with a
 *     bead between each two, or strands wound round each other — read as cards was grouped into
 *     locks with its neighbours (a guide that is the mean of five braids fanned round the head
 *     runs through the air between them), its lower pieces each hung from a root of their own that
 *     rides the head half a metre away. Posed, the braid came apart piece by piece.
 *   - A BEAD, a HAIR TIE, a FLYAWAY strand, the TUFT at a braid's end sit on hair that hangs. Riding
 *     the head, or the file's bones, they stayed in the air where the braid had been.
 *
 * WHAT STANDS.
 *   1b. TUBE ROPES (tubeRopes). A LINK is a piece whose cross-section is ROUND (sectionOf: across
 *       its own centreline it stands as far one way as the other, where a card stands across it
 *       one way alone) and that is slender. A card's centreline is its own; a piece that is no
 *       card (too large, no strip in its texture) is read by distance along its surface from one
 *       of its ends (pieceLine). Links that are the SAME STRAND — two copies of one tube in two
 *       zones, strands wound round each other — are one (sameStrand); strands that CONTINUE each
 *       other end to end are joined (joinEnds); and what is then long enough is a ROPE: one guide
 *       of its own (Guide::rope), never grouped with its neighbours, every vertex of its links
 *       bound where it lies along it.
 *   6.  RIDERS. A card that FLOATS (cardFloats: rooted well off the head's skin, or short and off
 *       it) rides the nearest guide that hangs there, if one is within reach (hairbuild.cpp's
 *       guidesFromCards finds it; bindRider binds it) — and a guide is carried on through a tuft
 *       that hangs from its tip. A small SOLID piece that nothing has bound, off the head and by a
 *       guide that hangs, rides that guide (bindSolidRiders).
 *   Hair with no tube and nothing that floats is built exactly as before.
 *
 *   THREE RULES OF A ROPE, each from a test hairstyle that broke without it (the constants say
 *   which): links of very different thickness are never one strand (a braid by a scarf); two ends
 *   that meet ON THE SCALP are a parting, never a continuation; and a rope that LIES ON THE HEAD
 *   for nearly all its length, or is COILED by it, is the head's own and rides it whole.
 *
 * LEVERS: POSESTUDIO_HAIR_NO_TUBE_ROPES=1, POSESTUDIO_HAIR_NO_RIDERS=1 (each the hair as before),
 * POSESTUDIO_HAIR_BRAID_ANY_RADII=1, POSESTUDIO_HAIR_BRAID_JOIN_ON_SCALP=1,
 * POSESTUDIO_HAIR_BRAID_ON_HEAD_HANGS=1 (each one rule off), POSESTUDIO_HAIR_TUBE_ROPE_LEAST=<m>,
 * POSESTUDIO_HAIR_BRAID_TRACE=1 (every link, strand, rope and what rides; =2 every piece read; =3 each
 * rope's line, point by point).
 */

#include "hairbuild.h"
#include "hairbuild_detail.h"

#include "envlever.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <cstdint>
#include <limits>
#include <memory>
#include <numeric>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace pose::hair::detail {

namespace {

const bool kNoTubeRopes = pose::envSet("POSESTUDIO_HAIR_NO_TUBE_ROPES");
const bool kNoRiders = pose::envSet("POSESTUDIO_HAIR_NO_RIDERS");
/// The A/Bs of three rules of the ropes (each the rope as first built): ends that meet on the
/// scalp joined like any other, links of any two thicknesses one strand, and no rope the head's
/// own however it lies on the head.
const bool kJoinOnScalpToo = pose::envSet("POSESTUDIO_HAIR_BRAID_JOIN_ON_SCALP");
const bool kAnyRadii = pose::envSet("POSESTUDIO_HAIR_BRAID_ANY_RADII");
const bool kOnHeadHangs = pose::envSet("POSESTUDIO_HAIR_BRAID_ON_HEAD_HANGS");
const int  kBraidTrace = pose::envIntOr("POSESTUDIO_HAIR_BRAID_TRACE", 0);

// --- What a link is (all lengths in metres at the reference figure's size) -------------------------

/// How round a link's cross-section is at the least: the lesser of the two ways it stands across
/// its centreline over the greater (1: a circle; a flat card: 0; a card cupped to a half pipe:
/// 0.43; the braids of a test hairstyle: 0.6 to 0.8).
constexpr float kTubeRound = 0.5f;
/// A link's least length, its least and most radius, and how slender it is at the least (its
/// length over its radius). A bead is round and short: no link.
constexpr float kLinkLeastLength = 0.03f;
constexpr float kLinkRadiusLeast = 0.0012f;
constexpr float kLinkRadiusMost = 0.045f;
constexpr float kLinkSlender = 5.0f;
/// The fewest vertices a card has that is a link (a tube has rings of them).
constexpr std::size_t kLinkLeastVertices = 48;
/// A piece that is NO CARD is read as a link from this many vertices and this long a box on, by
/// bands this wide of distance along its surface; it is slender by this much at the least, and no
/// thicker than a braid is (hairropes.cpp's kRopeThinNamed).
constexpr std::size_t kPieceLeastVertices = 200;
constexpr float       kPieceLeastExtent = 0.12f;
constexpr float       kPieceBand = 0.01f;
constexpr float       kPieceSlender = 6.0f;
constexpr float       kPieceRadiusMost = 0.045f;
/// The most vertices of a link its cross-section is read from (every n-th beyond).
constexpr std::size_t kSectionSamples = 6000;
/// Two links are the SAME STRAND when their lines lie within this share of the thinner one's
/// radius of each other (two copies of one tube), or wind round each other by this much (the
/// strands of one braid), over this share of the shorter one's length.
constexpr float kSameWithin = 0.5f;
constexpr float kWoundDeg = 150.0f;
constexpr float kWoundReach = 4.0f; ///< (of the radii's sum: how near two wound strands' lines stay)
constexpr float kSameShare = 0.6f;
/// The strands of one braid are of a size: two links whose radii differ by more than this are not
/// one strand. (A test hairstyle's head wrap, a tube 2 cm thick, took the nine braids that pass
/// under it for strands of itself, and they hung with it.)
constexpr float kSameRadii = 2.5f;
/// Two strands CONTINUE each other when an end of one lies within this of an end of the other
/// (a bead's length between them), no further aside of the way the first runs out than this, and
/// the two run the same way there (the cosine at the least).
constexpr float kJoinReach = 0.05f;
constexpr float kJoinAside = 0.025f;
constexpr float kJoinAligned = 0.5f;
/// A rope LIES ON THE HEAD — it is the head's own, and rides it whole (TubeRope::onHead) — when this
/// share of its length or more lies within kRopeOnHead of the head's skin: a scarf wound round the
/// head, a braid pinned up round it. (Left to the locks, a test hairstyle's head wrap, two round
/// pieces, was a lock that hung from the head like a hose.)
constexpr float kRopeOnHead = 0.06f;
constexpr float kRopeOnHeadShare = 0.85f;
/// Or it is COILED by the head: its two ends nearer each other than kCoilChord of its length (a
/// braid that hangs runs out; what is wound round the head, or pinned up in a loop, comes back)
/// with kCoilShare of its length within kCoilByHead of the head's skin. (The same wrap's second
/// band, twisted and standing off the braids under it, lay 'on the head' for too little of itself.)
constexpr float kCoilChord = 0.35f;
constexpr float kCoilByHead = 0.12f;
constexpr float kCoilShare = 0.5f;
/// Two ends that meet ON THE SCALP (both within this of the head's skin) are no continuation but a
/// PARTING: two braids that start there and run down either side of the head. (Joined, a test
/// hairstyle's side braids were one rope from tip to tip over the top of the head, rooted at one
/// of its tips: the braid stood out from the head like a wire.)
constexpr float kJoinOnScalp = 0.035f;
/// A rope's least length (POSESTUDIO_HAIR_TUBE_ROPE_LEAST): shorter, its links are cards again.
const float kTubeRopeLeast = pose::envOr("POSESTUDIO_HAIR_TUBE_ROPE_LEAST", 0.15f);

// --- What floats, and what rides ---------------------------------------------------------------------

/// A card FLOATS when both its ends lie further from the head's skin than kFloatFrom — or, a card
/// shorter than kFloatShort (one a lock would hold whole: it rides the head), further than
/// kFloatShortFrom.
constexpr float kFloatFrom = 0.10f;
constexpr float kFloatShort = 0.08f;
constexpr float kFloatShortFrom = 0.03f;
/// A rider shorter than this is carried RIGIDLY, by where its middle lies (a bead, a wisp); a longer
/// one vertex by vertex, where each lies along its guide.
constexpr float kRiderRigid = 0.04f;
/// A SOLID piece rides when nothing has bound it, its box is no longer than kSolidMost, no vertex
/// of it lies within kSolidOffHead of the head's skin, and a guide hangs within kSolidReach of its
/// middle.
constexpr float kSolidMost = 0.25f;
constexpr float kSolidOffHead = 0.03f;
constexpr float kSolidReach = 0.05f;

// --- Lines ----------------------------------------------------------------------------------------------

/// The arc length at each point of @p line.
std::vector<float> arcOf(const std::vector<glm::vec3>& line) {
    std::vector<float> s(line.size(), 0.0f);
    for (std::size_t k = 1; k < line.size(); ++k) {
        s[k] = s[k - 1] + glm::length(line[k] - line[k - 1]);
    }
    return s;
}

/// The nearest place on the polyline @p line to @p p.
struct OnLine {
    float       dist2 = std::numeric_limits<float>::max();
    std::size_t seg = 0;
    float       t = 0.0f;
    glm::vec3   point{0.0f};
};
OnLine nearestOnLine(const std::vector<glm::vec3>& line, const glm::vec3& p) {
    OnLine best;
    if (line.size() == 1) {
        best.point = line.front();
        best.dist2 = glm::dot(p - best.point, p - best.point);
        return best;
    }
    for (std::size_t k = 0; k + 1 < line.size(); ++k) {
        const glm::vec3 d = line[k + 1] - line[k];
        const float     len2 = glm::dot(d, d);
        const float     t = len2 > 1.0e-18f ? std::clamp(glm::dot(p - line[k], d) / len2, 0.0f, 1.0f) : 0.0f;
        const glm::vec3 q = line[k] + t * d;
        const float     dist2 = glm::dot(p - q, p - q);
        if (dist2 < best.dist2) {
            best = OnLine{dist2, k, t, q};
        }
    }
    return best;
}

/// The eigenvalues of the symmetric 3 x 3 matrix (xx xy xz / yy yz / zz), the greatest first.
std::array<double, 3> eigenvaluesOf(double xx, double xy, double xz, double yy, double yz, double zz) {
    const double p1 = xy * xy + xz * xz + yz * yz;
    std::array<double, 3> e{xx, yy, zz};
    if (p1 > 1.0e-30) {
        const double q = (xx + yy + zz) / 3.0;
        const double p2 = (xx - q) * (xx - q) + (yy - q) * (yy - q) + (zz - q) * (zz - q) + 2.0 * p1;
        const double p = std::sqrt(p2 / 6.0);
        const double bxx = (xx - q) / p, byy = (yy - q) / p, bzz = (zz - q) / p, bxy = xy / p, bxz = xz / p, byz = yz / p;
        const double det = bxx * (byy * bzz - byz * byz) - bxy * (bxy * bzz - byz * bxz) + bxz * (bxy * byz - byy * bxz);
        const double phi = std::acos(std::clamp(det / 2.0, -1.0, 1.0)) / 3.0;
        e[0] = q + 2.0 * p * std::cos(phi);
        e[2] = q + 2.0 * p * std::cos(phi + 2.0943951023931953);
        e[1] = 3.0 * q - e[0] - e[2];
    }
    std::sort(e.begin(), e.end(), std::greater<double>());
    return e;
}

/// A piece's CROSS-SECTION about its centreline: how round it is, and its radius.
struct Section {
    float round = 0.0f;
    float radius = 0.0f;
};

/// The cross-section of the piece of @p vertices (of @p positions) about its centreline @p line:
/// slice by slice along it (a centimetre each, 4 to 32 slices), how far the vertices stand across
/// the line the two ways they stand furthest — the root mean squares along the slice's two widest
/// directions: a ring's are equal, a card's second is nothing — and the median over the slices
/// that hold six vertices or more. Round 0 for a piece with fewer than three such slices.
Section sectionOf(const std::vector<glm::vec3>& line, const std::vector<float>& lineS, const std::vector<glm::vec3>& positions,
                  const std::vector<int>& vertices) {
    Section out;
    if (line.size() < 2 || lineS.back() <= 0.0f) {
        return out;
    }
    const int slices = std::clamp(static_cast<int>(lineS.back() / 0.01f), 4, 32);
    struct Slice {
        double c[6] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
        int    count = 0;
    };
    std::vector<Slice> slice(static_cast<std::size_t>(slices));
    const std::size_t  stride = std::max<std::size_t>(1, vertices.size() / kSectionSamples);
    for (std::size_t k = 0; k < vertices.size(); k += stride) {
        const glm::vec3& p = positions[static_cast<std::size_t>(vertices[k])];
        const OnLine     at = nearestOnLine(line, p);
        glm::vec3        tangent = line[at.seg + 1] - line[at.seg];
        const float      len = glm::length(tangent);
        if (len < 1.0e-9f) {
            continue;
        }
        tangent /= len;
        glm::vec3 o = p - at.point;
        o -= tangent * glm::dot(o, tangent);
        const float s = lineS[at.seg] + at.t * (lineS[at.seg + 1] - lineS[at.seg]);
        Slice&      in = slice[static_cast<std::size_t>(std::clamp(static_cast<int>(s / lineS.back() * static_cast<float>(slices)), 0, slices - 1))];
        in.c[0] += static_cast<double>(o.x) * o.x;
        in.c[1] += static_cast<double>(o.x) * o.y;
        in.c[2] += static_cast<double>(o.x) * o.z;
        in.c[3] += static_cast<double>(o.y) * o.y;
        in.c[4] += static_cast<double>(o.y) * o.z;
        in.c[5] += static_cast<double>(o.z) * o.z;
        ++in.count;
    }
    std::vector<float> rounds, radii;
    for (const Slice& in : slice) {
        if (in.count < 6) {
            continue;
        }
        const double                n = static_cast<double>(in.count);
        const std::array<double, 3> e = eigenvaluesOf(in.c[0] / n, in.c[1] / n, in.c[2] / n, in.c[3] / n, in.c[4] / n, in.c[5] / n);
        if (e[0] <= 1.0e-14) {
            continue;
        }
        rounds.push_back(static_cast<float>(std::sqrt(std::max(e[1], 0.0) / e[0])));
        radii.push_back(static_cast<float>(std::sqrt(std::max(e[0], 0.0) + std::max(e[1], 0.0))));
    }
    if (rounds.size() < 3) {
        return out;
    }
    std::sort(rounds.begin(), rounds.end());
    std::sort(radii.begin(), radii.end());
    out.round = rounds[rounds.size() / 2];
    out.radius = radii[radii.size() / 2];
    return out;
}

// --- A piece that is no card, read along its surface ---------------------------------------------

/// A mesh's edges, per vertex (built for a zone the first time one of its pieces is read).
struct Adjacency {
    std::vector<std::uint32_t> first; ///< Per vertex, where its neighbours begin; one more at the end.
    std::vector<std::uint32_t> other;
    Adjacency(std::size_t vertexCount, const std::vector<std::uint32_t>& indices) : first(vertexCount + 1, 0) {
        const auto each = [&](const std::function<void(std::uint32_t, std::uint32_t)>& edge) {
            for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
                const std::uint32_t a = indices[t], b = indices[t + 1], c = indices[t + 2];
                if (a >= vertexCount || b >= vertexCount || c >= vertexCount) {
                    continue;
                }
                edge(a, b);
                edge(b, a);
                edge(b, c);
                edge(c, b);
                edge(c, a);
                edge(a, c);
            }
        };
        each([&](std::uint32_t a, std::uint32_t) { ++first[a + 1]; });
        for (std::size_t v = 0; v < vertexCount; ++v) {
            first[v + 1] += first[v];
        }
        other.resize(first[vertexCount]);
        std::vector<std::uint32_t> at(first.begin(), first.end() - 1);
        each([&](std::uint32_t a, std::uint32_t b) { other[at[a]++] = b; });
    }
};

/// The distance along the surface from @p seed to every vertex of its piece (@p dist, per vertex of
/// the mesh: the piece's own entries must be at infinity on entry); returns the furthest vertex.
int surfaceDistances(const std::vector<glm::vec3>& positions, const Adjacency& edges, int seed, std::vector<float>& dist) {
    using At = std::pair<float, int>;
    std::priority_queue<At, std::vector<At>, std::greater<At>> open;
    dist[static_cast<std::size_t>(seed)] = 0.0f;
    open.emplace(0.0f, seed);
    int furthest = seed;
    while (!open.empty()) {
        const auto [d, v] = open.top();
        open.pop();
        if (d > dist[static_cast<std::size_t>(v)]) {
            continue;
        }
        if (d > dist[static_cast<std::size_t>(furthest)]) {
            furthest = v;
        }
        for (std::uint32_t e = edges.first[static_cast<std::size_t>(v)]; e < edges.first[static_cast<std::size_t>(v) + 1]; ++e) {
            const int   w = static_cast<int>(edges.other[e]);
            const float through = d + glm::length(positions[static_cast<std::size_t>(w)] - positions[static_cast<std::size_t>(v)]);
            if (through < dist[static_cast<std::size_t>(w)]) {
                dist[static_cast<std::size_t>(w)] = through;
                open.emplace(through, w);
            }
        }
    }
    return furthest;
}

/// The CENTRELINE of the piece of @p vertices that is no card: from one of its two ends (the vertex
/// furthest along the surface from the vertex furthest from any), the mean of each band of
/// @p band metres of distance along the surface. False for a piece with fewer than three bands.
/// @p dist is scratch (per vertex of the mesh, at infinity on entry and on return).
bool pieceLine(const std::vector<glm::vec3>& positions, const Adjacency& edges, const std::vector<int>& vertices, float band,
               std::vector<float>& dist, std::vector<glm::vec3>& line) {
    const float inf = std::numeric_limits<float>::max();
    const auto  clear = [&] {
        for (const int v : vertices) {
            dist[static_cast<std::size_t>(v)] = inf;
        }
    };
    const int a = surfaceDistances(positions, edges, vertices.front(), dist);
    clear();
    const int   b = surfaceDistances(positions, edges, a, dist);
    const float most = dist[static_cast<std::size_t>(b)];
    line.clear();
    if (!(most > 3.0f * band) || most >= inf) {
        clear();
        return false;
    }
    const int              bands = std::max(3, static_cast<int>(std::ceil(most / band)));
    std::vector<glm::vec3> sum(static_cast<std::size_t>(bands), glm::vec3(0.0f));
    std::vector<int>       count(static_cast<std::size_t>(bands), 0);
    for (const int v : vertices) {
        const float d = dist[static_cast<std::size_t>(v)];
        if (d >= inf) {
            continue; // (a vertex no triangle reaches)
        }
        const std::size_t k = static_cast<std::size_t>(std::clamp(static_cast<int>(d / most * static_cast<float>(bands)), 0, bands - 1));
        sum[k] += positions[static_cast<std::size_t>(v)];
        ++count[k];
    }
    clear();
    for (int k = 0; k < bands; ++k) {
        if (count[static_cast<std::size_t>(k)] > 0) {
            line.push_back(sum[static_cast<std::size_t>(k)] / static_cast<float>(count[static_cast<std::size_t>(k)]));
        }
    }
    return line.size() >= 3;
}

// --- Links, strands, ropes -------------------------------------------------------------------------

/// One LINK: a round, slender piece with its centreline.
struct Link {
    int                    mesh = -1;
    int                    card = -1;  ///< Its card among the cards read, or -1: a piece that is no card.
    std::vector<int>       vertices;   ///< (of a piece that is no card)
    std::vector<glm::vec3> line;
    std::vector<float>     s;
    float                  radius = 0.0f;
    float                  length() const { return s.empty() ? 0.0f : s.back(); }
};

/// Whether more than half of the piece of @p vertices is carried by a chain's bones (by half its
/// weight or more): a braid a chain of bones carries is that chain's (hairropes.h), no tube rope.
bool onChains(const MeshIn& mesh, const std::vector<int>& vertices, const std::unordered_set<int>& chainBones) {
    if (mesh.bones == nullptr || mesh.weights == nullptr || chainBones.empty()) {
        return false;
    }
    std::size_t theirs = 0;
    for (const int v : vertices) {
        const std::size_t i = static_cast<std::size_t>(v);
        if (i >= mesh.bones->size() || i >= mesh.weights->size()) {
            continue;
        }
        float share = 0.0f;
        for (int k = 0; k < 4; ++k) {
            share += chainBones.count(static_cast<int>((*mesh.bones)[i][k])) != 0 ? (*mesh.weights)[i][k] : 0.0f;
        }
        theirs += share >= 0.5f ? 1 : 0;
    }
    return 2 * theirs > vertices.size();
}

/// The LINKS of the hair: every connected piece of its zones that is round and slender, read along
/// its own surface (pieceLine — a card's rows of equal v are no rings on a tube whose texture is
/// not laid out along it: a test hairstyle's braids read by their rows stood 3 to 6 cm off "their"
/// line). A piece that is a card (@p cards) from kLinkLeastVertices vertices on; one that is none
/// from kPieceLeastVertices and kPieceLeastExtent on, and by the stricter measures (a cap, a shell).
/// Never a piece a chain's bones carry (hairropes.h has it).
std::vector<Link> linksOf(const BuildInput& in, const std::vector<Card>& cards, float scale) {
    std::vector<Link>       links;
    std::unordered_set<int> chainBones;
    for (const ChainIn& chain : in.chains) {
        chainBones.insert(chain.bones.begin(), chain.bones.end());
    }
    for (std::size_t m = 0; m < in.meshes.size(); ++m) {
        const MeshIn& mesh = in.meshes[m];
        if (mesh.positions == nullptr || mesh.indices == nullptr || mesh.positions->size() < kLinkLeastVertices) {
            continue;
        }
        const std::vector<glm::vec3>& positions = *mesh.positions;
        const std::vector<int>        piece = piecesOf(positions.size(), *mesh.indices);
        std::vector<int>              cardOf(positions.size(), -1); // (per piece, at its name: the card that is it)
        for (std::size_t c = 0; c < cards.size(); ++c) {
            if (cards[c].mesh == static_cast<int>(m) && !cards[c].vertices.empty()) {
                cardOf[static_cast<std::size_t>(piece[static_cast<std::size_t>(cards[c].vertices.front())])] = static_cast<int>(c);
            }
        }
        std::vector<int> size(positions.size(), 0);
        for (std::size_t v = 0; v < positions.size(); ++v) {
            ++size[static_cast<std::size_t>(piece[v])];
        }
        const auto least = [&](int name) { return cardOf[static_cast<std::size_t>(name)] >= 0 ? kLinkLeastVertices : kPieceLeastVertices; };
        std::unordered_map<int, std::vector<int>> pieces;
        for (std::size_t v = 0; v < positions.size(); ++v) {
            const int name = piece[v];
            if (static_cast<std::size_t>(size[static_cast<std::size_t>(name)]) >= least(name)) {
                pieces[name].push_back(static_cast<int>(v));
            }
        }
        std::vector<int> names;
        for (const auto& [name, vertices] : pieces) {
            names.push_back(name);
        }
        std::sort(names.begin(), names.end()); // (a hash map's order is no order)
        std::unique_ptr<Adjacency> edges;
        std::vector<float>         dist;
        for (const int name : names) {
            const std::vector<int>& vertices = pieces[name];
            const int               card = cardOf[static_cast<std::size_t>(name)];
            glm::vec3               lo(std::numeric_limits<float>::max()), hi(std::numeric_limits<float>::lowest());
            for (const int v : vertices) {
                lo = glm::min(lo, positions[static_cast<std::size_t>(v)]);
                hi = glm::max(hi, positions[static_cast<std::size_t>(v)]);
            }
            const float extent = glm::length(hi - lo);
            if (extent < (card >= 0 ? kLinkLeastLength : kPieceLeastExtent) * scale || onChains(mesh, vertices, chainBones)) {
                continue;
            }
            if (!edges) {
                edges = std::make_unique<Adjacency>(positions.size(), *mesh.indices);
                dist.assign(positions.size(), std::numeric_limits<float>::max());
            }
            Link l;
            if (!pieceLine(positions, *edges, vertices, std::min(kPieceBand * scale, extent / 6.0f), dist, l.line)) {
                continue;
            }
            l.s = arcOf(l.line);
            const Section section = sectionOf(l.line, l.s, positions, vertices);
            const bool    link = section.round >= kTubeRound && section.radius >= kLinkRadiusLeast * scale &&
                              section.radius <= (card >= 0 ? kLinkRadiusMost : kPieceRadiusMost) * scale &&
                              l.length() >= kLinkLeastLength * scale && l.length() >= (card >= 0 ? kLinkSlender : kPieceSlender) * section.radius;
            if (kBraidTrace >= 2 || (kBraidTrace >= 1 && link)) {
                std::fprintf(stderr, "[hair-braid] zone %zu piece %d (%zu vertices, %s): %.0f mm long, round %.2f, radius %.1f mm: %s\n", m, name,
                             vertices.size(), card >= 0 ? "a card" : "no card", static_cast<double>(l.length() * 1000.0f),
                             static_cast<double>(section.round), static_cast<double>(section.radius * 1000.0f), link ? "a link" : "no link");
            }
            if (!link) {
                continue;
            }
            l.mesh = static_cast<int>(m);
            l.card = card;
            if (card < 0) {
                l.vertices = vertices;
            }
            l.radius = section.radius;
            links.push_back(std::move(l));
        }
    }
    return links;
}

/// Whether links @p a and @p b are the SAME STRAND: over kSameShare of the shorter one's length
/// their lines lie on each other (two copies of one tube), or stay by each other and wind round
/// each other (the strands of one braid).
bool sameStrand(const Link& a, const Link& b) {
    if (!kAnyRadii && std::max(a.radius, b.radius) > kSameRadii * std::min(a.radius, b.radius)) {
        return false; // (a braid by a scarf is no strand of it)
    }
    const Link& shorter = a.length() <= b.length() ? a : b;
    const Link& longer = a.length() <= b.length() ? b : a;
    const float on = kSameWithin * std::min(a.radius, b.radius);
    const float by = kWoundReach * (a.radius + b.radius);
    const int   samples = 16;
    int         onIt = 0, byIt = 0;
    float       wound = 0.0f;
    glm::vec3   before(0.0f);
    bool        any = false;
    for (int k = 0; k < samples; ++k) {
        const float     s = shorter.length() * (static_cast<float>(k) + 0.5f) / static_cast<float>(samples);
        const glm::vec3 p = placeAt(shorter.line, shorter.s, s, false);
        const OnLine    at = nearestOnLine(longer.line, p);
        const float     d = std::sqrt(at.dist2);
        onIt += d <= on ? 1 : 0;
        if (d > by) {
            continue;
        }
        ++byIt;
        // The way from one line to the other, across the way they run: how far it turns from sample to sample.
        glm::vec3 tangent = longer.line[at.seg + 1] - longer.line[at.seg];
        const float len = glm::length(tangent);
        glm::vec3 o = p - at.point;
        if (len > 1.0e-9f) {
            tangent /= len;
            o -= tangent * glm::dot(o, tangent);
        }
        const float ol = glm::length(o);
        if (ol < 1.0e-6f) {
            continue;
        }
        o /= ol;
        if (any && len > 1.0e-9f) {
            wound += std::atan2(glm::dot(glm::cross(before, o), tangent), glm::dot(before, o));
        }
        before = o;
        any = true;
    }
    const int least = static_cast<int>(std::ceil(kSameShare * static_cast<float>(samples)));
    return onIt >= least || (byIt >= least && std::abs(wound) >= glm::radians(kWoundDeg));
}

/// One STRAND: the links that are the same strand, with the line they share.
struct Strand {
    std::vector<int>       links;
    std::vector<glm::vec3> line;
    std::vector<float>     s;
    float                  radius = 0.0f;
    float                  length() const { return s.empty() ? 0.0f : s.back(); }
};

/// The strands of @p links: the links grouped by sameStrand; a strand's line its longest link's —
/// at each of its points the mean with where the other links lie by it — and its radius what holds
/// them all.
std::vector<Strand> strandsOf(const std::vector<Link>& links) {
    std::vector<int> parent(links.size());
    std::iota(parent.begin(), parent.end(), 0);
    const std::function<int(int)> find = [&](int a) {
        while (parent[static_cast<std::size_t>(a)] != a) {
            parent[static_cast<std::size_t>(a)] = parent[static_cast<std::size_t>(parent[static_cast<std::size_t>(a)])];
            a = parent[static_cast<std::size_t>(a)];
        }
        return a;
    };
    std::vector<glm::vec3> lo(links.size()), hi(links.size());
    for (std::size_t i = 0; i < links.size(); ++i) {
        lo[i] = glm::vec3(std::numeric_limits<float>::max());
        hi[i] = glm::vec3(std::numeric_limits<float>::lowest());
        for (const glm::vec3& p : links[i].line) {
            lo[i] = glm::min(lo[i], p);
            hi[i] = glm::max(hi[i], p);
        }
    }
    for (std::size_t i = 0; i < links.size(); ++i) {
        for (std::size_t j = i + 1; j < links.size(); ++j) {
            const float     reach = kWoundReach * (links[i].radius + links[j].radius);
            const glm::vec3 gap = glm::max(lo[i] - hi[j], lo[j] - hi[i]);
            if (gap.x > reach || gap.y > reach || gap.z > reach || find(static_cast<int>(i)) == find(static_cast<int>(j))) {
                continue;
            }
            if (sameStrand(links[i], links[j])) {
                parent[static_cast<std::size_t>(find(static_cast<int>(j)))] = find(static_cast<int>(i));
            }
        }
    }
    std::vector<Strand>          strands;
    std::unordered_map<int, int> slot;
    for (std::size_t i = 0; i < links.size(); ++i) {
        const auto [it, added] = slot.emplace(find(static_cast<int>(i)), static_cast<int>(strands.size()));
        if (added) {
            strands.emplace_back();
        }
        strands[static_cast<std::size_t>(it->second)].links.push_back(static_cast<int>(i));
    }
    for (Strand& strand : strands) {
        int longest = strand.links.front();
        for (const int l : strand.links) {
            if (links[static_cast<std::size_t>(l)].length() > links[static_cast<std::size_t>(longest)].length()) {
                longest = l;
            }
        }
        const Link& lead = links[static_cast<std::size_t>(longest)];
        strand.line = lead.line;
        strand.radius = lead.radius;
        if (strand.links.size() > 1) {
            float reach = 0.0f;
            for (const int l : strand.links) {
                reach = std::max(reach, kWoundReach * (lead.radius + links[static_cast<std::size_t>(l)].radius));
            }
            std::vector<float> off(strand.links.size(), 0.0f);
            for (glm::vec3& p : strand.line) {
                glm::vec3 sum = p;
                int       count = 1;
                for (std::size_t k = 0; k < strand.links.size(); ++k) {
                    if (strand.links[k] == longest) {
                        continue;
                    }
                    const OnLine at = nearestOnLine(links[static_cast<std::size_t>(strand.links[k])].line, p);
                    if (at.dist2 <= reach * reach) {
                        sum += at.point;
                        ++count;
                        off[k] = std::max(off[k], std::sqrt(at.dist2));
                    }
                }
                p = sum / static_cast<float>(count);
            }
            for (std::size_t k = 0; k < strand.links.size(); ++k) {
                strand.radius = std::max(strand.radius, 0.5f * off[k] + links[static_cast<std::size_t>(strand.links[k])].radius);
            }
        }
        strand.s = arcOf(strand.line);
    }
    return strands;
}

/// The way strand @p strand runs OUT of its end @p end (0: its line's first point, 1: its last) —
/// from a point up to 2 cm in — and that end.
std::pair<glm::vec3, glm::vec3> endOf(const Strand& strand, int end, float scale) {
    const float     in = std::min(0.02f * scale, 0.5f * strand.length());
    const glm::vec3 tip = end == 0 ? strand.line.front() : strand.line.back();
    const glm::vec3 inner = placeAt(strand.line, strand.s, end == 0 ? in : strand.length() - in, false);
    const glm::vec3 d = tip - inner;
    const float     l = glm::length(d);
    return {tip, l > 1.0e-9f ? d / l : glm::vec3(0.0f)};
}

/// The strands joined END TO END: per strand end (2 * strand + end), the end that continues it, or -1.
std::vector<int> joinEnds(const std::vector<Strand>& strands, const PointGrid& head, float scale) {
    const float       scalp = kJoinOnScalp * scale;
    std::vector<char> onScalp(2 * strands.size(), 0);
    for (std::size_t i = 0; i < strands.size(); ++i) {
        onScalp[2 * i] = head.nearest(strands[i].line.front(), scalp * 1.01f + 1.0e-4f) <= scalp ? 1 : 0;
        onScalp[2 * i + 1] = head.nearest(strands[i].line.back(), scalp * 1.01f + 1.0e-4f) <= scalp ? 1 : 0;
    }
    struct Join {
        float dist;
        int   a, b;
    };
    std::vector<Join> joins;
    for (std::size_t i = 0; i < strands.size(); ++i) {
        for (std::size_t j = i + 1; j < strands.size(); ++j) {
            const float reach = std::max(kJoinReach * scale, 3.0f * std::max(strands[i].radius, strands[j].radius));
            for (int e = 0; e < 2; ++e) {
                const auto [pa, da] = endOf(strands[i], e, scale);
                for (int f = 0; f < 2; ++f) {
                    const auto [pb, db] = endOf(strands[j], f, scale);
                    const glm::vec3 gap = pb - pa;
                    const float     dist = glm::length(gap);
                    if (dist > reach || glm::dot(da, -db) < kJoinAligned || (!kJoinOnScalpToo && onScalp[2 * i + static_cast<std::size_t>(e)] != 0 && onScalp[2 * j + static_cast<std::size_t>(f)] != 0)) {
                        continue;
                    }
                    const float ahead = glm::dot(gap, da);
                    if (dist > 0.005f * scale && (ahead < 0.3f * dist || glm::length(gap - da * ahead) > kJoinAside * scale)) {
                        continue;
                    }
                    joins.push_back(Join{dist, static_cast<int>(2 * i) + e, static_cast<int>(2 * j) + f});
                }
            }
        }
    }
    std::sort(joins.begin(), joins.end(), [](const Join& x, const Join& y) { return x.dist != y.dist ? x.dist < y.dist : (x.a != y.a ? x.a < y.a : x.b < y.b); });
    std::vector<int> next(2 * strands.size(), -1);
    for (const Join& join : joins) {
        if (next[static_cast<std::size_t>(join.a)] < 0 && next[static_cast<std::size_t>(join.b)] < 0) {
            next[static_cast<std::size_t>(join.a)] = join.b;
            next[static_cast<std::size_t>(join.b)] = join.a;
        }
    }
    return next;
}

} // namespace

std::vector<TubeRope> tubeRopes(const BuildInput& in, const std::vector<Card>& cards, const PointGrid& head, float scale) {
    std::vector<TubeRope> ropes;
    if (kNoTubeRopes) {
        return ropes;
    }
    const std::vector<Link> links = linksOf(in, cards, scale);
    if (links.empty()) {
        return ropes;
    }
    const std::vector<Strand> strands = strandsOf(links);
    const std::vector<int>    next = joinEnds(strands, head, scale);
    std::vector<char>         walked(strands.size(), 0);
    int                       short_ = 0, onHead_ = 0;
    // Each rope from a strand end nothing continues (a ring of strands, which has none, from any).
    for (int pass = 0; pass < 2; ++pass) {
        for (std::size_t start = 0; start < 2 * strands.size(); ++start) {
            if (walked[start / 2] != 0 || (pass == 0 && next[start] >= 0)) {
                continue;
            }
            TubeRope         rope;
            std::vector<int> members;
            int              at = static_cast<int>(start); // (the end the rope enters the strand by)
            while (at >= 0 && walked[static_cast<std::size_t>(at) / 2] == 0) {
                const Strand& strand = strands[static_cast<std::size_t>(at) / 2];
                walked[static_cast<std::size_t>(at) / 2] = 1;
                members.push_back(at / 2);
                if (at % 2 == 0) {
                    rope.line.insert(rope.line.end(), strand.line.begin(), strand.line.end());
                } else {
                    rope.line.insert(rope.line.end(), strand.line.rbegin(), strand.line.rend());
                }
                rope.radius = std::max(rope.radius, strand.radius);
                at = next[static_cast<std::size_t>(at ^ 1)]; // (out by its other end, into what continues it)
            }
            const std::vector<float> s = arcOf(rope.line);
            rope.length = s.back();
            if (rope.length < kTubeRopeLeast * scale) {
                ++short_;
                continue;
            }
            // How much of it lies on the head.
            const float on = kRopeOnHead * scale, by = kCoilByHead * scale;
            float       onHead = 0.0f, byHead = 0.0f;
            for (std::size_t k = 0; k + 1 < rope.line.size(); ++k) {
                const float d = head.nearest(0.5f * (rope.line[k] + rope.line[k + 1]), by * 1.01f + 1.0e-4f);
                onHead += d <= on ? s[k + 1] - s[k] : 0.0f;
                byHead += d <= by ? s[k + 1] - s[k] : 0.0f;
            }
            const bool coiled = glm::distance(rope.line.front(), rope.line.back()) < kCoilChord * rope.length && byHead >= kCoilShare * rope.length;
            rope.onHead = !kOnHeadHangs && (onHead >= kRopeOnHeadShare * rope.length || coiled);
            onHead_ += rope.onHead ? 1 : 0;
            // Root first: the end nearer the head's skin (the higher one, where neither is near it).
            const float reach = 0.4f * scale;
            const float front = head.nearest(rope.line.front(), reach), back = head.nearest(rope.line.back(), reach);
            if (std::abs(front - back) > 0.01f * scale ? back < front : rope.line.back().y > rope.line.front().y) {
                std::reverse(rope.line.begin(), rope.line.end());
            }
            for (const int member : members) {
                for (const int l : strands[static_cast<std::size_t>(member)].links) {
                    const Link& link = links[static_cast<std::size_t>(l)];
                    if (link.card >= 0) {
                        rope.cards.push_back(link.card);
                    } else {
                        rope.pieces.emplace_back(link.mesh, link.vertices);
                    }
                }
            }
            if (kBraidTrace >= 1) {
                std::fprintf(stderr, "[hair-braid] rope %zu: %zu strand(s), %zu card(s) and %zu other piece(s), %.0f mm long, radius %.1f mm%s, root %.3f %.3f %.3f\n",
                             ropes.size(), members.size(), rope.cards.size(), rope.pieces.size(), static_cast<double>(rope.length * 1000.0f),
                             static_cast<double>(rope.radius * 1000.0f), rope.onHead ? " (lies on the head: rides it)" : "",
                             static_cast<double>(rope.line.front().x),
                             static_cast<double>(rope.line.front().y), static_cast<double>(rope.line.front().z));
            }
            if (kBraidTrace >= 3) {
                for (const glm::vec3& q : rope.line) {
                    std::fprintf(stderr, "[hair-braid-line] %zu %.4f %.4f %.4f\n", ropes.size(), static_cast<double>(q.x), static_cast<double>(q.y),
                                 static_cast<double>(q.z));
                }
            }
            ropes.push_back(std::move(rope));
        }
    }
    if (kBraidTrace >= 1) {
        std::fprintf(stderr, "[hair-braid] %zu link(s) in %zu strand(s): %zu rope(s), %d too short for one, %d lying on the head\n", links.size(),
                     strands.size(), ropes.size(), short_, onHead_);
    }
    return ropes;
}

bool cardFloats(const Card& card, const PointGrid& head, float scale) {
    if (kNoRiders || card.line.empty()) {
        return false;
    }
    const float from = (card.length() < kFloatShort * scale ? kFloatShortFrom : kFloatFrom) * scale;
    const float reach = from * 1.01f + 1.0e-4f;
    return head.nearest(card.line.front(), reach) > from && head.nearest(card.line.back(), reach) > from;
}

float freeDistance(const std::vector<glm::vec3>& rest, const std::vector<float>& held, const glm::vec3& p) {
    float best = std::numeric_limits<float>::max();
    for (std::size_t n = 0; n + 1 < rest.size(); ++n) {
        if (n + 1 < held.size() && held[n + 1] >= 0.5f) {
            continue; // (a segment the head holds)
        }
        const glm::vec3 d = rest[n + 1] - rest[n];
        const float     len2 = glm::dot(d, d);
        const float     t = len2 > 1.0e-18f ? std::clamp(glm::dot(p - rest[n], d) / len2, 0.0f, 1.0f) : 0.0f;
        const glm::vec3 off = p - (rest[n] + t * d);
        best = std::min(best, glm::dot(off, off));
    }
    return best < std::numeric_limits<float>::max() ? std::sqrt(best) : best;
}

float cardFreeDistance(const std::vector<glm::vec3>& rest, const std::vector<float>& held, const Card& card) {
    return std::min({freeDistance(rest, held, card.line.front()), freeDistance(rest, held, card.line.back()),
                     freeDistance(rest, held, card.line[card.line.size() / 2])});
}

namespace {

/// The binding at the place of free guide @p g nearest @p p; where @p spread is given, how far
/// @p p stands across the guide there gathered into it.
Binding bindingNear(const Guide& g, const glm::vec3& p, const SpreadDirections* dirs, std::vector<SpreadAt>* spread) {
    const int   segments = static_cast<int>(g.rest.size()) - 1;
    const float on = nearestOnGuide(g.rest, p, 0.0f, static_cast<float>(segments));
    const float q = std::clamp(on, 0.0f, static_cast<float>(segments));
    const int   seg = std::min(static_cast<int>(q), segments - 1);
    const float f = q - static_cast<float>(seg);
    if (spread != nullptr && dirs != nullptr) {
        if (spread->empty()) {
            spread->assign(g.rest.size(), noSpread());
        }
        const glm::vec3 o = acrossLock(g, seg, f, on, segments, p);
        SpreadAt&       at = (*spread)[static_cast<std::size_t>(std::clamp(static_cast<int>(std::lround(q)), 0, segments))];
        for (int d = 0; d < kSpreadDirections; ++d) {
            const float along = glm::dot(o, dirs->d[d]);
            if (along > at.most[d]) {
                at.most[d] = along;
                at.point[d] = o;
            }
        }
    }
    return bindingAt(g, seg, f, segments);
}

/// The head's own binding (a guide held whole rides the head).
Binding headBinding() {
    Binding b;
    b.joint[0] = kBindToHead;
    b.weight[0] = 1.0f;
    return b;
}

} // namespace

void bindToGuide(const Guide& g, const std::vector<glm::vec3>& positions, const std::vector<int>& vertices, const SpreadDirections* dirs,
                 std::vector<SpreadAt>* spread, std::vector<Binding>& bindings) {
    for (const int v : vertices) {
        const std::size_t i = static_cast<std::size_t>(v);
        if (i >= positions.size() || i >= bindings.size()) {
            continue;
        }
        bindings[i] = g.free() ? bindingNear(g, positions[i], dirs, spread) : headBinding();
    }
}

void bindRigidly(const Guide& g, const std::vector<glm::vec3>& positions, const std::vector<int>& vertices, std::vector<Binding>& bindings) {
    glm::vec3 middle(0.0f);
    int       count = 0;
    for (const int v : vertices) {
        if (static_cast<std::size_t>(v) < positions.size()) {
            middle += positions[static_cast<std::size_t>(v)];
            ++count;
        }
    }
    if (count == 0) {
        return;
    }
    const Binding b = g.free() ? bindingNear(g, middle / static_cast<float>(count), nullptr, nullptr) : headBinding();
    for (const int v : vertices) {
        if (static_cast<std::size_t>(v) < bindings.size()) {
            bindings[static_cast<std::size_t>(v)] = b;
        }
    }
}

void bindRider(const Card& card, const Guide& g, const std::vector<glm::vec3>& positions, float scale, std::vector<Binding>& bindings) {
    if (card.length() < kRiderRigid * scale) {
        bindRigidly(g, positions, card.vertices, bindings);
    } else {
        bindToGuide(g, positions, card.vertices, nullptr, nullptr, bindings);
    }
}

int bindSolidRiders(const BuildInput& in, const PointGrid& head, float scale, Build& out) {
    if (kNoRiders) {
        return 0;
    }
    // The guides that hang.
    std::vector<int> hanging;
    for (std::size_t g = 0; g < out.guides.size(); ++g) {
        if (out.guides[g].free()) {
            hanging.push_back(static_cast<int>(g));
        }
    }
    if (hanging.empty()) {
        return 0;
    }
    int riders = 0;
    for (std::size_t m = 0; m < in.meshes.size() && m < out.bindings.size(); ++m) {
        const MeshIn& mesh = in.meshes[m];
        if (mesh.positions == nullptr || mesh.indices == nullptr) {
            continue;
        }
        const std::vector<glm::vec3>& positions = *mesh.positions;
        std::vector<Binding>&         bindings = out.bindings[m];
        if (bindings.size() != positions.size()) {
            continue;
        }
        // The pieces nothing has bound.
        const std::vector<int> piece = piecesOf(positions.size(), *mesh.indices);
        std::vector<char>      bound(positions.size(), 0); // (per piece, at its name)
        for (std::size_t v = 0; v < positions.size(); ++v) {
            if (bindings[v].joint[0] != -1) {
                bound[static_cast<std::size_t>(piece[v])] = 1;
            }
        }
        std::unordered_map<int, std::vector<int>> pieces;
        for (std::size_t v = 0; v < positions.size(); ++v) {
            if (bound[static_cast<std::size_t>(piece[v])] == 0) {
                pieces[piece[v]].push_back(static_cast<int>(v));
            }
        }
        std::vector<int> names;
        for (const auto& [name, vertices] : pieces) {
            names.push_back(name);
        }
        std::sort(names.begin(), names.end());
        for (const int name : names) {
            const std::vector<int>& vertices = pieces[name];
            if (vertices.size() < 3) {
                continue;
            }
            glm::vec3 lo(std::numeric_limits<float>::max()), hi(std::numeric_limits<float>::lowest()), middle(0.0f);
            for (const int v : vertices) {
                lo = glm::min(lo, positions[static_cast<std::size_t>(v)]);
                hi = glm::max(hi, positions[static_cast<std::size_t>(v)]);
                middle += positions[static_cast<std::size_t>(v)];
            }
            middle /= static_cast<float>(vertices.size());
            const float extent = glm::length(hi - lo);
            if (extent > kSolidMost * scale) {
                continue;
            }
            // Off the head: no vertex of it (of up to 24 of them) by the head's skin.
            const float       off = kSolidOffHead * scale;
            const std::size_t stride = std::max<std::size_t>(1, vertices.size() / 24);
            bool              onHead = false;
            for (std::size_t k = 0; k < vertices.size() && !onHead; k += stride) {
                onHead = head.nearest(positions[static_cast<std::size_t>(vertices[k])], off * 1.01f + 1.0e-4f) <= off;
            }
            if (onHead) {
                continue;
            }
            // The guide that hangs nearest its middle.
            int   carrier = -1;
            float nearest = kSolidReach * scale;
            for (const int g : hanging) {
                const float d = freeDistance(out.guides[static_cast<std::size_t>(g)].rest, out.guides[static_cast<std::size_t>(g)].held, middle);
                if (d < nearest) {
                    nearest = d;
                    carrier = g;
                }
            }
            if (carrier < 0) {
                continue;
            }
            const Guide& g = out.guides[static_cast<std::size_t>(carrier)];
            if (extent < kRiderRigid * scale) {
                bindRigidly(g, positions, vertices, bindings);
            } else {
                bindToGuide(g, positions, vertices, nullptr, nullptr, bindings);
            }
            ++riders;
            if (kBraidTrace >= 2) {
                std::fprintf(stderr, "[hair-braid] zone %zu piece %d (%zu vertices, %.0f mm): rides guide %d, %.1f mm from it\n", m, name, vertices.size(),
                             static_cast<double>(extent * 1000.0f), carrier, static_cast<double>(nearest * 1000.0f));
            }
        }
    }
    return riders;
}

} // namespace pose::hair::detail
