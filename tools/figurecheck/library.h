// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file library.h
 * @brief The figure check's synthetic content library: what writes it, and the JSON builders the
 *        checks reuse for the presets and files that are their own.
 *
 * The real thing — a figure, its morphs, its characters — is vendor content and lives outside
 * the repository. The checks (check_figure.cpp) run the importer on a library written here, in
 * the format's own layout: one base figure (a box of eight vertices, two material zones, three
 * bones), the morph files a character is made of, a follower, a corrective pack, variant
 * figures. Every id that CAN have a space in it has one: that is the first thing real content
 * does that a reader written against tidy ids gets wrong.
 *
 * library.cpp holds the writers (writeLibrary and its parts); the small builders declared here
 * — a bone, a dial, a driver formula, a preset — are what a check composes a file of its own
 * from.
 */

#ifndef FIGURECHECK_LIBRARY_H
#define FIGURECHECK_LIBRARY_H

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace figurecheck {

namespace fs = std::filesystem;
using nlohmann::json;

/// The folder (as a reference spells it) the synthetic figure's morph files lie under.
inline const char* const kMorphs = "/data/Maker/Figure/Morphs/Maker";
/// The character of the synthetic library: the folder her morphs lie in.
inline const std::string character = "Some Character";

// ---- files ----

/// Writes @p document to @p path. A write that fails is a FAILED CHECK (checktool::writeFile).
void writeJson(const fs::path& path, const json& document);
/// A gzip stream of @p text — how the format's files are usually stored. @p statedSize, where it
/// is not negative, is written in the trailer in place of the text's real size.
std::vector<std::uint8_t> gzipOf(const std::string& text, long long statedSize = -1);
/// Writes @p document gzip-compressed (see gzipOf for @p statedSize).
void writeGzipJson(const fs::path& path, const json& document, long long statedSize = -1);
/// "Some Character Head" -> "Some%20Character%20Head", as a reference spells it.
std::string encoded(const std::string& id);

// ---- the builders (library.cpp says what each makes) ----

json bone(const std::string& id, const std::string& type, const std::string& parent, double y);
json baseFigure();
json push(const std::string& url);
json push(double value);
json drives(const std::string& driverId, const std::string& output, double factor, const std::string& stage = std::string());
std::string valueOf(const std::string& folder, const std::string& file, const std::string& id);
json dial(const std::string& folder, const std::string& file, const std::string& id, double value, const std::string& parent = "Figure");
json figureNode();
json preset(json nodes, json modifiers);

// ---- the library ----

/// The whole synthetic library under @p library (a content root: it holds "data").
void writeLibrary(const fs::path& library);
/// The presets more than one check reads (each check writes the ones that are its own).
void writeSharedPresets(const fs::path& presets);

} // namespace figurecheck

#endif // FIGURECHECK_LIBRARY_H
