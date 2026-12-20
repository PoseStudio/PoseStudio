// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file checks.h
 * @brief What the import check's groups share (PoseStudioImportCheck, check_import.cpp): the
 *        pass / fail counter, the folder the run writes its files into, and the small writers
 *        the generated files are made with.
 *
 * Every file a check reads is MADE by the check, into one folder per run under the OS temp
 * folder (a checktool::TempDir of main()'s: removed at the end unless POSESTUDIO_IMPORTCHECK_KEEP
 * is set — how a failing case's file is looked at). One group a file: check_obj.cpp (the OBJ reader), check_gltf.cpp (glTF /
 * GLB / VRM), check_splat.cpp (PLY / .splat / .spz), check_rigged.cpp (what the rigged readers
 * share, the texture finder, the USD and FBX readers), check_meshes.cpp (the mesh repairs, the
 * occlusion bake, the material helpers).
 */

#ifndef IMPORTCHECK_CHECKS_H
#define IMPORTCHECK_CHECKS_H

#include "checktool.h"

#include <cstdint>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

namespace importcheck {

/// One check: prints PASS or FAIL with its name and counts it (checktool.h).
using checktool::check;

/// A check that @p got lies within @p tolerance of @p want; a failure prints the two numbers.
void checkNear(double got, double want, double tolerance, const std::string& name);

/// Counts a check that failed for the reason given (a file that should have been read was refused).
void fail(const std::string& name, const std::string& why);

/// A check that @p read REFUSES its input: it must throw a std::exception whose message contains
/// @p needle (a few words of the message the user is to see). Anything else — no exception, or
/// another message — fails, and prints what happened instead. A crash is not caught: that is the
/// point of running these.
template <class Read>
void checkRefused(Read&& read, const char* needle, const std::string& name) {
    try {
        read();
    } catch (const std::exception& e) {
        const bool said = std::string(e.what()).find(needle) != std::string::npos;
        if (said) {
            check(true, name);
        } else {
            fail(name, std::string("refused with another message: ") + e.what());
        }
        return;
    }
    fail(name, "was read without a complaint");
}

/// The folder this run writes into: main() makes it (a checktool::TempDir) and names it here
/// before the first group runs.
void setWorkFolder(const std::filesystem::path& folder);
const std::filesystem::path& workFolder();

/// Writes @p text / @p bytes as the file @p relative under the run's folder (its folders made),
/// byte for byte, and returns the file's path as the readers take one.
std::string writeText(const std::string& relative, const std::string& text);
std::string writeBytes(const std::string& relative, const std::vector<std::uint8_t>& bytes);

/// @p bytes as base64 text (for a glTF buffer or image written as a data URI).
std::string base64(const std::vector<std::uint8_t>& bytes);

/// Appends a value's bytes, little-endian as every format here stores them.
void putU8(std::vector<std::uint8_t>& out, std::uint8_t v);
void putU16(std::vector<std::uint8_t>& out, std::uint16_t v);
void putU32(std::vector<std::uint8_t>& out, std::uint32_t v);
void putF32(std::vector<std::uint8_t>& out, float v);

/// The bytes of a (tiny, valid) PNG picture: one opaque pixel. The readers hand an image on
/// undecoded, so what matters is that the bytes arrive whole.
std::vector<std::uint8_t> tinyPng();

// ---- the groups ---------------------------------------------------------------------------------

void checkObj();    // check_obj.cpp
void checkGltf();   // check_gltf.cpp
void checkSplats(); // check_splat.cpp
void checkRigged(); // check_rigged.cpp
void checkMeshes(); // check_meshes.cpp

} // namespace importcheck

#endif // IMPORTCHECK_CHECKS_H
