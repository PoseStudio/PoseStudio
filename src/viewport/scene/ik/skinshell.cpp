// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file skinshell.cpp
 * @brief The skin shell's BUILD (skinshell.h): the skin samples of each field with their normals,
 *        the signed-distance grids, the probes, the self-check, and the cache of built shells.
 *
 * The steps, in order (SkinShellBuilder::run): the mesh sample binned once (a point grid over
 * the whole figure: every neighbour search below reads it); per field — its samples thinned,
 * their normals (pcaNormal, orient, vote), the samples' own grid, the node values (nodeValue) and
 * validities; per probed bone — its points thinned, the extreme ones kept; the self-check.
 * Qt-free (std + GLM).
 */

#include "skinshell.h"

#include "bodymesh.h"
#include "parallelfor.h"
#include "smoothstep.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <utility>

namespace pose {

namespace {

/// IK_SKIN_TRACE: one line per field as built (its samples, spacing, grid and self-check).
const bool kTrace = std::getenv("IK_SKIN_TRACE") != nullptr;
/// IK_SKIN_NO_REDISTANCE: the A/B of redistance() — the fields as their node values were first
/// written (steep where a closed-off end meets flesh the tangent carried on).
const bool kNoRedistance = std::getenv("IK_SKIN_NO_REDISTANCE") != nullptr;
/// IK_SKIN_INNER_SKIN_STAYS: the A/B of SkinShellInput::outerOnly — a field flagged so is made of
/// every surface its bones carry, the ones inside it too, as before 2026-12-07.
const bool kInnerSkinStays = std::getenv("IK_SKIN_INNER_SKIN_STAYS") != nullptr;
/// IK_SKIN_COVER_ANY_SKIN: the A/B of the cover test's facing rule — any of the field's own skin
/// far enough along a sample's normal covers it, whichever way that skin faces and whatever
/// stands before it (the back of an ear is then left out with the back of an eyeball).
const bool kCoverAnySkin = std::getenv("IK_SKIN_COVER_ANY_SKIN") != nullptr;
/// IK_SKIN_NO_MESH_NORMALS: the A/B of the samples' orientation by the render mesh's own normals
/// (buildField, step 2) — every normal oriented by the way out of the bone and the vote alone,
/// as before 2026-12-06 (and as a skeleton dump without normals in its sidecar still is).
const bool kNoMeshNormals = std::getenv("IK_SKIN_NO_MESH_NORMALS") != nullptr;

// THE NUMBERS (metres at the reference figure's size; the builder scales them by the figure's).
constexpr std::size_t kFieldMinPoints = 40;   // less skin than this makes no field
constexpr std::size_t kProbeMinPoints = 4;    // ... and less than this no probes
constexpr float kSampleCell = 0.005f;         // a field's samples: the mesh points thinned to this
// THE SKIN THAT SHOWS (SkinShellInput::outerOnly; buildField, step 2b): a sample is COVERED where
// its normal's line LEAVES the part through the field's own skin — a point of it within
// kCoverReach of the line (or 1.5 sample spacings, on a coarse mesh), between kCoverFrom and
// kCoverFar along it (m, figure-scaled), whose own normal runs WITH the line (their cosine over
// kCoverFacing: skin seen from within) — with no skin before it that the line ENTERS (a point
// from the reach on whose normal runs against the line by as much: skin seen from outside).
constexpr float kCoverReach = 0.008f;
constexpr float kCoverFrom = 0.025f;
constexpr float kCoverFar = 0.30f;
constexpr float kCoverFacing = 0.3f;
constexpr float kCellPerSpacing = 0.75f;      // a grid's spacing as a share of its samples' ...
constexpr float kCellMin = 0.004f;            // ... never finer than this
constexpr float kCellMax = 0.008f;            // ... nor coarser
constexpr int   kNodesMost = 90000;           // a field's nodes at most (the spacing grows to fit)
constexpr float kPad = 0.030f;                // the grid reaches this far beyond the skin's box
constexpr float kBand = 0.040f;               // nearer the skin than this a node's value is the blended one
/// THE RIM IS CLOSED IN THE FIELD ITSELF. A bone's field is made of that bone's skin alone, and
/// past the rim of it (a forearm's field beyond the wrist) the samples' tangent would carry on
/// for ever: a surface that is not there. From kValidFrom spacings past the last sample the
/// stored value RISES by this much per metre further out — the zero level turns inward and
/// closes like a cone — so the field is one continuous function with one gradient everywhere,
/// and a reader needs no weight to fade a contact out by (a row weighted by "how far this is
/// the bone's own skin" cost a pose in a way its own gradient did not show: the solver refused
/// every step near such a rim). The next bone's field is whole there: two fields overlap by
/// kValidFrom spacings, so nothing is left open between them.
constexpr float kRimSlope = 1.5f;
constexpr float kEdgeClear = 0.025f;          // a field reads at least this clear at its grid's faces (m, figure-scaled)
constexpr float kValidFrom = 1.5f;            // a node whose foot lies further than this many sample
constexpr float kValidTo = 2.5f;              //   spacings from its nearest sample is fading / not this bone's
constexpr int   kNormalNeighbours = 12;       // the neighbours a normal is fitted to
constexpr float kNeighbourCell = 0.015f;      // the whole mesh sample's bins
constexpr float kMeshTurnsBelow = -0.3f;      // a sample is turned by the mesh's normal where they meet below this cosine ...
constexpr float kOutTrustedFrom = 0.35f;      // ... unless its way out of the bone agrees with it from this cosine on

/// One node's distance by the Eikonal equation's upwind update: @p a, @p b, @p c the nearer
/// neighbour's distance along each axis (1e30 where there is none), @p h the grid's spacing.
float eikonalUpdate(float a, float b, float c, float h) {
    if (a > b) {
        std::swap(a, b);
    }
    if (b > c) {
        std::swap(b, c);
    }
    if (a > b) {
        std::swap(a, b);
    }
    if (a > 1.0e29f) {
        return 1.0e30f;
    }
    float d = a + h;
    if (d > b) {
        d = 0.5f * (a + b + std::sqrt(std::max(0.0f, 2.0f * h * h - (b - a) * (b - a))));
        if (d > c) {
            const float sum = a + b + c;
            d = (sum + std::sqrt(std::max(0.0f, sum * sum - 3.0f * (a * a + b * b + c * c - h * h)))) / 3.0f;
        }
    }
    return d;
}

/// THE FIELD IS MADE A DISTANCE: its zero level — the skin, and where the field closes itself
/// off — is kept, and every node is given its distance TO it (2026-12-03).
///
/// The node values as first written are a distance near the skin and something else further
/// in: the nearest sample's tangent carried on, which jumps where the nearest sample changes
/// sides, and — the case that was met — a closed-off end. A hand's grid ends in the middle of
/// the wrist, where the clear band at the grid's faces (kEdgeClear, falling a metre a metre
/// inward) runs into flesh the tangent calls four centimetres deep: one node reads a millimetre
/// clear and the next forty deep, a slope of seven to fifteen where a distance has one. A probe
/// crossing such a spot costs fifty to two hundred times what its depth is worth, a hair of
/// motion (0.07mm) raises the cost by more than a whole tick's pull on the cursor, and no step
/// the solver tries is small enough: it refused them all, called it a minimum, and the fold
/// retry's kick then took the pose somewhere else — 6-8cm at a fingertip in one tick with the
/// wrists tied, which is exactly where one hand's skin lies at the open end of the other's
/// field. (Found on the character sweep, read off IK_JS_TRIAL_PLANE_TRACE: a row at 1.8e7 where
/// the shell's rows weigh 3e5.)
///
/// So: the nodes NEXT TO the zero level keep their value unless it is further out than the level
/// can be — a node whose neighbour along a grid line has the other sign lies no further from the
/// level than that crossing, and is brought in to it. A value that IS a distance never exceeds
/// that bound, so near the skin the blended values stay as they are and the skin stays exactly
/// where it was (the plane through the crossings of several axes was tried first, and is no
/// bound where two sheets of skin pass one node: it moved the level by up to a cell there, 5.8mm
/// in the build's self-check where it reads 3.4). Every other node gets the Eikonal distance from
/// those, by fast sweeping (eight orderings a round, until a round changes nothing: the solution
/// is the equations' own, so a mirrored bone's field is the mirror image). The sign is the node's
/// own. IK_SKIN_NO_REDISTANCE is the A/B.
void redistance(SkinField& field) {
    const int         nx = field.nx, ny = field.ny, nz = field.nz;
    const float       h = field.cell;
    const std::size_t sx = 1, sy = static_cast<std::size_t>(nx), sz = static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny);
    std::vector<float>& f = field.dist;
    if (nx < 3 || ny < 3 || nz < 3 || f.size() != sz * static_cast<std::size_t>(nz)) {
        return;
    }
    std::vector<float> dist(f.size(), 1.0e30f);
    std::vector<char>  fixed(f.size(), 0);
    const int          size[3] = {nx, ny, nz};
    const std::size_t  stride[3] = {sx, sy, sz};
    bool               any = false;
    for (int z = 0; z < nz; ++z) {
        for (int y = 0; y < ny; ++y) {
            for (int x = 0; x < nx; ++x) {
                const std::size_t i = static_cast<std::size_t>(x) + sy * static_cast<std::size_t>(y) + sz * static_cast<std::size_t>(z);
                const float       own = f[i];
                const bool        inside = own < 0.0f;
                const int         at[3] = {x, y, z};
                float             nearest = 1.0e30f; // the nearest crossing of the level along a grid line through the node
                for (int axis = 0; axis < 3; ++axis) {
                    for (int way = -1; way <= 1; way += 2) {
                        const int to = at[axis] + way;
                        if (to < 0 || to >= size[axis]) {
                            continue;
                        }
                        const float other = f[way < 0 ? i - stride[axis] : i + stride[axis]];
                        if ((other < 0.0f) != inside) {
                            nearest = std::min(nearest, h * own / (own - other)); // (opposite signs: the quotient is in 0..1)
                        }
                    }
                }
                if (nearest < 1.0e29f) {
                    dist[i] = std::min(std::abs(own), std::max(nearest, 0.0f));
                    fixed[i] = 1;
                    any = true;
                }
            }
        }
    }
    if (!any) {
        return; // (no level in the grid: nothing to measure from)
    }
    for (int round = 0; round < 8; ++round) {
        bool changed = false;
        for (int sweep = 0; sweep < 8; ++sweep) {
            const bool upX = (sweep & 1) == 0, upY = (sweep & 2) == 0, upZ = (sweep & 4) == 0;
            for (int kz = 0; kz < nz; ++kz) {
                const int z = upZ ? kz : nz - 1 - kz;
                for (int ky = 0; ky < ny; ++ky) {
                    const int y = upY ? ky : ny - 1 - ky;
                    for (int kx = 0; kx < nx; ++kx) {
                        const int         x = upX ? kx : nx - 1 - kx;
                        const std::size_t i = static_cast<std::size_t>(x) + sy * static_cast<std::size_t>(y) + sz * static_cast<std::size_t>(z);
                        if (fixed[i]) {
                            continue;
                        }
                        const float a = std::min(x > 0 ? dist[i - sx] : 1.0e30f, x < nx - 1 ? dist[i + sx] : 1.0e30f);
                        const float b = std::min(y > 0 ? dist[i - sy] : 1.0e30f, y < ny - 1 ? dist[i + sy] : 1.0e30f);
                        const float c = std::min(z > 0 ? dist[i - sz] : 1.0e30f, z < nz - 1 ? dist[i + sz] : 1.0e30f);
                        const float d = eikonalUpdate(a, b, c, h);
                        if (d < dist[i]) {
                            dist[i] = d;
                            changed = true;
                        }
                    }
                }
            }
        }
        if (!changed) {
            break;
        }
    }
    for (std::size_t i = 0; i < f.size(); ++i) {
        if (dist[i] < 1.0e29f) {
            f[i] = f[i] < 0.0f ? -dist[i] : dist[i];
        }
    }
}

/// A set of points binned on a regular grid: the neighbour searches' index.
struct PointGrid {
    glm::vec3        lo{0.0f};
    float            cell = 1.0f;
    int              nx = 1, ny = 1, nz = 1;
    std::vector<int> start; // per cell: the first of its points in `order` (cells + 1 entries)
    std::vector<int> order; // the points, cell by cell

    void build(const std::vector<glm::vec3>& points, float cellSize) {
        cell = cellSize;
        glm::vec3 hi(0.0f);
        if (!points.empty()) {
            lo = hi = points[0];
        }
        for (const glm::vec3& p : points) {
            lo = glm::min(lo, p);
            hi = glm::max(hi, p);
        }
        // (A sample with an outlier kilometres away must not ask for a billion bins.)
        for (;;) {
            const glm::vec3 span = (hi - lo) / cell;
            nx = std::max(1, static_cast<int>(span.x) + 1);
            ny = std::max(1, static_cast<int>(span.y) + 1);
            nz = std::max(1, static_cast<int>(span.z) + 1);
            if (static_cast<double>(nx) * ny * nz <= 4.0e6) {
                break;
            }
            cell *= 1.5f;
        }
        const std::size_t cells = static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny) * static_cast<std::size_t>(nz);
        start.assign(cells + 1, 0);
        for (const glm::vec3& p : points) {
            ++start[index(cellOf(p)) + 1];
        }
        for (std::size_t c = 0; c < cells; ++c) {
            start[c + 1] += start[c];
        }
        order.assign(points.size(), 0);
        std::vector<int> fill(start.begin(), start.end() - 1);
        for (std::size_t i = 0; i < points.size(); ++i) {
            order[static_cast<std::size_t>(fill[index(cellOf(points[i]))]++)] = static_cast<int>(i);
        }
    }
    glm::ivec3 cellOf(const glm::vec3& p) const {
        const glm::vec3 g = (p - lo) / cell;
        return glm::ivec3(std::max(0, std::min(nx - 1, static_cast<int>(std::floor(g.x)))),
                          std::max(0, std::min(ny - 1, static_cast<int>(std::floor(g.y)))),
                          std::max(0, std::min(nz - 1, static_cast<int>(std::floor(g.z)))));
    }
    std::size_t index(const glm::ivec3& c) const {
        return static_cast<std::size_t>(c.x) + static_cast<std::size_t>(nx) * (static_cast<std::size_t>(c.y) + static_cast<std::size_t>(ny) * static_cast<std::size_t>(c.z));
    }
    /// Every point binned within @p rings cells of @p p's (a cube of 2 rings + 1 a side).
    template <class Fn>
    void visit(const glm::vec3& p, int rings, Fn&& fn) const {
        const glm::ivec3 c = cellOf(p);
        for (int z = std::max(0, c.z - rings); z <= std::min(nz - 1, c.z + rings); ++z) {
            for (int y = std::max(0, c.y - rings); y <= std::min(ny - 1, c.y + rings); ++y) {
                for (int x = std::max(0, c.x - rings); x <= std::min(nx - 1, c.x + rings); ++x) {
                    const std::size_t at = index(glm::ivec3(x, y, z));
                    for (int k = start[at]; k < start[at + 1]; ++k) {
                        fn(order[static_cast<std::size_t>(k)]);
                    }
                }
            }
        }
    }
    /// Only the cells of the outermost shell of that cube (the ring search's next ring).
    template <class Fn>
    void visitShell(const glm::vec3& p, int ring, Fn&& fn) const {
        const glm::ivec3 c = cellOf(p);
        const auto cellAt = [&](int x, int y, int z) {
            if (x < 0 || y < 0 || z < 0 || x >= nx || y >= ny || z >= nz) {
                return;
            }
            const std::size_t at = index(glm::ivec3(x, y, z));
            for (int k = start[at]; k < start[at + 1]; ++k) {
                fn(order[static_cast<std::size_t>(k)]);
            }
        };
        if (ring == 0) {
            cellAt(c.x, c.y, c.z);
            return;
        }
        for (int z = c.z - ring; z <= c.z + ring; ++z) {
            const bool zFace = z == c.z - ring || z == c.z + ring;
            for (int y = c.y - ring; y <= c.y + ring; ++y) {
                if (zFace || y == c.y - ring || y == c.y + ring) {
                    for (int x = c.x - ring; x <= c.x + ring; ++x) {
                        cellAt(x, y, z);
                    }
                } else {
                    cellAt(c.x - ring, y, z);
                    cellAt(c.x + ring, y, z);
                }
            }
        }
    }
    int ringsToCover() const { return std::max(nx, std::max(ny, nz)); }
};

/// The unit eigenvector of the least eigenvalue of the symmetric matrix @p m (cyclic Jacobi).
glm::vec3 leastEigenvector(glm::mat3 m) {
    glm::mat3 v(1.0f);
    for (int sweep = 0; sweep < 12; ++sweep) {
        const float off = std::abs(m[0][1]) + std::abs(m[0][2]) + std::abs(m[1][2]);
        if (off < 1.0e-12f) {
            break;
        }
        for (int p = 0; p < 2; ++p) {
            for (int q = p + 1; q < 3; ++q) {
                if (std::abs(m[p][q]) < 1.0e-20f) {
                    continue;
                }
                const float theta = (m[q][q] - m[p][p]) / (2.0f * m[p][q]);
                const float t = (theta >= 0.0f ? 1.0f : -1.0f) / (std::abs(theta) + std::sqrt(theta * theta + 1.0f));
                const float c = 1.0f / std::sqrt(t * t + 1.0f);
                const float s = t * c;
                for (int k = 0; k < 3; ++k) { // m = m * J
                    const float mkp = m[k][p], mkq = m[k][q];
                    m[k][p] = c * mkp - s * mkq;
                    m[k][q] = s * mkp + c * mkq;
                }
                for (int k = 0; k < 3; ++k) { // m = J^T * m
                    const float mpk = m[p][k], mqk = m[q][k];
                    m[p][k] = c * mpk - s * mqk;
                    m[q][k] = s * mpk + c * mqk;
                }
                for (int k = 0; k < 3; ++k) { // the eigenvectors, as rows of v
                    const float vpk = v[p][k], vqk = v[q][k];
                    v[p][k] = c * vpk - s * vqk;
                    v[q][k] = s * vpk + c * vqk;
                }
            }
        }
    }
    int least = 0;
    if (m[1][1] < m[least][least]) least = 1;
    if (m[2][2] < m[least][least]) least = 2;
    const glm::vec3 e(v[least][0], v[least][1], v[least][2]);
    const float     len = glm::length(e);
    return len > 1.0e-9f ? e / len : glm::vec3(0.0f, 1.0f, 0.0f);
}

/// The point of the segment a-b nearest @p p.
glm::vec3 nearestOnSegment(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b) {
    const glm::vec3 ab = b - a;
    const float     l2 = glm::dot(ab, ab);
    const float     t = l2 > 1.0e-12f ? glm::clamp(glm::dot(p - a, ab) / l2, 0.0f, 1.0f) : 0.0f;
    return a + ab * t;
}

/// @p points thinned to one a cell of @p cell: of each cell's points the one nearest its middle
/// (the lowest index of equals), in the order of the points' own indices — the same set whatever
/// order the cells are met in.
std::vector<int> thin(const std::vector<glm::vec3>& points, float cell) {
    struct Keyed {
        std::int64_t key;
        float        off;
        int          index;
    };
    std::vector<Keyed> keyed;
    keyed.reserve(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const glm::vec3 g = points[i] / cell;
        const glm::vec3 f = glm::floor(g);
        const glm::vec3 d = g - f - glm::vec3(0.5f);
        const std::int64_t key = (static_cast<std::int64_t>(f.x) + 1048576) + ((static_cast<std::int64_t>(f.y) + 1048576) << 21) +
                                 ((static_cast<std::int64_t>(f.z) + 1048576) << 42);
        keyed.push_back({key, glm::dot(d, d), static_cast<int>(i)});
    }
    std::sort(keyed.begin(), keyed.end(), [](const Keyed& a, const Keyed& b) {
        return a.key != b.key ? a.key < b.key : a.off != b.off ? a.off < b.off : a.index < b.index;
    });
    std::vector<int> kept;
    for (std::size_t i = 0; i < keyed.size(); ++i) {
        if (i == 0 || keyed[i].key != keyed[i - 1].key) {
            kept.push_back(keyed[i].index);
        }
    }
    std::sort(kept.begin(), kept.end());
    return kept;
}

struct SkinShellBuilder {
    const SkinShellInput&             in;
    const std::vector<glm::vec3>&     bindPos;
    const std::vector<BodyMeshPoint>& mesh;
    const std::size_t                 n;
    const float                       scale;
    std::vector<glm::vec3>            meshPos; // the mesh sample's positions (the neighbour grid's points)
    PointGrid                         meshGrid;

    // What a field's build leaves for the self-check.
    struct Made {
        int                    heldOut = 0;
        int                    heldOff = 0;
        float                  worst = 0.0f;
        int                    turned = 0; // samples the mesh's normals turned the other way (step 2)
        int                    covered = 0; // samples left out as covered by the field's own skin (step 2b)
    };

    explicit SkinShellBuilder(const SkinShellInput& input)
        : in(input), bindPos(*input.bindPos), mesh(*input.mesh), n(input.bindPos->size()), scale(input.sizeScale) {}

    /// The normal of the skin at @p p: the least-variance direction of its nearest neighbours in
    /// the mesh sample (unoriented) — the points of the bones flagged in @p ofSurface: the field's
    /// own and the bones next to them in the skeleton, whose skin continues it.
    glm::vec3 pcaNormal(const glm::vec3& p, const std::vector<char>& ofSurface) const {
        std::vector<std::pair<float, int>> nearby;
        for (int rings = 1; rings <= 3 && nearby.size() < static_cast<std::size_t>(kNormalNeighbours); ++rings) {
            nearby.clear();
            meshGrid.visit(p, rings, [&](int i) {
                const int bone = mesh[static_cast<std::size_t>(i)].bone;
                if (bone < 0 || static_cast<std::size_t>(bone) >= n || !ofSurface[static_cast<std::size_t>(bone)]) {
                    return; // (another sheet of skin — the other thigh at the crotch, a finger beside a finger)
                }
                const glm::vec3 d = meshPos[static_cast<std::size_t>(i)] - p;
                nearby.emplace_back(glm::dot(d, d), i);
            });
        }
        if (nearby.size() < 4) {
            return glm::vec3(0.0f);
        }
        const std::size_t k = std::min(nearby.size(), static_cast<std::size_t>(kNormalNeighbours));
        std::partial_sort(nearby.begin(), nearby.begin() + static_cast<std::ptrdiff_t>(k), nearby.end());
        glm::vec3 mean(0.0f);
        for (std::size_t i = 0; i < k; ++i) {
            mean += meshPos[static_cast<std::size_t>(nearby[i].second)];
        }
        mean /= static_cast<float>(k);
        glm::mat3 cov(0.0f);
        for (std::size_t i = 0; i < k; ++i) {
            const glm::vec3 d = meshPos[static_cast<std::size_t>(nearby[i].second)] - mean;
            for (int a = 0; a < 3; ++a) {
                for (int b = 0; b < 3; ++b) {
                    cov[a][b] += d[a] * d[b];
                }
            }
        }
        return leastEigenvector(cov);
    }

    /// One field: the skin of @p owner and of the bones merged into it.
    void buildField(int owner, const std::vector<int>& memberPoints, SkinField& field, Made& made) const {
        const glm::vec3 joint = bindPos[static_cast<std::size_t>(owner)];
        // 1. The samples: the members' points, thinned.
        std::vector<glm::vec3> own;
        own.reserve(memberPoints.size());
        for (const int i : memberPoints) {
            own.push_back(meshPos[static_cast<std::size_t>(i)]);
        }
        const std::vector<int> kept = thin(own, kSampleCell * scale);
        std::vector<glm::vec3> samples;
        samples.reserve(kept.size());
        for (const int k : kept) {
            samples.push_back(own[static_cast<std::size_t>(k)]);
        }
        std::size_t m = samples.size();
        if (m < kFieldMinPoints / 2) {
            return;
        }
        // 2. Their normals: fitted, turned away from the inner skeleton, voted consistent.
        std::vector<std::pair<glm::vec3, glm::vec3>> inner; // the joint to each child's joint (of every member)
        std::vector<char>                            isMember(n, 0);
        for (std::size_t b = 0; b < n; ++b) {
            isMember[b] = in.fieldOf[b] == owner ? 1 : 0;
        }
        for (std::size_t b = 0; b < n; ++b) {
            if (!isMember[b]) {
                continue;
            }
            for (const int c : (*in.children)[b]) {
                inner.emplace_back(bindPos[b], bindPos[static_cast<std::size_t>(c)]);
            }
        }
        if (inner.empty()) {
            inner.emplace_back(joint, joint);
        }
        std::vector<char> ofSurface = isMember; // ... and the bones next to a member: its children, its parent
        for (std::size_t b = 0; b < n; ++b) {
            for (const int c : (*in.children)[b]) {
                if (isMember[b]) {
                    ofSurface[static_cast<std::size_t>(c)] = 1;
                }
                if (isMember[static_cast<std::size_t>(c)]) {
                    ofSurface[b] = 1;
                }
            }
        }
        std::vector<glm::vec3> normals(m, glm::vec3(0.0f));
        std::vector<glm::vec3> outs(m, glm::vec3(0.0f)); // each sample's way out of the bone
        for (std::size_t i = 0; i < m; ++i) {
            glm::vec3 nearest = inner[0].first;
            float     best = 1.0e30f;
            for (const auto& seg : inner) {
                const glm::vec3 q = nearestOnSegment(samples[i], seg.first, seg.second);
                const float     d = glm::dot(samples[i] - q, samples[i] - q);
                if (d < best) {
                    best = d;
                    nearest = q;
                }
            }
            glm::vec3       out = samples[i] - nearest;
            const float     outLen = glm::length(out);
            out = outLen > 1.0e-6f ? out / outLen : glm::vec3(0.0f, 1.0f, 0.0f);
            glm::vec3 nrm = pcaNormal(samples[i], ofSurface);
            if (glm::dot(nrm, nrm) < 0.5f) {
                nrm = out; // (too few neighbours to fit: the way out of the bone)
            } else if (glm::dot(nrm, out) < 0.0f) {
                nrm = -nrm;
            }
            normals[i] = nrm;
            outs[i] = out;
        }
        PointGrid grid;
        grid.build(samples, 0.018f * scale);
        // The samples' spacing: the median distance to the nearest other sample.
        std::vector<float> nearestOther(m, 0.0f);
        for (std::size_t i = 0; i < m; ++i) {
            float best = 1.0e30f;
            for (int ring = 0; ring <= grid.ringsToCover(); ++ring) {
                grid.visitShell(samples[i], ring, [&](int j) {
                    if (static_cast<std::size_t>(j) != i) {
                        const glm::vec3 d = samples[static_cast<std::size_t>(j)] - samples[i];
                        best = std::min(best, glm::dot(d, d));
                    }
                });
                if (best < 1.0e29f && std::sqrt(best) <= static_cast<float>(ring) * grid.cell) {
                    break;
                }
            }
            nearestOther[i] = best < 1.0e29f ? std::sqrt(best) : kSampleCell * scale;
        }
        std::vector<float> sorted = nearestOther;
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(m / 2), sorted.end());
        const float spacing = glm::clamp(sorted[m / 2], 0.5f * kSampleCell * scale, 0.02f * scale);
        // The vote: a sample whose neighbours' normals mostly oppose its own is turned (a cleft's
        // normals lie square to the way out of the bone, and that test alone cannot tell them).
        for (int pass = 0; pass < 3; ++pass) {
            std::vector<char> turn(m, 0);
            for (std::size_t i = 0; i < m; ++i) {
                float agree = 0.0f;
                grid.visit(samples[i], 1, [&](int j) {
                    const std::size_t jj = static_cast<std::size_t>(j);
                    const glm::vec3   d = samples[jj] - samples[i];
                    const float       d2 = glm::dot(d, d);
                    if (jj != i && d2 < 6.25f * spacing * spacing) {
                        agree += glm::dot(normals[jj], normals[i]) / (1.0f + d2 / (spacing * spacing));
                    }
                });
                turn[i] = agree < 0.0f ? 1 : 0;
            }
            bool any = false;
            for (std::size_t i = 0; i < m; ++i) {
                if (turn[i]) {
                    normals[i] = -normals[i];
                    any = true;
                }
            }
            if (!any) {
                break;
            }
        }
        // ... and where the render mesh says which side is out, it is believed. The way out of
        // the bone cannot tell a skin that runs ALONG it: the chest bone owns a strip of a full
        // breast's underside at the fold, whose way out of the chest is forward, square to the
        // skin's own normal (down) — fitted, it pointed up into the breast, the whole strip
        // agreed with itself so the vote kept it, and the field called a block of open air
        // 5 cm deep under the breast "inside the chest" (a hand could not be brought under it,
        // and the breast's contact was lifted by a hand that touched nothing: 2026-12-06). A
        // vertex's own normal is the modeller's statement of out; only its SIGN is taken, the
        // fitted direction (smoothed over the neighbours) is kept. And it decides only where it
        // CLEARLY disagrees (kMeshTurnsBelow) and the way out of the bone does not clearly say
        // what the sample says now (kOutTrustedFrom): a mouth's inside, an ear's bowl face into
        // the head, rightly as surfaces, but taken as the head's skin they would carve pockets of
        // "outside" inside it — where the way out is sure of itself it is kept. (The fullest test
        // bust's head, self-check: 5 of 2,850 points off its own surface as fitted, at the ears;
        // 12 with every mesh normal taken; 10 with this rule, at the mouth's corners, 3-4 mm. The
        // chest's strip is all of the other kind: 52 of its 56 turned samples were square to the
        // way out.)
        if (!kNoMeshNormals) {
            for (std::size_t i = 0; i < m; ++i) {
                const glm::vec3& meshNormal = mesh[static_cast<std::size_t>(memberPoints[static_cast<std::size_t>(kept[i])])].normal;
                if (glm::dot(meshNormal, meshNormal) > 0.25f && glm::dot(normals[i], meshNormal) < kMeshTurnsBelow &&
                    glm::dot(normals[i], outs[i]) < kOutTrustedFrom) {
                    normals[i] = -normals[i];
                    ++made.turned;
                }
            }
        }
        // 2b. ONLY THE SKIN THAT SHOWS, for a field that asks (SkinShellInput::outerOnly;
        //     2026-12-07, IK_SKIN_INNER_SKIN_STAYS is the A/B). A node's value is its distance to
        //     the tangent of the NEAREST sample, whatever that sample is a surface of. A head
        //     carries surfaces inside itself — the eyeballs are whole spheres, whose back halves
        //     face INTO the head; the teeth, the tongue, the inside of the mouth — and behind an
        //     eyeball or in the mouth the nearest surface is one of those, seen from its outer
        //     side: the nodes read OUTSIDE, in the middle of the head. On the base figure that
        //     pocket reached from the mouth to five centimetres under the crown and was open to
        //     the field's outside (a flood fill from the grid's faces found 8 of its nodes shut in,
        //     so filling what a field encloses was no answer and was not kept): the skull's skin
        //     was a shell four centimetres thick with "air" behind it, and whatever read the
        //     field at a place IN the head read the pocket — a pointer held under the skin (the
        //     way out was DOWN), a hand carried to where the pointer is to ask how deep the body
        //     is there (clear: no body at all). So a sample whose normal's line LEAVES THE
        //     PART THROUGH ITS OWN SKIN is not skin that shows, and the field is made without
        //     it: the line out of the back of an eyeball, of a tooth's root, of the tongue's
        //     underside runs through flesh and comes out through the skull or a cheek, seen from
        //     within, centimetres on (kCoverFrom). The line out of skin that shows either meets
        //     nothing, or first ENTERS other skin — the skull behind an ear, the cheek beside
        //     the wing of the nose, the other lip — which the render mesh's own normals tell
        //     (they run against the line there): such a sample faces a gap of the outside, and
        //     stays. (Two cuts before this one, each measured: any skin from the reach on took
        //     the lips' seam and the lids with the mouth and the eyes, and a hand held on the
        //     chin of one rig no longer came to rest; any skin from kCoverFrom on, whichever way
        //     it faced, took the backs of the ears — their line runs on through the head and
        //     out of its far side — so the gap behind an ear was solid, and on a long-eared
        //     character a hand taken up past the ear to the top of the head re-folded its arm
        //     148 mm in one tick where it had moved 45.) A mesh sample with no normals — a
        //     skeleton dump's first sidecar format — tells no way a skin faces: there every
        //     skin met is taken as a way out, the second cut's rule. The samples left out are
        //     no part of the self-check either (they are not on the surface by design).
        std::vector<glm::vec3> checkSamples; // every sample as thinned, and which of them was left out (the self-check's)
        std::vector<char>      checkHidden;
        if (!kInnerSkinStays && static_cast<std::size_t>(owner) < in.outerOnly.size() && in.outerOnly[static_cast<std::size_t>(owner)] != 0) {
            const float reach = std::max(kCoverReach * scale, 1.5f * spacing);
            const float from = std::max(kCoverFrom * scale, reach);
            const float far = kCoverFar * scale;
            PointGrid   ownGrid;
            ownGrid.build(own, 1.25f * reach);
            std::vector<char> hidden(m, 0);
            std::size_t       count = 0;
            for (std::size_t i = 0; i < m; ++i) {
                const glm::vec3& q = samples[i];
                const glm::vec3& along = normals[i];
                float            leaves = 1.0e30f; // how far along the line it first leaves through the field's own skin ...
                float            enters = 1.0e30f; // ... and first enters other skin of it
                // (Steps of half the reach along the line, each asking the cells about it: every
                // point within the reach of the line is within one cell of a step. Nothing met
                // further on than where the line first leaves can change the verdict.)
                for (float s = reach; s <= far && s <= leaves + reach; s += 0.5f * reach) {
                    ownGrid.visit(q + along * s, 1, [&](int j) {
                        const std::size_t jj = static_cast<std::size_t>(j);
                        const glm::vec3   d = own[jj] - q;
                        const float       a = glm::dot(d, along);
                        if (a < reach || a > far || glm::dot(d, d) - a * a > reach * reach) {
                            return;
                        }
                        const glm::vec3& faces = mesh[static_cast<std::size_t>(memberPoints[jj])].normal;
                        const float      with = kCoverAnySkin || glm::dot(faces, faces) < 0.25f ? 1.0f : glm::dot(faces, along);
                        if (with > kCoverFacing && a >= from) {
                            leaves = std::min(leaves, a);
                        } else if (with < -kCoverFacing) {
                            enters = std::min(enters, a);
                        }
                    });
                }
                const bool covered = leaves < 1.0e29f && enters >= leaves;
                hidden[i] = covered ? 1 : 0;
                count += covered ? 1 : 0;
            }
            if (count > 0 && m - count >= kFieldMinPoints / 2) {
                checkSamples = samples;
                checkHidden = hidden;
                std::size_t to = 0;
                for (std::size_t i = 0; i < m; ++i) {
                    if (!hidden[i]) {
                        samples[to] = samples[i];
                        normals[to] = normals[i];
                        ++to;
                    }
                }
                samples.resize(to);
                normals.resize(to);
                m = to;
                made.covered = static_cast<int>(count);
                grid.build(samples, 0.018f * scale);
            }
        }
        // 3. The grid: the samples' box, padded; the spacing by the samples'.
        glm::vec3 lo = samples[0], hi = samples[0];
        for (const glm::vec3& p : samples) {
            lo = glm::min(lo, p);
            hi = glm::max(hi, p);
        }
        field.centre = 0.5f * (lo + hi) - joint;
        field.radius = 0.5f * glm::length(hi - lo);
        field.spacing = spacing;
        field.samples = static_cast<int>(m);
        const float pad = kPad * scale;
        float       cell = glm::clamp(kCellPerSpacing * spacing, kCellMin * scale, kCellMax * scale);
        const glm::vec3 boxCentre = 0.5f * (lo + hi);
        const glm::vec3 half = 0.5f * (hi - lo) + glm::vec3(pad);
        int nx = 0, ny = 0, nz = 0;
        for (;;) {
            // (An odd count of nodes about the box's middle: a mirrored bone's grid is the mirror image.)
            nx = 2 * static_cast<int>(std::ceil(half.x / cell)) + 1;
            ny = 2 * static_cast<int>(std::ceil(half.y / cell)) + 1;
            nz = 2 * static_cast<int>(std::ceil(half.z / cell)) + 1;
            if (static_cast<double>(nx) * ny * nz <= static_cast<double>(kNodesMost)) {
                break;
            }
            cell *= 1.12f;
        }
        field.cell = cell;
        field.nx = nx;
        field.ny = ny;
        field.nz = nz;
        const glm::vec3 originModel = boxCentre - cell * glm::vec3(static_cast<float>(nx / 2), static_cast<float>(ny / 2), static_cast<float>(nz / 2));
        field.origin = originModel - joint;
        const std::size_t nodes = static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny) * static_cast<std::size_t>(nz);
        field.dist.assign(nodes, 0.0f);
        field.valid.assign(nodes, 0);
        // 4. The node values.
        const float band = kBand * scale;
        const float h = spacing; // the blend's width across the skin
        const int   blendRings = std::max(1, static_cast<int>(std::ceil(2.0f * h / grid.cell)));
        for (int z = 0; z < nz; ++z) {
            for (int y = 0; y < ny; ++y) {
                for (int x = 0; x < nx; ++x) {
                    const glm::vec3 p = originModel + cell * glm::vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
                    // The nearest sample: ring by ring until no nearer one can be further out.
                    int   nearest = -1;
                    float best = 1.0e30f;
                    // (A node outside the samples' own grid is binned at the grid's nearest point, and
                    // a sample d from the node lies sqrt(d^2 - outside^2) at most from that point.)
                    const glm::vec3 clampedTo = glm::clamp(p, grid.lo, grid.lo + grid.cell * glm::vec3(static_cast<float>(grid.nx), static_cast<float>(grid.ny), static_cast<float>(grid.nz)));
                    const float     outside2 = glm::dot(p - clampedTo, p - clampedTo);
                    for (int ring = 0; ring <= grid.ringsToCover(); ++ring) {
                        grid.visitShell(p, ring, [&](int j) {
                            const glm::vec3 d = samples[static_cast<std::size_t>(j)] - p;
                            const float     d2 = glm::dot(d, d);
                            if (d2 < best) {
                                best = d2;
                                nearest = j;
                            }
                        });
                        if (nearest >= 0 && std::sqrt(std::max(0.0f, best - outside2)) <= static_cast<float>(ring) * grid.cell) {
                            break;
                        }
                    }
                    const std::size_t at = static_cast<std::size_t>(x) + static_cast<std::size_t>(nx) * (static_cast<std::size_t>(y) + static_cast<std::size_t>(ny) * static_cast<std::size_t>(z));
                    if (nearest < 0) {
                        field.dist[at] = band;
                        continue;
                    }
                    const glm::vec3& q0 = samples[static_cast<std::size_t>(nearest)];
                    const glm::vec3& n0 = normals[static_cast<std::size_t>(nearest)];
                    const float      d0 = std::sqrt(best);
                    const float      along = glm::dot(p - q0, n0);
                    // ONE FUNCTION, EVERYWHERE IN THE GRID: the signed distance to the skin's tangent
                    // there — blended over the samples about the node's foot near the skin, the
                    // nearest sample's own tangent plane further off, one fading into the other —
                    // never "the distance to the nearest sample" (which jumps away from the
                    // tangent's value by centimetres past the rim, where the two were switched).
                    float value = along;
                    if (d0 < band) {
                        const glm::vec3 foot = p - along * n0;
                        float           sumW = 0.0f, sumD = 0.0f;
                        grid.visit(foot, blendRings, [&](int j) {
                            const std::size_t jj = static_cast<std::size_t>(j);
                            const glm::vec3   t = samples[jj] - foot;
                            const float       t2 = glm::dot(t, t);
                            const float       facing = glm::dot(normals[jj], n0);
                            if (t2 > 4.0f * h * h || facing <= 0.2f) {
                                return;
                            }
                            const float w = std::exp(-t2 / (h * h)) * facing;
                            sumW += w;
                            sumD += w * glm::dot(p - samples[jj], normals[jj]);
                        });
                        const float nearby = sumW > 1.0e-6f ? sumD / sumW : along;
                        value = glm::mix(nearby, along, smooth01(0.7f * band, band, d0));
                    }
                    // Whether the node projects onto THIS bone's skin: by how far its foot lies
                    // from the nearest sample, in sample spacings — and past the rim the value
                    // rises with it (kRimSlope).
                    const float tang = std::sqrt(std::max(0.0f, d0 * d0 - along * along));
                    value += kRimSlope * std::max(0.0f, tang - kValidFrom * spacing);
                    // ... and it is CLEAR at the grid's own faces (kEdgeClear, falling a metre a
                    // metre inward): where a thick part is cut off — a thigh's field at the knee —
                    // the grid ends inside what the tangent carried on would call flesh, and a
                    // point entering the grid there must not find itself centimetres deep at once.
                    const int edge = std::min({x, nx - 1 - x, y, ny - 1 - y, z, nz - 1 - z});
                    field.dist[at] = std::max(value, kEdgeClear * scale - static_cast<float>(edge) * cell);
                    field.valid[at] = static_cast<unsigned char>(255.0f * (1.0f - smooth01(kValidFrom * spacing, kValidTo * spacing, tang)) + 0.5f);
                }
            }
        }
        // 4b. ... made a DISTANCE (redistance, above).
        if (!kNoRedistance) {
            redistance(field);
        }
        // 4c, 4d. What the readers' culls ask of the finished values (finishSkinField, below).
        finishSkinField(field);
        // 5. The self-check: every point of the members' skin the field was NOT made from should
        //    read on the surface.
        std::vector<char> wasKept(own.size(), 0);
        for (const int k : kept) {
            wasKept[static_cast<std::size_t>(k)] = 1;
        }
        PointGrid checkGrid; // (the samples as thinned: a point by a sample that was left out is not on the surface either)
        if (!checkSamples.empty()) {
            checkGrid.build(checkSamples, 0.018f * scale);
        }
        for (std::size_t i = 0; i < own.size(); ++i) {
            if (wasKept[i]) {
                continue;
            }
            if (!checkSamples.empty()) {
                int   nearest = -1;
                float best = 1.0e30f;
                for (int ring = 0; ring <= checkGrid.ringsToCover(); ++ring) {
                    checkGrid.visitShell(own[i], ring, [&](int j) {
                        const glm::vec3 d = checkSamples[static_cast<std::size_t>(j)] - own[i];
                        const float     d2 = glm::dot(d, d);
                        if (d2 < best) {
                            best = d2;
                            nearest = j;
                        }
                    });
                    if (nearest >= 0 && std::sqrt(best) <= static_cast<float>(ring) * checkGrid.cell) {
                        break;
                    }
                }
                if (nearest >= 0 && checkHidden[static_cast<std::size_t>(nearest)]) {
                    continue;
                }
            }
            float     d = 0.0f, v = 0.0f, slope = 1.0f;
            glm::vec3 g(0.0f);
            if (!field.sample(own[i] - joint, d, g, v, slope) || v < 0.99f) {
                continue;
            }
            ++made.heldOut;
            made.worst = std::max(made.worst, std::abs(d));
            if (std::abs(d) > 0.003f * scale) {
                ++made.heldOff;
            }
        }
    }

    /// A bone's probes: its own skin thinned to @p cell, and its extreme points along 26 directions
    /// (a fingertip, a heel, an elbow's point are probes whatever the thinning kept).
    void buildProbes(int bone, const std::vector<int>& points, float cell, std::vector<glm::vec3>& out, glm::vec3& centre, float& radius) const {
        const glm::vec3 joint = bindPos[static_cast<std::size_t>(bone)];
        std::vector<glm::vec3> own;
        own.reserve(points.size());
        for (const int i : points) {
            own.push_back(meshPos[static_cast<std::size_t>(i)]);
        }
        std::vector<int> kept = thin(own, cell);
        std::vector<char> isKept(own.size(), 0);
        for (const int k : kept) {
            isKept[static_cast<std::size_t>(k)] = 1;
        }
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dz = -1; dz <= 1; ++dz) {
                    if (dx == 0 && dy == 0 && dz == 0) {
                        continue;
                    }
                    const glm::vec3 dir(static_cast<float>(dx), static_cast<float>(dy), static_cast<float>(dz));
                    int             best = -1;
                    float           farthest = -1.0e30f;
                    for (std::size_t i = 0; i < own.size(); ++i) {
                        const float t = glm::dot(own[i] - joint, dir);
                        if (t > farthest) {
                            farthest = t;
                            best = static_cast<int>(i);
                        }
                    }
                    if (best >= 0 && !isKept[static_cast<std::size_t>(best)]) {
                        // (... unless a kept point stands within a third of the spacing of it.)
                        bool nearby = false;
                        for (const int k : kept) {
                            const glm::vec3 d = own[static_cast<std::size_t>(k)] - own[static_cast<std::size_t>(best)];
                            nearby = nearby || glm::dot(d, d) < cell * cell / 9.0f;
                        }
                        if (!nearby) {
                            isKept[static_cast<std::size_t>(best)] = 1;
                            kept.push_back(best);
                        }
                    }
                }
            }
        }
        std::sort(kept.begin(), kept.end());
        out.clear();
        glm::vec3 lo(0.0f), hi(0.0f);
        for (std::size_t k = 0; k < kept.size(); ++k) {
            const glm::vec3 local = own[static_cast<std::size_t>(kept[k])] - joint;
            out.push_back(local);
            lo = k == 0 ? local : glm::min(lo, local);
            hi = k == 0 ? local : glm::max(hi, local);
        }
        centre = 0.5f * (lo + hi);
        radius = 0.5f * glm::length(hi - lo);
    }
};

/// A hash of everything a shell is made from (FNV-1a over the inputs' bytes).
std::uint64_t inputHash(const SkinShellInput& in) {
    std::uint64_t h = 1469598103934665603ull;
    const auto mix = [&](const void* data, std::size_t bytes) {
        const unsigned char* p = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < bytes; ++i) {
            h = (h ^ p[i]) * 1099511628211ull;
        }
    };
    for (const glm::vec3& p : *in.bindPos) {
        mix(&p, sizeof(float) * 3);
    }
    for (const BodyMeshPoint& p : *in.mesh) {
        mix(&p.pos, sizeof(float) * 3);
        mix(&p.bone, sizeof(int));
        mix(&p.normal, sizeof(float) * 3);
    }
    if (!in.fieldOf.empty()) {
        mix(in.fieldOf.data(), in.fieldOf.size() * sizeof(int));
    }
    if (!in.clusterCell.empty()) {
        mix(in.clusterCell.data(), in.clusterCell.size() * sizeof(float));
    }
    if (!in.probeCell.empty()) {
        mix(in.probeCell.data(), in.probeCell.size() * sizeof(float));
    }
    if (!in.outerOnly.empty()) {
        mix(in.outerOnly.data(), in.outerOnly.size() * sizeof(char));
    }
    mix(&in.sizeScale, sizeof(float));
    return h;
}

} // namespace

void finishSkinField(SkinField& field) {
    const int nx = field.nx, ny = field.ny, nz = field.nz;
    if (field.dist.empty() || nx < 2 || ny < 2 || nz < 2 || field.cell <= 0.0f) {
        return;
    }
    // 4c. How steep the interpolated field is at its steepest (SkinField::steepest): inside a
    //     cell the slope along an axis is a mean of the cell's four edge differences along
    //     it, so the cell's slope is at most the length of the three greatest of them.
    {
        const std::size_t sx = 1, sy = static_cast<std::size_t>(nx), sz = static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny);
        const std::vector<float>& f = field.dist;
        float                     most = 0.0f;
        for (int z = 0; z + 1 < nz; ++z) {
            for (int y = 0; y + 1 < ny; ++y) {
                for (int x = 0; x + 1 < nx; ++x) {
                    const std::size_t i = static_cast<std::size_t>(x) + sy * static_cast<std::size_t>(y) + sz * static_cast<std::size_t>(z);
                    const float mx = std::max({std::abs(f[i + sx] - f[i]), std::abs(f[i + sx + sy] - f[i + sy]), std::abs(f[i + sx + sz] - f[i + sz]),
                                               std::abs(f[i + sx + sy + sz] - f[i + sy + sz])});
                    const float my = std::max({std::abs(f[i + sy] - f[i]), std::abs(f[i + sy + sx] - f[i + sx]), std::abs(f[i + sy + sz] - f[i + sz]),
                                               std::abs(f[i + sy + sx + sz] - f[i + sx + sz])});
                    const float mz = std::max({std::abs(f[i + sz] - f[i]), std::abs(f[i + sz + sx] - f[i + sx]), std::abs(f[i + sz + sy] - f[i + sy]),
                                               std::abs(f[i + sz + sx + sy] - f[i + sx + sy])});
                    most = std::max(most, mx * mx + my * my + mz * mz);
                }
            }
        }
        field.steepest = std::sqrt(most) / field.cell;
    }
    field.perCell = 1.0f / field.cell;
    // 4d. The floor under the field (SkinField::floorUnder): per cell of a grid of half the
    //     resolution, the least of the nodes it spans — three a side, its far faces shared
    //     with its neighbours, so every cell of the field lies whole inside one of them.
    {
        field.floorNx = std::max(1, nx / 2);
        field.floorNy = std::max(1, ny / 2);
        field.floorNz = std::max(1, nz / 2);
        field.floorUnder.assign(static_cast<std::size_t>(field.floorNx) * static_cast<std::size_t>(field.floorNy) * static_cast<std::size_t>(field.floorNz), 0.0f);
        const std::size_t sy = static_cast<std::size_t>(nx), sz = static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny);
        for (int cz = 0; cz < field.floorNz; ++cz) {
            for (int cy = 0; cy < field.floorNy; ++cy) {
                for (int cx = 0; cx < field.floorNx; ++cx) {
                    float least = 1.0e30f;
                    for (int z = 2 * cz; z <= std::min(2 * cz + 2, nz - 1); ++z) {
                        for (int y = 2 * cy; y <= std::min(2 * cy + 2, ny - 1); ++y) {
                            for (int x = 2 * cx; x <= std::min(2 * cx + 2, nx - 1); ++x) {
                                least = std::min(least, field.dist[static_cast<std::size_t>(x) + sy * static_cast<std::size_t>(y) + sz * static_cast<std::size_t>(z)]);
                            }
                        }
                    }
                    field.floorUnder[static_cast<std::size_t>(cx) +
                                     static_cast<std::size_t>(field.floorNx) * (static_cast<std::size_t>(cy) + static_cast<std::size_t>(field.floorNy) * static_cast<std::size_t>(cz))] = least;
                }
            }
        }
    }
}

std::shared_ptr<const SkinShell> SkinShell::build(const SkinShellInput& in) {
    if (in.bindPos == nullptr || in.children == nullptr || in.mesh == nullptr || in.mesh->empty() ||
        in.fieldOf.size() != in.bindPos->size() || in.probeCell.size() != in.bindPos->size() ||
        in.clusterCell.size() != in.bindPos->size()) {
        return nullptr;
    }
    // THE CACHE: a shell is a function of its inputs, and the same inputs come again — the
    // harness builds an armature (and its rig) for every scenario of a run, a scene may hold a
    // figure twice. Eight shells are kept, the least recently asked for dropped first.
    static std::mutex                                                             cacheLock;
    static std::vector<std::pair<std::uint64_t, std::shared_ptr<const SkinShell>>> cache;
    const std::uint64_t                                                           key = inputHash(in);
    {
        const std::lock_guard<std::mutex> hold(cacheLock);
        for (std::size_t i = 0; i < cache.size(); ++i) {
            if (cache[i].first == key) {
                auto hit = cache[i];
                cache.erase(cache.begin() + static_cast<std::ptrdiff_t>(i));
                cache.push_back(hit);
                return hit.second;
            }
        }
    }
    const auto        began = std::chrono::steady_clock::now();
    SkinShellBuilder  builder(in);
    const std::size_t n = builder.n;
    builder.meshPos.reserve(in.mesh->size());
    for (const BodyMeshPoint& p : *in.mesh) {
        builder.meshPos.push_back(p.pos);
    }
    builder.meshGrid.build(builder.meshPos, kNeighbourCell * in.sizeScale);
    // The mesh points of each field's members, and of each probed bone.
    std::vector<std::vector<int>> fieldPoints(n), bonePoints(n);
    for (std::size_t i = 0; i < in.mesh->size(); ++i) {
        const int bone = (*in.mesh)[i].bone;
        if (bone < 0 || static_cast<std::size_t>(bone) >= n) {
            continue;
        }
        const int owner = in.fieldOf[static_cast<std::size_t>(bone)];
        if (owner >= 0 && static_cast<std::size_t>(owner) < n) {
            fieldPoints[static_cast<std::size_t>(owner)].push_back(static_cast<int>(i));
        }
        if (in.probeCell[static_cast<std::size_t>(bone)] > 0.0f) {
            bonePoints[static_cast<std::size_t>(bone)].push_back(static_cast<int>(i));
        }
    }
    auto shell = std::make_shared<SkinShell>();
    shell->m_fields.assign(n, SkinField{});
    shell->m_probes.assign(n, {});
    shell->m_probeCluster.assign(n, {});
    shell->m_clusterCount.assign(n, 0);
    shell->m_clusterCentre.assign(n, {});
    shell->m_clusterRadius.assign(n, {});
    shell->m_clusterStart.assign(n, {});
    shell->m_clusterMember.assign(n, {});
    shell->m_probeCentre.assign(n, glm::vec3(0.0f));
    shell->m_probeRadius.assign(n, 0.0f);
    std::vector<int> owners;
    for (std::size_t b = 0; b < n; ++b) {
        if (fieldPoints[b].size() >= kFieldMinPoints) {
            owners.push_back(static_cast<int>(b));
        }
    }
    std::vector<SkinShellBuilder::Made> made(owners.size());
    parallelFor(static_cast<int>(owners.size()), [&](int k) {
        const std::size_t owner = static_cast<std::size_t>(owners[static_cast<std::size_t>(k)]);
        builder.buildField(static_cast<int>(owner), fieldPoints[owner], shell->m_fields[owner], made[static_cast<std::size_t>(k)]);
    });
    for (std::size_t b = 0; b < n; ++b) {
        if (bonePoints[b].size() >= kProbeMinPoints) {
            builder.buildProbes(static_cast<int>(b), bonePoints[b], in.probeCell[b], shell->m_probes[b], shell->m_probeCentre[b], shell->m_probeRadius[b]);
            shell->probeCount += static_cast<int>(shell->m_probes[b].size());
            // The probes' CLUSTERS: the cells of a grid in the bone's frame, numbered as first met
            // (the probes stand in a fixed order, so the numbering is the same every build).
            const std::vector<glm::vec3>& probes = shell->m_probes[b];
            std::vector<int>&             cluster = shell->m_probeCluster[b];
            cluster.assign(probes.size(), 0);
            int         count = probes.empty() ? 0 : 1;
            const float cell = in.clusterCell[b];
            if (cell > 0.0f && !probes.empty()) {
                std::vector<std::array<int, 3>> cells;
                count = 0;
                for (std::size_t k = 0; k < probes.size(); ++k) {
                    const std::array<int, 3> at = {static_cast<int>(std::floor(probes[k].x / cell)), static_cast<int>(std::floor(probes[k].y / cell)),
                                                   static_cast<int>(std::floor(probes[k].z / cell))};
                    int found = -1;
                    for (std::size_t c = 0; c < cells.size() && found < 0; ++c) {
                        found = cells[c] == at ? static_cast<int>(c) : -1;
                    }
                    if (found < 0) {
                        found = static_cast<int>(cells.size());
                        cells.push_back(at);
                    }
                    cluster[k] = found;
                }
                count = static_cast<int>(cells.size());
            }
            shell->m_clusterCount[b] = count;
            // Each cluster's bounding sphere: a reader asks a field about a cluster's centre
            // before it asks about the cluster's probes (IkRig::walkSkin).
            std::vector<glm::vec3>& centres = shell->m_clusterCentre[b];
            std::vector<float>&     radii = shell->m_clusterRadius[b];
            std::vector<glm::vec3>  lo(static_cast<std::size_t>(count), glm::vec3(1.0e30f)), hi(static_cast<std::size_t>(count), glm::vec3(-1.0e30f));
            for (std::size_t k = 0; k < probes.size(); ++k) {
                lo[static_cast<std::size_t>(cluster[k])] = glm::min(lo[static_cast<std::size_t>(cluster[k])], probes[k]);
                hi[static_cast<std::size_t>(cluster[k])] = glm::max(hi[static_cast<std::size_t>(cluster[k])], probes[k]);
            }
            centres.assign(static_cast<std::size_t>(count), glm::vec3(0.0f));
            radii.assign(static_cast<std::size_t>(count), 0.0f);
            for (std::size_t c = 0; c < centres.size(); ++c) {
                centres[c] = 0.5f * (lo[c] + hi[c]);
            }
            for (std::size_t k = 0; k < probes.size(); ++k) {
                const std::size_t c = static_cast<std::size_t>(cluster[k]);
                radii[c] = std::max(radii[c], glm::length(probes[k] - centres[c]));
            }
            // ... and each cluster's probes listed, in rising order of their index (a counting sort).
            std::vector<int>& starts = shell->m_clusterStart[b];
            std::vector<int>& members = shell->m_clusterMember[b];
            starts.assign(static_cast<std::size_t>(count) + 1, 0);
            for (std::size_t k = 0; k < probes.size(); ++k) {
                ++starts[static_cast<std::size_t>(cluster[k]) + 1];
            }
            for (std::size_t c = 0; c < static_cast<std::size_t>(count); ++c) {
                starts[c + 1] += starts[c];
            }
            members.assign(probes.size(), 0);
            std::vector<int> next(starts.begin(), starts.end() - 1);
            for (std::size_t k = 0; k < probes.size(); ++k) {
                members[static_cast<std::size_t>(next[static_cast<std::size_t>(cluster[k])]++)] = static_cast<int>(k);
            }
        }
    }
    int heldOut = 0, heldOff = 0;
    for (std::size_t k = 0; k < owners.size(); ++k) {
        const SkinField& field = shell->m_fields[static_cast<std::size_t>(owners[k])];
        if (field.empty()) {
            continue;
        }
        ++shell->fieldCount;
        shell->nodeCount += field.nx * field.ny * field.nz;
        heldOut += made[k].heldOut;
        heldOff += made[k].heldOff;
        shell->checkWorst = std::max(shell->checkWorst, made[k].worst);
        if (kTrace) {
            std::fprintf(stderr, "[skin] field of bone %d: %d samples (of %zu points), spacing %.1f mm, grid %dx%dx%d at %.1f mm, steepest %.2f; held out %d, off the surface %d, worst %.1f mm; %d normals turned by the mesh's; %d covered samples left out\n",
                         owners[k], field.samples, fieldPoints[static_cast<std::size_t>(owners[k])].size(), field.spacing * 1000.0f, field.nx, field.ny,
                         field.nz, field.cell * 1000.0f, field.steepest, made[k].heldOut, made[k].heldOff, made[k].worst * 1000.0f, made[k].turned, made[k].covered);
        }
    }
    shell->checkOffShare = heldOut > 0 ? static_cast<float>(heldOff) / static_cast<float>(heldOut) : 0.0f;
    shell->buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    if (kTrace) {
        std::fprintf(stderr, "[skin] %d fields, %d nodes, %d probes in %.0f ms; self-check: %.2f%% of %d held-out points off the surface, worst %.1f mm\n",
                     shell->fieldCount, shell->nodeCount, shell->probeCount, shell->buildMs, 100.0f * shell->checkOffShare, heldOut,
                     shell->checkWorst * 1000.0f);
    }
    {
        const std::lock_guard<std::mutex> hold(cacheLock);
        cache.emplace_back(key, shell);
        if (cache.size() > 8) {
            cache.erase(cache.begin());
        }
    }
    return shell;
}

} // namespace pose
