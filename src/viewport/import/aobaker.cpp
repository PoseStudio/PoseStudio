// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file aobaker.cpp
 * @brief Implementation of bakeVertexAO. See aobaker.h.
 */

#include "aobaker.h"

#include "decodedimage.h"
#include "envlever.h" // envSet: POSESTUDIO_AO_TRACE
#include "modeldata.h"
#include "opacitymask.h" // maskIsGradient: which masked zones are cards (a shape) and block light
#include "parallelfor.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <vector>

namespace pose {

namespace {

constexpr int   kSamples = 32;          // hemisphere rays per vertex (cosine-weighted Fibonacci set)
constexpr float kMaxDistance = 0.6f;    // occlusion range (world units ≈ m): local cavity AO only
constexpr float kRayEpsilon = 0.003f;   // origin offset along the normal (self-intersection guard)
// A CARD's rays start half a millimetre off it (2026-12-18): a hair's innermost strands lie within
// a millimetre or two of its scalp cap and of each other, and started 3 mm off, the cap's rays
// began above them — the top of a cap under a head of hair read open, and showed through the
// strands as the cap's own light brown where a render has it in their shade. A card is a sheet:
// its own triangle is behind its rays, and what a curled card's neighbours block is real.
// (POSESTUDIO_AO_CARD_OFFSET_AS_SKIN=1: 3 mm, as before — the A/B.)
constexpr float kCardRayEpsilon = 0.0005f;
// THE SHADE ON HER (aoOpenness) is read against what is fitted onto her alone, never her own
// skin: no self-intersection to guard against, and a strand lying a millimetre off her scalp
// blocks its light.
constexpr float kShadeRayEpsilon = 0.0002f;
// THE BAKE'S SIZE LIMIT is its caller's (aobaker.h: kAoMostTriangles, kAoMostWearableTriangles);
// POSESTUDIO_AO_MOST_TRIANGLES=<n> is the limit for every bake of the run (600000: a fitted
// hair's as it was until 2026-12-23).
std::size_t limitOf(std::size_t asked) {
    static const int lever = envIntOr("POSESTUDIO_AO_MOST_TRIANGLES", 0);
    return lever > 0 ? static_cast<std::size_t>(lever) : asked;
}
constexpr int   kBvhLeafSize = 4;

/// THE BAKE'S COST (2026-12-20): a ray through a head of hair crosses dozens of cards before it
/// meets a solid texel of one, and each crossing asked the card's MASK — one byte of a decoded
/// image of 64 MB, at a place no cache holds — while the tree was walked in the order it was
/// built in, the far half of the hair as often before the near one: fitting a long hairstyle
/// spent ten seconds here, of fourteen. Two changes, neither of which changes what is baked (the
/// trace's hash, POSESTUDIO_AO_TRACE, is the proof): the mask is read from a copy of one BIT a
/// texel (SolidMask: 2 MB for a 4096 x 4096 image), and the tree is walked NEARER CHILD FIRST, so
/// the nearest blocker is found early and what lies beyond it is never looked into.
/// POSESTUDIO_AO_WALK_AS_BUILT=1 is the walk as it was: the image's own bytes, the built order.
const bool kWalkAsBuilt = envSet("POSESTUDIO_AO_WALK_AS_BUILT");

/// A card's mask as the rays read it: one bit a texel, set where the mask is SOLID (half or more).
struct SolidMask {
    uint32_t              width = 0, height = 0;
    std::vector<uint64_t> bits; ///< Row by row, 64 texels a word.

    explicit SolidMask(const DecodedImage& image) : width(image.width), height(image.height) {
        const std::size_t texels = static_cast<std::size_t>(width) * height;
        bits.assign((texels + 63u) / 64u, 0u);
        const std::size_t words = bits.size();
        constexpr std::size_t kWordsABlock = 4096;
        parallelFor(static_cast<int>((words + kWordsABlock - 1) / kWordsABlock), [&](int block) {
            const std::size_t first = static_cast<std::size_t>(block) * kWordsABlock;
            const std::size_t last = std::min(first + kWordsABlock, words);
            for (std::size_t w = first; w < last; ++w) {
                uint64_t          word = 0u;
                const std::size_t base = w * 64u;
                const std::size_t count = std::min<std::size_t>(64u, texels - base);
                for (std::size_t i = 0; i < count; ++i) {
                    word |= static_cast<uint64_t>(image.pixels[(base + i) * 4u + 3u] >= 128u ? 1u : 0u) << i;
                }
                bits[w] = word;
            }
        });
    }

    bool at(uint32_t x, uint32_t y) const {
        const std::size_t texel = static_cast<std::size_t>(y) * width + x;
        return ((bits[texel >> 6] >> (texel & 63u)) & 1u) != 0u;
    }
};

struct Triangle {
    glm::vec3 a, b, c;
    /// A CARD's triangle: its mask (the decoded base color, the mask in its alpha; the same as one
    /// bit a texel in @p solid) and its corners' UVs as the shader reads them; null for an opaque
    /// triangle, which blocks every ray it meets.
    const DecodedImage* mask = nullptr;
    const SolidMask*    solid = nullptr;
    glm::vec2           ta{0.0f}, tb{0.0f}, tc{0.0f};
    /// Which way is OUT of the body this triangle is skin of (zero: it does not say — a model's
    /// own triangles, whose winding is not to be trusted). A ray that leaves it from inside
    /// started in that body (the file comment of aobaker.h).
    glm::vec3 outward{0.0f};
};

/// POSESTUDIO_AO_INSIDE_OPEN=1: a ray that leaves a body from inside is read by its distance, as
/// every hit was before 2026-12-18 (the A/B of the rule).
const bool kInsideReadByDistance = envSet("POSESTUDIO_AO_INSIDE_OPEN");

/// Whether the card @p tri is of is solid (half or more) at @p uv — the texel under it, the image
/// tiled as the sampler tiles it (REPEAT).
bool solidAt(const Triangle& tri, glm::vec2 uv) {
    const DecodedImage& mask = *tri.mask;
    const float u = uv.x - std::floor(uv.x);
    const float v = uv.y - std::floor(uv.y);
    const uint32_t x = std::min(static_cast<uint32_t>(u * static_cast<float>(mask.width)), mask.width - 1u);
    const uint32_t y = std::min(static_cast<uint32_t>(v * static_cast<float>(mask.height)), mask.height - 1u);
    if (tri.solid != nullptr) {
        return tri.solid->at(x, y);
    }
    return mask.pixels[(static_cast<std::size_t>(y) * mask.width + x) * 4u + 3u] >= 128u;
}

/// The masks of a bake as the rays read them (SolidMask), one per image, made as its first card
/// is met and kept where they are for as long as the triangles point at them.
class SolidMasks {
public:
    /// @p image's, or null with POSESTUDIO_AO_WALK_AS_BUILT (the rays then read the image itself).
    const SolidMask* of(const DecodedImage* image) {
        if (kWalkAsBuilt || image == nullptr) {
            return nullptr;
        }
        for (std::size_t i = 0; i < m_images.size(); ++i) {
            if (m_images[i] == image) {
                return &m_masks[i];
            }
        }
        m_images.push_back(image);
        m_masks.emplace_back(*image);
        return &m_masks.back();
    }

private:
    std::vector<const DecodedImage*> m_images;
    std::deque<SolidMask>            m_masks; // (a deque: a mask stays where it is as more are made)
};

/// FNV-1a over the bytes of @p values: what the trace prints of a bake, so that a change to how
/// the rays are cast can be seen to change nothing of what they find.
uint64_t hashOf(uint64_t hash, const float* values, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        unsigned char bytes[sizeof(float)];
        std::memcpy(bytes, &values[i], sizeof(float));
        for (unsigned char byte : bytes) {
            hash = (hash ^ byte) * 1099511628211ull;
        }
    }
    return hash;
}
constexpr uint64_t kHashSeed = 14695981039346656037ull;

// Flat median-split BVH over triangle centroids; stack traversal, closest-hit within tMax.
struct BvhNode {
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    int32_t   left = -1;   // internal: child node indices; leaf: -1
    int32_t   right = -1;
    uint32_t  firstTri = 0; // leaf: range into the (reordered) triangle list
    uint32_t  triCount = 0;
    int32_t   axis = 0;     // internal: the axis it was split along (left: the lower centroids)
};

/// THE TREE AS THE RAYS WALK IT (2026-12-21): a node in 32 bytes — two to a cache line — and of a
/// triangle the 36 bytes the intersection reads (a corner and the two edges from it: the very
/// differences the test computed per ray), apart from what only a HIT reads (the mask, the UVs,
/// the way out). The walk is bound by memory, not arithmetic: half a million triangles of a hair
/// and the figure under it do not fit a cache. The numbers are the same, so the answers are (the
/// trace's hashes). A node's left child is the node after it (the build is depth first).
struct PackedNode {
    glm::vec3 boundsMin{0.0f};
    uint32_t  rightOrFirst = 0; ///< Internal: the right child. Leaf: its first triangle.
    glm::vec3 boundsMax{0.0f};
    uint16_t  triCount = 0;     ///< 0: an internal node.
    uint16_t  axis = 0;         ///< Internal: the axis it was split along.
};
static_assert(sizeof(PackedNode) == 32, "two nodes to a cache line");

struct HotTriangle {
    glm::vec3 a{0.0f}, e1{0.0f}, e2{0.0f};
};

class Bvh {
public:
    explicit Bvh(std::vector<Triangle> tris) : m_tris(std::move(tris)) {
        if (m_tris.empty()) {
            return;
        }
        std::vector<BvhNode> nodes;
        nodes.reserve(m_tris.size() * 2);
        build(nodes, 0, static_cast<uint32_t>(m_tris.size()));
        m_nodes.resize(nodes.size());
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const BvhNode& from = nodes[i];
            PackedNode&    to = m_nodes[i];
            to.boundsMin = from.boundsMin;
            to.boundsMax = from.boundsMax;
            to.triCount = static_cast<uint16_t>(from.left < 0 ? from.triCount : 0u);
            to.rightOrFirst = from.left < 0 ? from.firstTri : static_cast<uint32_t>(from.right);
            to.axis = static_cast<uint16_t>(from.axis);
        }
        m_hot.resize(m_tris.size());
        for (std::size_t i = 0; i < m_tris.size(); ++i) {
            m_hot[i] = {m_tris[i].a, m_tris[i].b - m_tris[i].a, m_tris[i].c - m_tris[i].a};
        }
    }

    bool empty() const { return m_tris.empty(); }

    /// The closest hit along a ray: its distance in (0, tMax) (-1: none), and whether the ray
    /// LEAVES that triangle's body there from inside (Triangle::outward).
    struct Hit {
        float t = -1.0f;
        bool  inside = false;
    };

    Hit raycast(const glm::vec3& origin, const glm::vec3& dir, float tMax) const {
        Hit out;
        if (m_nodes.empty()) {
            return out;
        }
        const glm::vec3 invDir = 1.0f / dir; // IEEE inf on zero components is fine for slab tests
        float best = tMax;
        bool hit = false;
        bool inside = false;
        int stack[64];
        int top = 0;
        stack[top++] = 0;
        while (top > 0) {
            const int         index = stack[--top];
            const PackedNode& node = m_nodes[static_cast<std::size_t>(index)];
            if (!slabTest(node, origin, invDir, best)) {
                continue;
            }
            if (node.triCount != 0u) { // leaf
                for (uint32_t i = 0; i < node.triCount; ++i) {
                    float       u = 0.0f;
                    float       v = 0.0f;
                    const float t = intersect(m_hot[node.rightOrFirst + i], origin, dir, best, u, v);
                    if (t <= 0.0f) {
                        continue;
                    }
                    const Triangle& tri = m_tris[node.rightOrFirst + i];
                    // (A card stops the ray only where its mask is solid at the point met.)
                    if (tri.mask == nullptr || solidAt(tri, tri.ta * (1.0f - u - v) + tri.tb * u + tri.tc * v)) {
                        best = t;
                        hit = true;
                        inside = glm::dot(tri.outward, dir) > 0.0f;
                    }
                }
            } else if (top + 2 <= static_cast<int>(sizeof(stack) / sizeof(stack[0]))) {
                // A full stack silently drops both children (slight under-occlusion). Safe by
                // construction: the median split halves a range exactly, so the tree is
                // ⌈log2(limit/leafSize)⌉ ≈ 20 levels deep at the largest limit a caller asks for
                // (kAoMostWearableTriangles) and the traversal holds one pending sibling per
                // level — about 21 entries of the 64.
                // THE NEARER CHILD FIRST (the one the ray comes to first along the split's axis is
                // put on the stack last): its hit shortens the ray before the further one is
                // asked, which is then mostly passed over whole. The nearest hit is the same in
                // either order. (kWalkAsBuilt: the right child first, always.)
                const bool leftNearer = !kWalkAsBuilt && dir[node.axis] > 0.0f;
                const int left = index + 1;
                const int right = static_cast<int>(node.rightOrFirst);
                stack[top++] = leftNearer ? right : left;
                stack[top++] = leftNearer ? left : right;
            }
        }
        if (hit) {
            out.t = best;
            out.inside = inside;
        }
        return out;
    }

private:
    // Builds the node for triangle range [first, first+count) and returns its index.
    int32_t build(std::vector<BvhNode>& nodes, uint32_t first, uint32_t count) {
        const int32_t nodeIndex = static_cast<int32_t>(nodes.size());
        nodes.emplace_back();
        glm::vec3 mn(1e30f);
        glm::vec3 mx(-1e30f);
        for (uint32_t i = 0; i < count; ++i) {
            const Triangle& t = m_tris[first + i];
            mn = glm::min(mn, glm::min(t.a, glm::min(t.b, t.c)));
            mx = glm::max(mx, glm::max(t.a, glm::max(t.b, t.c)));
        }
        nodes[static_cast<std::size_t>(nodeIndex)].boundsMin = mn;
        nodes[static_cast<std::size_t>(nodeIndex)].boundsMax = mx;
        if (count <= static_cast<uint32_t>(kBvhLeafSize)) {
            nodes[static_cast<std::size_t>(nodeIndex)].firstTri = first;
            nodes[static_cast<std::size_t>(nodeIndex)].triCount = count;
            return nodeIndex;
        }
        // Split at the median centroid along the widest axis.
        const glm::vec3 extent = mx - mn;
        const int axis = (extent.x > extent.y && extent.x > extent.z) ? 0
                         : (extent.y > extent.z)                      ? 1
                                                                      : 2;
        const uint32_t mid = count / 2;
        std::nth_element(m_tris.begin() + first, m_tris.begin() + first + mid,
                         m_tris.begin() + first + count, [axis](const Triangle& x, const Triangle& y) {
                             return (x.a[axis] + x.b[axis] + x.c[axis]) <
                                    (y.a[axis] + y.b[axis] + y.c[axis]);
                         });
        const int32_t left = build(nodes, first, mid);
        const int32_t right = build(nodes, first + mid, count - mid);
        nodes[static_cast<std::size_t>(nodeIndex)].left = left;
        nodes[static_cast<std::size_t>(nodeIndex)].right = right;
        nodes[static_cast<std::size_t>(nodeIndex)].axis = axis;
        return nodeIndex;
    }

    static bool slabTest(const PackedNode& node, const glm::vec3& origin, const glm::vec3& invDir,
                         float tMax) {
        const glm::vec3 t0 = (node.boundsMin - origin) * invDir;
        const glm::vec3 t1 = (node.boundsMax - origin) * invDir;
        const glm::vec3 tsmall = glm::min(t0, t1);
        const glm::vec3 tbig = glm::max(t0, t1);
        const float tEnter = std::max(std::max(tsmall.x, tsmall.y), tsmall.z);
        const float tExit = std::min(std::min(tbig.x, tbig.y), std::min(tbig.z, tMax));
        return tEnter <= tExit && tExit > 0.0f;
    }

    // Möller–Trumbore, two-sided (imported winding is inconsistent). Returns t in (0, tMax) or -1,
    // with the hit's barycentric coordinates (of corners b and c) in @p u and @p v.
    static float intersect(const HotTriangle& tri, const glm::vec3& origin, const glm::vec3& dir,
                           float tMax, float& u, float& v) {
        const glm::vec3& e1 = tri.e1;
        const glm::vec3& e2 = tri.e2;
        const glm::vec3 p = glm::cross(dir, e2);
        const float det = glm::dot(e1, p);
        if (std::abs(det) < 1e-9f) {
            return -1.0f;
        }
        const float invDet = 1.0f / det;
        const glm::vec3 s = origin - tri.a;
        u = glm::dot(s, p) * invDet;
        if (u < 0.0f || u > 1.0f) {
            return -1.0f;
        }
        const glm::vec3 q = glm::cross(s, e1);
        v = glm::dot(dir, q) * invDet;
        if (v < 0.0f || u + v > 1.0f) {
            return -1.0f;
        }
        const float t = glm::dot(e2, q) * invDet;
        return (t > 0.0f && t < tMax) ? t : -1.0f;
    }

    std::vector<Triangle>    m_tris;  ///< In the tree's order: what a hit reads.
    std::vector<HotTriangle> m_hot;   ///< The same triangles, as the intersection reads them.
    std::vector<PackedNode>  m_nodes;
};

// Deterministic cosine-weighted hemisphere directions about +Z (Fibonacci spiral): sampling with
// pdf ∝ cosθ means visibility just averages — no per-sample weighting needed.
std::vector<glm::vec3> cosineHemisphere(int count) {
    std::vector<glm::vec3> dirs;
    dirs.reserve(static_cast<std::size_t>(count));
    const float golden = 2.39996323f; // golden angle (radians)
    for (int i = 0; i < count; ++i) {
        const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
        const float cosTheta = std::sqrt(1.0f - u); // cosine-weighted in elevation
        const float sinTheta = std::sqrt(u);
        const float phi = golden * static_cast<float>(i);
        dirs.emplace_back(sinTheta * std::cos(phi), sinTheta * std::sin(phi), cosTheta);
    }
    return dirs;
}

/// Whether a mesh blocks light for the bake: opaque, uncut, and not glass. A see-through shell or
/// a cutout card receives occlusion and never casts it — a clear cornea must not darken the iris
/// behind it. Clear comes in two spellings: a low opacity (the native figures' eye shells, whose
/// reader turns a refraction weight above a half into an opacity of 0.05) and a TRANSMISSION
/// above a half at full opacity (a glTF or FBX glass: spectacle lenses a centimetre in front of
/// the eyes would cut the environment light behind them almost to nothing).
bool castsOcclusion(const MeshData& mesh) {
    return mesh.opacity >= 0.999f && !mesh.hasOpacityMask && !(mesh.transmission > 0.5f);
}

/// The MASK a CUTOUT CARD blocks light through, or null for a zone that is no card: a masked zone
/// whose mask is a SHAPE (opacitymask.h — hair, its cap, lashes, brows), at half its opacity or
/// more and transmitting no more than half. Its mask is the decoded base color's alpha (the decode
/// layer bakes it there, onto a white canvas for a zone with no base color map of its own). A
/// gradient — an eye's occlusion shadow, a tear line — casts nothing, as before.
const DecodedImage* cardMask(const MeshData& mesh) {
    const DecodedImage* image = mesh.diffuseImage.get();
    if (!mesh.hasOpacityMask || mesh.opacity < 0.5f || mesh.transmission > 0.5f || image == nullptr ||
        image->width == 0 || image->height == 0 ||
        image->pixels.size() < static_cast<std::size_t>(image->width) * image->height * 4u || maskIsGradient(image)) {
        return nullptr;
    }
    return image;
}

/// A vertex's UV as the shader reads it (mesh.vert): the zone's tiling, then its rotation about
/// the UV origin, then its offset.
glm::vec2 shaderUv(const MeshData& mesh, glm::vec2 uv) {
    glm::vec2 scaled = uv * mesh.uvTiling;
    if (mesh.uvRotation != 0.0f) {
        const float c = std::cos(mesh.uvRotation);
        const float s = std::sin(mesh.uvRotation);
        scaled = glm::vec2(c * scaled.x + s * scaled.y, -s * scaled.x + c * scaled.y);
    }
    return scaled + mesh.uvOffset;
}

bool finitePoint(const glm::vec3& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

/// How many of @p mesh's vertices are baked ray by ray: all of them, less the ones ADDED between two
/// of the file's (MeshData::between — the last of the list, each blended from two baked ones). All
/// of them where that list does not stand for the vertices as they are (the geometry replaced since,
/// or a source out of the baked range), and with POSESTUDIO_AO_BAKE_ADDED set (the A/B).
std::size_t bakedVertexCount(const MeshData& mesh) {
    static const bool bakeAdded = envSet("POSESTUDIO_AO_BAKE_ADDED");
    const std::size_t all = mesh.vertices.size();
    if (bakeAdded || mesh.between.empty() || mesh.between.size() >= all || !mesh.fileVertices.empty()) {
        return all;
    }
    const std::size_t baked = all - mesh.between.size();
    for (const MeshData::Between& from : mesh.between) {
        if (from.a >= baked || from.b >= baked) {
            return all;
        }
    }
    return baked;
}

/// How many triangles of @p data block light: its opaque meshes' and its cards'.
std::size_t castingTriangleCount(const ModelData& data) {
    std::size_t count = 0;
    for (const MeshData& mesh : data.meshes) {
        if (castsOcclusion(mesh) || cardMask(mesh) != nullptr) {
            count += mesh.indices.size() / 3;
        }
    }
    return count;
}

/// Appends every triangle of @p data that blocks light — its opaque meshes', its cards' with their
/// masks (each also as @p masks keeps it for the rays) — to @p tris.
void collectCasting(const ModelData& data, std::vector<Triangle>& tris, SolidMasks& masks) {
    for (const MeshData& mesh : data.meshes) {
        const DecodedImage* mask = cardMask(mesh);
        if (!castsOcclusion(mesh) && mask == nullptr) {
            continue;
        }
        const SolidMask* solid = masks.of(mask);
        // (A triangle that names a vertex the mesh has not got, or has a corner at a position
        // that is not a number, is no occluder: every reader hands over sound meshes — see
        // meshrepair.h — but the bake is also run on models that came another way, and one NaN
        // among the centroids makes the tree's median split compare by an order that is none.)
        const std::size_t vertexCount = mesh.vertices.size();
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            const uint32_t i0 = mesh.indices[i], i1 = mesh.indices[i + 1], i2 = mesh.indices[i + 2];
            if (i0 >= vertexCount || i1 >= vertexCount || i2 >= vertexCount) {
                continue;
            }
            const glm::vec3& a = mesh.vertices[i0].pos;
            const glm::vec3& b = mesh.vertices[i1].pos;
            const glm::vec3& c = mesh.vertices[i2].pos;
            if (!finitePoint(a) || !finitePoint(b) || !finitePoint(c)) {
                continue;
            }
            Triangle tri{a, b, c};
            if (mask != nullptr) {
                tri.mask = mask;
                tri.solid = solid;
                tri.ta = shaderUv(mesh, mesh.vertices[i0].uv);
                tri.tb = shaderUv(mesh, mesh.vertices[i1].uv);
                tri.tc = shaderUv(mesh, mesh.vertices[i2].uv);
            }
            tris.push_back(tri);
        }
    }
}

/// One hemisphere's openness about @p n from @p pos against @p bvh: 1 open … 0 occluded at the
/// point itself. Each ray is blocked by the nearest thing it meets, the harder the nearer — and
/// in full where it leaves a body from inside (Triangle::outward).
float opennessAbout(const Bvh& bvh, const std::vector<glm::vec3>& hemisphere, const glm::vec3& pos, const glm::vec3& n,
                    float epsilon = kRayEpsilon, float spin = 0.0f) {
    // Tangent frame about the normal for the hemisphere directions — turned by @p spin about it,
    // where neighbours are to sample different directions (aoOpenness).
    const glm::vec3 helper = (std::abs(n.y) < 0.99f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3       tangent = glm::normalize(glm::cross(helper, n));
    glm::vec3       bitangent = glm::cross(n, tangent);
    if (spin != 0.0f) {
        const glm::vec3 turned = std::cos(spin) * tangent + std::sin(spin) * bitangent;
        tangent = turned;
        bitangent = glm::cross(n, turned);
    }
    const glm::vec3 origin = pos + n * epsilon;

    float occlusion = 0.0f;
    for (const glm::vec3& h : hemisphere) {
        const glm::vec3 dir = tangent * h.x + bitangent * h.y + n * h.z;
        const Bvh::Hit  hit = bvh.raycast(origin, dir, kMaxDistance);
        if (hit.t > 0.0f) {
            occlusion += (hit.inside && !kInsideReadByDistance) ? 1.0f : 1.0f - hit.t / kMaxDistance; // nearer blockers occlude harder
        }
    }
    return glm::clamp(1.0f - occlusion / static_cast<float>(hemisphere.size()), 0.0f, 1.0f);
}

} // namespace

/// See aobaker.h. (Its tree is the bake's own; the images its triangles' masks point into, and
/// those masks as the rays read them, are held here.)
class AoCaster {
public:
    AoCaster(std::vector<Triangle> tris, std::vector<DecodedImagePtr> images, std::unique_ptr<SolidMasks> masks)
        : bvh(std::move(tris)), images(std::move(images)), masks(std::move(masks)) {}

    Bvh                          bvh;
    std::vector<DecodedImagePtr> images;
    std::unique_ptr<SolidMasks>  masks;
};

std::shared_ptr<const AoCaster> makeAoCaster(const ModelData& data, std::size_t mostTriangles) {
    const std::size_t count = castingTriangleCount(data);
    if (count == 0 || count > limitOf(mostTriangles)) {
        return nullptr;
    }
    std::vector<Triangle>       tris;
    std::unique_ptr<SolidMasks> masks = std::make_unique<SolidMasks>();
    tris.reserve(count);
    collectCasting(data, tris, *masks);
    if (tris.empty()) {
        return nullptr;
    }
    std::vector<DecodedImagePtr> images;
    for (const MeshData& mesh : data.meshes) {
        if (cardMask(mesh) != nullptr && std::find(images.begin(), images.end(), mesh.diffuseImage) == images.end()) {
            images.push_back(mesh.diffuseImage);
        }
    }
    std::shared_ptr<const AoCaster> caster = std::make_shared<AoCaster>(std::move(tris), std::move(images), std::move(masks));
    return caster;
}

std::vector<float> aoOpenness(const AoCaster& caster, const std::vector<glm::vec3>& positions,
                              const std::vector<glm::vec3>& normals) {
    std::vector<float> open(positions.size(), 1.0f);
    if (positions.empty() || normals.size() != positions.size() || caster.bvh.empty()) {
        return open;
    }
    const std::vector<glm::vec3> hemisphere = cosineHemisphere(kSamples);
    constexpr std::size_t        kBlock = 512;
    const std::size_t            blocks = (positions.size() + kBlock - 1) / kBlock;
    parallelFor(static_cast<int>(blocks), [&](int b) {
        const std::size_t first = static_cast<std::size_t>(b) * kBlock;
        const std::size_t last = std::min(first + kBlock, positions.size());
        for (std::size_t i = first; i < last; ++i) {
            const float length = glm::length(normals[i]);
            if (!(length > 1e-6f) || !finitePoint(positions[i])) {
                continue; // (no direction to open toward: left open)
            }
            // Each point's rays turned by its own share of a turn (the golden-ratio sequence): the
            // same 32 directions at every point make whole patches of skin meet the same strands
            // and miss the same gaps — blotches; turned apart, the error is each point's own,
            // which the caller's smoothing takes out.
            const float spin = 6.2831853f * std::fmod(static_cast<float>(i) * 0.6180339887f, 1.0f);
            open[i] = opennessAbout(caster.bvh, hemisphere, positions[i], normals[i] / length, kShadeRayEpsilon, spin);
        }
    });
    static const bool trace = envSet("POSESTUDIO_AO_TRACE");
    if (trace) {
        std::fprintf(stderr, "[ao] the openness of %zu points: hash %016llx\n", open.size(),
                     static_cast<unsigned long long>(hashOf(kHashSeed, open.data(), open.size())));
    }
    return open;
}

void bakeVertexAO(ModelData& data, const std::vector<glm::vec3>& extraOccluders, const std::vector<glm::vec3>& extraOutward,
                  std::size_t mostTriangles, const std::atomic<bool>* cancel) {
    data.occlusionBaked = false;
    // Occluders: every triangle of the meshes that block light — opaque ones (castsOcclusion) and
    // cards through their masks (cardMask) — across the model, and the extra ones handed over.
    //
    // Check the cap BEFORE materializing anything: a 50M-triangle OBJ would otherwise push
    // ~1.8 GB into `tris` only to throw it away at the cap check.
    std::size_t occluderTriangles = extraOccluders.size() / 3 + castingTriangleCount(data);
    if (occluderTriangles == 0 || occluderTriangles > limitOf(mostTriangles)) {
        static const bool traceSkipped = envSet("POSESTUDIO_AO_TRACE");
        if (traceSkipped && occluderTriangles > 0) {
            std::fprintf(stderr, "[ao] NOT baked: %zu occluder triangles, over the limit of %zu\n", occluderTriangles, limitOf(mostTriangles));
        }
        return; // nothing to occlude, or huge model: leave every vertex fully lit vs stalling
    }
    std::vector<Triangle> tris;
    tris.reserve(occluderTriangles);
    const bool outwardGiven = extraOutward.size() * 3 == extraOccluders.size() - extraOccluders.size() % 3;
    for (std::size_t i = 0; i + 2 < extraOccluders.size(); i += 3) {
        const glm::vec3& a = extraOccluders[i];
        const glm::vec3& b = extraOccluders[i + 1];
        const glm::vec3& c = extraOccluders[i + 2];
        if (finitePoint(a) && finitePoint(b) && finitePoint(c)) {
            Triangle tri{a, b, c};
            if (outwardGiven && finitePoint(extraOutward[i / 3])) {
                tri.outward = extraOutward[i / 3];
            }
            tris.push_back(tri);
        }
    }
    SolidMasks masks; // (the cards' masks as the rays read them: for as long as the tree is)
    collectCasting(data, tris, masks);
    const Bvh bvh(std::move(tris));
    // (A bake past the ordinary size limit casts half the rays a vertex — kAoFewerRays: every
    // bake the ordinary limit lets through is ray for ray what it was.)
    const std::vector<glm::vec3> hemisphere = cosineHemisphere(occluderTriangles > kAoMostTriangles ? kSamples / 2 : kSamples);

    // One vertex's bake: it reads the tree and writes its own `ao`, nothing else. A CARD's vertex
    // takes the more open of its two sides (see the header).
    const auto bakeVertex = [&](Vertex& v, bool card) {
        const glm::vec3 n = glm::normalize(v.normal);
        static const bool  cardsAsSkin = envSet("POSESTUDIO_AO_CARD_OFFSET_AS_SKIN");
        const float        epsilon = (card && !cardsAsSkin) ? kCardRayEpsilon : kRayEpsilon;
        float              ao = opennessAbout(bvh, hemisphere, v.pos, n, epsilon);
        if (card && ao < 1.0f) {
            ao = std::max(ao, opennessAbout(bvh, hemisphere, v.pos, -n, epsilon));
        }
        v.ao = ao;
    };

    // ONE parallel loop over fixed blocks of vertices across ALL the meshes. parallelFor started
    // its threads per call when this was written (util/parallelfor.h: a pool since 2026-12-02),
    // and a call per mesh — nothing for a figure's thirty zones — was a second and more of
    // thread starts alone for a scene of two thousand small primitives. One loop is the better
    // shape with a pool too: the blocks balance across the meshes, a small one beside a large.
    // A vertex's result does not depend on which thread bakes it, or when.
    struct Block {
        MeshData*   mesh;
        std::size_t first;
        std::size_t count;
        bool        card;
    };
    constexpr std::size_t kBlockVertices = 512;
    std::vector<Block>    blocks;
    for (MeshData& mesh : data.meshes) {
        const bool        card = cardMask(mesh) != nullptr;
        const std::size_t baked = bakedVertexCount(mesh);
        for (std::size_t first = 0; first < baked; first += kBlockVertices) {
            blocks.push_back({&mesh, first, std::min(kBlockVertices, baked - first), card});
        }
    }
    parallelFor(static_cast<int>(blocks.size()), [&](int b) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            return; // (given up: the blocks left are passed over)
        }
        const Block& block = blocks[static_cast<std::size_t>(b)];
        for (std::size_t i = 0; i < block.count; ++i) {
            bakeVertex(block.mesh->vertices[block.first + i], block.card);
        }
    });
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
        return;
    }
    data.occlusionBaked = true;
    // The vertices added between two of the file's (MeshData::between): the two's, blended.
    for (MeshData& mesh : data.meshes) {
        const std::size_t baked = bakedVertexCount(mesh);
        for (std::size_t v = baked; v < mesh.vertices.size(); ++v) {
            const MeshData::Between& from = mesh.between[v - baked];
            mesh.vertices[v].ao = glm::mix(mesh.vertices[from.a].ao, mesh.vertices[from.b].ao, from.t);
        }
    }

    // POSESTUDIO_AO_TRACE=1: what each zone came out at — whether it casts (opaque), casts
    // through its mask (a card) or only receives, and its occlusion's mean, tenth and middle.
    static const bool trace = envSet("POSESTUDIO_AO_TRACE");
    if (trace) {
        uint64_t hash = kHashSeed;
        for (const MeshData& mesh : data.meshes) {
            for (const Vertex& v : mesh.vertices) {
                hash = hashOf(hash, &v.ao, 1);
            }
        }
        std::fprintf(stderr, "[ao] %zu occluder triangles (%zu extra); what was baked: hash %016llx\n", occluderTriangles,
                     extraOccluders.size() / 3, static_cast<unsigned long long>(hash));
        for (const MeshData& mesh : data.meshes) {
            std::vector<float> values;
            values.reserve(mesh.vertices.size());
            double sum = 0.0;
            for (const Vertex& v : mesh.vertices) {
                values.push_back(v.ao);
                sum += v.ao;
            }
            if (values.empty()) {
                continue;
            }
            std::sort(values.begin(), values.end());
            const char* kind = castsOcclusion(mesh) ? "casts" : (cardMask(mesh) != nullptr ? "card" : "receives");
            std::fprintf(stderr, "[ao]   %-24s %7zu vertices  %-8s  mean %.3f  p10 %.3f  p50 %.3f\n", mesh.name.c_str(),
                         values.size(), kind, sum / static_cast<double>(values.size()), values[values.size() / 10],
                         values[values.size() / 2]);
        }
    }
}

} // namespace pose
