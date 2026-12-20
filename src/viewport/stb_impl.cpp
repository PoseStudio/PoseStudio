// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file stb_impl.cpp
 * @brief The single translation unit that compiles stb_image's implementation.
 *
 * stb_image is header-only: exactly one TU must define STB_IMAGE_IMPLEMENTATION (the same one-TU
 * pattern as vma_impl.cpp for VMA and objimporter.cpp for tinyobjloader). Everyone else includes
 * <stb_image.h> for declarations only. Used by environmentsource.cpp to decode `.hdr` panoramas,
 * through loadRadianceRgb below (radiancefile.h: read as the render engine reads them).
 */

// On Windows, make stbi's file open treat narrow paths as UTF-8 (via _wfopen): the callers hand
// it QString::toStdString() output, which is UTF-8 — without this, an .hdr in a folder with
// non-ASCII characters fails to open on systems whose ANSI code page isn't UTF-8.
#define STBI_WINDOWS_UTF8
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include "radiancefile.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace pose {

bool radianceDecoderAddsHalfStep() {
    // One texel, read flat (a width under 8 is never run-length coded): the RGBE (128, 64, 1, 136),
    // exponent 136 being a scale of one. Asked once; the answer is the compiled stb's.
    static const bool adds = [] {
        std::string file = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 1\n";
        file += static_cast<char>(128);
        file += static_cast<char>(64);
        file += static_cast<char>(1);
        file += static_cast<char>(136);
        int    w = 0;
        int    h = 0;
        int    channels = 0;
        float* rgb = stbi_loadf_from_memory(reinterpret_cast<const stbi_uc*>(file.data()), static_cast<int>(file.size()), &w, &h,
                                            &channels, 3);
        const bool half = rgb != nullptr && w == 1 && h == 1 && rgb[0] == 128.5f && rgb[1] == 64.5f && rgb[2] == 1.5f;
        stbi_image_free(rgb);
        return half;
    }();
    return adds;
}

float radianceWithoutHalfStep(float value) {
    // (m + 0.5) * 2^(e-136) = (2m + 1) * 2^(e-137): the half step is the significand's lowest set
    // bit. Clearing it subtracts exactly that (no borrow); a significand with no bit below the
    // implicit one is a power of two, i.e. m was 0, and the value is 0. A subnormal value has no
    // implicit bit, and the same clearing holds.
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    const std::uint32_t significand = bits & 0x007FFFFFu;
    if (significand == 0) {
        return (bits & 0x7F800000u) != 0 ? 0.0f : value; // a power of two, or zero itself
    }
    bits &= ~(significand & (0u - significand));
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof out);
    return out;
}

float* loadRadianceRgb(const char* path, int* width, int* height) {
    int    channels = 0;
    float* rgb = stbi_loadf(path, width, height, &channels, 3);
    if (rgb == nullptr || *width <= 0 || *height <= 0) {
        stbi_image_free(rgb);
        return nullptr;
    }
    // Only a Radiance file's values are RGBE; anything else stb float-decodes (an 8-bit picture,
    // through its gamma) is left as stb gives it.
    if (stbi_is_hdr(path) != 0 && radianceDecoderAddsHalfStep()) {
        const std::size_t count = static_cast<std::size_t>(*width) * static_cast<std::size_t>(*height) * 3;
        for (std::size_t i = 0; i < count; ++i) {
            rgb[i] = radianceWithoutHalfStep(rgb[i]);
        }
    }
    return rgb;
}

void freeRadiance(float* pixels) {
    stbi_image_free(pixels);
}

} // namespace pose
