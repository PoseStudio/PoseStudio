// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file renderparts.cpp
 * @brief The hands' and feet's masks in a render (renderparts.h): every hiding mesh rasterized
 *        through the render's camera, two by two samples a pixel, with a depth test.
 */

#include "renderparts.h"

#include "parallelfor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace pose {

namespace {

constexpr int kSamples = 2;            ///< samples a pixel each way
constexpr int kLeastBoxSide = 6;       ///< a part's box under this many pixels is too small to be anything
constexpr double kMostBoxShare = 0.6;  ///< … and over this share of the picture's shorter side, too large for a close-up
constexpr int kLeastPixels = 40;       ///< a part showing less flesh than this is left out
constexpr int kBoxMargin = 2;          ///< pixels added round a part's projected box

/// A vertex in the picture: x, y in pixels, and its NEARNESS — 1 / distance in a perspective view,
/// −distance in an orthographic one: larger is nearer, and linear across a triangle on the screen
/// either way, so it can be interpolated there.
struct Projected {
    float x = 0.0f;
    float y = 0.0f;
    float nearness = 0.0f;
    bool  valid = false; ///< in front of the camera's near plane
};

struct CameraFrame {
    float right[3];
    float up[3];
    float back[3]; ///< the camera's +Z: it looks down −Z
    float eye[3];
    bool  ortho = false;
    float scaleX = 1.0f; ///< NDC x per camera-space unit (at distance 1 in perspective)
    float scaleY = 1.0f;
    float shiftX = 0.0f; ///< a shift lens's move of the picture, in NDC
    float shiftY = 0.0f;
    float nearClip = 0.05f;
};

CameraFrame frameOf(const renderapi::Camera& camera, int width, int height) {
    CameraFrame f;
    const float* m = camera.cameraToWorld;
    for (int i = 0; i < 3; ++i) {
        f.right[i] = m[i];
        f.up[i] = m[4 + i];
        f.back[i] = m[8 + i];
        f.eye[i] = m[12 + i];
    }
    const float aspect = static_cast<float>(width) / static_cast<float>(std::max(1, height));
    const float orthoHeight = renderapi::cameraOrthoHeight(camera, width, height);
    f.ortho = orthoHeight > 0.0f;
    if (f.ortho) {
        const float half = 0.5f * orthoHeight;
        f.scaleX = 1.0f / (half * aspect);
        f.scaleY = 1.0f / half;
        f.shiftX = 2.0f * camera.shiftX;
        f.shiftY = 2.0f * camera.shiftY;
    } else {
        const float t = std::tan(0.5f * renderapi::cameraFovY(camera, width, height));
        f.scaleX = 1.0f / (t * aspect);
        f.scaleY = 1.0f / t;
        // (A shift lens: the picture's middle looks that far off the camera's axis.)
        f.shiftX = 2.0f * camera.shiftX;
        f.shiftY = 2.0f * camera.shiftY;
    }
    f.nearClip = std::max(1e-4f, camera.nearClip);
    return f;
}

Projected project(const CameraFrame& f, const float* p, int width, int height) {
    const float d[3] = {p[0] - f.eye[0], p[1] - f.eye[1], p[2] - f.eye[2]};
    const float cx = d[0] * f.right[0] + d[1] * f.right[1] + d[2] * f.right[2];
    const float cy = d[0] * f.up[0] + d[1] * f.up[1] + d[2] * f.up[2];
    const float distance = -(d[0] * f.back[0] + d[1] * f.back[1] + d[2] * f.back[2]);
    Projected out;
    if (!(distance > f.nearClip) || !std::isfinite(distance)) {
        return out;
    }
    float nx = 0.0f;
    float ny = 0.0f;
    if (f.ortho) {
        nx = cx * f.scaleX - f.shiftX;
        ny = cy * f.scaleY - f.shiftY;
        out.nearness = -distance;
    } else {
        nx = cx * f.scaleX / distance - f.shiftX;
        ny = cy * f.scaleY / distance - f.shiftY;
        out.nearness = 1.0f / distance;
    }
    out.x = (nx + 1.0f) * 0.5f * static_cast<float>(width);
    out.y = (1.0f - ny) * 0.5f * static_cast<float>(height);
    out.valid = std::isfinite(out.x) && std::isfinite(out.y);
    return out;
}

struct Box {
    float x0 = std::numeric_limits<float>::max();
    float y0 = std::numeric_limits<float>::max();
    float x1 = std::numeric_limits<float>::lowest();
    float y1 = std::numeric_limits<float>::lowest();
    void add(float x, float y) {
        x0 = std::min(x0, x);
        y0 = std::min(y0, y);
        x1 = std::max(x1, x);
        y1 = std::max(y1, y);
    }
    bool empty() const { return !(x1 >= x0 && y1 >= y0); }
};

/// A triangle's label: the one at least two of its corners share, else none.
std::uint8_t triangleLabel(const std::uint8_t* labels, std::uint32_t a, std::uint32_t b, std::uint32_t c) {
    if (labels == nullptr) {
        return kRenderPartNone;
    }
    const std::uint8_t la = labels[a];
    const std::uint8_t lb = labels[b];
    const std::uint8_t lc = labels[c];
    if (la == lb || la == lc) {
        return la;
    }
    return lb == lc ? lb : static_cast<std::uint8_t>(kRenderPartNone);
}

} // namespace

std::vector<RenderPart> findRenderParts(const std::vector<RenderPartMesh>& meshes, const renderapi::Camera& camera,
                                        int width, int height) {
    std::vector<RenderPart> parts;
    if (width < 1 || height < 1) {
        return parts;
    }
    const CameraFrame frame = frameOf(camera, width, height);

    // Every vertex in the picture, once.
    std::vector<std::vector<Projected>> projected(meshes.size());
    parallelFor(static_cast<int>(meshes.size()), [&](int m) {
        const RenderPartMesh& mesh = meshes[static_cast<std::size_t>(m)];
        if (mesh.positions == nullptr || (!mesh.hides && mesh.labels == nullptr)) {
            return;
        }
        std::vector<Projected>& out = projected[static_cast<std::size_t>(m)];
        out.resize(mesh.vertexCount);
        for (std::size_t v = 0; v < mesh.vertexCount; ++v) {
            out[v] = project(frame, mesh.positions + 3 * v, width, height);
        }
    });

    // Each part's box: its labelled vertices in the picture.
    std::array<Box, kRenderPartLabels> boxes{};
    for (std::size_t m = 0; m < meshes.size(); ++m) {
        const RenderPartMesh& mesh = meshes[m];
        if (mesh.labels == nullptr || projected[m].empty()) {
            continue;
        }
        for (std::size_t v = 0; v < mesh.vertexCount; ++v) {
            const std::uint8_t label = mesh.labels[v];
            if (label != kRenderPartNone && label < kRenderPartLabels && projected[m][v].valid) {
                boxes[label].add(projected[m][v].x, projected[m][v].y);
            }
        }
    }

    const double mostSide = kMostBoxShare * std::min(width, height);
    std::vector<int> wanted;
    std::vector<RenderPart> found(kRenderPartLabels);
    for (int label = 1; label < kRenderPartLabels; ++label) {
        const Box& b = boxes[static_cast<std::size_t>(label)];
        if (b.empty()) {
            continue;
        }
        const int x0 = std::max(0, static_cast<int>(std::floor(b.x0)) - kBoxMargin);
        const int y0 = std::max(0, static_cast<int>(std::floor(b.y0)) - kBoxMargin);
        const int x1 = std::min(width, static_cast<int>(std::ceil(b.x1)) + kBoxMargin);
        const int y1 = std::min(height, static_cast<int>(std::ceil(b.y1)) + kBoxMargin);
        const int w = x1 - x0;
        const int h = y1 - y0;
        if (w < kLeastBoxSide || h < kLeastBoxSide || std::max(w, h) > mostSide) {
            continue;
        }
        RenderPart& part = found[static_cast<std::size_t>(label)];
        part.label = label;
        part.x = x0;
        part.y = y0;
        part.width = w;
        part.height = h;
        wanted.push_back(label);
    }

    // Each part's box rasterized on its own (a part at a time on the pool): every hiding
    // triangle that reaches into it, nearest wins, the winner's label kept a sample.
    parallelFor(static_cast<int>(wanted.size()), [&](int k) {
        RenderPart& part = found[static_cast<std::size_t>(wanted[static_cast<std::size_t>(k)])];
        const int sw = part.width * kSamples;
        const int sh = part.height * kSamples;
        std::vector<float> depth(static_cast<std::size_t>(sw) * sh, std::numeric_limits<float>::lowest());
        std::vector<std::uint8_t> label(depth.size(), kRenderPartNone);
        const float ox = static_cast<float>(part.x);
        const float oy = static_cast<float>(part.y);
        const float s = static_cast<float>(kSamples);
        for (std::size_t m = 0; m < meshes.size(); ++m) {
            const RenderPartMesh& mesh = meshes[m];
            if (!mesh.hides || projected[m].empty() || mesh.indices == nullptr) {
                continue;
            }
            const std::vector<Projected>& pv = projected[m];
            for (std::size_t t = 0; t + 2 < mesh.indexCount; t += 3) {
                const std::uint32_t ia = mesh.indices[t];
                const std::uint32_t ib = mesh.indices[t + 1];
                const std::uint32_t ic = mesh.indices[t + 2];
                if (ia >= mesh.vertexCount || ib >= mesh.vertexCount || ic >= mesh.vertexCount) {
                    continue;
                }
                const Projected& a = pv[ia];
                const Projected& b = pv[ib];
                const Projected& c = pv[ic];
                if (!a.valid || !b.valid || !c.valid) {
                    continue; // (a triangle through the camera's near plane: none of a close-up's business)
                }
                // In the box's sample grid.
                const float ax = (a.x - ox) * s, ay = (a.y - oy) * s;
                const float bx = (b.x - ox) * s, by = (b.y - oy) * s;
                const float cx = (c.x - ox) * s, cy = (c.y - oy) * s;
                const int minX = std::max(0, static_cast<int>(std::floor(std::min({ax, bx, cx}))));
                const int maxX = std::min(sw - 1, static_cast<int>(std::ceil(std::max({ax, bx, cx}))));
                const int minY = std::max(0, static_cast<int>(std::floor(std::min({ay, by, cy}))));
                const int maxY = std::min(sh - 1, static_cast<int>(std::ceil(std::max({ay, by, cy}))));
                if (minX > maxX || minY > maxY) {
                    continue;
                }
                const float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
                if (std::abs(area) < 1e-12f) {
                    continue;
                }
                const float inv = 1.0f / area;
                const std::uint8_t triLabel = triangleLabel(mesh.labels, ia, ib, ic);
                for (int y = minY; y <= maxY; ++y) {
                    const float py = static_cast<float>(y) + 0.5f;
                    for (int x = minX; x <= maxX; ++x) {
                        const float px = static_cast<float>(x) + 0.5f;
                        // Barycentric weights by the edge functions (either winding).
                        const float w0 = ((bx - px) * (cy - py) - (by - py) * (cx - px)) * inv;
                        const float w1 = ((cx - px) * (ay - py) - (cy - py) * (ax - px)) * inv;
                        const float w2 = 1.0f - w0 - w1;
                        if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) {
                            continue;
                        }
                        const float n = w0 * a.nearness + w1 * b.nearness + w2 * c.nearness;
                        const std::size_t i = static_cast<std::size_t>(y) * sw + x;
                        if (n > depth[i]) {
                            depth[i] = n;
                            label[i] = triLabel;
                        }
                    }
                }
            }
        }
        part.mask.assign(static_cast<std::size_t>(part.width) * part.height, 0);
        long long sum = 0;
        for (int y = 0; y < part.height; ++y) {
            for (int x = 0; x < part.width; ++x) {
                int count = 0;
                for (int sy = 0; sy < kSamples; ++sy) {
                    for (int sx = 0; sx < kSamples; ++sx) {
                        const std::size_t i = static_cast<std::size_t>(y * kSamples + sy) * sw + (x * kSamples + sx);
                        count += label[i] == part.label ? 1 : 0;
                    }
                }
                const int value = (count * 255 + (kSamples * kSamples) / 2) / (kSamples * kSamples);
                part.mask[static_cast<std::size_t>(y) * part.width + x] = static_cast<std::uint8_t>(value);
                sum += value;
            }
        }
        part.pixels = static_cast<int>(sum / 255);
    });

    for (int label : wanted) {
        RenderPart& part = found[static_cast<std::size_t>(label)];
        if (part.pixels >= kLeastPixels) {
            parts.push_back(std::move(part));
        }
    }
    return parts;
}

} // namespace pose
