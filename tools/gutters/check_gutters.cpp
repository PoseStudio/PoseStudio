// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_gutters.cpp
 * @brief The guard of the import's gutter fill (src/viewport/import/texturegutters.h): every
 *        texel a UV triangle covers is left as decoded, the rest is filled from the islands.
 *
 * Made for the defect of 2026-11-14: a quad that fills the WHOLE UV square — its corners on 0 and
 * 1, a cube's or a plane's default mapping — lost half of every map at import, because the
 * duplicate-triangle test folded a UV of 1 onto 0 and took the quad's second triangle for a copy
 * of its first. On images and UV layouts made here. No Qt, no device (the Vulkan HEADERS only:
 * the vertex layout names them). CTest: gutter-check.
 */

#include "texturegutters.h"
#include "vertex.h"

#include "checktool.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <cstdio>
#include <vector>

using pose::UvMeshRef;
using pose::Vertex;

namespace {

using checktool::check;

constexpr int kSize = 64;

/// An image no fill could reproduce: every texel its own color. (@p w and @p h up to 64.)
std::vector<uint8_t> pattern(int w = kSize, int h = kSize) {
    std::vector<uint8_t> pixels(static_cast<std::size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t* t = pixels.data() + (static_cast<std::size_t>(y) * w + x) * 4;
            t[0] = static_cast<uint8_t>(x * 4);
            t[1] = static_cast<uint8_t>(y * 4);
            t[2] = static_cast<uint8_t>((x * 7 + y * 13) & 0xff);
            t[3] = 255;
        }
    }
    return pixels;
}

struct Layout {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
};

/// A quad over the UV rectangle (u0, v0)-(u1, v1), as two triangles with corners of their own.
void addQuad(Layout& l, float u0, float v0, float u1, float v1) {
    const uint32_t  first = static_cast<uint32_t>(l.vertices.size());
    const glm::vec2 corners[4] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
    for (const glm::vec2& c : corners) {
        Vertex v{};
        v.uv = c;
        l.vertices.push_back(v);
    }
    l.indices.insert(l.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
}

/// How many texels of the rectangle [x0, x1) x [y0, y1) differ between @p a and @p b, two images
/// @p w texels wide.
int changed(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int x0, int y0, int x1, int y1, int w = kSize) {
    int count = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * w + x) * 4;
            count += (a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2] || a[i + 3] != b[i + 3]) ? 1 : 0;
        }
    }
    return count;
}

std::vector<uint8_t> filled(const Layout& l) {
    std::vector<uint8_t> pixels = pattern();
    pose::fillImageGutters(pixels, kSize, kSize, {UvMeshRef{&l.vertices, &l.indices}});
    return pixels;
}

/// What the tool says of itself: for --help, and for an argument it does not know.
const char* const kUsage =
    "usage: PoseStudioGutterCheck    the checks of the import's gutter fill (CTest gutter-check); it takes no arguments\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {}, kUsage); code >= 0) {
        return code;
    }
    const std::vector<uint8_t> original = pattern();
    const int                  all = kSize * kSize;

    // THE DEFECT: a quad over the whole square. Nothing of the image is background.
    Layout whole;
    addQuad(whole, 0.0f, 0.0f, 1.0f, 1.0f);
    check(changed(filled(whole), original, 0, 0, kSize, kSize) == 0, "a quad over the whole UV square leaves the image as it is");

    // A cube: six such quads, one on top of the other.
    Layout cube;
    for (int f = 0; f < 6; ++f) {
        addQuad(cube, 0.0f, 0.0f, 1.0f, 1.0f);
    }
    check(changed(filled(cube), original, 0, 0, kSize, kSize) == 0, "six of them (a cube's faces) too");

    // The same quad a tile over, and one that straddles the tile's edge: the sampler wraps.
    Layout shifted;
    addQuad(shifted, 1.0f, -1.0f, 2.0f, 0.0f);
    check(changed(filled(shifted), original, 0, 0, kSize, kSize) == 0, "the whole square one tile over is the whole image as well");
    Layout straddling;
    addQuad(straddling, 0.5f, 0.0f, 1.5f, 1.0f);
    check(changed(filled(straddling), original, 0, 0, kSize, kSize) == 0, "a quad a tile wide that straddles the edge covers every texel");

    // Half the square is an island; the other half is background and is filled from it.
    Layout half;
    addQuad(half, 0.0f, 0.0f, 0.5f, 1.0f);
    const std::vector<uint8_t> halfFilled = filled(half);
    check(changed(halfFilled, original, 0, 0, kSize / 2, kSize) == 0, "the left half as an island is left texel for texel");
    const int right = changed(halfFilled, original, kSize / 2, 0, kSize, kSize);
    checktool::note("(%d of %d texels of the other half were filled)", right, all / 2);
    check(right > all / 2 * 9 / 10, "... and the background beside it is filled");

    // Each triangle of the half-square quad by itself covers its own half of the island — the
    // duplicate test must tell two triangles that share two corners apart everywhere, not only
    // on the square's border.
    Layout tri;
    {
        Layout quad;
        addQuad(quad, 0.0f, 0.0f, 1.0f, 1.0f);
        tri.vertices = quad.vertices;
        tri.indices.assign(quad.indices.begin(), quad.indices.begin() + 3);
    }
    const std::vector<uint8_t> triFilled = filled(tri);
    int                        kept = 0, lost = 0;
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const bool inside = x > y + 1; // (0,0) (1,0) (1,1): right of the diagonal, a texel clear of it
            const bool outside = x < y - 1;
            const bool same = changed(triFilled, original, x, y, x + 1, y + 1) == 0;
            kept += (inside && !same) ? 1 : 0;
            lost += (outside && same) ? 1 : 0;
        }
    }
    check(kept == 0, "one triangle of the square: every texel inside it is left");
    check(lost < all / 100, "... and what lies across its diagonal is background");

    // Copies of one triangle in other tiles are one triangle (the fill's result is the same).
    Layout tiled = half;
    addQuad(tiled, 1.0f, 0.0f, 1.5f, 1.0f);
    addQuad(tiled, 0.0f, -1.0f, 0.5f, 0.0f);
    check(changed(filled(tiled), halfFilled, 0, 0, kSize, kSize) == 0, "copies of an island in other tiles change nothing");

    // A mesh tiled many times over leaves no background: the image is not touched.
    Layout many;
    addQuad(many, 0.0f, 0.0f, 8.0f, 0.4f);
    check(changed(filled(many), original, 0, 0, kSize, kSize) == 0, "a mesh that spans many tiles is not filled");

    // AN IMAGE THAT IS NOT SQUARE. Every image above is as wide as it is high, where a width
    // taken for a height — in the raster, in the pyramid's levels — reads the same. Twice as wide
    // as high, with an island over its left half and then over its top half.
    {
        constexpr int              w = 64;
        constexpr int              h = 32;
        const std::vector<uint8_t> wide = pattern(w, h);
        std::vector<uint8_t>       leftIsland = wide;
        pose::fillImageGutters(leftIsland, w, h, {UvMeshRef{&half.vertices, &half.indices}});
        check(changed(leftIsland, wide, 0, 0, w / 2, h, w) == 0 && changed(leftIsland, wide, w / 2, 0, w, h, w) > w * h / 2 * 9 / 10,
              "an image twice as wide as high: an island over its left half is left, and the right half filled");
        Layout top;
        addQuad(top, 0.0f, 0.0f, 1.0f, 0.5f);
        std::vector<uint8_t> topIsland = wide;
        pose::fillImageGutters(topIsland, w, h, {UvMeshRef{&top.vertices, &top.indices}});
        check(changed(topIsland, wide, 0, 0, w, h / 2, w) == 0 && changed(topIsland, wide, 0, h / 2, w, h, w) > w * h / 2 * 9 / 10,
              "... and an island over its top half: the top rows left, the bottom rows filled");
    }

    // THE ALPHA IS FILLED WITH THE COLOR. A cutout baked into the base color's alpha is what the
    // fill is run for as much as the color (a card's shape must not meet an opaque background in
    // the mip chain): beside an island whose alpha is 77 everywhere, the background reads 77.
    {
        std::vector<uint8_t> cutout = pattern();
        for (int y = 0; y < kSize; ++y) {
            for (int x = 0; x < kSize / 2; ++x) {
                cutout[(static_cast<std::size_t>(y) * kSize + x) * 4 + 3] = 77;
            }
        }
        const std::vector<uint8_t> before = cutout;
        pose::fillImageGutters(cutout, kSize, kSize, {UvMeshRef{&half.vertices, &half.indices}});
        int alphaFilled = 0;
        for (int y = 0; y < kSize; ++y) {
            for (int x = kSize / 2; x < kSize; ++x) {
                alphaFilled += cutout[(static_cast<std::size_t>(y) * kSize + x) * 4 + 3] == 77 ? 1 : 0;
            }
        }
        checktool::note("(%d of %d background texels took the island's alpha)", alphaFilled, all / 2);
        check(changed(cutout, before, 0, 0, kSize / 2, kSize) == 0 && alphaFilled == all / 2,
              "the alpha is filled with the color: the background beside an island of alpha 77 reads 77");
    }

    return checktool::finish();
}
