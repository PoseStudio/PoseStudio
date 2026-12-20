// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file checktool_gzip.h
 * @brief A gzip stream made in a check tool — the add-on of checktool.h for the tools that link
 *        miniz (posestudio_miniz) anyway.
 *
 * Several of the formats PoseStudio reads are usually stored gzip-compressed (the native figure
 * format's `.duf` / `.dsf`, a shader preset, an `.spz` splat scene), so their checks write
 * compressed files of their own: sound ones, and ones that LIE — the trailer of a gzip stream
 * states the size of what it holds, and a reader that believes it can be made to allocate
 * anything. This is the one writer for them.
 */

#ifndef POSESTUDIO_CHECKTOOL_GZIP_H
#define POSESTUDIO_CHECKTOOL_GZIP_H

#include "checktool.h"

#include <miniz.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace checktool {

/// The @p size bytes at @p data as one gzip stream (RFC 1952): the ten-byte header, the bytes as
/// raw DEFLATE data, their CRC-32 and their size. @p statedSize, where it is not negative, is
/// written in the trailer in place of the real size (a stream that lies about what it holds).
/// A compressor that fails is a failed check, and the stream then holds no data.
inline std::vector<std::uint8_t> gzip(const void* data, std::size_t size, long long statedSize = -1) {
    std::vector<std::uint8_t> out = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff};
    std::size_t               deflatedSize = 0;
    void*                     deflated = tdefl_compress_mem_to_heap(data, size, &deflatedSize, TDEFL_DEFAULT_MAX_PROBES);
    if (deflated != nullptr) {
        const auto* bytes = static_cast<const std::uint8_t*>(deflated);
        out.insert(out.end(), bytes, bytes + deflatedSize);
        mz_free(deflated);
    } else {
        check(false, "the check tool's own compressor: deflating " + std::to_string(size) + " bytes");
    }
    const auto crc = static_cast<std::uint32_t>(mz_crc32(MZ_CRC32_INIT, static_cast<const unsigned char*>(data), size));
    const auto stated = static_cast<std::uint32_t>(statedSize >= 0 ? statedSize : static_cast<long long>(size));
    for (const std::uint32_t word : {crc, stated}) {
        for (int byte = 0; byte < 4; ++byte) {
            out.push_back(static_cast<std::uint8_t>((word >> (8 * byte)) & 0xffu));
        }
    }
    return out;
}

/// ... of a text.
inline std::vector<std::uint8_t> gzip(std::string_view text, long long statedSize = -1) {
    return gzip(text.data(), text.size(), statedSize);
}

/// ... of bytes.
inline std::vector<std::uint8_t> gzip(const std::vector<std::uint8_t>& bytes, long long statedSize = -1) {
    return gzip(bytes.data(), bytes.size(), statedSize);
}

} // namespace checktool

#endif // POSESTUDIO_CHECKTOOL_GZIP_H
