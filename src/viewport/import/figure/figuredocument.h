// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figuredocument.h
 * @brief Loads one native figure scene file (.duf/.dsf) into a parsed JSON tree.
 *
 * The native figure scene format is JSON, stored either as plain UTF-8 or gzip-compressed. This is
 * the lowest layer of the figure importer (import/figure/): it reads the file, transparently
 * inflates it if gzipped, and parses it. Everything above it (geometry/uv/node/skin/morph/material
 * parsers) works against the resulting nlohmann::json tree. Pure std + miniz + nlohmann — no Qt,
 * no Vulkan — so it stays trivially testable, like the rest of the import/ core.
 */

#ifndef FIGUREDOCUMENT_H
#define FIGUREDOCUMENT_H

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace pose {

/// True if @p bytes begins with the gzip magic (1f 8b). Cheap header sniff, not a full validation.
bool isGzip(const std::vector<uint8_t>& bytes);

/// The most one gzip stream may inflate to through gunzip(data, size): a gigabyte. A base figure's
/// file is tens of megabytes of JSON and a compressed splat scene a few hundred; a hostile stream
/// of a few hundred kilobytes, on the other hand, inflates to whatever the machine will commit.
constexpr std::size_t kGunzipMaxBytes = std::size_t(1) << 30;

/// Inflates a gzip stream to its decompressed bytes. Parses the gzip container (header flags +
/// trailer) and raw-inflates the DEFLATE payload via miniz, straight into the returned vector at
/// the size the trailer states (a trailer that states it wrong costs a second pass, never the
/// result). Throws std::runtime_error if @p data is not a well-formed gzip stream, inflation
/// fails, or the stream inflates to more than kGunzipMaxBytes. The trailer's CRC-32 is not
/// compared. Shared with the shader-preset and `.spz` readers.
std::vector<uint8_t> gunzip(const uint8_t* data, std::size_t size);

/// The same with the limit given: a stream that inflates to more than @p maxBytes is refused,
/// whatever its trailer states.
std::vector<uint8_t> gunzip(const uint8_t* data, std::size_t size, std::size_t maxBytes);

/// The whole of the file at @p path as it lies on disk (still gzip-compressed if it is). Throws
/// std::runtime_error naming @p path when the file cannot be opened, is empty, or cannot be read.
/// For a caller that wants the bytes BEFORE the parse — the corrective scan's text prefilter;
/// everyone else uses FigureDocument::loadFromFile.
std::vector<uint8_t> readFileBytes(const std::string& path);

/**
 * @class FigureDocument
 * @brief A parsed figure scene file: its JSON root, plus the load pipeline that produced it.
 */
class FigureDocument {
public:
    /// Reads @p path, gzip-inflating it if needed, and parses the JSON. Throws std::runtime_error on
    /// IO, decompression, or JSON-parse failure (the message names @p path).
    static FigureDocument loadFromFile(const std::string& path);

    /// Parses an in-memory buffer (already-decompressed or gzip; auto-detected). @p sourceName is
    /// only used to contextualise error messages. Throws std::runtime_error on failure.
    static FigureDocument loadFromBytes(std::vector<uint8_t> bytes, const std::string& sourceName);

    /// The parsed JSON tree (asset_info, geometry_library, node_library, modifier_library, scene, …).
    const nlohmann::json& root() const { return m_root; }

private:
    explicit FigureDocument(nlohmann::json root) : m_root(std::move(root)) {}

    nlohmann::json m_root;
};

} // namespace pose

#endif // FIGUREDOCUMENT_H
