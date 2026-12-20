// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file gzipinflate.cpp
 * @brief The bounded gzip inflate. See gzipinflate.h.
 */

#include "gzipinflate.h"

#include "gzipheader.h" // readGzipHeader: where the DEFLATE data begins

#include <miniz.h>

#include <algorithm>
#include <stdexcept>

namespace pose {

struct GzipInflater::Decoder {
    tinfl_decompressor state;
};

GzipInflater::GzipInflater(const std::uint8_t* data, std::size_t size) : m_decoder(std::make_unique<Decoder>()) {
    // The container (RFC 1952): a header (util/gzipheader.h walks it — the fixed ten bytes, then
    // the optional fields its flags name), the raw DEFLATE payload, and an eight-byte trailer
    // (CRC-32, size). So a stream is at least 18 bytes.
    const GzipHeader header = size < 18 ? GzipHeader{} : readGzipHeader(data, size);
    switch (header.status) {
    case GzipHeaderStatus::Ok:
        break;
    case GzipHeaderStatus::NotGzip:
        throw std::runtime_error("not a gzip stream");
    case GzipHeaderStatus::NotDeflate: // (only DEFLATE is defined)
        throw std::runtime_error("the gzip stream uses a compression method that is not DEFLATE");
    case GzipHeaderStatus::CutShort:
        throw std::runtime_error("the gzip stream's header is cut short");
    }
    const std::size_t at = header.payload;
    if (size - at < 8) { // the trailer
        throw std::runtime_error("the gzip stream's header is cut short");
    }
    m_data = data + at;
    m_size = size - at - 8;
    tinfl_init(&m_decoder->state);
}

GzipInflater::~GzipInflater() = default;

bool GzipInflater::inflateTo(std::vector<std::uint8_t>& out, std::size_t wanted) {
    std::size_t have = out.size();
    while (!m_ended && have < wanted) {
        // Room for the next piece: all that is wanted when that is what a stream of this size
        // commonly holds (packed splat data inflates to less than four times its size: one
        // allocation, nothing copied), else twice what there is — a stream that turns out to be
        // a run of zeros is paid for as it is inflated, never in advance.
        const std::size_t step = std::max<std::size_t>({have * 2, m_size * 4, std::size_t(64) * 1024});
        out.resize(std::min(wanted, step));
        std::size_t        taken = m_size - m_consumed;
        std::size_t        made = out.size() - have;
        const tinfl_status status = tinfl_decompress(&m_decoder->state, m_data + m_consumed, &taken, out.data(), out.data() + have, &made,
                                                     TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        m_consumed += taken;
        have += made;
        if (status == TINFL_STATUS_DONE) {
            m_ended = true;
        } else if (status != TINFL_STATUS_HAS_MORE_OUTPUT) {
            // (A stream that wants input it has not got, or is no DEFLATE data at all.)
            out.resize(have);
            throw std::runtime_error("the compressed (gzip) stream is damaged or cut short");
        }
    }
    out.resize(have);
    return m_ended;
}

} // namespace pose
