// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file foldcontactlattice.cpp
 * @brief FOLD CONTACT's lattice toolkit: a fold's two segments rasterized into height fields over
 *        the bisecting plane (buildFields), and the 2D field operations the solver is made of —
 *        reading a field between its cells, the chamfer distances from a contact's edge, closing
 *        its holes, the binomial blur. None of it knows what a press is: foldcontact.cpp does.
 *        See foldcontact.h for the geometry and foldcontact_detail.h for the types.
 */

#include "foldcontact_detail.h"

namespace pose::foldcontact::detail {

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

// (Why holes are closed: a triangle whose corner is hardly the limb's, or that locally faces away,
// is not part of the height fields, and such a hole must not be taken for the contact's edge — the
// rim would dent the press round every one. The contact is dilated @p reach times, then eroded as
// often, and each filled cell takes the mean of the contact cells beside it, ring by ring inward.)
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
    // The lattice: the limb's skin with a margin — room for the lips' reach and the fields' blurs
    // beside it — from a little before the joint on (what lies further toward the front of the
    // joint is its cap, never the fold). The cell grows for a limb that would need more cells
    // than the fields are worth.
    const float margin = params.latticeMargin * scale;
    uLo = std::max(uLo, -params.latticeBefore * scale) - margin;
    uHi += margin;
    vLo -= margin;
    vHi += margin;
    Grid& g = f.grid;
    g.cell = params.cell * scale;
    g.cell = std::max({g.cell, (uHi - uLo) / static_cast<float>(params.mostCells), (vHi - vLo) / static_cast<float>(params.mostCells)});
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

} // namespace pose::foldcontact::detail
