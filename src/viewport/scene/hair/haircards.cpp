// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file haircards.cpp
 * @brief THE HAIR, READ (hair.h's step 1): whether a zone's name reads as hair, and a zone's
 *        CARDS — its connected pieces that are strips, each with its centerline from the root.
 *        Qt-free (std + GLM).
 *
 * IN ORDER:
 *   wordsOf / nameIsHair  a zone's name cut into words, read as hair or not;
 *   piecesOf              the connected pieces of a mesh (union-find over its triangles; the
 *                         rounding reads them too: hairround.cpp);
 *   Edges                 the mesh's edges per vertex, built when a piece first asks;
 *   geodesicCenterline    the centerline of a card whose rows of equal v hold one vertex each, by
 *                         geodesic distance from its root end;
 *   centerline            a piece's centerline (the mean of each row of vertices sharing a v, or
 *                         geodesicCenterline), each vertex's arc length along it, and whether the
 *                         piece is a strip;
 *   zoneCards             a zone's strips, with which end is the root (each card's own where its
 *                         two ends lie clearly apart from the head, else voted over the zone);
 *   isCardZone            the same, without a head: is the zone made of cards at all.
 */

#include "hairbuild.h"
#include "hairbuild_detail.h"

#include "envlever.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <limits>
#include <numeric>
#include <queue>
#include <unordered_map>
#include <utility>

namespace pose::hair {

namespace {

using detail::Card;

/// Every card read by its rows of equal v, as before 2026-12-17 (POSESTUDIO_HAIR_ROWS_ALWAYS): a card
/// whose rows hold one vertex each zig-zags from edge to edge (geodesicCenterline).
const bool kRowsAlways = pose::envSet("POSESTUDIO_HAIR_ROWS_ALWAYS");
/// Every card rooted by its zone's vote, as before 2026-12-17 (POSESTUDIO_HAIR_ROOT_BY_ZONE): a zone
/// whose cards are laid out both ways round in the texture then has some of its locks hanging
/// upside down from their tips.
const bool kRootByZone = pose::envSet("POSESTUDIO_HAIR_ROOT_BY_ZONE");
/// POSESTUDIO_HAIR_CARD_TRACE=1 prints each card read longer than 40 cm (=2: every card): its
/// vertices, its centerline's points and length, how far the line reaches each way, its two ends.
const int kCardTrace = pose::envIntOr("POSESTUDIO_HAIR_CARD_TRACE", 0);
/// A row-read centerline kept however it ZIGZAGS, as before 2026-12-17 (POSESTUDIO_HAIR_ZIGZAG_ROWS):
/// a piece whose rows of equal v hold one or two vertices from either edge, more than the four
/// thirds the rows' count lets through to the geodesic reading, read as a line from edge to edge and
/// back — a bun's pieces on a test figure, 1.2 to 2.8 m of "card" within a 14 cm box.
const bool kZigzagRows = pose::envSet("POSESTUDIO_HAIR_ZIGZAG_ROWS");
/// How much nearer the head's skin one end of a card must be than the other for the card to choose
/// its own root (m). A card whose two ends lie both by the head — a fringe, a loop over the ear —
/// cannot tell, and takes its zone's vote.
constexpr float kOwnRootClear = 0.02f;
/// A card read row by row up to this many rows, and as this many bands of v beyond (centerline).
constexpr std::size_t kMostRows = 64;
constexpr int         kRowBands = 48;
/// A banded card's line ending at its first and last bands' means, as before 2026-12-19
/// (POSESTUDIO_HAIR_BAND_ENDS_AS_MEANS; centerline's note).
const bool kBandEndsAsMeans = pose::envSet("POSESTUDIO_HAIR_BAND_ENDS_AS_MEANS");

// --- What reads as hair --------------------------------------------------------------------------

/// A zone's name, cut into lower-case words: at anything that is not a letter, and where a
/// lower-case letter meets an upper-case one ("HairBack" is "hair", "back").
std::vector<std::string> wordsOf(const std::string& name) {
    std::vector<std::string> words;
    std::string              word;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        if (!std::isalpha(c)) {
            if (!word.empty()) {
                words.push_back(word);
                word.clear();
            }
            continue;
        }
        if (std::isupper(c) && i > 0 && std::islower(static_cast<unsigned char>(name[i - 1])) && !word.empty()) {
            words.push_back(word);
            word.clear();
        }
        word.push_back(static_cast<char>(std::tolower(c)));
    }
    if (!word.empty()) {
        words.push_back(word);
    }
    return words;
}

/// Whether @p word is one of @p list.
bool anyOf(const std::string& word, std::initializer_list<const char*> list) {
    for (const char* w : list) {
        if (word == w) {
            return true;
        }
    }
    return false;
}

// --- A mesh's pieces, and a piece's centerline ----------------------------------------------------

} // namespace

std::vector<int> detail::piecesOf(std::size_t vertexCount, const std::vector<std::uint32_t>& indices) {
    std::vector<int> parent(vertexCount);
    std::iota(parent.begin(), parent.end(), 0);
    const auto find = [&parent](int a) {
        int r = a;
        while (parent[static_cast<std::size_t>(r)] != r) {
            r = parent[static_cast<std::size_t>(r)];
        }
        while (parent[static_cast<std::size_t>(a)] != r) {
            const int next = parent[static_cast<std::size_t>(a)];
            parent[static_cast<std::size_t>(a)] = r;
            a = next;
        }
        return r;
    };
    for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
        if (indices[t] >= vertexCount || indices[t + 1] >= vertexCount || indices[t + 2] >= vertexCount) {
            continue;
        }
        const int a = find(static_cast<int>(indices[t])), b = find(static_cast<int>(indices[t + 1])), c = find(static_cast<int>(indices[t + 2]));
        parent[static_cast<std::size_t>(b)] = a;
        parent[static_cast<std::size_t>(c)] = a;
    }
    std::vector<int> piece(vertexCount);
    for (std::size_t i = 0; i < vertexCount; ++i) {
        piece[i] = find(static_cast<int>(i));
    }
    return piece;
}

namespace {

/// The mesh's EDGES, per vertex, with their lengths — built the first time a piece asks for them
/// (geodesicCenterline; most zones never do).
class Edges {
public:
    Edges(const std::vector<glm::vec3>& positions, const std::vector<std::uint32_t>& indices) : m_positions(positions), m_indices(indices) {}
    /// The vertices one edge from @p vertex, each with the edge's length.
    const std::vector<std::pair<int, float>>& of(int vertex) const {
        build();
        return m_adjacent[static_cast<std::size_t>(vertex)];
    }

private:
    void build() const {
        if (m_built) {
            return;
        }
        m_built = true;
        m_adjacent.assign(m_positions.size(), {});
        const std::size_t count = m_positions.size();
        for (std::size_t t = 0; t + 2 < m_indices.size(); t += 3) {
            const std::uint32_t corner[3] = {m_indices[t], m_indices[t + 1], m_indices[t + 2]};
            if (corner[0] >= count || corner[1] >= count || corner[2] >= count) {
                continue;
            }
            for (int e = 0; e < 3; ++e) {
                const std::uint32_t a = corner[e], b = corner[(e + 1) % 3];
                const float         length = glm::length(m_positions[a] - m_positions[b]);
                m_adjacent[a].emplace_back(static_cast<int>(b), length);
                m_adjacent[b].emplace_back(static_cast<int>(a), length);
            }
        }
    }
    const std::vector<glm::vec3>&                           m_positions;
    const std::vector<std::uint32_t>&                       m_indices;
    mutable bool                                            m_built = false;
    mutable std::vector<std::vector<std::pair<int, float>>> m_adjacent;
};

/// How many of a line's turns REVERSE it — the segments either side of a point pointing more than
/// 120 degrees apart. A card's centerline turns gently; a line read across a card from edge to edge
/// and back reverses at most of its points.
int reversalsOf(const std::vector<glm::vec3>& line) {
    int reversals = 0;
    for (std::size_t k = 1; k + 1 < line.size(); ++k) {
        const glm::vec3 a = line[k] - line[k - 1];
        const glm::vec3 b = line[k + 1] - line[k];
        const float     la = glm::length(a), lb = glm::length(b);
        if (la > 1.0e-6f && lb > 1.0e-6f && glm::dot(a, b) < -0.5f * la * lb) {
            ++reversals;
        }
    }
    return reversals;
}

/// THE CENTERLINE OF A CARD WHOSE ROWS OF EQUAL V HOLD ONE VERTEX EACH — the v of its two edges
/// differs a little (a texture packed with a shear), or the texture runs along it at a slant (a
/// ribbon of a painted hair texture): read by rows, its "line" went from edge to edge and back,
/// turning 150 to 180 degrees from row to row, two to ten times the card's length (three test
/// figures of 2026-12-17: a braided bun, two anime avatars). It is read by GEODESIC DISTANCE
/// instead, which needs no rows: Dijkstra's over the piece's edges from its root end (the vertices
/// within 5% of the root end's v, @p vLo .. @p vHi), the line sampled at even distances, a sample
/// a band of about four vertices (2 to 20), each the LOCAL-LINEAR Gaussian mean of the vertices
/// about it — a band holds vertices from all across the card, so its mean lies on the middle; and
/// the local-linear fit keeps the two ends where they are (a plain mean pulls them inward by half a
/// band). Each vertex's arc length is the line's at its distance. False for a piece that is no
/// strip, as centerline's own test says.
bool geodesicCenterline(const std::vector<glm::vec3>& positions, const std::vector<glm::vec2>& uvs, const Edges& edges, Card& card,
                        bool rootAtMin, float vLo, float vHi) {
    const std::size_t            n = card.vertices.size();
    std::unordered_map<int, int> local;
    local.reserve(n * 2);
    for (std::size_t k = 0; k < n; ++k) {
        local.emplace(card.vertices[k], static_cast<int>(k));
    }
    // The distance over the piece from its root end.
    std::vector<float>                                                         distance(n, std::numeric_limits<float>::max());
    using Item = std::pair<float, int>; // (distance, local vertex)
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    const float                                                      rootBand = 0.05f * (vHi - vLo);
    for (std::size_t k = 0; k < n; ++k) {
        const float v = uvs[static_cast<std::size_t>(card.vertices[k])].y;
        if (rootAtMin ? v <= vLo + rootBand : v >= vHi - rootBand) {
            distance[k] = 0.0f;
            open.emplace(0.0f, static_cast<int>(k));
        }
    }
    while (!open.empty()) {
        const auto [at, k] = open.top();
        open.pop();
        if (at > distance[static_cast<std::size_t>(k)]) {
            continue;
        }
        for (const auto& [other, length] : edges.of(card.vertices[static_cast<std::size_t>(k)])) {
            const auto it = local.find(other);
            if (it == local.end()) {
                continue; // (a piece is connected: every edge of its vertices is its own)
            }
            const float through = at + length;
            if (through < distance[static_cast<std::size_t>(it->second)]) {
                distance[static_cast<std::size_t>(it->second)] = through;
                open.emplace(through, it->second);
            }
        }
    }
    float reach = 0.0f;
    for (const float d : distance) {
        if (d == std::numeric_limits<float>::max()) {
            return false; // (a vertex the root end does not reach)
        }
        reach = std::max(reach, d);
    }
    if (reach < 0.005f) {
        return false; // (a speck)
    }
    // The line: local-linear Gaussian means at even distances.
    const int           samples = std::clamp(static_cast<int>(std::lround(static_cast<double>(n) / 4.0)), 2, 20);
    const double        sigma = static_cast<double>(reach) / static_cast<double>(samples);
    std::vector<double> weight(n);
    card.line.clear();
    card.lineS.clear();
    for (int s = 0; s <= samples; ++s) {
        const double at = static_cast<double>(reach) * static_cast<double>(s) / static_cast<double>(samples);
        double       sum = 0.0, dSum = 0.0;
        glm::dvec3   pSum(0.0);
        for (std::size_t k = 0; k < n; ++k) {
            const double e = (static_cast<double>(distance[k]) - at) / sigma;
            weight[k] = std::exp(-0.5 * e * e);
            sum += weight[k];
            dSum += weight[k] * static_cast<double>(distance[k]);
            pSum += weight[k] * glm::dvec3(positions[static_cast<std::size_t>(card.vertices[k])]);
        }
        const double     dMean = dSum / sum;
        const glm::dvec3 pMean = pSum / sum;
        double           dd = 0.0;
        glm::dvec3       dp(0.0);
        for (std::size_t k = 0; k < n; ++k) {
            const double e = static_cast<double>(distance[k]) - dMean;
            dd += weight[k] * e * e;
            dp += weight[k] * e * (glm::dvec3(positions[static_cast<std::size_t>(card.vertices[k])]) - pMean);
        }
        const glm::dvec3 point = dd > 1.0e-18 ? pMean + dp / dd * (at - dMean) : pMean;
        card.line.push_back(glm::vec3(point));
        card.lineS.push_back(s == 0 ? 0.0f : card.lineS.back() + glm::length(card.line.back() - card.line[card.line.size() - 2]));
    }
    const float length = card.lineS.back();
    if (length < 0.005f) {
        return false; // (a speck)
    }
    // Each vertex's arc length (the line's at its distance), and how far it stands off the line.
    float off = 0.0f;
    card.vertexS.resize(n);
    for (std::size_t k = 0; k < n; ++k) {
        const float     x = distance[k] / reach * static_cast<float>(samples);
        const int       j = std::min(static_cast<int>(x), samples - 1);
        const float     t = x - static_cast<float>(j);
        const auto      sj = static_cast<std::size_t>(j);
        card.vertexS[k] = card.lineS[sj] + t * (card.lineS[sj + 1] - card.lineS[sj]);
        const glm::vec3 onLine = card.line[sj] + t * (card.line[sj + 1] - card.line[sj]);
        off += glm::length(positions[static_cast<std::size_t>(card.vertices[k])] - onLine);
    }
    off /= static_cast<float>(n);
    return off < 0.75f * length;
}

/// A piece's centerline: the mean place of each row of vertices sharing a v (rounded to 1e-4), or
/// of kRowBands bands of v where there are more than kMostRows rows, between the first row and the
/// last as they are (a card's ends are its ends: read as the means of its first and last bands,
/// the line stopped half a band short of each, and what lay beyond rode the end as one piece — and
/// a card ROUNDED at import, hairround.h, has several times the rows it was modelled with);
/// ordered from the low v when
/// @p rootAtMin, else from the high v — or, where its rows hold under four thirds of a vertex on
/// average (the v of a row's vertices differs), by geodesic distance (geodesicCenterline, over
/// @p edges). False for a piece that is no strip.
bool centerline(const std::vector<glm::vec3>& positions, const std::vector<glm::vec2>& uvs, const Edges& edges, Card& card, bool rootAtMin) {
    std::vector<std::pair<float, int>> byV; // (v, vertex)
    byV.reserve(card.vertices.size());
    float vLo = std::numeric_limits<float>::max(), vHi = std::numeric_limits<float>::lowest();
    for (const int i : card.vertices) {
        const float v = uvs[static_cast<std::size_t>(i)].y;
        byV.emplace_back(v, i);
        vLo = std::min(vLo, v);
        vHi = std::max(vHi, v);
    }
    if (!(vHi - vLo > 1.0e-4f)) {
        return false; // (no long axis to read)
    }
    std::sort(byV.begin(), byV.end());
    // The rows: each run of vertices that share a v (to 1e-4), or kRowBands bands of v.
    std::vector<std::pair<float, glm::vec3>> rows; // (v, mean place)
    {
        std::vector<std::pair<float, glm::vec3>> exact;
        std::size_t                              start = 0;
        while (start < byV.size()) {
            const float  v0 = std::round(byV[start].first * 1.0e4f);
            std::size_t  end = start;
            glm::vec3    sum(0.0f);
            float        vSum = 0.0f;
            while (end < byV.size() && std::round(byV[end].first * 1.0e4f) == v0) {
                sum += positions[static_cast<std::size_t>(byV[end].second)];
                vSum += byV[end].first;
                ++end;
            }
            if (end == start) {
                return false; // (a v that equals nothing, itself included: zoneCards refuses such a zone)
            }
            const float count = static_cast<float>(end - start);
            exact.emplace_back(vSum / count, sum / count);
            start = end;
        }
        if (exact.size() * 4 > card.vertices.size() * 3 && !kRowsAlways) {
            return geodesicCenterline(positions, uvs, edges, card, rootAtMin, vLo, vHi);
        }
        if (exact.size() <= kMostRows) {
            rows = std::move(exact);
        } else {
            constexpr int kBands = kRowBands;
            std::vector<glm::vec3> sum(kBands, glm::vec3(0.0f));
            std::vector<float>     vSum(kBands, 0.0f);
            std::vector<int>       count(kBands, 0);
            for (const auto& [v, i] : byV) {
                const int band = std::clamp(static_cast<int>((v - vLo) / (vHi - vLo) * kBands), 0, kBands - 1);
                sum[static_cast<std::size_t>(band)] += positions[static_cast<std::size_t>(i)];
                vSum[static_cast<std::size_t>(band)] += v;
                ++count[static_cast<std::size_t>(band)];
            }
            for (int b = 0; b < kBands; ++b) {
                if (count[static_cast<std::size_t>(b)] > 0) {
                    const float c = static_cast<float>(count[static_cast<std::size_t>(b)]);
                    rows.emplace_back(vSum[static_cast<std::size_t>(b)] / c, sum[static_cast<std::size_t>(b)] / c);
                }
            }
            // (The first row and the last as they are, where a band's mean stands in from them.)
            if (!kBandEndsAsMeans && !rows.empty()) {
                if (exact.front().first < rows.front().first - 1.0e-6f) {
                    rows.insert(rows.begin(), exact.front());
                }
                if (exact.back().first > rows.back().first + 1.0e-6f) {
                    rows.push_back(exact.back());
                }
            }
        }
    }
    if (rows.size() < 2) {
        return false;
    }
    // The line from the root, with each row's arc length along it.
    if (!rootAtMin) {
        std::reverse(rows.begin(), rows.end());
    }
    card.line.clear();
    card.lineS.clear();
    std::vector<float> lineV;
    float              s = 0.0f;
    for (std::size_t r = 0; r < rows.size(); ++r) {
        if (r > 0) {
            s += glm::length(rows[r].second - rows[r - 1].second);
        }
        card.line.push_back(rows[r].second);
        card.lineS.push_back(s);
        lineV.push_back(rows[r].first);
    }
    if (s < 0.005f) {
        return false; // (a speck)
    }
    // A line that reverses at a quarter of its turns or more went from edge to edge and back: the
    // rows of equal v are no rows across the card (kZigzagRows' note) — read by geodesic distance.
    if (!kZigzagRows && !kRowsAlways && card.line.size() >= 6 && reversalsOf(card.line) * 4 >= static_cast<int>(card.line.size()) - 2) {
        return geodesicCenterline(positions, uvs, edges, card, rootAtMin, vLo, vHi);
    }
    // A STRIP is longer than it is wide: the vertices stand off the line less than its length.
    float off = 0.0f;
    card.vertexS.resize(card.vertices.size());
    for (std::size_t k = 0; k < card.vertices.size(); ++k) {
        const int   i = card.vertices[k];
        const float v = uvs[static_cast<std::size_t>(i)].y;
        // The arc length at v: the line's v runs one way (rising from the root at the low v, or
        // falling), interpolated between the two rows about it.
        std::size_t j = 0;
        while (j + 2 < lineV.size() && (rootAtMin ? lineV[j + 1] < v : lineV[j + 1] > v)) {
            ++j;
        }
        const float span = lineV[j + 1] - lineV[j];
        const float t = std::abs(span) > 1.0e-9f ? std::clamp((v - lineV[j]) / span, 0.0f, 1.0f) : 0.0f;
        card.vertexS[k] = card.lineS[j] + t * (card.lineS[j + 1] - card.lineS[j]);
        const glm::vec3 onLine = card.line[j] + t * (card.line[j + 1] - card.line[j]);
        off += glm::length(positions[static_cast<std::size_t>(i)] - onLine);
    }
    off /= static_cast<float>(card.vertices.size());
    return off < 0.75f * s;
}

} // namespace

// --- A zone's cards ------------------------------------------------------------------------------

bool detail::zoneCards(const MeshIn& mesh, int meshIndex, const PointGrid* head, std::vector<Card>& strips, bool& rootAtMin,
                       int* ownRoots) {
    strips.clear();
    rootAtMin = true;
    if (ownRoots != nullptr) {
        *ownRoots = 0;
    }
    if (mesh.positions == nullptr || mesh.uvs == nullptr || mesh.indices == nullptr || mesh.uvs->size() != mesh.positions->size()) {
        return false;
    }
    const std::vector<glm::vec3>& positions = *mesh.positions;
    const std::vector<glm::vec2>& uvs = *mesh.uvs;
    // A DAMAGED TEXTURE COORDINATE (a v or a u that is no number: the import's mesh repair looks at
    // positions alone) leaves the rows no order — sorted by it they are in none, and a row "of
    // vertices sharing that v" never ends. Such a zone is no card zone.
    for (const glm::vec2& uv : uvs) {
        if (!std::isfinite(uv.x) || !std::isfinite(uv.y)) {
            return false;
        }
    }
    const std::vector<int>        piece = detail::piecesOf(positions.size(), *mesh.indices);
    std::unordered_map<int, std::size_t> slot;
    std::vector<Card>                    pieces;
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const auto [it, added] = slot.emplace(piece[i], pieces.size());
        if (added) {
            pieces.emplace_back();
            pieces.back().mesh = meshIndex;
        }
        pieces[it->second].vertices.push_back(static_cast<int>(i));
    }
    // Which end is the root: the end nearer the head's skin. A card whose two ends lie clearly apart
    // from the head (kOwnRootClear) says so itself; the others take the vote of the zone's cards (a
    // tool lays most of a zone's cards out the same way round, but not always all of them: a
    // texture with some strips painted root-down and some root-up).
    std::vector<int> own(pieces.size(), -1); // Per piece: 1 = its root at the low v, 0 = at the high v, -1 = the zone's.
    if (head != nullptr && !head->empty()) {
        int votes[2] = {0, 0};
        for (std::size_t p = 0; p < pieces.size(); ++p) {
            const Card& c = pieces[p];
            if (c.vertices.size() < 4 || c.vertices.size() > detail::kMostCardVertices) {
                continue;
            }
            std::vector<std::pair<float, int>> byV;
            for (const int i : c.vertices) {
                byV.emplace_back(uvs[static_cast<std::size_t>(i)].y, i);
            }
            std::sort(byV.begin(), byV.end());
            if (!(byV.back().first - byV.front().first > 1.0e-4f)) {
                continue;
            }
            const std::size_t end = std::max<std::size_t>(1, byV.size() * 8 / 100);
            float             lo = 0.0f, hi = 0.0f;
            for (std::size_t k = 0; k < end; ++k) {
                lo += head->nearest(positions[static_cast<std::size_t>(byV[k].second)], 0.15f);
                hi += head->nearest(positions[static_cast<std::size_t>(byV[byV.size() - 1 - k].second)], 0.15f);
            }
            lo /= static_cast<float>(end);
            hi /= static_cast<float>(end);
            if (std::abs(lo - hi) > 0.004f) {
                ++votes[lo < hi ? 0 : 1];
            }
            if (!kRootByZone && std::abs(lo - hi) > kOwnRootClear) {
                own[p] = lo < hi ? 1 : 0;
            }
        }
        rootAtMin = votes[0] >= votes[1];
    }
    // The strips; a zone whose pieces are mostly no strips (a solid hair shell) is no card zone.
    const Edges edges(positions, *mesh.indices);
    std::size_t stripVertices = 0;
    int         against = 0;
    for (std::size_t p = 0; p < pieces.size(); ++p) {
        Card& c = pieces[p];
        if (c.vertices.size() < 3 || c.vertices.size() > detail::kMostCardVertices) {
            continue;
        }
        const bool atMin = own[p] < 0 ? rootAtMin : own[p] == 1;
        if (centerline(positions, uvs, edges, c, atMin)) {
            if (kCardTrace >= 2 || (kCardTrace == 1 && c.length() > 0.4f)) {
                glm::vec3 lo(std::numeric_limits<float>::max()), hi(std::numeric_limits<float>::lowest());
                for (const glm::vec3& q : c.line) {
                    lo = glm::min(lo, q);
                    hi = glm::max(hi, q);
                }
                std::fprintf(stderr,
                             "[hair-card] zone %d piece %zu: %zu vertices, line %zu points (%d reversing) %.1f mm, reaching %.0f %.0f %.0f mm; root %.3f %.3f "
                             "%.3f, tip %.3f %.3f %.3f\n",
                             meshIndex, p, c.vertices.size(), c.line.size(), reversalsOf(c.line), static_cast<double>(c.length() * 1000.0f),
                             static_cast<double>((hi.x - lo.x) * 1000.0f), static_cast<double>((hi.y - lo.y) * 1000.0f),
                             static_cast<double>((hi.z - lo.z) * 1000.0f), static_cast<double>(c.line.front().x),
                             static_cast<double>(c.line.front().y), static_cast<double>(c.line.front().z), static_cast<double>(c.line.back().x),
                             static_cast<double>(c.line.back().y), static_cast<double>(c.line.back().z));
            }
            stripVertices += c.vertices.size();
            strips.push_back(std::move(c));
            against += atMin != rootAtMin ? 1 : 0;
        }
    }
    if (strips.size() < 8 || stripVertices * 2 < positions.size()) {
        strips.clear();
        return false;
    }
    if (ownRoots != nullptr) {
        *ownRoots = against;
    }
    return true;
}

// --- The interface (hairbuild.h) -------------------------------------------------------------------

bool nameIsHair(const std::string& name) {
    bool hair = false;
    for (const std::string& w : wordsOf(name)) {
        if (anyOf(w, {"lash", "lashes", "eyelash", "eyelashes", "brow", "brows", "eyebrow", "eyebrows", "scalp", "beard", "mustache",
                      "moustache", "stubble", "goatee", "sideburn", "sideburns"})) {
            return false;
        }
        if (w.rfind("hair", 0) == 0 || anyOf(w, {"bang", "bangs", "fringe", "ponytail", "ponytails", "pony", "pigtail", "pigtails",
                                                  "braid", "braids", "bun", "buns", "mohawk", "afro", "dread", "dreads", "dreadlock",
                                                  "dreadlocks", "wig", "ahoge", "tress", "tresses"})) {
            hair = true;
        }
    }
    return hair;
}

bool nameIsHairAccessory(const std::string& name) {
    for (const std::string& w : wordsOf(name)) {
        if (anyOf(w, {"clip", "clips", "hairclip", "hairclips", "band", "bands", "hairband", "hairbands", "headband", "headbands", "pin",
                      "pins", "hairpin", "hairpins", "barrette", "barrettes", "scrunchie", "scrunchies", "tie", "ties", "hairtie", "stick",
                      "sticks", "comb", "combs", "tiara", "accessory", "accessories"})) {
            return true;
        }
    }
    return false;
}

bool nameIsBraid(const std::string& name) {
    for (const std::string& w : wordsOf(name)) {
        if (anyOf(w, {"braid", "braids", "braided", "plait", "plaits", "dread", "dreads", "dreadlock", "dreadlocks", "cornrow", "cornrows"})) {
            return true;
        }
    }
    return false;
}

bool isCardZone(const MeshIn& mesh) {
    std::vector<Card> strips;
    bool              rootAtMin = true;
    return detail::zoneCards(mesh, 0, nullptr, strips, rootAtMin);
}

} // namespace pose::hair
