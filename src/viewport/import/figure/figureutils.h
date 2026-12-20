// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figureutils.h
 * @brief Shared JSON / URI / path helpers for the native figure importer (import/figure/).
 *
 * Every parser in this folder walks the same few conventions of the scene format — array blocks
 * written as {"count":N,"values":[...]} or bare, channel objects carrying a dialed `current_value`
 * over a default `value`, channel references of the form "[Scope:][file]#id[?property]", and the
 * geometry/modifier library lookups — and each used to carry a private copy (five valuesArray()s,
 * two percent-decoders, three channel-reference splitters that agreed on real content and differed
 * on corner cases). They live here ONCE so a fix lands everywhere and the parsers read the same
 * way. Two things a newcomer must not "fix":
 *
 *  - The channel readers come in TWO deliberate flavours, documented side by side below: the
 *    "current wins" readers (channelScalar/channelBool/channelColor) for DIALED values
 *    — a material color, a morph weight — and the "rest wins" reader (restVec3Channels) for BIND
 *    transforms, where a scene's current_value is the posed state and the bind must come from rest.
 *  - parseChannelRef() returns BOTH the raw and the percent-decoded id, and AN ID IS COMPARED
 *    DECODED: a reference writes it percent-encoded ("#Some%20Character%20Body"), the file that
 *    defines it writes it plain ("id": "Some Character Body"). The morph resolver compared raw
 *    with raw until 2026-11-10 — and looked a modifier up in its file by the raw spelling, so a
 *    control whose id has a space in it was never found, its formulas never walked, and the
 *    character it stands for imported as the base figure (a third of one library's morphs have
 *    such ids). rawKey is for a caller that must hand the reference on as written.
 *
 * Pure std + GLM + nlohmann — no Qt, no Vulkan.
 */

#ifndef FIGUREUTILS_H
#define FIGUREUTILS_H

#include <glm/glm.hpp>

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pose {

/// A channel reference / channel-driver URL split into its parts. The written form is
/// "[Scope:][file]#id[?property]" — e.g. "lForeArm:/data/…/base.dsf#lForeArm?rotation/y",
/// "figure:#Some%20Character%20Body%201?value", "/data/…/x.dsf#FBMHeavy".
struct ChannelRef {
    std::string scope;      ///< The "Name:" alias prefix, without the colon (empty if none).
    std::string fileUrl;    ///< Scope-stripped "[file]#id" (everything before '?') — what the resolver loads.
    std::string rawKey;     ///< The id after '#' (the whole fileUrl if it has no '#'), URL-encoded as written.
    std::string decodedKey; ///< rawKey percent-decoded ("Some%20Body" -> "Some Body").
    std::string property;   ///< The part after '?' ("value", "rotation/y", "scale/general"), or empty.
};

/// Splits @p ref per the ChannelRef layout. The scope is stripped only when its colon precedes any
/// '/' and any '#', so a colon inside a path or fragment ("/data/x.dsf#Some:Channel",
/// "#Some:Channel") is never mistaken for a scope separator. Never throws; malformed input just
/// leaves the parts it can't find empty.
ChannelRef parseChannelRef(const std::string& ref);

/// Percent-decodes a URL-encoded string ("My%20Figures" -> "My Figures"). Invalid escapes are kept
/// literally; '+' is left as-is (the figure format encodes spaces as %20, not '+').
std::string urlDecode(const std::string& s);

/// The id a plain reference names — what follows its '#', percent-decoded: "#Some%20Hair" and
/// "/data/x.dsf#Some%20Hair" both give "Some Hair" (a reference with no '#' is taken to be the id
/// itself). A bone's `parent`, a skin joint's `node`, a material's base `url`, a scene entry's
/// `geometry` are all compared with a file's own "id" fields through this: AN ID IS COMPARED
/// DECODED (see the file comment), and each of those sites once compared it as written.
std::string referencedId(const std::string& reference);

/// 'x' / 'y' / 'z' -> 0 / 1 / 2, anything else -1: the axis a property's trailing letter names
/// ("rotation/x", "center_point/y").
int axisIndex(char letter);

/// @p s with its ASCII capitals lowered — A-Z only, every other byte (a UTF-8 sequence's
/// included) as it is, whatever the process locale: util/asciilower.h's asciiLower, under the
/// name this folder's parsers have always called it by. What ids, file names and extensions are
/// compared by.
std::string toLowerAscii(std::string s);

/// The parent directory of @p path (std::filesystem semantics; empty for a bare file name).
std::string directoryOf(const std::string& path);

/// The element array of a format array block: {"count":N,"values":[...]} yields its "values", a
/// bare array yields itself. (A few blocks, e.g. polygon_vertex_indices, are written bare.)
const nlohmann::json& valuesArray(const nlohmann::json& node);

/// Nested-object navigation returning nullptr anywhere along a miss (a null @p node, or no @p key).
/// Note it only FINDS: the result may be any JSON type — check is_object()/is_string() before
/// calling value()/get() on it (both throw on the wrong type).
const nlohmann::json* childOf(const nlohmann::json* node, const char* key);

// --- Tolerant field readers --------------------------------------------------------------------
// nlohmann's value("key", fallback) THROWS on a value that is no object, and on a key that holds
// another type than the fallback's. These files are machine-written and nearly always well
// typed — which is why the one that is not must cost the field it is wrong in, never the import
// (a third-party morph with "formulas": [null] once could abort a whole character). Each reader
// returns its fallback for a non-object, a missing key, and a value of another type; on a
// well-typed file it is value() exactly.

/// The string at @p key of @p object.
std::string stringOf(const nlohmann::json& object, const char* key,
                     const std::string& fallback = std::string());

/// The boolean at @p key of @p object (a number counts as "not zero": a switch written 0 / 1).
bool boolOf(const nlohmann::json& object, const char* key, bool fallback);

/// The number at @p key of @p object, as a float / as an int. A boolean reads as 0 / 1: a channel
/// that is a switch writes its value as true / false.
float floatOf(const nlohmann::json& object, const char* key, float fallback);
int   intOf(const nlohmann::json& object, const char* key, int fallback);

/// The number at @p key of @p object in double precision — a channel field may also be written
/// as a boolean (a switch), read as 0 / 1 — into @p out. False, and @p out untouched, when the
/// field is absent or anything else.
bool numberOf(const nlohmann::json& object, const char* key, double& out);

/// A channel's OWN DEFAULT — what it is where no preset dials it — from the channel object of
/// the file that DEFINES it: its `value`, else (a file that writes only that) its
/// `current_value`; a switch's true / false as 1 / 0. False, and @p out untouched, where it
/// states neither. The "rest wins" order of restVec3Channels, and the inverse of the dialed
/// readers below: the morph walk and the corrective scan's gates both ask what a channel is
/// when nothing sets it (the gate read `value` alone until 2026-12-01).
bool channelDefault(const nlohmann::json& channel, double& out);

/// The geometry_library entry named @p fragment in @p doc, else the FIRST entry (also when
/// @p fragment is empty); nullptr if the document carries no geometry.
const nlohmann::json* findGeometryEntry(const nlohmann::json& doc, const std::string& fragment);

/// The vertex count of @p doc's first geometry_library entry — its "vertices.count" when written,
/// else the length of its values array; 0 if the document carries no geometry. Cheap: it never
/// reads the vertices themselves (used to test two cages for topology compatibility).
std::size_t geometryVertexCount(const nlohmann::json& doc);

/// The modifier_library entry whose "id" equals @p id, or nullptr. @p id is the id as the file
/// writes it — a reference's DECODED key, never its percent-encoded spelling.
const nlohmann::json* findModifierById(const nlohmann::json& doc, const std::string& id);

/// The modifier whose morph a reference to @p fragment applies: the entry whose "id" equals
/// @p fragment (the decoded id), if it carries a "morph". nullptr if that entry is a control with
/// none, and nullptr if the file defines no such entry — never some other entry's morph.
const nlohmann::json* findMorphModifier(const nlohmann::json& doc, const std::string& fragment);

// --- Channel readers ---------------------------------------------------------------------------
// A channel object carries the channel default in "value" and the DIALED state in "current_value".
// For everything a preset dials — material colors and scalars, morph weights, enable flags — the
// dialed value must win: reading "value" alone once rendered every zone with the 0.75-grey channel
// default (textures ~25% too dark) and drew black-dialed pupils as bright dots. These readers try
// "current_value" first, then "value", then the fallback.

/// The channel's scalar as float ("current_value", else "value"), else @p fallback.
float channelScalar(const nlohmann::json& channel, float fallback);

/// The channel's boolean ("current_value", else "value"; numbers are tolerated as != 0), else
/// @p fallback.
bool channelBool(const nlohmann::json& channel, bool fallback);

/// An RGB triple out of a JSON array of three numbers or more ([r, g, b, …]) into @p out; false,
/// and @p out untouched, for anything else. The one reading of a color VALUE — a channel's
/// (channelColor) and a hierarchical preset track's key (scenematerials).
bool rgbOf(const nlohmann::json& value, glm::vec3& out);

/// Reads a float_color channel's RGB ("current_value", else "value") into @p out; false (and
/// @p out untouched) when the channel carries neither as an array of three numbers or more.
bool channelColor(const nlohmann::json& channel, glm::vec3& out);

// --- A channel's MAP ---------------------------------------------------------------------------
// A material channel carries its texture in one of two fields, and a hierarchical preset's tracks
// set either: "image_file", a path, or "image", an entry of the document's image_library. The
// library forms are what real content was found to write (a run over a whole content library,
// 2026-11-19, for the shader presets; the figure's own material reader knew the index alone and
// read its entry's first layer only — a character whose skin was named by "#id" imported
// untextured, in silence, until 2026-12-01).

/// The image an `image_file` / `image` VALUE names — a channel's field, or a track's key — as the
/// URI the file wrote; "" for none:
///   - a string that begins with '#': the entry of @p imageLibrary it names, by the entry's id or
///     its name (the reference spells it percent-encoded, the library plain);
///   - any other string: the URI itself;
///   - an integer: the entry at that index (negative, or past the end: none);
///   - anything else — null is the usual "no map" — none.
/// Of a library entry the FIRST LAYER THAT IS AN IMAGE is read: an entry may layer several
/// images, and a layer may be a flat color, which names no file. (The layers are not composed:
/// a layered entry imports as its first image.) @p layers (optional) receives how many layers
/// the entry has — 1 for a plain URI, 0 for none.
std::string imageValueUri(const nlohmann::json& value, const nlohmann::json& imageLibrary, int* layers = nullptr);

/// A channel's map: its "image_file" where that is a path (a string that is not empty), else its
/// "image" — each read by imageValueUri. Empty where the channel carries no map.
std::string channelImageUri(const nlohmann::json& channel, const nlohmann::json& imageLibrary);

/// Reads an array of three channel_float objects ([{id:x,value:..},{id:y,..},{id:z,..}]) into a
/// vec3 taking each channel's "value" (its REST value) and only falling back to "current_value".
/// This is the deliberate INVERSE of the readers above: these are rest transforms — center/end
/// points, rest orientation — where a scene's dialed current_value is the POSED state, and the
/// bind must come from the rest state. Missing/non-array input yields zeros.
glm::vec3 restVec3Channels(const nlohmann::json& arr);

} // namespace pose

#endif // FIGUREUTILS_H
