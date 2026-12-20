// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file gzipheader.h
 * @brief The gzip container's HEADER, walked once (RFC 1952): where the DEFLATE data of a gzip
 *        stream begins. Pure std — no miniz: this only finds the payload, it inflates nothing.
 *
 * Three readers inflate gzip streams, each in its own way and for its own reason — the native
 * figure files whole, at the size the trailer states (import/figure/figuredocument.cpp: gunzip);
 * an `.spz` header first and then exactly as far as the header says (import/splat/gzipinflate.cpp);
 * a shader preset's first lines alone, or its text up to a ceiling (scene/shaderpresetfile.cpp)
 * — and each had its own copy of this walk. The walk is here; what a reader does with a stream
 * that is no gzip, and how much room it wants after the header (a trailer of eight bytes, or
 * none for the HEAD of a file), stays the reader's: its messages are what its callers and its
 * checks read.
 *
 * It lives in util/ because the three readers share no other layer (import/figure is a library
 * of its own; scene/ and import/splat/ are the application's).
 */

#ifndef GZIPHEADER_H
#define GZIPHEADER_H

#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace pose {

/// What the first bytes of a would-be gzip stream turned out to be.
enum class GzipHeaderStatus {
    Ok,         ///< A gzip header of a DEFLATE stream, wholly inside the bytes given.
    NotGzip,    ///< Under ten bytes (the fixed header), or not the magic number 1f 8b.
    NotDeflate, ///< A compression method other than 8 — DEFLATE is the only one defined.
    CutShort,   ///< The bytes end inside one of the header's optional fields.
};

struct GzipHeader {
    GzipHeaderStatus status = GzipHeaderStatus::NotGzip;
    /// Where the DEFLATE data begins (status Ok only). At most the size given: a header that
    /// ends exactly at the end of the bytes is Ok and leaves no payload — whether that is an
    /// error (no room for the eight-byte trailer) is the caller's rule.
    std::size_t payload = 0;
};

/// Walks the gzip header at @p data: the fixed ten bytes — magic (2), method (1), flags (1),
/// time (4), extra flags (1), system (1) — then the optional fields the flags name. Tested in
/// this order: the magic number, the method, the fields.
inline GzipHeader readGzipHeader(const std::uint8_t* data, std::size_t size) {
    GzipHeader header;
    if (size < 10 || data[0] != 0x1f || data[1] != 0x8b) {
        return header;
    }
    if (data[2] != 8) {
        header.status = GzipHeaderStatus::NotDeflate;
        return header;
    }
    header.status = GzipHeaderStatus::CutShort; // (until the walk gets through)
    const std::uint8_t flags = data[3];
    std::size_t        at = 10;
    const auto         has = [&](std::size_t n) { return n <= size - at; }; // (at never passes size)
    if ((flags & 0x04) != 0) { // FEXTRA: a two-byte length and that many bytes
        if (!has(2)) {
            return header;
        }
        const std::size_t length = static_cast<std::size_t>(data[at]) | (static_cast<std::size_t>(data[at + 1]) << 8);
        at += 2;
        if (!has(length)) {
            return header;
        }
        at += length;
    }
    for (const std::uint8_t text : {std::uint8_t(0x08), std::uint8_t(0x10)}) { // FNAME, FCOMMENT: each ends in a zero
        if ((flags & text) != 0) {
            while (at < size && data[at] != 0) {
                ++at;
            }
            if (!has(1)) {
                return header;
            }
            ++at;
        }
    }
    if ((flags & 0x02) != 0) { // FHCRC: a two-byte checksum of the header
        if (!has(2)) {
            return header;
        }
        at += 2;
    }
    header.status = GzipHeaderStatus::Ok;
    header.payload = at;
    return header;
}

} // namespace pose

#endif // GZIPHEADER_H
