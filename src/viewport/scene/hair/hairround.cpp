// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairround.cpp
 * @brief THE HAIR, ROUNDED (hairround.h has the why and the rules): a card zone's cards that are
 *        regular grids cut finer along their length where they turn, each new point on the
 *        centripetal Catmull-Rom curve through its rail. Qt-free (std + GLM).
 *
 * IN ORDER:
 *   curveWeights   the four weights of the curve through four points of a rail, at a place between
 *                  the middle two (an end, and a fold, continued by its point reflection);
 *   readGrid       a connected piece read as a grid: its rows (vertices sharing a v), its columns
 *                  (their order along u), every triangle a half of a cell — or not a grid;
 *   planCuts       how sharply each row of a grid turns, which rows are folds, and into how many
 *                  pieces each row interval is cut;
 *   addVertices    the new vertices of a grid's cut intervals (the recipe: RoundedVertex);
 *   roundCards     the zone: its pieces, each grid planned and cut, its triangles written anew.
 */

#include "hairround.h"

#include "hairbuild_detail.h" // piecesOf

#include "envlever.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <unordered_map>
#include <utility>

namespace pose::hair {

namespace {

/// The cards as modelled, as before 2026-12-19 (POSESTUDIO_HAIR_AS_MODELLED): nothing is cut — a
/// curl modelled as straight pieces shows every strand painted on its card turning the same corner.
const bool kAsModelled = pose::envSet("POSESTUDIO_HAIR_AS_MODELLED");
/// The turn a piece may hold and the most pieces an interval is cut into, for a look without a
/// rebuild (POSESTUDIO_HAIR_ROUND_TURN, degrees; POSESTUDIO_HAIR_ROUND_MOST): kRoundTurnDeg and
/// kRoundMost unless set.
const float kTurnDeg = std::max(1.0f, pose::envNonEmptyOr("POSESTUDIO_HAIR_ROUND_TURN", kRoundTurnDeg));
const int   kMost = std::clamp(pose::envIntOr("POSESTUDIO_HAIR_ROUND_MOST", kRoundMost), 1, 16);

constexpr float kDegrees = 57.29577951f;
/// Two vertices are in one ROW when their texture v differ by no more than this, and two vertices
/// of a row are in different COLUMNS when their u differ by more than kColumnApart.
constexpr float kRowApart = 2.0e-5f;
constexpr float kColumnApart = 1.0e-6f;
/// A grid wider than this many columns is no hair card (a cap, a sheet): left alone.
constexpr int kMostColumns = 64;

/// The angle (degrees) between two vectors; 0 where either has no length.
float turnBetween(const glm::vec3& a, const glm::vec3& b) {
    const float la = glm::length(a), lb = glm::length(b);
    if (la < 1.0e-9f || lb < 1.0e-9f) {
        return 0.0f;
    }
    return std::acos(std::clamp(glm::dot(a, b) / (la * lb), -1.0f, 1.0f)) * kDegrees;
}

/// THE CURVE: the weights @p w of the four points p0..p3 in the centripetal Catmull-Rom curve
/// through them, @p t of the way from p1 to p2 (Barry and Goldman's pyramid, run on the points'
/// weights). @p d01, @p d12, @p d23 are the distances between the points. Without a p0 (@p has0
/// false: the rail's first point, or a fold) the curve is continued past p1 by p2's point
/// reflection in it, which leaves it straight on from p1 — the reflected point's weight is folded
/// into p1's and p2's, and w[0] is 0; likewise without a p3.
void curveWeights(float d01, float d12, float d23, float t, bool has0, bool has3, float w[4]) {
    w[0] = 0.0f;
    w[1] = 1.0f - t;
    w[2] = t;
    w[3] = 0.0f;
    if (d12 < 1.0e-9f) {
        return; // (the two points are one: the chord)
    }
    // A point that lies on its neighbour says nothing of the way the rail runs: as without it.
    has0 = has0 && d01 > 1.0e-5f * d12;
    has3 = has3 && d23 > 1.0e-5f * d12;
    const double k0 = 0.0;
    const double k1 = k0 + std::sqrt(static_cast<double>(has0 ? d01 : d12));
    const double k2 = k1 + std::sqrt(static_cast<double>(d12));
    const double k3 = k2 + std::sqrt(static_cast<double>(has3 ? d23 : d12));
    const double u = k1 + static_cast<double>(t) * (k2 - k1);
    // Each level a blend of the one before; a point is its four weights.
    struct Weights {
        double v[4];
    };
    const auto blend = [](const Weights& a, const Weights& b, double ka, double kb, double at) {
        Weights      r{};
        const double fa = (kb - at) / (kb - ka), fb = (at - ka) / (kb - ka);
        for (int i = 0; i < 4; ++i) {
            r.v[i] = fa * a.v[i] + fb * b.v[i];
        }
        return r;
    };
    const Weights p0{{1.0, 0.0, 0.0, 0.0}}, p1{{0.0, 1.0, 0.0, 0.0}}, p2{{0.0, 0.0, 1.0, 0.0}}, p3{{0.0, 0.0, 0.0, 1.0}};
    const Weights a1 = blend(p0, p1, k0, k1, u), a2 = blend(p1, p2, k1, k2, u), a3 = blend(p2, p3, k2, k3, u);
    const Weights b1 = blend(a1, a2, k0, k2, u), b2 = blend(a2, a3, k1, k3, u);
    Weights       c = blend(b1, b2, k1, k2, u);
    if (!has0) { // p0 = 2 p1 - p2
        c.v[1] += 2.0 * c.v[0];
        c.v[2] -= c.v[0];
        c.v[0] = 0.0;
    }
    if (!has3) { // p3 = 2 p2 - p1
        c.v[2] += 2.0 * c.v[3];
        c.v[1] -= c.v[3];
        c.v[3] = 0.0;
    }
    for (int i = 0; i < 4; ++i) {
        w[i] = static_cast<float>(c.v[i]);
    }
}

/// One card read as a GRID.
struct Grid {
    int                        rows = 0, columns = 0;
    std::vector<std::uint32_t> vertex; ///< rows x columns: the zone's vertex at (row, column).
    std::vector<float>         turn;   ///< Per row: the sharpest turn (degrees) any column makes there (0 at the ends).
    std::vector<char>          fold;   ///< Per row: 1 where that turn is a fold (kRoundFoldDeg).
    std::vector<int>           pieces; ///< Per row interval (rows - 1): how many pieces it is cut into.
    /// Per row interval: the first vertex added to it (its sub-row 1, column 0), as an index into
    /// Rounded::added; sub-row k's column c is at first + (k - 1) * columns + c.
    std::vector<std::uint32_t> firstAdded;
    std::uint32_t              at(int row, int column) const {
        return vertex[static_cast<std::size_t>(row) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(column)];
    }
};

/// Where a vertex stands in its card's grid.
struct GridPlace {
    int grid = -1; ///< Its grid (an index into the zone's grids), or -1: no grid's.
    int row = 0, column = 0;
};

/// Reads the connected piece whose vertices are @p vertices and whose triangles are @p triangles
/// (each the index of its first corner in @p indices) as a GRID: rows of vertices that share a v,
/// the same number in every row and three rows at least, ordered along u within a row, every
/// triangle a half of a cell between two rows and two columns next to each other, every cell two
/// triangles over its four corners. @p place (per vertex of the zone) gets the piece's rows and
/// columns as scratch, whether or not the piece is a grid. False for a piece that is none.
bool readGrid(const std::vector<glm::vec2>& uvs, const std::vector<std::uint32_t>& indices, const std::vector<std::uint32_t>& vertices,
              const std::vector<std::size_t>& triangles, std::vector<GridPlace>& place, Grid& grid) {
    if (vertices.size() < 6 || triangles.size() < 4) {
        return false; // (under three rows of two)
    }
    for (const std::uint32_t v : vertices) {
        if (!std::isfinite(uvs[v].x) || !std::isfinite(uvs[v].y)) {
            return false; // (a damaged texture coordinate: its rows and columns have no order)
        }
    }
    // The rows: the vertices in order of v, a new row where v steps.
    std::vector<std::uint32_t> byV = vertices;
    std::sort(byV.begin(), byV.end(), [&uvs](std::uint32_t a, std::uint32_t b) {
        return uvs[a].y != uvs[b].y ? uvs[a].y < uvs[b].y : a < b;
    });
    std::vector<std::size_t> rowStart{0};
    for (std::size_t k = 1; k < byV.size(); ++k) {
        if (uvs[byV[k]].y - uvs[byV[k - 1]].y > kRowApart) {
            rowStart.push_back(k);
        }
    }
    const std::size_t rows = rowStart.size();
    if (rows < 3 || byV.size() % rows != 0) {
        return false;
    }
    const std::size_t columns = byV.size() / rows;
    if (columns < 2 || columns > static_cast<std::size_t>(kMostColumns)) {
        return false;
    }
    for (std::size_t r = 0; r < rows; ++r) {
        if (rowStart[r] != r * columns) {
            return false; // (rows of different sizes)
        }
        // The columns: a row's vertices in order of u, each apart from the next.
        const auto first = byV.begin() + static_cast<std::ptrdiff_t>(r * columns);
        std::sort(first, first + static_cast<std::ptrdiff_t>(columns), [&uvs](std::uint32_t a, std::uint32_t b) {
            return uvs[a].x != uvs[b].x ? uvs[a].x < uvs[b].x : a < b;
        });
        for (std::size_t c = 0; c < columns; ++c) {
            const std::uint32_t v = byV[r * columns + c];
            if (c > 0 && !(uvs[v].x - uvs[byV[r * columns + c - 1]].x > kColumnApart)) {
                return false; // (two vertices of a row at one u: no telling their columns)
            }
            place[v].row = static_cast<int>(r);
            place[v].column = static_cast<int>(c);
        }
    }
    // The cells: every triangle three corners of one, every cell two triangles over its four.
    if (triangles.size() != 2 * (rows - 1) * (columns - 1)) {
        return false;
    }
    std::vector<unsigned char> corners((rows - 1) * (columns - 1), 0);
    std::vector<unsigned char> halves((rows - 1) * (columns - 1), 0);
    for (const std::size_t t : triangles) {
        int rowLo = 1 << 30, rowHi = -1, columnLo = 1 << 30, columnHi = -1;
        for (int e = 0; e < 3; ++e) {
            const GridPlace& p = place[indices[t + static_cast<std::size_t>(e)]];
            rowLo = std::min(rowLo, p.row);
            rowHi = std::max(rowHi, p.row);
            columnLo = std::min(columnLo, p.column);
            columnHi = std::max(columnHi, p.column);
        }
        if (rowHi - rowLo != 1 || columnHi - columnLo != 1) {
            return false;
        }
        const std::size_t cell = static_cast<std::size_t>(rowLo) * (columns - 1) + static_cast<std::size_t>(columnLo);
        unsigned char     mask = 0;
        for (int e = 0; e < 3; ++e) {
            const GridPlace& p = place[indices[t + static_cast<std::size_t>(e)]];
            mask = static_cast<unsigned char>(mask | (1u << ((p.row - rowLo) * 2 + (p.column - columnLo))));
        }
        if (mask != 0b0111 && mask != 0b1011 && mask != 0b1101 && mask != 0b1110) {
            return false; // (a corner twice: a triangle with no area in the grid)
        }
        corners[cell] = static_cast<unsigned char>(corners[cell] | mask);
        ++halves[cell];
    }
    for (std::size_t cell = 0; cell < corners.size(); ++cell) {
        if (halves[cell] != 2 || corners[cell] != 0b1111) {
            return false;
        }
    }
    grid.rows = static_cast<int>(rows);
    grid.columns = static_cast<int>(columns);
    grid.vertex = std::move(byV);
    return true;
}

/// Plans @p grid's cuts: per row the sharpest turn any of its rails makes there and whether it is a
/// fold, and per row interval how many pieces it is cut into — as many as the sharper turn of its
/// two ends holds kRoundTurnDeg, kRoundMost at most, and none shorter than @p shortest (m).
/// Returns the sharpest turn that is no fold.
float planCuts(const std::vector<glm::vec3>& positions, float shortest, Grid& grid) {
    const int rows = grid.rows, columns = grid.columns;
    grid.turn.assign(static_cast<std::size_t>(rows), 0.0f);
    grid.fold.assign(static_cast<std::size_t>(rows), 0);
    float sharpest = 0.0f;
    for (int r = 1; r + 1 < rows; ++r) {
        float turn = 0.0f;
        for (int c = 0; c < columns; ++c) {
            turn = std::max(turn, turnBetween(positions[grid.at(r, c)] - positions[grid.at(r - 1, c)],
                                              positions[grid.at(r + 1, c)] - positions[grid.at(r, c)]));
        }
        grid.turn[static_cast<std::size_t>(r)] = turn;
        grid.fold[static_cast<std::size_t>(r)] = turn > kRoundFoldDeg ? 1 : 0;
        if (turn <= kRoundFoldDeg) {
            sharpest = std::max(sharpest, turn);
        }
    }
    grid.pieces.assign(static_cast<std::size_t>(rows - 1), 1);
    for (int r = 0; r + 1 < rows; ++r) {
        const auto  at = static_cast<std::size_t>(r);
        const float turn = std::max(grid.fold[at] != 0 ? 0.0f : grid.turn[at], grid.fold[at + 1] != 0 ? 0.0f : grid.turn[at + 1]);
        int         pieces = std::clamp(static_cast<int>(std::ceil(turn / kTurnDeg - 1.0e-3f)), 1, kMost);
        float       length = 1.0e9f;
        for (int c = 0; c < columns; ++c) {
            length = std::min(length, glm::length(positions[grid.at(r + 1, c)] - positions[grid.at(r, c)]));
        }
        pieces = std::min(pieces, std::max(1, static_cast<int>(length / shortest)));
        grid.pieces[at] = pieces;
    }
    return sharpest;
}

/// Adds the vertices of @p grid's cut intervals to @p added (Grid::firstAdded says where each
/// interval's begin): per sub-row and column, the place on the curve through the column's four
/// rows about the interval — a rail's end and a fold continued by reflection (curveWeights).
void addVertices(const std::vector<glm::vec3>& positions, Grid& grid, std::vector<RoundedVertex>& added) {
    const int rows = grid.rows, columns = grid.columns;
    grid.firstAdded.assign(static_cast<std::size_t>(rows - 1), 0);
    for (int r = 0; r + 1 < rows; ++r) {
        const auto at = static_cast<std::size_t>(r);
        const int  pieces = grid.pieces[at];
        grid.firstAdded[at] = static_cast<std::uint32_t>(added.size());
        if (pieces < 2) {
            continue;
        }
        const bool has0 = r > 0 && grid.fold[at] == 0;
        const bool has3 = r + 2 < rows && grid.fold[at + 1] == 0;
        for (int k = 1; k < pieces; ++k) {
            for (int c = 0; c < columns; ++c) {
                RoundedVertex v;
                v.from[1] = grid.at(r, c);
                v.from[2] = grid.at(r + 1, c);
                v.from[0] = has0 ? grid.at(r - 1, c) : v.from[1];
                v.from[3] = has3 ? grid.at(r + 2, c) : v.from[2];
                v.t = static_cast<float>(k) / static_cast<float>(pieces);
                curveWeights(glm::length(positions[v.from[1]] - positions[v.from[0]]), glm::length(positions[v.from[2]] - positions[v.from[1]]),
                             glm::length(positions[v.from[3]] - positions[v.from[2]]), v.t, has0, has3, v.weight);
                added.push_back(v);
            }
        }
    }
}

/// Where the recipe @p v puts its vertex.
glm::vec3 placeOf(const std::vector<glm::vec3>& positions, const RoundedVertex& v) {
    return v.weight[0] * positions[v.from[0]] + v.weight[1] * positions[v.from[1]] + v.weight[2] * positions[v.from[2]] +
           v.weight[3] * positions[v.from[3]];
}

/// The sharpest turn (degrees) along @p grid's rails once cut, folds apart.
float sharpestRounded(const std::vector<glm::vec3>& positions, const Grid& grid, const std::vector<RoundedVertex>& added) {
    float                  sharpest = 0.0f;
    std::vector<glm::vec3> rail;
    std::vector<char>      isFold;
    for (int c = 0; c < grid.columns; ++c) {
        rail.clear();
        isFold.clear();
        for (int r = 0; r < grid.rows; ++r) {
            rail.push_back(positions[grid.at(r, c)]);
            isFold.push_back(grid.fold[static_cast<std::size_t>(r)]);
            if (r + 1 < grid.rows) {
                const auto at = static_cast<std::size_t>(r);
                for (int k = 1; k < grid.pieces[at]; ++k) {
                    rail.push_back(placeOf(positions, added[grid.firstAdded[at] + static_cast<std::size_t>((k - 1) * grid.columns + c)]));
                    isFold.push_back(0);
                }
            }
        }
        for (std::size_t i = 1; i + 1 < rail.size(); ++i) {
            if (isFold[i] == 0) {
                sharpest = std::max(sharpest, turnBetween(rail[i] - rail[i - 1], rail[i + 1] - rail[i]));
            }
        }
    }
    return sharpest;
}

} // namespace

Rounded roundCards(const MeshIn& mesh, float scale) {
    Rounded out;
    if (kAsModelled || mesh.positions == nullptr || mesh.uvs == nullptr || mesh.indices == nullptr ||
        mesh.uvs->size() != mesh.positions->size()) {
        return out;
    }
    const std::vector<glm::vec3>&     positions = *mesh.positions;
    const std::vector<glm::vec2>&     uvs = *mesh.uvs;
    const std::vector<std::uint32_t>& indices = *mesh.indices;
    const std::size_t                 count = positions.size();
    const auto                        inRange = [&](std::size_t t) {
        return indices[t] < count && indices[t + 1] < count && indices[t + 2] < count;
    };

    // The pieces: each one's vertices and triangles, in the zone's order.
    const std::vector<int>                  piece = detail::piecesOf(count, indices);
    std::unordered_map<int, std::size_t>    slotOf;
    std::vector<std::vector<std::uint32_t>> verticesOf;
    std::vector<std::vector<std::size_t>>   trianglesOf;
    std::vector<std::size_t>                slot(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto [it, isNew] = slotOf.emplace(piece[i], verticesOf.size());
        if (isNew) {
            verticesOf.emplace_back();
            trianglesOf.emplace_back();
        }
        slot[i] = it->second;
        verticesOf[it->second].push_back(static_cast<std::uint32_t>(i));
    }
    for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
        if (inRange(t)) {
            trianglesOf[slot[indices[t]]].push_back(t);
        }
    }

    // Each piece that is a grid, planned and cut.
    const float            shortest = kRoundShortest * std::max(0.25f, scale);
    std::vector<Grid>      grids;
    std::vector<GridPlace> place(count);
    for (std::size_t p = 0; p < verticesOf.size(); ++p) {
        if (verticesOf[p].size() < 3) {
            continue;
        }
        ++out.cards;
        Grid grid;
        if (!readGrid(uvs, indices, verticesOf[p], trianglesOf[p], place, grid)) {
            continue;
        }
        ++out.grids;
        const float sharpest = planCuts(positions, shortest, grid);
        out.sharpestBefore = std::max(out.sharpestBefore, sharpest);
        // A CARD STAYS A CARD: cut past the most vertices a piece may have and still be read as one
        // (detail::kMostCardVertices), it would be drawn rounded and no longer hang — left as modelled.
        std::size_t cut = verticesOf[p].size();
        for (const int pieces : grid.pieces) {
            cut += static_cast<std::size_t>(std::max(pieces - 1, 0)) * static_cast<std::size_t>(grid.columns);
        }
        if (verticesOf[p].size() <= detail::kMostCardVertices && cut > detail::kMostCardVertices) {
            out.sharpestAfter = std::max(out.sharpestAfter, sharpest);
            continue;
        }
        const std::size_t before = out.added.size();
        addVertices(positions, grid, out.added);
        out.sharpestAfter = std::max(out.sharpestAfter, sharpestRounded(positions, grid, out.added));
        if (out.added.size() == before) {
            continue; // (a card that turns nowhere sharply: as modelled)
        }
        ++out.rounded;
        for (const std::uint32_t v : verticesOf[p]) {
            place[v].grid = static_cast<int>(grids.size());
        }
        grids.push_back(std::move(grid));
    }
    if (out.added.empty()) {
        return out;
    }

    // The triangles anew, in their order: a cut cell's half once per piece of its interval, its
    // corners on the lower row at the piece's lower sub-row and the others at the upper one — the
    // winding and the diagonal as modelled.
    const auto base = static_cast<std::uint32_t>(count);
    out.indices.reserve(indices.size() * 2);
    for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
        const int g = inRange(t) ? place[indices[t]].grid : -1;
        if (g < 0) {
            out.indices.insert(out.indices.end(), {indices[t], indices[t + 1], indices[t + 2]});
            continue;
        }
        const Grid& grid = grids[static_cast<std::size_t>(g)];
        const int   row = std::min({place[indices[t]].row, place[indices[t + 1]].row, place[indices[t + 2]].row});
        const int   pieces = grid.pieces[static_cast<std::size_t>(row)];
        // The vertex of sub-row k (0 .. pieces) of the interval, in a column.
        const auto subRow = [&](int k, int column) {
            if (k == 0) {
                return grid.at(row, column);
            }
            if (k == pieces) {
                return grid.at(row + 1, column);
            }
            return base + grid.firstAdded[static_cast<std::size_t>(row)] + static_cast<std::uint32_t>((k - 1) * grid.columns + column);
        };
        for (int k = 0; k < pieces; ++k) {
            for (int e = 0; e < 3; ++e) {
                const GridPlace& corner = place[indices[t + static_cast<std::size_t>(e)]];
                out.indices.push_back(subRow(corner.row == row ? k : k + 1, corner.column));
            }
        }
    }
    return out;
}

} // namespace pose::hair
