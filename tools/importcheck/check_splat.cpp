// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_splat.cpp
 * @brief The import check's group for the Gaussian splat readers (import/splat/splatimporter.h):
 *        a scene written here in each of the three formats — the reference PLY layout, the
 *        compact .splat, and .spz versions 1 to 3 — and read back value by value, and the damaged
 *        headers and streams each reader must refuse with its message.
 */

#include "checks.h"

#include "gzipinflate.h"
#include "splatimporter.h"

#include <glm/glm.hpp>
#include <glm/gtc/packing.hpp>

#include "checktool_gzip.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace pose;

namespace importcheck {

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr float kShC0 = 0.28209479177387814f; // the degree-0 harmonic's constant

// ---- PLY --------------------------------------------------------------------------------------

/// One splat as the reference PLY stores it (logarithmic scales, a logit opacity, an
/// unnormalized quaternion w x y z, the color's degree-0 coefficients, and the higher harmonics
/// CHANNEL-major: every coefficient of red, then of green, then of blue).
struct PlySplat {
    float              position[3];
    float              dc[3];
    std::vector<float> rest; // 0, 9, 24 or 45 values
    float              opacity;
    float              scale[3];
    float              rotation[4];
};

std::string plyHeader(std::size_t count, int rest, const char* format = "binary_little_endian", const char* before = "",
                      const char* extraProperty = "", bool withScales = true) {
    std::string h = std::string("ply\nformat ") + format + " 1.0\n" + before + "element vertex " + std::to_string(count) + "\n";
    h += "property float x\nproperty float y\nproperty float z\nproperty float nx\nproperty float ny\nproperty float nz\n";
    h += "property float f_dc_0\nproperty float f_dc_1\nproperty float f_dc_2\n";
    for (int i = 0; i < rest; ++i) {
        h += "property float f_rest_" + std::to_string(i) + "\n";
    }
    h += "property float opacity\n";
    if (withScales) {
        h += "property float scale_0\nproperty float scale_1\nproperty float scale_2\n";
    }
    h += "property float rot_0\nproperty float rot_1\nproperty float rot_2\nproperty float rot_3\n";
    h += extraProperty;
    h += "end_header\n";
    return h;
}

Bytes plyBody(const std::vector<PlySplat>& splats, bool withScales = true) {
    Bytes out;
    for (const PlySplat& s : splats) {
        for (float v : s.position) {
            putF32(out, v);
        }
        for (int i = 0; i < 3; ++i) {
            putF32(out, 0.0f); // the normals: written by the trainers, read by nobody
        }
        for (float v : s.dc) {
            putF32(out, v);
        }
        for (float v : s.rest) {
            putF32(out, v);
        }
        putF32(out, s.opacity);
        if (withScales) {
            for (float v : s.scale) {
                putF32(out, v);
            }
        }
        for (float v : s.rotation) {
            putF32(out, v);
        }
    }
    return out;
}

Bytes joined(const std::string& header, const Bytes& body) {
    Bytes out(header.begin(), header.end());
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

PlySplat plainSplat(float x, float y, float z, int rest) {
    PlySplat s{};
    s.position[0] = x;
    s.position[1] = y;
    s.position[2] = z;
    s.dc[0] = 0.25f;
    s.dc[1] = -0.5f;
    s.dc[2] = 1.0f;
    s.rest.resize(static_cast<std::size_t>(rest));
    for (int i = 0; i < rest; ++i) {
        s.rest[static_cast<std::size_t>(i)] = static_cast<float>(i);
    }
    s.opacity = 0.0f; // a logit of 0: half
    s.scale[0] = std::log(0.5f);
    s.scale[1] = std::log(0.25f);
    s.scale[2] = std::log(0.125f);
    s.rotation[0] = 2.0f; // (w x y z), twice the identity
    s.rotation[1] = s.rotation[2] = s.rotation[3] = 0.0f;
    return s;
}

void checkPly() {
    {
        const std::vector<PlySplat> splats = {plainSplat(1.0f, 2.0f, 3.0f, 0), plainSplat(-1.0f, 0.5f, 0.0f, 0)};
        const std::string           path = writeBytes("splat/degree0.ply", joined(plyHeader(2, 0), plyBody(splats)));
        try {
            const SplatData data = loadSplatFile(path);
            check(data.count() == 2 && data.shDegree == 0 && data.format == "ply" && data.yDown, "ply: a scene of two splats is read, y-down");
            check(data.positions[0] == glm::vec3(1.0f, 2.0f, 3.0f) && data.positions[1] == glm::vec3(-1.0f, 0.5f, 0.0f), "ply: the positions as written");
            checkNear(data.scales[0].x, 0.5, 1e-6, "ply: a scale is the exponential of the file's logarithm");
            checkNear(data.scales[0].z, 0.125, 1e-6, "ply: ... on each axis");
            checkNear(data.opacities[0], 0.5, 1e-6, "ply: an opacity is the file's logit through the sigmoid");
            check(data.rotations[0] == glm::vec4(1.0f, 0.0f, 0.0f, 0.0f), "ply: a rotation is normalized");
            check(data.sh.size() == 6 && data.sh[0] == 0.25f && data.sh[1] == -0.5f && data.sh[2] == 1.0f, "ply: the color's coefficients as written");
            check(data.droppedNonFinite == 0, "ply: nothing is left out of a sound file");
        } catch (const std::exception& e) {
            fail("ply: a scene of two splats is read, y-down", e.what());
        }
    }
    {
        // Degree 3: 45 further coefficients, numbered 0..44 in the file's CHANNEL-major order.
        const std::vector<PlySplat> splats = {plainSplat(0.0f, 0.0f, 0.0f, 45), plainSplat(1.0f, 1.0f, 1.0f, 45)};
        const std::string           path = writeBytes("splat/degree3.ply", joined(plyHeader(2, 45), plyBody(splats)));
        try {
            SplatData data = loadSplatFile(path);
            check(data.shDegree == 3 && data.coefficients() == 16 && data.sh.size() == 2u * 16u * 3u, "ply: 45 further coefficients are degree 3");
            const float* sh = data.sh.data() + 48; // the second splat
            check(sh[3] == 0.0f && sh[4] == 15.0f && sh[5] == 30.0f, "ply: the harmonics are regrouped by coefficient (r g b of the first)");
            check(sh[15 * 3] == 14.0f && sh[15 * 3 + 1] == 29.0f && sh[15 * 3 + 2] == 44.0f, "ply: ... to the last");
            // Turned over about x and back: the scene as it was read.
            const SplatData before = data;
            turnOverYDown(data);
            check(data.positions[1] == glm::vec3(1.0f, -1.0f, -1.0f), "ply: turned over, y and z change sign");
            check(data.sh[48 + 4] == -15.0f && data.sh[48 + 9] == before.sh[48 + 9], "ply: ... and so do the harmonics odd in y or z, alone");
            turnOverYDown(data);
            bool back = data.positions == before.positions && data.sh == before.sh;
            for (std::size_t i = 0; i < data.count() && back; ++i) {
                // (a quaternion and its negative are one rotation: two half turns give -q)
                back = data.rotations[i] == before.rotations[i] || data.rotations[i] == -before.rotations[i];
            }
            check(back, "ply: turned over twice, the scene is as it was read");
        } catch (const std::exception& e) {
            fail("ply: 45 further coefficients are degree 3", e.what());
        }
    }
    {
        // A training that did not converge leaves values that are not numbers.
        std::vector<PlySplat> splats = {plainSplat(0.0f, 0.0f, 0.0f, 0), plainSplat(1.0f, 0.0f, 0.0f, 0), plainSplat(2.0f, 0.0f, 0.0f, 0)};
        splats[1].position[1] = std::numeric_limits<float>::quiet_NaN();
        const std::string path = writeBytes("splat/nan.ply", joined(plyHeader(3, 0), plyBody(splats)));
        try {
            const SplatData data = loadSplatFile(path);
            check(data.count() == 2 && data.droppedNonFinite == 1 && data.positions[1].x == 2.0f, "ply: a splat with a value that is not a number is left out, and counted");
        } catch (const std::exception& e) {
            fail("ply: a splat with a value that is not a number is left out, and counted", e.what());
        }
    }
    const std::vector<PlySplat> two = {plainSplat(0.0f, 0.0f, 0.0f, 0), plainSplat(1.0f, 0.0f, 0.0f, 0)};
    {
        Bytes cut = joined(plyHeader(2, 0), plyBody(two));
        cut.resize(cut.size() - 10);
        checkRefused([&] { loadSplatFile(writeBytes("splat/cut.ply", cut)); }, "truncated", "ply: a file cut short is refused");
    }
    checkRefused([&] { loadSplatFile(writeBytes("splat/huge.ply", joined(plyHeader(4000000000000000000ull, 0), plyBody(two)))); }, "truncated",
                 "ply: a vertex count no file could hold is refused (no allocation by it)");
    checkRefused([&] { loadSplatFile(writeBytes("splat/points.ply", joined(plyHeader(2, 0, "binary_little_endian", "", "", false), plyBody(two, false)))); },
                 "not a Gaussian splat PLY", "ply: a plain point cloud (no scales) is refused");
    checkRefused([&] {
        loadSplatFile(writeBytes("splat/facesfirst.ply",
                                 joined(plyHeader(2, 0, "binary_little_endian", "element face 1\nproperty int a\n"), plyBody(two))));
    }, "not its first element", "ply: an element ahead of the vertices is refused");
    checkRefused([&] { loadSplatFile(writeBytes("splat/ascii.ply", joined(plyHeader(2, 0, "ascii"), plyBody(two)))); }, "only binary little-endian",
                 "ply: an ASCII file is refused");
    checkRefused([&] {
        loadSplatFile(writeBytes("splat/list.ply", joined(plyHeader(2, 0, "binary_little_endian", "", "property list uchar int extras\n"), plyBody(two))));
    }, "list properties", "ply: a list property on the vertices is refused");
    checkRefused([&] {
        loadSplatFile(writeBytes("splat/chunked.ply",
                                 joined(plyHeader(2, 0, "binary_little_endian", "element chunk 1\nproperty float min_x\n"), plyBody(two))));
    }, "chunked", "ply: a compressed (chunked) PLY is refused, by name");
    checkRefused([&] { loadSplatFile(writeText("splat/noheader.ply", "ply\nformat binary_little_endian 1.0\nelement vertex 2\n")); }, "not a PLY file",
                 "ply: a header that never ends is refused");
    checkRefused([&] { loadSplatFile(writeBytes("splat/empty.ply", {})); }, "empty", "ply: an empty file is refused");
}

// ---- .splat -----------------------------------------------------------------------------------

void checkSplatFormat() {
    Bytes file;
    for (int i = 0; i < 2; ++i) {
        putF32(file, 1.0f + static_cast<float>(i)); // position
        putF32(file, 2.0f);
        putF32(file, 3.0f);
        putF32(file, 0.5f); // scales, linear
        putF32(file, 0.25f);
        putF32(file, 0.125f);
        const std::uint8_t rest[8] = {255, 128, 0, 51, 255, 128, 128, 128}; // r g b a, then the rotation w x y z
        file.insert(file.end(), rest, rest + 8);
    }
    try {
        const SplatData data = loadSplatFile(writeBytes("splat/two.splat", file));
        check(data.count() == 2 && data.shDegree == 0 && data.format == "splat" && data.yDown, "splat: 64 bytes are two splats, y-down");
        check(data.positions[1] == glm::vec3(2.0f, 2.0f, 3.0f) && data.scales[0] == glm::vec3(0.5f, 0.25f, 0.125f), "splat: positions and scales as written");
        checkNear(data.sh[0], (1.0 - 0.5) / kShC0, 1e-5, "splat: a color byte is put back as the degree-0 coefficient");
        checkNear(data.sh[2], (0.0 - 0.5) / kShC0, 1e-5, "splat: ... on each channel");
        checkNear(data.opacities[0], 0.2, 1e-6, "splat: the alpha byte is the opacity");
        check(data.rotations[0] == glm::vec4(1.0f, 0.0f, 0.0f, 0.0f), "splat: the rotation bytes are a normalized quaternion");
    } catch (const std::exception& e) {
        fail("splat: 64 bytes are two splats, y-down", e.what());
    }
    file.push_back(0);
    checkRefused([&] { loadSplatFile(writeBytes("splat/odd.splat", file)); }, "not a .splat file", "splat: a size that is no multiple of 32 bytes is refused");
    checkRefused([] { loadSplatFile(writeBytes("splat/scene.ksplat", {1, 2, 3})); }, "not supported yet", "splat: a .ksplat is refused, by name");
    try {
        loadSplatFile(writeBytes("splat/odd2.splat", file));
    } catch (const std::exception& e) {
        // (the import's failure box names the file: a message that names it too reads twice over)
        check(std::string(e.what()).find("odd2") == std::string::npos, "splat: a refusal says why, and leaves naming the file to whoever shows it");
    }
    checkRefused([] { loadSplatFile(writeBytes("splat/scene.bin", {1, 2, 3})); }, "not a Gaussian splat file", "splat: another extension is refused");
}

// ---- .spz -------------------------------------------------------------------------------------

/// @p payload as one gzip stream (checktool_gzip.h).
Bytes gzipOf(const Bytes& payload) {
    return checktool::gzip(payload);
}

Bytes spzHeader(std::uint32_t version, std::uint32_t count, std::uint8_t degree, std::uint8_t fractionalBits, std::uint32_t magic = 0x5053474eu) {
    Bytes h;
    putU32(h, magic);
    putU32(h, version);
    putU32(h, count);
    putU8(h, degree);
    putU8(h, fractionalBits);
    putU8(h, 0); // flags
    putU8(h, 0); // reserved
    return h;
}

void putFixed24(Bytes& out, float value, int fractionalBits) {
    const std::int32_t v = static_cast<std::int32_t>(std::lround(value * static_cast<float>(1 << fractionalBits)));
    out.push_back(static_cast<std::uint8_t>(v & 0xff));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xff));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xff));
}

/// The version-3 rotation word: the index of the largest component (of x y z w) in the top two
/// bits, then the three others in index order, ten bits each — a sign bit over nine bits of the
/// component's size against 1 / sqrt(2).
std::uint32_t smallestThree(glm::vec4 xyzw) {
    int largest = 0;
    for (int i = 1; i < 4; ++i) {
        if (std::abs(xyzw[i]) > std::abs(xyzw[largest])) {
            largest = i;
        }
    }
    if (xyzw[largest] < 0.0f) {
        xyzw = -xyzw; // (the same rotation; the largest is stored as positive)
    }
    std::uint32_t word = static_cast<std::uint32_t>(largest) << 30;
    int           field = 0;
    for (int i = 0; i < 4; ++i) {
        if (i == largest) {
            continue;
        }
        const std::uint32_t size = static_cast<std::uint32_t>(std::lround(std::abs(xyzw[i]) * 1.41421356f * 511.0f));
        word |= ((xyzw[i] < 0.0f ? 0x200u : 0u) | (size & 0x1ffu)) << (20 - 10 * field);
        ++field;
    }
    return word;
}

/// Two splats in the packed layout of @p version: the positions (1.5, -0.25, 2) and (0, 1, -1),
/// alphas 255 and 128, the colors' bytes, scale bytes 160 (1) and 144 (1 / e), a rotation, and —
/// from degree 1 on — nine harmonics bytes each.
Bytes spzScene(std::uint32_t version, std::uint8_t degree, const glm::vec4& rotationXyzw) {
    constexpr int   kFractionalBits = 12;
    const glm::vec3 positions[2] = {glm::vec3(1.5f, -0.25f, 2.0f), glm::vec3(0.0f, 1.0f, -1.0f)};
    Bytes           out = spzHeader(version, 2, degree, kFractionalBits);
    for (const glm::vec3& p : positions) {
        for (int c = 0; c < 3; ++c) {
            if (version == 1) {
                putU16(out, glm::packHalf1x16(p[c]));
            } else {
                putFixed24(out, p[c], kFractionalBits);
            }
        }
    }
    out.insert(out.end(), {255, 128});                         // alphas
    out.insert(out.end(), {255, 128, 0, 0, 0, 255});            // colors
    out.insert(out.end(), {160, 160, 144, 144, 144, 144});      // scales
    for (int i = 0; i < 2; ++i) {
        if (version >= 3) {
            putU32(out, smallestThree(rotationXyzw));
        } else {
            for (int c = 0; c < 3; ++c) {
                putU8(out, static_cast<std::uint8_t>(std::lround(rotationXyzw[c] * 127.5f + 127.5f)));
            }
        }
    }
    const int harmonics = degree == 0 ? 0 : degree == 1 ? 3 : degree == 2 ? 8 : 15;
    for (int i = 0; i < 2 * harmonics * 3; ++i) {
        putU8(out, static_cast<std::uint8_t>(i % 3 == 0 ? 192 : i % 3 == 1 ? 128 : 64)); // r 0.5, g 0, b -0.5
    }
    return out;
}

void checkSpz() {
    // A rotation with every component set, w the largest: (x y z w) = (0.1, -0.2, 0.3, ...).
    glm::vec4 rotation(0.1f, -0.2f, 0.3f, 0.0f);
    rotation.w = std::sqrt(1.0f - glm::dot(glm::vec3(rotation), glm::vec3(rotation)));
    for (std::uint32_t version = 1; version <= 3; ++version) {
        const std::string label = "spz: version " + std::to_string(version);
        const std::string path = writeBytes("splat/v" + std::to_string(version) + ".spz", gzipOf(spzScene(version, version == 3 ? 1 : 0, rotation)));
        try {
            const SplatData data = loadSplatFile(path);
            check(data.count() == 2 && data.format == "spz" && !data.yDown, label + " is read: two splats, y-up as written");
            check(glm::length(data.positions[0] - glm::vec3(1.5f, -0.25f, 2.0f)) < 1e-3f && glm::length(data.positions[1] - glm::vec3(0.0f, 1.0f, -1.0f)) < 1e-3f,
                  label + ": the positions");
            checkNear(data.opacities[1], 128.0 / 255.0, 1e-6, label + ": the alpha byte is the opacity");
            checkNear(data.sh[0], (1.0 - 0.5) / 0.15, 1e-4, label + ": a color byte is put back as the degree-0 coefficient");
            checkNear(data.scales[0].x, 1.0, 1e-5, label + ": a scale byte of 160 is a scale of one");
            checkNear(data.scales[1].y, std::exp(-1.0), 1e-5, label + ": ... and 144 one over e");
            // (w, x, y, z) in the scene; the bytes of versions 1 and 2 hold a component to a 128th.
            const glm::vec4 want(rotation.w, rotation.x, rotation.y, rotation.z);
            check(glm::length(data.rotations[0] - want) < (version >= 3 ? 4e-3f : 1.5e-2f), label + ": the rotation");
            if (version == 3) {
                check(data.shDegree == 1 && data.sh.size() == 2u * 4u * 3u, label + ": nine further bytes are degree 1");
                check(data.sh[3] == 0.5f && data.sh[4] == 0.0f && data.sh[5] == -0.5f, label + ": ... a byte to a 128th about 128");
            }
        } catch (const std::exception& e) {
            fail(label + " is read: two splats, y-up as written", e.what());
        }
    }
    {
        // The header says five splats; the stream holds two.
        Bytes scene = spzScene(2, 0, rotation);
        scene[8] = 5;
        checkRefused([&] { loadSplatFile(writeBytes("splat/short.spz", gzipOf(scene))); }, "truncated", "spz: fewer bytes than the header's count needs are refused");
    }
    checkRefused([&] { loadSplatFile(writeBytes("splat/headeronly.spz", gzipOf({0x4e, 0x47, 0x53, 0x50, 2, 0, 0}))); }, "truncated",
                 "spz: a stream shorter than the header is refused");
    checkRefused([&] { loadSplatFile(writeBytes("splat/magic.spz", gzipOf(spzHeader(2, 1, 0, 12, 0x12345678u)))); }, "bad magic",
                 "spz: another magic number is refused");
    checkRefused([&] { loadSplatFile(writeBytes("splat/v9.spz", gzipOf(spzHeader(9, 1, 0, 12)))); }, "is not read", "spz: a version past 3 is refused, by number");
    checkRefused([&] { loadSplatFile(writeBytes("splat/degree9.spz", gzipOf(spzHeader(2, 1, 9, 12)))); }, "harmonics degree", "spz: a degree past 4 is refused");
    checkRefused([&] { loadSplatFile(writeBytes("splat/none.spz", gzipOf(spzHeader(2, 0, 0, 12)))); }, "holds no splats", "spz: a count of zero is refused");
    checkRefused([&] { loadSplatFile(writeBytes("splat/v4.spz", {'N', 'G', 'S', 'P', 4, 0, 0, 0, 1, 2, 3, 4})); }, "version 4",
                 "spz: a version-4 file (not one gzip stream) is refused, by name");
    checkRefused([&] { loadSplatFile(writeBytes("splat/plain.spz", {1, 2, 3, 4, 5, 6, 7, 8})); }, "no gzip stream", "spz: a file that is no gzip stream is refused");
    {
        // THE STREAM IS FOLLOWED AS FAR AS ITS HEADER SAYS, AND NO FURTHER. A sound scene of two
        // splats with 256 MiB of zeros after it (a quarter of a megabyte, packed): read as its two
        // splats, the zeros never inflated.
        Bytes padded = spzScene(2, 0, rotation);
        padded.resize(padded.size() + (std::size_t(256) << 20), 0);
        const Bytes packed = gzipOf(padded);
        try {
            const SplatData data = loadSplatFile(writeBytes("splat/padded.spz", packed));
            check(data.count() == 2 && packed.size() < (std::size_t(1) << 20), "spz: a stream longer than its header's count is read as far as the count reaches");
        } catch (const std::exception& e) {
            fail("spz: a stream longer than its header's count is read as far as the count reaches", e.what());
        }
        // The inflater itself, on the same stream: asked for sixteen bytes it makes sixteen, in a
        // buffer no larger; asked for a megabyte more, that; and it says when the stream has ended.
        GzipInflater inflater(packed.data(), packed.size());
        Bytes        out;
        const bool   endedEarly = inflater.inflateTo(out, 16);
        check(!endedEarly && out.size() == 16 && out.capacity() < 4096 && out[0] == 0x4e, "inflate: the first bytes of a stream are inflated alone");
        inflater.inflateTo(out, 16 + (std::size_t(1) << 20));
        check(out.size() == 16 + (std::size_t(1) << 20) && out[0] == 0x4e && std::equal(out.begin(), out.begin() + 54, padded.begin()),
              "inflate: ... and the stream is taken up where it was left");
        const Bytes  small = gzipOf({1, 2, 3, 4, 5});
        GzipInflater whole(small.data(), small.size());
        Bytes        five;
        check(whole.inflateTo(five, 100) && five == Bytes({1, 2, 3, 4, 5}), "inflate: a stream shorter than what is asked for ends, and says so");
        checkRefused([] {
            const Bytes none = {0x1f, 0x8b, 0x08, 0x00};
            GzipInflater bad(none.data(), none.size());
        }, "not a gzip stream", "inflate: a stream cut off in its header is refused");
        // A header that claims more than its stream could hold at DEFLATE's best is cut short,
        // and is told so before anything is allocated for the claim.
        checkRefused([&] {
            Bytes         lying = spzHeader(2, 4000000000u, 3, 12);
            lying.resize(lying.size() + 4096, 0);
            loadSplatFile(writeBytes("splat/lying.spz", gzipOf(lying)));
        }, "cannot hold", "spz: a count its stream could not hold is refused before anything is allocated");
    }
    {
        // A sound container around bytes that are no DEFLATE stream.
        Bytes broken = gzipOf(spzScene(2, 0, rotation));
        for (std::size_t i = 10; i + 8 < broken.size(); ++i) {
            broken[i] = 0xff;
        }
        bool refused = false;
        try {
            loadSplatFile(writeBytes("splat/garbage.spz", broken));
        } catch (const std::exception&) {
            refused = true;
        }
        check(refused, "spz: a damaged compressed stream is refused");
    }
}

} // namespace

void checkSplats() {
    checkPly();
    checkSplatFormat();
    checkSpz();
}

} // namespace importcheck
