// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file foldcontact.cpp
 * @brief The geometry of one fold in one pose: the height fields, the contact surface at equal
 *        strain, the press and the spread. See foldcontact.h.
 */

#include "foldcontact.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace pose::foldcontact {

namespace {

constexpr float kNone = 1.0e30f; ///< A height-field cell nothing covers (its sign says which field).

float smooth01(float edge0, float edge1, float x) {
    if (edge1 <= edge0) {
        return x < edge0 ? 0.0f : 1.0f;
    }
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// The (u, v) lattice the height fields live on: cell (i, j) is centred at uOf(i), vOf(j).
struct Grid {
    float u0 = 0.0f;
    float v0 = 0.0f;
    float cell = 0.004f;
    int   nu = 0;
    int   nv = 0;

    std::size_t size() const { return static_cast<std::size_t>(nu) * static_cast<std::size_t>(nv); }
    std::size_t at(int i, int j) const { return static_cast<std::size_t>(j) * static_cast<std::size_t>(nu) + static_cast<std::size_t>(i); }
    float       uOf(int i) const { return u0 + (static_cast<float>(i) + 0.5f) * cell; }
    float       vOf(int j) const { return v0 + (static_cast<float>(j) + 0.5f) * cell; }
    /// The cell a coordinate falls in, as a real number of cells from cell 0's centre.
    float       iOf(float u) const { return (u - u0) / cell - 0.5f; }
    float       jOf(float v) const { return (v - v0) / cell - 0.5f; }
};

/// A field that keeps the least value written to a cell (the upper segment's lowest skin) or the
/// greatest (the lower segment's highest).
struct Field {
    std::vector<float> value;
    bool               keepLeast = true;

    void reset(const Grid& g, bool least) {
        keepLeast = least;
        value.assign(g.size(), least ? kNone : -kNone);
    }
    bool has(std::size_t k) const { return keepLeast ? value[k] < 0.5f * kNone : value[k] > -0.5f * kNone; }
    void put(std::size_t k, float z) { value[k] = keepLeast ? std::min(value[k], z) : std::max(value[k], z); }
};

/// Rasterizes the triangle (a, b, c) — (u, v, z) each — into @p field: every cell whose centre it
/// covers takes its height there, and each corner's own cell takes the corner's (a triangle smaller
/// than a cell covers no centre).
void rasterize(const Grid& g, Field& field, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    for (const glm::vec3* p : {&a, &b, &c}) {
        const int i = static_cast<int>(std::lround(g.iOf(p->x)));
        const int j = static_cast<int>(std::lround(g.jOf(p->y)));
        if (i >= 0 && i < g.nu && j >= 0 && j < g.nv) {
            field.put(g.at(i, j), p->z);
        }
    }
    const float denom = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
    if (std::abs(denom) < 1.0e-12f) {
        return;
    }
    const float uMin = std::min({a.x, b.x, c.x});
    const float uMax = std::max({a.x, b.x, c.x});
    const float vMin = std::min({a.y, b.y, c.y});
    const float vMax = std::max({a.y, b.y, c.y});
    const int   i0 = std::max(0, static_cast<int>(std::ceil(g.iOf(uMin))));
    const int   i1 = std::min(g.nu - 1, static_cast<int>(std::floor(g.iOf(uMax))));
    const int   j0 = std::max(0, static_cast<int>(std::ceil(g.jOf(vMin))));
    const int   j1 = std::min(g.nv - 1, static_cast<int>(std::floor(g.jOf(vMax))));
    const float inv = 1.0f / denom;
    for (int j = j0; j <= j1; ++j) {
        const float v = g.vOf(j);
        for (int i = i0; i <= i1; ++i) {
            const float u = g.uOf(i);
            const float w0 = ((b.y - c.y) * (u - c.x) + (c.x - b.x) * (v - c.y)) * inv;
            const float w1 = ((c.y - a.y) * (u - c.x) + (a.x - c.x) * (v - c.y)) * inv;
            const float w2 = 1.0f - w0 - w1;
            if (w0 < -1.0e-4f || w1 < -1.0e-4f || w2 < -1.0e-4f) {
                continue;
            }
            field.put(g.at(i, j), w0 * a.z + w1 * b.z + w2 * c.z);
        }
    }
}

/// A plain scalar field's value at (u, v), bilinear between cell centres, clamped at the edges.
float sample(const Grid& g, const std::vector<float>& f, float u, float v) {
    const float fi = std::clamp(g.iOf(u), 0.0f, static_cast<float>(g.nu - 1));
    const float fj = std::clamp(g.jOf(v), 0.0f, static_cast<float>(g.nv - 1));
    const int   i0 = std::min(g.nu - 1, static_cast<int>(fi));
    const int   j0 = std::min(g.nv - 1, static_cast<int>(fj));
    const int   i1 = std::min(g.nu - 1, i0 + 1);
    const int   j1 = std::min(g.nv - 1, j0 + 1);
    const float ti = fi - static_cast<float>(i0);
    const float tj = fj - static_cast<float>(j0);
    const float a = f[g.at(i0, j0)] * (1.0f - ti) + f[g.at(i1, j0)] * ti;
    const float b = f[g.at(i0, j1)] * (1.0f - ti) + f[g.at(i1, j1)] * ti;
    return a * (1.0f - tj) + b * tj;
}

/// The contact surface's height at (u, v) from the cells that have one, or false where fewer than
/// half the surrounding weight does (the point is not under a contact).
bool sampleSurface(const Grid& g, const std::vector<float>& zStar, const std::vector<unsigned char>& inContact, float u, float v,
                   float& out) {
    const float fi = g.iOf(u);
    const float fj = g.jOf(v);
    if (fi < -0.5f || fj < -0.5f || fi > static_cast<float>(g.nu) - 0.5f || fj > static_cast<float>(g.nv) - 0.5f) {
        return false;
    }
    const float ci = std::clamp(fi, 0.0f, static_cast<float>(g.nu - 1));
    const float cj = std::clamp(fj, 0.0f, static_cast<float>(g.nv - 1));
    const int   i0 = std::min(g.nu - 1, static_cast<int>(ci));
    const int   j0 = std::min(g.nv - 1, static_cast<int>(cj));
    const int   i1 = std::min(g.nu - 1, i0 + 1);
    const int   j1 = std::min(g.nv - 1, j0 + 1);
    const float ti = ci - static_cast<float>(i0);
    const float tj = cj - static_cast<float>(j0);
    const std::size_t k[4] = {g.at(i0, j0), g.at(i1, j0), g.at(i0, j1), g.at(i1, j1)};
    const float       w[4] = {(1.0f - ti) * (1.0f - tj), ti * (1.0f - tj), (1.0f - ti) * tj, ti * tj};
    float             sum = 0.0f;
    float             weight = 0.0f;
    for (int c = 0; c < 4; ++c) {
        if (inContact[k[c]] != 0) {
            sum += w[c] * zStar[k[c]];
            weight += w[c];
        }
    }
    if (weight < 0.5f) {
        return false;
    }
    out = sum / weight;
    return true;
}

/// Per cell of the contact (@p in), how far it lies INSIDE the contact's edge, in cells (0 for a
/// cell outside it; a cell beside the edge reads 1): a two-pass chamfer sweep. What lies beyond the
/// lattice is outside. Returns the greatest of them — the contact's inradius.
float insideDistance(const Grid& g, const std::vector<unsigned char>& in, std::vector<float>& d) {
    constexpr float kFar = 1.0e9f;
    constexpr float kDiag = 1.41421356f;
    d.assign(g.size(), 0.0f);
    for (std::size_t k = 0; k < g.size(); ++k) {
        d[k] = in[k] != 0 ? kFar : 0.0f;
    }
    const auto at = [&](int i, int j) { return (i < 0 || j < 0 || i >= g.nu || j >= g.nv) ? 0.0f : d[g.at(i, j)]; };
    for (int j = 0; j < g.nv; ++j) {
        for (int i = 0; i < g.nu; ++i) {
            float& here = d[g.at(i, j)];
            if (here == 0.0f) {
                continue;
            }
            here = std::min({here, at(i - 1, j) + 1.0f, at(i, j - 1) + 1.0f, at(i - 1, j - 1) + kDiag, at(i + 1, j - 1) + kDiag});
        }
    }
    float most = 0.0f;
    for (int j = g.nv - 1; j >= 0; --j) {
        for (int i = g.nu - 1; i >= 0; --i) {
            float& here = d[g.at(i, j)];
            if (here == 0.0f) {
                continue;
            }
            here = std::min({here, at(i + 1, j) + 1.0f, at(i, j + 1) + 1.0f, at(i + 1, j + 1) + kDiag, at(i - 1, j + 1) + kDiag});
            most = std::max(most, here);
        }
    }
    return most;
}

/// Closes the small HOLES of the contact @p in — cells with no reading of their own inside it: a
/// triangle whose corner is hardly the limb's, or that locally faces away, is not part of the height
/// fields — so that a hole is not taken for the contact's edge (the rim would dent the press round
/// every one). A hole up to twice @p reach cells wide joins the contact (dilated, then eroded), and
/// takes each of @p fields' values from the contact cells about it.
void closeHoles(const Grid& g, std::vector<unsigned char>& in, const std::vector<std::vector<float>*>& fields, int reach) {
    const auto pass = [&](const std::vector<unsigned char>& from, bool grow) {
        std::vector<unsigned char> to(from.size());
        for (int j = 0; j < g.nv; ++j) {
            for (int i = 0; i < g.nu; ++i) {
                bool any = false;
                bool all = true;
                for (int dj = -1; dj <= 1; ++dj) {
                    for (int di = -1; di <= 1; ++di) {
                        const int  ii = i + di;
                        const int  jj = j + dj;
                        const bool set = ii >= 0 && jj >= 0 && ii < g.nu && jj < g.nv && from[g.at(ii, jj)] != 0;
                        any = any || set;
                        all = all && set;
                    }
                }
                to[g.at(i, j)] = (grow ? any : all) ? 1 : 0;
            }
        }
        return to;
    };
    std::vector<unsigned char> closed = in;
    for (int k = 0; k < reach; ++k) {
        closed = pass(closed, true);
    }
    for (int k = 0; k < reach; ++k) {
        closed = pass(closed, false);
    }
    // The filled cells take the mean of the contact cells beside them, ring by ring inward.
    const std::size_t fieldCount = fields.size();
    for (int round = 0; round < 2 * reach + 1; ++round) {
        std::vector<std::size_t> filled;
        std::vector<float>       values; // fieldCount a filled cell
        for (int j = 0; j < g.nv; ++j) {
            for (int i = 0; i < g.nu; ++i) {
                const std::size_t k = g.at(i, j);
                if (closed[k] == 0 || in[k] != 0) {
                    continue;
                }
                const std::size_t first = values.size();
                values.resize(first + fieldCount, 0.0f);
                int n = 0;
                for (int dj = -1; dj <= 1; ++dj) {
                    for (int di = -1; di <= 1; ++di) {
                        const int ii = i + di;
                        const int jj = j + dj;
                        if (ii >= 0 && jj >= 0 && ii < g.nu && jj < g.nv && in[g.at(ii, jj)] != 0) {
                            for (std::size_t f = 0; f < fieldCount; ++f) {
                                values[first + f] += (*fields[f])[g.at(ii, jj)];
                            }
                            ++n;
                        }
                    }
                }
                if (n > 0) {
                    for (std::size_t f = 0; f < fieldCount; ++f) {
                        values[first + f] /= static_cast<float>(n);
                    }
                    filled.push_back(k);
                } else {
                    values.resize(first);
                }
            }
        }
        if (filled.empty()) {
            break;
        }
        for (std::size_t c = 0; c < filled.size(); ++c) {
            in[filled[c]] = 1;
            for (std::size_t f = 0; f < fieldCount; ++f) {
                (*fields[f])[filled[c]] = values[c * fieldCount + f];
            }
        }
    }
}

/// Per cell, how far it lies OUTSIDE the contact @p in, in cells (0 for a cell of it), and the
/// contact cell nearest to it (@p nearest; a contact cell is its own): a two-pass chamfer sweep.
void outsideDistance(const Grid& g, const std::vector<unsigned char>& in, std::vector<float>& d, std::vector<std::size_t>& nearest) {
    constexpr float kFar = 1.0e9f;
    constexpr float kDiag = 1.41421356f;
    d.assign(g.size(), kFar);
    nearest.assign(g.size(), 0);
    for (std::size_t k = 0; k < g.size(); ++k) {
        if (in[k] != 0) {
            d[k] = 0.0f;
            nearest[k] = k;
        }
    }
    const auto relax = [&](int i, int j, int di, int dj, float cost) {
        const int ii = i + di;
        const int jj = j + dj;
        if (ii < 0 || jj < 0 || ii >= g.nu || jj >= g.nv) {
            return;
        }
        const std::size_t from = g.at(ii, jj);
        const std::size_t to = g.at(i, j);
        if (d[from] + cost < d[to]) {
            d[to] = d[from] + cost;
            nearest[to] = nearest[from];
        }
    };
    for (int j = 0; j < g.nv; ++j) {
        for (int i = 0; i < g.nu; ++i) {
            relax(i, j, -1, 0, 1.0f);
            relax(i, j, 0, -1, 1.0f);
            relax(i, j, -1, -1, kDiag);
            relax(i, j, 1, -1, kDiag);
        }
    }
    for (int j = g.nv - 1; j >= 0; --j) {
        for (int i = g.nu - 1; i >= 0; --i) {
            relax(i, j, 1, 0, 1.0f);
            relax(i, j, 0, 1, 1.0f);
            relax(i, j, 1, 1, kDiag);
            relax(i, j, -1, 1, kDiag);
        }
    }
}

/// A 3 x 3 binomial blur of @p f, @p passes times.
void blur(const Grid& g, std::vector<float>& f, int passes) {
    std::vector<float> tmp(f.size());
    for (int pass = 0; pass < passes; ++pass) {
        for (int j = 0; j < g.nv; ++j) {
            for (int i = 0; i < g.nu; ++i) {
                const int il = std::max(0, i - 1);
                const int ir = std::min(g.nu - 1, i + 1);
                tmp[g.at(i, j)] = 0.25f * f[g.at(il, j)] + 0.5f * f[g.at(i, j)] + 0.25f * f[g.at(ir, j)];
            }
        }
        for (int j = 0; j < g.nv; ++j) {
            const int jl = std::max(0, j - 1);
            const int jr = std::min(g.nv - 1, j + 1);
            for (int i = 0; i < g.nu; ++i) {
                f[g.at(i, j)] = 0.25f * tmp[g.at(i, jl)] + 0.5f * tmp[g.at(i, j)] + 0.25f * tmp[g.at(i, jr)];
            }
        }
    }
}

/// One segment's cross-section along the fold, slice by slice of u: where its pressed side and its
/// far side stand (z), its extent across (v), and how far its sides spread.
struct Slices {
    std::vector<float>         pressedZ; ///< The side that meets the other segment (the upper's least z, the lower's greatest).
    std::vector<float>         farZ;     ///< The far side.
    std::vector<float>         vLow;
    std::vector<float>         vHigh;
    std::vector<float>         spread;   ///< How far each side comes out (m).
    std::vector<unsigned char> valid;

    void reset(int n) {
        pressedZ.assign(static_cast<std::size_t>(n), 0.0f);
        farZ.assign(static_cast<std::size_t>(n), 0.0f);
        vLow.assign(static_cast<std::size_t>(n), 0.0f);
        vHigh.assign(static_cast<std::size_t>(n), 0.0f);
        spread.assign(static_cast<std::size_t>(n), 0.0f);
        valid.assign(static_cast<std::size_t>(n), 0);
    }
};

/// Fills the slices no skin covers from the nearest that one does, then smooths each profile along
/// u (a box of @p radius cells, twice): a slice is a few millimetres thick and the profiles are
/// read at every vertex.
void finishSlices(Slices& s, int radius) {
    const int n = static_cast<int>(s.valid.size());
    int       first = -1;
    int       last = -1;
    for (int i = 0; i < n; ++i) {
        if (s.valid[static_cast<std::size_t>(i)] != 0) {
            if (first < 0) {
                first = i;
            }
            last = i;
        }
    }
    if (first < 0) {
        return;
    }
    auto fill = [&](std::vector<float>& a) {
        int prev = first;
        for (int i = 0; i < n; ++i) {
            if (s.valid[static_cast<std::size_t>(i)] != 0) {
                prev = i;
                continue;
            }
            int next = -1;
            for (int k = i + 1; k <= last; ++k) {
                if (s.valid[static_cast<std::size_t>(k)] != 0) {
                    next = k;
                    break;
                }
            }
            const int from = (next >= 0 && i > first && (next - i) < (i - prev)) ? next : (i < first ? first : prev);
            a[static_cast<std::size_t>(i)] = a[static_cast<std::size_t>(from)];
        }
    };
    auto smoothen = [&](std::vector<float>& a) {
        std::vector<float> tmp(a.size());
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i < n; ++i) {
                float sum = 0.0f;
                int   count = 0;
                for (int k = std::max(0, i - radius); k <= std::min(n - 1, i + radius); ++k) {
                    sum += a[static_cast<std::size_t>(k)];
                    ++count;
                }
                tmp[static_cast<std::size_t>(i)] = sum / static_cast<float>(count);
            }
            a.swap(tmp);
        }
    };
    for (std::vector<float>* a : {&s.pressedZ, &s.farZ, &s.vLow, &s.vHigh}) {
        fill(*a);
        smoothen(*a);
    }
    smoothen(s.spread);
}

/// Smooths a per-point vector field over the skin: each point goes half way to the mean of the
/// points it shares a triangle with, @p passes times.
void smoothOverSkin(const std::vector<uint32_t>& tris, std::vector<glm::vec3>& field, int passes) {
    const std::size_t      count = field.size();
    std::vector<glm::vec3> sum(count);
    std::vector<float>     shares(count);
    for (int pass = 0; pass < passes; ++pass) {
        std::fill(sum.begin(), sum.end(), glm::vec3(0.0f));
        std::fill(shares.begin(), shares.end(), 0.0f);
        for (std::size_t t = 0; t + 2 < tris.size(); t += 3) {
            const uint32_t a = tris[t], b = tris[t + 1], c = tris[t + 2];
            if (a >= count || b >= count || c >= count) {
                continue;
            }
            sum[a] += field[b] + field[c];
            sum[b] += field[a] + field[c];
            sum[c] += field[a] + field[b];
            shares[a] += 2.0f;
            shares[b] += 2.0f;
            shares[c] += 2.0f;
        }
        for (std::size_t p = 0; p < count; ++p) {
            if (shares[p] > 0.0f) {
                field[p] = 0.5f * field[p] + (0.5f / shares[p]) * sum[p];
            }
        }
    }
}

float sliceAt(const std::vector<float>& a, float fi) {
    const int   n = static_cast<int>(a.size());
    const float c = std::clamp(fi, 0.0f, static_cast<float>(n - 1));
    const int   i0 = std::min(n - 1, static_cast<int>(c));
    const int   i1 = std::min(n - 1, i0 + 1);
    const float t = c - static_cast<float>(i0);
    return a[static_cast<std::size_t>(i0)] * (1.0f - t) + a[static_cast<std::size_t>(i1)] * t;
}

/// Everything the height fields say about a fold in a pose.
struct Fields {
    Grid                       grid;
    std::vector<glm::vec3>     local;      ///< Per point: (u, v, z).
    Field                      upperFace;  ///< The upper segment's skin facing the lower one: its least z.
    Field                      lowerFace;  ///< The lower segment's skin facing the upper one: its greatest z.
    Field                      upperSure, lowerSure; ///< The least WEIGHT of each segment's facing skin over a cell (see THE LIP's trust).
    Field                      upperLow, upperHigh; ///< The upper segment's whole extent in z.
    Field                      lowerLow, lowerHigh; ///< The lower segment's.
    bool                       any = false;
};

/// The points in the fold's frame, the lattice over them, and the six fields.
bool buildFields(const Input& in, const Params& params, Fields& f) {
    if (!in.frame.valid || in.positions == nullptr || in.side == nullptr || in.triangles == nullptr || in.normals == nullptr ||
        in.weight == nullptr) {
        return false;
    }
    const std::vector<glm::vec3>&   pos = *in.positions;
    const std::vector<glm::vec3>&   nrm = *in.normals;
    const std::vector<signed char>& side = *in.side;
    const std::vector<float>&       weight = *in.weight;
    const std::vector<uint32_t>&    tris = *in.triangles;
    const std::size_t               count = pos.size();
    if (count == 0 || side.size() != count || nrm.size() != count || weight.size() != count) {
        return false;
    }
    const float scale = in.scale > 0.0f ? in.scale : 1.0f;
    const Frame& fr = in.frame;
    f.local.resize(count);
    float uLo = kNone, uHi = -kNone, vLo = kNone, vHi = -kNone;
    for (std::size_t p = 0; p < count; ++p) {
        const glm::vec3 d = pos[p] - fr.origin;
        f.local[p] = glm::vec3(glm::dot(d, fr.along), glm::dot(d, fr.across), glm::dot(d, fr.normal));
        if (side[p] == 0 || weight[p] < kRasterWeight) {
            continue;
        }
        uLo = std::min(uLo, f.local[p].x);
        uHi = std::max(uHi, f.local[p].x);
        vLo = std::min(vLo, f.local[p].y);
        vHi = std::max(vHi, f.local[p].y);
    }
    if (uLo > uHi) {
        return false;
    }
    // The lattice: the limb's skin with a margin for the drape, from a little before the joint on
    // (what lies further toward the front of the joint is its cap, never the fold). The cell grows
    // for a limb that would need more cells than the fields are worth.
    const float margin = 0.04f * scale;
    uLo = std::max(uLo, -0.08f * scale) - margin;
    uHi += margin;
    vLo -= margin;
    vHi += margin;
    Grid& g = f.grid;
    g.cell = params.cell * scale;
    constexpr int kMostCells = 320;
    g.cell = std::max({g.cell, (uHi - uLo) / static_cast<float>(kMostCells), (vHi - vLo) / static_cast<float>(kMostCells)});
    g.u0 = uLo;
    g.v0 = vLo;
    g.nu = std::max(2, static_cast<int>(std::ceil((uHi - uLo) / g.cell)));
    g.nv = std::max(2, static_cast<int>(std::ceil((vHi - vLo) / g.cell)));
    f.upperFace.reset(g, true);
    f.upperLow.reset(g, true);
    f.upperHigh.reset(g, false);
    f.lowerFace.reset(g, false);
    f.lowerLow.reset(g, true);
    f.lowerHigh.reset(g, false);
    f.upperSure.reset(g, true);
    f.lowerSure.reset(g, true);
    for (std::size_t t = 0; t + 2 < tris.size(); t += 3) {
        const uint32_t ia = tris[t], ib = tris[t + 1], ic = tris[t + 2];
        if (ia >= count || ib >= count || ic >= count) {
            continue;
        }
        const signed char s = side[ia];
        if (s == 0 || side[ib] != s || side[ic] != s) {
            continue; // (a triangle across the fold's own crease is neither segment's)
        }
        if (weight[ia] < kRasterWeight || weight[ib] < kRasterWeight || weight[ic] < kRasterWeight) {
            continue;
        }
        const glm::vec3& a = f.local[ia];
        const glm::vec3& b = f.local[ib];
        const glm::vec3& c = f.local[ic];
        const float      facing = glm::dot(nrm[ia] + nrm[ib] + nrm[ic], fr.normal) / 3.0f;
        if (s > 0) {
            rasterize(g, f.upperLow, a, b, c);
            rasterize(g, f.upperHigh, a, b, c);
            if (facing < -params.facing) {
                rasterize(g, f.upperFace, a, b, c);
                rasterize(g, f.upperSure, glm::vec3(a.x, a.y, weight[ia]), glm::vec3(b.x, b.y, weight[ib]), glm::vec3(c.x, c.y, weight[ic]));
            }
        } else {
            rasterize(g, f.lowerLow, a, b, c);
            rasterize(g, f.lowerHigh, a, b, c);
            if (facing > params.facing) {
                rasterize(g, f.lowerFace, a, b, c);
                rasterize(g, f.lowerSure, glm::vec3(a.x, a.y, weight[ia]), glm::vec3(b.x, b.y, weight[ib]), glm::vec3(c.x, c.y, weight[ic]));
            }
        }
        f.any = true;
    }
    return f.any;
}

} // namespace

Frame makeFrame(const glm::vec3& joint, const glm::vec3& upperJoint, const glm::vec3& lowerEnd) {
    Frame           fr;
    const glm::vec3 toUpper = upperJoint - joint;
    const glm::vec3 toLower = lowerEnd - joint;
    const float     lu = glm::length(toUpper);
    const float     ll = glm::length(toLower);
    if (lu < 1.0e-5f || ll < 1.0e-5f) {
        return fr;
    }
    const glm::vec3 aU = toUpper / lu;
    const glm::vec3 aL = toLower / ll;
    const float     cosOpen = std::clamp(glm::dot(aU, aL), -1.0f, 1.0f);
    const glm::vec3 hinge = glm::cross(aU, aL);
    const glm::vec3 bis = aU + aL;
    if (glm::length(hinge) < 0.02f || glm::length(bis) < 0.02f) {
        return fr; // (straight: no fold. Folded flat onto itself the hinge is lost too — no joint does that)
    }
    fr.origin = joint;
    fr.across = glm::normalize(hinge);
    fr.along = glm::normalize(bis);
    fr.normal = glm::cross(fr.across, fr.along);
    if (glm::dot(fr.normal, aU) < 0.0f) {
        fr.normal = -fr.normal;
    }
    const float half = 0.5f * std::acos(cosOpen);
    fr.tanHalf = std::tan(half);
    fr.foldDeg = 180.0f - glm::degrees(2.0f * half);
    fr.valid = true;
    return fr;
}

Report measure(const Input& in, const Params& params) {
    Report report;
    Fields f;
    if (!buildFields(in, params, f)) {
        return report;
    }
    const Grid& g = f.grid;
    const float cellArea = g.cell * g.cell;
    for (std::size_t k = 0; k < g.size(); ++k) {
        if (!f.upperFace.has(k) || !f.lowerFace.has(k)) {
            continue;
        }
        const float depth = f.lowerFace.value[k] - f.upperFace.value[k];
        if (depth > 0.0f) {
            report.overlapDepth = std::max(report.overlapDepth, depth);
            report.overlapVolume += depth * cellArea;
            report.overlapArea += cellArea;
        }
    }
    return report;
}

namespace {

/// Each point's SURFACE normal — the area-weighted sum of its triangles' — for the points at
/// @p pos (unnormalized; zero for a point no triangle reaches).
void surfaceNormals(const std::vector<glm::vec3>& pos, const std::vector<uint32_t>& tris, std::vector<glm::vec3>& out) {
    out.assign(pos.size(), glm::vec3(0.0f));
    for (std::size_t t = 0; t + 2 < tris.size(); t += 3) {
        const uint32_t a = tris[t], b = tris[t + 1], c = tris[t + 2];
        if (a >= pos.size() || b >= pos.size() || c >= pos.size()) {
            continue;
        }
        const glm::vec3 n = glm::cross(pos[b] - pos[a], pos[c] - pos[a]);
        out[a] += n;
        out[b] += n;
        out[c] += n;
    }
}

/// @p v turned by the least rotation that takes the unit vector @p from onto the unit vector @p to.
glm::vec3 turned(const glm::vec3& v, const glm::vec3& from, const glm::vec3& to) {
    const glm::vec3 axis = glm::cross(from, to);
    const float     c = glm::dot(from, to);
    if (c < -0.999f) {
        return v; // (a surface turned inside out: no least rotation — leave the normal)
    }
    // Rodrigues with the axis unnormalized: v c + axis x v + axis (axis . v) / (1 + c).
    return v * c + glm::cross(axis, v) + axis * (glm::dot(axis, v) / (1.0f + c));
}

} // namespace

bool solve(const Input& in, const Params& params, std::vector<glm::vec3>& displacement, Report& report, Shading* shading,
           std::vector<glm::vec3>* sideways) {
    report = Report();
    displacement.assign(in.positions != nullptr ? in.positions->size() : 0, glm::vec3(0.0f));
    if (sideways != nullptr) {
        sideways->assign(displacement.size(), glm::vec3(0.0f));
    }
    if (shading != nullptr) {
        // (Where nothing moves: the input's normals, and no occlusion.)
        if (in.normals != nullptr) {
            shading->normal = *in.normals;
        } else {
            shading->normal.clear();
        }
        shading->occlusion.assign(displacement.size(), 0.0f);
    }
    Fields f;
    if (!buildFields(in, params, f)) {
        return false;
    }
    const Grid&  g = f.grid;
    const Frame& fr = in.frame;
    const float  scale = in.scale > 0.0f ? in.scale : 1.0f;
    const float  gap = params.gap * scale;
    const float  minFlesh = params.minFlesh * scale;
    const float  cellArea = g.cell * g.cell;

    // THE CONTACT: where the lower segment's facing skin stands over the upper one's (or within
    // the gap of it), each side gives in proportion to the flesh it has between its skin and its
    // bone — the bones stand u * tanHalf either side of the bisecting plane.
    std::vector<float>         pressUpper(g.size(), 0.0f);
    std::vector<float>         pressLower(g.size(), 0.0f);
    std::vector<float>         surface(g.size(), 0.0f); // where the two skins meet, per contact cell
    std::vector<float>         room(g.size(), kNone);   // the upper skin's height over the lower's where both face each other (negative in the overlap)
    std::vector<unsigned char> inContact(g.size(), 0);
    bool                       touching = false;
    for (int j = 0; j < g.nv; ++j) {
        for (int i = 0; i < g.nu; ++i) {
            const std::size_t k = g.at(i, j);
            if (!f.upperFace.has(k) || !f.lowerFace.has(k)) {
                continue;
            }
            const float zU = f.upperFace.value[k];
            const float zL = f.lowerFace.value[k];
            const float depth = zL - zU;
            room[k] = -depth;
            if (depth > 0.0f) {
                report.overlapDepth = std::max(report.overlapDepth, depth);
                report.overlapVolume += depth * cellArea;
                report.overlapArea += cellArea;
            }
            const float need = depth + gap;
            if (need <= 0.0f) {
                continue;
            }
            const float bone = std::max(0.0f, g.uOf(i)) * fr.tanHalf;
            const float fleshU = std::max(minFlesh, bone - zU);
            const float fleshL = std::max(minFlesh, zL + bone);
            const float total = std::min(need, params.maxStrain * (fleshU + fleshL));
            pressUpper[k] = total * fleshU / (fleshU + fleshL);
            pressLower[k] = total - pressUpper[k];
            surface[k] = zU + pressUpper[k];
            inContact[k] = 1;
            touching = touching || depth > 0.0f;
        }
    }
    if (!touching) {
        return true; // (the two segments do not meet in this pose: nothing moves)
    }

    // THE RIM: the press is the contact's alone, and comes in from its edge — nothing AT the
    // edge, whole a rim's width inside it (over no more than a share of the contact's own
    // inradius: a narrow contact keeps a pressed middle). So the line the two skins meet along
    // stays closed, wherever the contact ends and for whatever reason: where the skins part, at
    // the narrower segment's side, and toward the joint, where the region's own skin runs out.
    // Then the field's kinks are rounded.
    std::vector<float> sure(g.size(), 1.0f); // the lesser weight of the two facing skins, per contact cell (see WHAT THE SWELL TRUSTS)
    for (std::size_t k = 0; k < g.size(); ++k) {
        if (inContact[k] != 0 && f.upperSure.has(k) && f.lowerSure.has(k)) {
            sure[k] = std::min(f.upperSure.value[k], f.lowerSure.value[k]);
        }
    }
    closeHoles(g, inContact, {&pressUpper, &pressLower, &surface, &sure}, 2);
    const std::vector<float> needUpper = pressUpper; // (what each side gives where the two meet, before the rim)
    const std::vector<float> needLower = pressLower;
    std::vector<float>       inner(g.size(), 0.0f);  // the rim's share: 0 at the contact's edge and outside it, 1 a rim inside
    float                    inradius = 0.0f;
    {
        std::vector<float> inside;
        inradius = insideDistance(g, inContact, inside) * g.cell;
        const float rim = std::max(g.cell, std::min(params.rim * scale, params.rimShare * inradius));
        for (std::size_t k = 0; k < g.size(); ++k) {
            if (inContact[k] == 0) {
                continue;
            }
            // (A cell beside the edge reads 1: its centre stands half a cell inside.)
            const float t = smooth01(0.0f, rim, (inside[k] - 0.5f) * g.cell);
            inner[k] = t;
            pressUpper[k] *= t;
            pressLower[k] *= t;
        }
        blur(g, pressUpper, params.smoothPasses);
        blur(g, pressLower, params.smoothPasses);
    }

    // WHAT THE SWELL TRUSTS: a contact cell only where both facing skins are the limb's own. Toward
    // the hip a thigh's skin becomes the buttock's (and toward the ankle a calf's the foot's): its
    // weight falls under what the height fields take, and the contact "ends" there with the two
    // still deep in each other — the region's edge, not a line the skins part along, and what lies
    // beyond it is a contact of another joint that nothing here presses. Flesh swelled beside it
    // — a lip, or a slice's spread — stood out as a ridge where the calf runs into the buttock.
    std::vector<float> trust(g.size(), 1.0f);
    for (std::size_t k = 0; k < g.size(); ++k) {
        if (inContact[k] != 0) {
            trust[k] = smooth01(params.lipTrustFrom, params.lipTrustTo, sure[k]);
        }
    }

    // THE LIP's fields: how far a cell lies outside the contact, the height the two skins meet at
    // on the nearest part of its edge, and how much each side swells there — the press smoothed
    // wide, read at the nearest contact cell and carried outward (the flesh displaced inside the
    // edge is what comes out beside it).
    std::vector<float>       outside, rimHeight, swellUpper, swellLower;
    std::vector<std::size_t> nearest;
    float                    lipReach = 0.0f;
    outsideDistance(g, inContact, outside, nearest);
    rimHeight.resize(g.size());
    for (std::size_t k = 0; k < g.size(); ++k) {
        rimHeight[k] = surface[nearest[k]];
        trust[k] = trust[nearest[k]]; // (a cell beside the contact trusts as the contact's nearest cell does: the press field's smoothing reaches a cell past the edge)
    }
    blur(g, rimHeight, 2);
    if (params.lip > 0.0f) {
        std::vector<float> wideUpper = needUpper;
        std::vector<float> wideLower = needLower;
        // (A 3 x 3 binomial blur N times is a Gaussian of sqrt(N / 2) cells.)
        const float cells = params.lipWide * scale / g.cell;
        const int   passes = std::clamp(static_cast<int>(std::lround(2.0f * cells * cells)), 1, 64);
        blur(g, wideUpper, passes);
        blur(g, wideLower, passes);
        swellUpper.resize(g.size());
        swellLower.resize(g.size());
        for (std::size_t k = 0; k < g.size(); ++k) {
            swellUpper[k] = wideUpper[nearest[k]] * trust[k];
            swellLower[k] = wideLower[nearest[k]] * trust[k];
        }
        blur(g, swellUpper, 2);
        blur(g, swellLower, 2);
        lipReach = std::max(2.0f * g.cell, std::min(params.lipReach * scale, 1.5f * inradius));
    }
    // The room between the two skins at (u, v) — bilinear over the cells in which they face each
    // other — and the share of the four cells about the point that have one (@p share: 0 where
    // neither skin faces the other there). Continuous in the point: read as the least of the cells
    // about it, it stepped from cell to cell and the lips it bounds came out notched.
    const auto roomAt = [&](float u, float v, float& share) {
        const float ci = std::clamp(g.iOf(u), 0.0f, static_cast<float>(g.nu - 1));
        const float cj = std::clamp(g.jOf(v), 0.0f, static_cast<float>(g.nv - 1));
        const int   i0 = std::min(g.nu - 1, static_cast<int>(ci));
        const int   j0 = std::min(g.nv - 1, static_cast<int>(cj));
        const int   i1 = std::min(g.nu - 1, i0 + 1);
        const int   j1 = std::min(g.nv - 1, j0 + 1);
        const float ti = ci - static_cast<float>(i0);
        const float tj = cj - static_cast<float>(j0);
        const std::size_t k[4] = {g.at(i0, j0), g.at(i1, j0), g.at(i0, j1), g.at(i1, j1)};
        const float       w[4] = {(1.0f - ti) * (1.0f - tj), ti * (1.0f - tj), (1.0f - ti) * tj, ti * tj};
        float             sum = 0.0f;
        share = 0.0f;
        for (int c = 0; c < 4; ++c) {
            if (room[k[c]] < 0.5f * kNone) {
                sum += w[c] * room[k[c]];
                share += w[c];
            }
        }
        return share > 1.0e-4f ? sum / share : 0.0f;
    };

    // THE SLICES: each segment's cross-section along the fold, and what each slice loses under
    // the press — which comes out at its two sides.
    Slices upper, lower;
    upper.reset(g.nu);
    lower.reset(g.nu);
    for (int i = 0; i < g.nu; ++i) {
        const auto  si = static_cast<std::size_t>(i);
        float       upLost = 0.0f, loLost = 0.0f;
        float       upLow = kNone, upHigh = -kNone, loLow = kNone, loHigh = -kNone;
        float       upV0 = kNone, upV1 = -kNone, loV0 = kNone, loV1 = -kNone;
        for (int j = 0; j < g.nv; ++j) {
            const std::size_t k = g.at(i, j);
            const float       v = g.vOf(j);
            if (f.upperLow.has(k)) {
                upLow = std::min(upLow, f.upperLow.value[k]);
                upHigh = std::max(upHigh, f.upperHigh.value[k]);
                upV0 = std::min(upV0, v);
                upV1 = std::max(upV1, v);
                upLost += pressUpper[k] * trust[k] * g.cell;
            }
            if (f.lowerLow.has(k)) {
                loLow = std::min(loLow, f.lowerLow.value[k]);
                loHigh = std::max(loHigh, f.lowerHigh.value[k]);
                loV0 = std::min(loV0, v);
                loV1 = std::max(loV1, v);
                loLost += pressLower[k] * trust[k] * g.cell;
            }
        }
        if (upLow < upHigh) {
            upper.valid[si] = 1;
            upper.pressedZ[si] = upLow;
            upper.farZ[si] = upHigh;
            upper.vLow[si] = upV0;
            upper.vHigh[si] = upV1;
            const float thick = std::max(upHigh - upLow, 2.0f * minFlesh);
            upper.spread[si] = std::min(params.spread * upLost / (2.0f * params.spreadHeight * thick),
                                        params.spreadMost * 0.5f * (upV1 - upV0));
        }
        if (loLow < loHigh) {
            lower.valid[si] = 1;
            lower.pressedZ[si] = loHigh;
            lower.farZ[si] = loLow;
            lower.vLow[si] = loV0;
            lower.vHigh[si] = loV1;
            const float thick = std::max(loHigh - loLow, 2.0f * minFlesh);
            lower.spread[si] = std::min(params.spread * loLost / (2.0f * params.spreadHeight * thick),
                                        params.spreadMost * 0.5f * (loV1 - loV0));
        }
    }
    const int smoothCells = std::max(1, static_cast<int>(std::lround(0.012f * scale / g.cell)));
    finishSlices(upper, smoothCells);
    finishSlices(lower, smoothCells);

    // THE WARP, point by point.
    const std::vector<signed char>& side = *in.side;
    const std::vector<float>&       weight = *in.weight;
    const std::vector<glm::vec3>&   normals = *in.normals;
    const float                     mostPush = params.mostPush * scale;
    const float                     lipMost = params.lipMost * scale;
    std::vector<glm::vec3>          swell(f.local.size(), glm::vec3(0.0f)); // the spread and the lip: what is seen
    std::vector<glm::vec3>          pressed3(f.local.size(), glm::vec3(0.0f)); // the press, per point
    std::vector<glm::vec3>          lipRaw(f.local.size(), glm::vec3(0.0f));   // the lip before it is smoothed over the skin
    std::vector<float>              lipSeen(f.local.size(), 0.0f);             // ... and the share of it a point may take (its weight, and whether it is seen)
    for (std::size_t p = 0; p < f.local.size(); ++p) {
        if (side[p] == 0 || weight[p] <= 0.0f) {
            continue;
        }
        const glm::vec3& q = f.local[p];
        const float      fi = g.iOf(q.x);
        if (fi < -1.0f || fi > static_cast<float>(g.nu) || g.jOf(q.y) < -1.0f || g.jOf(q.y) > static_cast<float>(g.nv)) {
            continue;
        }
        const bool    isUpper = side[p] > 0;
        const Slices& s = isUpper ? upper : lower;
        const float   pressed = sliceAt(s.pressedZ, fi);
        const float   farSide = sliceAt(s.farZ, fi);
        const float   thick = std::max(std::abs(farSide - pressed), 2.0f * minFlesh);
        // 0 at the segment's pressed side, 1 at its far side.
        const float across = std::clamp((isUpper ? q.z - pressed : pressed - q.z) / thick, 0.0f, 1.0f);
        // (The field's own value, for every layer of the segment alike: skin under clothing
        // moves as the clothing over it does.)
        const float press = std::clamp(sample(g, isUpper ? pressUpper : pressLower, q.x, q.y) *
                                           (1.0f - smooth01(params.pressFrom, params.pressTo, across)),
                                       0.0f, mostPush);
        const float vLow = sliceAt(s.vLow, fi);
        const float vHigh = sliceAt(s.vHigh, fi);
        const float half = std::max(0.5f * (vHigh - vLow), minFlesh);
        const float off = q.y - 0.5f * (vHigh + vLow);
        // How far the point stands from the line the two skins meet along: across the lattice
        // from the contact's edge, and off the height they meet at there (a side wall's points
        // stand over the edge, not beside it).
        const float beside = sample(g, outside, q.x, q.y) * g.cell;
        const float off2 = q.z - sample(g, rimHeight, q.x, q.y);
        const float away = std::sqrt(beside * beside + off2 * off2);
        // (Nothing swells by the joint itself: the swell comes in along the fold.)
        const float fleshy = smooth01(params.swellFrom * scale, params.swellTo * scale, q.x);
        const float spread = sliceAt(s.spread, fi) * smooth01(params.sideFrom, params.sideTo, std::abs(off) / half) *
                             (1.0f - smooth01(params.spreadFrom, params.spreadTo, across)) * smooth01(0.0f, params.spreadAway * scale, away) * fleshy;
        // THE LIP: beside the contact's edge the skin swells along its own normal — by how far
        // the point stands from that line, nothing at the line itself and nothing inside the
        // contact.
        float     lip = 0.0f;
        float     seen = 1.0f;
        glm::vec3 outward(0.0f);
        if (lipReach > 0.0f) {
            const float x = away / lipReach;
            const float length = glm::length(normals[p]);
            if (x < 1.0f && length > 1.0e-6f) {
                outward = normals[p] / length;
                lip = std::min(lipMost, params.lip * sample(g, isUpper ? swellUpper : swellLower, q.x, q.y)) *
                      smooth01(0.0f, params.lipPeak, x) * (1.0f - smooth01(params.lipPeak, 1.0f, x)) * (1.0f - sample(g, inner, q.x, q.y)) * fleshy;
                // Only skin that is SEEN swells: a point over the contact's own cells that stands
                // on the far side of where the two skins meet is inside the other segment — a side
                // wall running on under the other's — and swelled, it came out through the other's
                // skin as a fleck beside the crease.
                const float own = isUpper ? off2 : -off2; // (how far the point stands on its own side of the meeting height)
                seen = std::max(smooth01(0.0f, 2.0f * g.cell, beside), smooth01(-0.002f * scale, 0.004f * scale, own));
                // Where the point faces the other segment across the wedge beside the contact, no
                // further than its share of the room there: the lips close part of the wedge, and
                // never pass through each other.
                const float toward = glm::dot(outward, fr.normal) * (isUpper ? -1.0f : 1.0f);
                if (toward > 0.05f) {
                    float       share = 0.0f;
                    const float between = roomAt(q.x, q.y, share);
                    if (share > 0.0f) {
                        const float bounded = std::min(lip, std::max(0.0f, params.lipWedge * between) / toward);
                        lip = glm::mix(lip, bounded, smooth01(0.0f, 0.5f, share) * smooth01(0.05f, 0.25f, toward));
                    }
                }
            }
        }
        const float w = std::min(weight[p], 1.0f);
        lipSeen[p] = seen * w;
        lipRaw[p] = (lip * seen) * outward;
        if (press <= 0.0f && spread <= 0.0f) {
            continue;
        }
        swell[p] = ((off < 0.0f ? -spread : spread) * w) * fr.across;
        pressed3[p] = ((isUpper ? press : -press) * w) * fr.normal;
        report.mostPress = std::max(report.mostPress, press * w);
        report.mostSpread = std::max(report.mostSpread, spread * w);
    }
    // The lips are a few vertices wide, and every factor above is read per vertex: smoothed over
    // the skin they are one rounded swell (unsmoothed, the outline of a calf seen from behind was
    // notched vertex by vertex). A point takes its own share of the smoothed lip — none where it
    // is not seen, its weight where it is.
    if (lipReach > 0.0f) {
        smoothOverSkin(*in.triangles, lipRaw, params.lipSmooth);
    }
    for (std::size_t p = 0; p < f.local.size(); ++p) {
        const glm::vec3 lip3 = lipSeen[p] * lipRaw[p];
        swell[p] += lip3;
        displacement[p] = pressed3[p] + swell[p]; // (the whole move)
        if (sideways != nullptr) {
            (*sideways)[p] = swell[p];
        }
        report.mostLip = std::max(report.mostLip, glm::length(lip3));
        if (glm::dot(displacement[p], displacement[p]) > 1.0e-10f) {
            ++report.moved;
        }
    }
    // (The caller that asked for the two parts gets the press alone — once the shading is done.)
    const auto inParts = [&]() {
        if (sideways != nullptr) {
            for (std::size_t p = 0; p < displacement.size(); ++p) {
                displacement[p] -= (*sideways)[p];
            }
        }
        return true;
    };
    if (shading == nullptr) {
        return inParts();
    }

    // THE SHADING. (1) The normals: each point's own, turned as its surface turned under the
    // SWELL — the spread and the lip, which are what is seen and are smooth. Never under the
    // press: the pressed interior is hidden, and its triangles are slivers.
    const std::vector<glm::vec3>& pos = *in.positions;
    const std::vector<uint32_t>&  tris = *in.triangles;
    std::vector<glm::vec3>        before, after, movedPos;
    if (params.mostTurnDeg > 0.0f) {
        movedPos.resize(pos.size());
        for (std::size_t p = 0; p < pos.size(); ++p) {
            movedPos[p] = pos[p] + params.shadeGain * swell[p];
        }
        surfaceNormals(pos, tris, before);
        surfaceNormals(movedPos, tris, after);
    }
    for (std::size_t p = 0; p < before.size(); ++p) {
        const float lb = glm::length(before[p]);
        const float la = glm::length(after[p]);
        if (lb < 1.0e-12f || la < 1.0e-12f) {
            continue;
        }
        const glm::vec3 from = before[p] / lb;
        glm::vec3       to = after[p] / la;
        const float     c = std::clamp(glm::dot(from, to), -1.0f, 1.0f);
        if (c > 0.99999f) {
            continue; // (the surface did not turn here)
        }
        // No further than mostTurn (a guard: the swell is smooth, and turns a normal by far less).
        const float angle = std::acos(c);
        const float most = glm::radians(params.mostTurnDeg);
        if (angle > most) {
            const float s = std::sin(angle);
            if (s < 1.0e-5f) {
                continue;
            }
            const float t = most / angle;
            to = (std::sin((1.0f - t) * angle) * from + std::sin(t * angle) * to) / s;
        }
        // ... and by the point's own share of the answer, as its place moved by it.
        const float     w = std::clamp(weight[p], 0.0f, 1.0f);
        const glm::vec3 n = glm::mix(shading->normal[p], turned(shading->normal[p], from, to), w);
        const float     ln = glm::length(n);
        if (ln > 1.0e-6f && std::isfinite(ln)) {
            shading->normal[p] = n / ln;
        }
    }

    // (2) The occlusion: the two skins as PRESSED, and how much room each facing point has left
    // to the other segment's — none where they touch.
    std::vector<float>         upperAfter(g.size(), 0.0f), lowerAfter(g.size(), 0.0f);
    std::vector<unsigned char> hasUpper(g.size(), 0), hasLower(g.size(), 0);
    for (std::size_t k = 0; k < g.size(); ++k) {
        if (f.upperFace.has(k)) {
            upperAfter[k] = f.upperFace.value[k] + pressUpper[k];
            hasUpper[k] = 1;
        }
        if (f.lowerFace.has(k)) {
            lowerAfter[k] = f.lowerFace.value[k] - pressLower[k];
            hasLower[k] = 1;
        }
    }
    const float reach = params.occlusionReach * scale;
    for (std::size_t p = 0; p < f.local.size(); ++p) {
        if (side[p] == 0 || weight[p] <= 0.0f) {
            continue;
        }
        const glm::vec3& q = f.local[p];
        const bool       isUpper = side[p] > 0;
        float            other = 0.0f;
        if (!sampleSurface(g, isUpper ? lowerAfter : upperAfter, isUpper ? hasLower : hasUpper, q.x, q.y, other)) {
            continue; // (the other segment does not reach under this point)
        }
        const float   fi = g.iOf(q.x);
        const Slices& s = isUpper ? upper : lower;
        const float   pressed = sliceAt(s.pressedZ, fi);
        const float   thick = std::max(std::abs(sliceAt(s.farZ, fi) - pressed), 2.0f * minFlesh);
        const float   across = std::clamp((isUpper ? q.z - pressed : pressed - q.z) / thick, 0.0f, 1.0f);
        const float   z = q.z + glm::dot(displacement[p], fr.normal);
        const float   room = isUpper ? z - other : other - z;
        const float   closed = 1.0f - smooth01(0.0f, reach, room);
        shading->occlusion[p] = params.occlusionMost * closed * (1.0f - smooth01(params.occlusionFrom, params.occlusionTo, across)) *
                                std::min(weight[p], 1.0f);
    }
    return inParts();
}

} // namespace pose::foldcontact
