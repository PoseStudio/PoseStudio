// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figuredocument.cpp
 * @brief Implementation of FigureDocument + the gzip helpers. See figuredocument.h.
 */

#include "figuredocument.h"

#include "gzipheader.h" // readGzipHeader: where the DEFLATE data begins

#include <miniz.h>

#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace pose {

namespace {

// The fallback's first guess where the trailer's size is no help (JSON deflates five- to tenfold).
constexpr std::size_t kInflateFirstGuess = std::size_t(64) << 10;

} // namespace

bool isGzip(const std::vector<uint8_t>& bytes) {
    return bytes.size() >= 2 && bytes[0] == 0x1f && bytes[1] == 0x8b;
}

std::vector<uint8_t> gunzip(const uint8_t* data, std::size_t size) {
    return gunzip(data, size, kGunzipMaxBytes);
}

std::vector<uint8_t> gunzip(const uint8_t* data, std::size_t size, std::size_t maxBytes) {
    // The gzip (RFC 1952) container's header (util/gzipheader.h walks it), then raw-DEFLATE
    // inflate of the payload via miniz. We use miniz's tinfl (raw deflate) rather than its zlib
    // API because the zlib API expects a zlib header, not a gzip one — so the gzip framing is
    // stripped here. A stream is at least 18 bytes: the fixed header's ten and the trailer's eight.
    const GzipHeader header = size < 18 ? GzipHeader{} : readGzipHeader(data, size);
    switch (header.status) {
    case GzipHeaderStatus::Ok:
        break;
    case GzipHeaderStatus::NotGzip:
        throw std::runtime_error("gunzip: not a gzip stream");
    case GzipHeaderStatus::NotDeflate: // CM: only DEFLATE is defined
        throw std::runtime_error("gunzip: unsupported compression method");
    case GzipHeaderStatus::CutShort:
        throw std::runtime_error("gunzip: truncated gzip header");
    }
    const std::size_t pos = header.payload;

    // The remaining bytes are the DEFLATE stream followed by an 8-byte trailer (CRC32 + ISIZE).
    if (pos + 8 > size) {
        throw std::runtime_error("gunzip: no room for gzip trailer");
    }
    const std::size_t deflateSize = size - pos - 8;

    // STRAIGHT INTO THE RESULT, AT THE SIZE THE TRAILER STATES. The trailer's last four bytes are
    // ISIZE: the plain size (mod 2^32). A well-formed stream inflates into a vector of exactly
    // that size in one call. (It used to go through tinfl_decompress_mem_to_heap: a malloc'd
    // buffer doubled from 128 bytes — some twenty reallocations for a figure file — and then
    // copied into the vector: three times the document, transiently, for each of the hundreds of
    // documents of an import, and with NO BOUND on what a stream may inflate to: a few hundred
    // kilobytes of deflated zeros inflate to whatever the machine will commit — on the GUI
    // thread, and once for every file of a folder a script link shows, figureFileKind.)
    const uint8_t*    trailer = data + size - 8;
    const std::size_t stated = static_cast<std::size_t>(trailer[4]) | (static_cast<std::size_t>(trailer[5]) << 8) |
                               (static_cast<std::size_t>(trailer[6]) << 16) |
                               (static_cast<std::size_t>(trailer[7]) << 24);
    if (stated > 0 && stated <= maxBytes) {
        std::vector<uint8_t> out(stated);
        const std::size_t    written =
            tinfl_decompress_mem_to_mem(out.data(), out.size(), data + pos, deflateSize, 0 /*raw deflate*/);
        if (written != TINFL_DECOMPRESS_MEM_TO_MEM_FAILED) {
            out.resize(written); // (a stream that ends short of its stated size is what it holds)
            return out;
        }
        // Failed: a damaged stream — or a trailer that states too little (a second gzip member
        // after the first, a size written wrong). The loop below tells the two apart.
    }

    // THE FALLBACK, for a trailer that is no help (zero, too small, over the limit): inflate into
    // a vector that grows, and stop at the limit — what tinfl_decompress_mem_to_heap does, bounded.
    // So a trailer that states it wrong costs a second pass and never the result, and one that
    // understates is no way round the limit.
    if (maxBytes == 0) {
        throw std::runtime_error("gunzip: nothing may be inflated (a limit of zero bytes)");
    }
    tinfl_decompressor inflator;
    tinfl_init(&inflator);
    std::vector<uint8_t> out(std::min(maxBytes, std::max(kInflateFirstGuess, deflateSize * 4)));
    std::size_t          consumed = 0;
    std::size_t          written = 0;
    for (;;) {
        std::size_t        inAvail = deflateSize - consumed;
        std::size_t        outAvail = out.size() - written;
        const tinfl_status status =
            tinfl_decompress(&inflator, data + pos + consumed, &inAvail, out.data(), out.data() + written,
                             &outAvail, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        consumed += inAvail;
        written += outAvail;
        if (status == TINFL_STATUS_DONE) {
            break;
        }
        if (status != TINFL_STATUS_HAS_MORE_OUTPUT) {
            throw std::runtime_error("gunzip: inflate failed");
        }
        if (out.size() >= maxBytes) {
            throw std::runtime_error("gunzip: the stream inflates to more than the " +
                                     std::to_string(maxBytes >> 20) + " MB allowed");
        }
        out.resize(std::min(maxBytes, out.size() * 2));
    }
    out.resize(written);
    return out;
}

FigureDocument FigureDocument::loadFromBytes(std::vector<uint8_t> bytes, const std::string& sourceName) {
    if (isGzip(bytes)) {
        try {
            bytes = gunzip(bytes.data(), bytes.size());
        } catch (const std::exception& e) {
            // Name the file: a figure import touches hundreds of documents, and a bare
            // "inflate failed" gives no clue which one was corrupt.
            throw std::runtime_error("Failed to decompress figure file '" + sourceName +
                                     "': " + e.what());
        }
    }
    try {
        // The payload is UTF-8 JSON. Parse directly over the byte range.
        nlohmann::json root = nlohmann::json::parse(bytes.begin(), bytes.end());
        return FigureDocument(std::move(root));
    } catch (const nlohmann::json::exception& e) {
        throw std::runtime_error("Failed to parse figure file '" + sourceName + "': " + e.what());
    }
}

std::vector<uint8_t> readFileBytes(const std::string& path) {
    // One sized read, not an istreambuf_iterator: the iterator pulls a character at a time through
    // virtual calls, which was measurable across the hundreds of files a figure import touches.
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        throw std::runtime_error("Cannot open figure file: " + path);
    }
    const std::streamoff size = file.tellg();
    if (size <= 0) {
        throw std::runtime_error("Figure file is empty: " + path);
    }
    std::vector<uint8_t> bytes(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), size)) {
        throw std::runtime_error("Cannot read figure file: " + path);
    }
    return bytes;
}

FigureDocument FigureDocument::loadFromFile(const std::string& path) {
    return loadFromBytes(readFileBytes(path), path);
}

} // namespace pose
