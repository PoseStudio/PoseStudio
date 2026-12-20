// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file checks.cpp
 * @brief The import check's counter, its work folder and its file writers. See checks.h.
 */

#include "checks.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <system_error>

namespace importcheck {

namespace {

namespace fs = std::filesystem;

fs::path g_work;

} // namespace

void checkNear(double got, double want, double tolerance, const std::string& name) {
    const bool ok = std::isfinite(got) && std::abs(got - want) <= tolerance;
    check(ok, name);
    if (!ok) {
        std::printf("       got %.9g, expected %.9g within %.3g\n", got, want, tolerance);
    }
}

void fail(const std::string& name, const std::string& why) {
    check(false, name);
    std::printf("       %s\n", why.c_str());
}

void setWorkFolder(const fs::path& folder) {
    g_work = folder;
}

const fs::path& workFolder() {
    return g_work;
}

std::string writeBytes(const std::string& relative, const std::vector<std::uint8_t>& bytes) {
    const fs::path  path = workFolder() / relative;
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!bytes.empty()) {
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    out.close();
    // (generic: forward slashes, as a path reaches a reader from the application)
    return path.generic_string();
}

std::string writeText(const std::string& relative, const std::string& text) {
    return writeBytes(relative, std::vector<std::uint8_t>(text.begin(), text.end()));
}

std::string base64(const std::vector<std::uint8_t>& bytes) {
    static const char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string       out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const unsigned b0 = bytes[i];
        const unsigned b1 = i + 1 < bytes.size() ? bytes[i + 1] : 0u;
        const unsigned b2 = i + 2 < bytes.size() ? bytes[i + 2] : 0u;
        out.push_back(kAlphabet[b0 >> 2]);
        out.push_back(kAlphabet[((b0 & 3u) << 4) | (b1 >> 4)]);
        out.push_back(i + 1 < bytes.size() ? kAlphabet[((b1 & 15u) << 2) | (b2 >> 6)] : '=');
        out.push_back(i + 2 < bytes.size() ? kAlphabet[b2 & 63u] : '=');
    }
    return out;
}

void putU8(std::vector<std::uint8_t>& out, std::uint8_t v) {
    out.push_back(v);
}

void putU16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xffu));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}

void putU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<std::uint8_t>((v >> shift) & 0xffu));
    }
}

void putF32(std::vector<std::uint8_t>& out, float v) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    putU32(out, bits);
}

std::vector<std::uint8_t> tinyPng() {
    // One opaque pixel, as an image library wrote it.
    return {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
            0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53, 0xde, 0x00, 0x00, 0x00,
            0x0c, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0x38, 0x51, 0xa1, 0x01, 0x00, 0x03, 0x74, 0x01, 0x69, 0xcb,
            0xfa, 0xd0, 0xd7, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};
}

} // namespace importcheck
