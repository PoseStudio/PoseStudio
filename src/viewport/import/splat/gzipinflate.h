// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file gzipinflate.h
 * @brief A gzip stream inflated only AS FAR AS ITS CALLER ASKS — for a file whose own header
 *        says how many bytes it holds (an `.spz`). Qt-free (std + miniz).
 *
 * DEFLATE packs a run of one byte a thousandfold, so the size of what a compressed file inflates
 * to is the FILE's word, not its length's: fifty megabytes of packed zeros ask for fifty
 * gigabytes. Inflating a stream whole before looking at it (figuredocument.h's gunzip, right
 * for the native figure files it was written for: text of a few megabytes) lets a damaged or
 * hostile file take the machine's memory first. Here the caller inflates the first bytes, reads
 * from them how much a sound file holds, and inflates exactly that much: the stream is never
 * followed past it, and what was inflated is never copied.
 */

#ifndef GZIPINFLATE_H
#define GZIPINFLATE_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace pose {

/// ONE gzip stream (RFC 1952: a header, a raw DEFLATE payload, a CRC-32 and a size) being
/// inflated, piece by piece, into a buffer of the caller's. The bytes handed to the constructor
/// are BORROWED and must outlive the inflater.
class GzipInflater {
public:
    /// Reads the container's header. Throws std::runtime_error for bytes that are no gzip stream
    /// (too short, another magic number, a compression method other than DEFLATE, a header that
    /// runs past the end).
    GzipInflater(const std::uint8_t* data, std::size_t size);
    ~GzipInflater();
    GzipInflater(const GzipInflater&) = delete;
    GzipInflater& operator=(const GzipInflater&) = delete;

    /// Inflates on until @p out holds @p wanted bytes or the stream ends, whichever comes first.
    /// @p out must be the buffer the earlier calls filled, untouched (the first call: empty); it
    /// is left holding exactly what has been inflated so far, and never more than @p wanted.
    /// Returns true once the stream has ENDED. Throws std::runtime_error for a payload that is
    /// no DEFLATE data or stops in the middle.
    bool inflateTo(std::vector<std::uint8_t>& out, std::size_t wanted);

    /// The size of the compressed payload. No DEFLATE stream inflates to more than kMaxRatio
    /// times its own size, so a header that claims more is wrong — which a caller can say before
    /// it inflates anything.
    std::size_t compressedSize() const { return m_size; }
    static constexpr std::size_t kMaxRatio = 1032;

private:
    struct Decoder; ///< miniz's inflate state (kept out of this header)

    const std::uint8_t*      m_data = nullptr; ///< the DEFLATE payload
    std::size_t              m_size = 0;
    std::size_t              m_consumed = 0;   ///< how much of it has been read
    bool                     m_ended = false;
    std::unique_ptr<Decoder> m_decoder;
};

} // namespace pose

#endif // GZIPINFLATE_H
