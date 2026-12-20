// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file textfile.h
 * @brief How the Qt-free scene codecs open and SAVE a text file: a path given as UTF-8, and a
 *        save that replaces the file in one step or leaves it as it was (pure std, header-only).
 *
 * WHERE IT FITS: the `.pose` codec (posefile.cpp) and the `.pss` project codec (projectfile.cpp)
 * read and write files themselves — they are the two formats of scene/ whose codecs own their
 * file I/O (the `.psm` material file is a TEXT codec, and the window writes its bytes through
 * Qt). Both go through the two functions here.
 *
 * A PATH IS UTF-8. The Qt layer hands the core `QString::toStdString()`, which is UTF-8; a
 * `std::ifstream(std::string)` on Windows reads those bytes in the PROCESS's code page, which is
 * UTF-8 only for an executable that embeds the application's manifest — the application itself,
 * on Windows 10 1903 and later; not a test tool, not an older system. utf8Path() makes the
 * std::filesystem::path the streams then open by its native (wide) name, so a project in a
 * folder with any name opens the same everywhere.
 *
 * A SAVE NEVER COSTS THE FILE THAT WAS THERE. Opening a file for writing empties it, and a
 * stream's state read before it is flushed says nothing about the bytes still in its buffer: a
 * save to a full disk, or to a drive that has gone, emptied the last good project and reported
 * success. writeTextFileSafely() writes a sibling temporary file, flushes and closes it, checks
 * that all of it was written, and only then renames it over the target — one step that
 * replaces an existing file on every platform — so the target holds either the whole new text
 * or what it held before.
 */

#ifndef TEXTFILE_H
#define TEXTFILE_H

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>
#include <thread>

namespace pose {

/// The path @p utf8 names, as the standard streams open it by its native name (see the file
/// comment). The identity on a system whose paths are bytes.
inline std::filesystem::path utf8Path(const std::string& utf8) {
    return std::filesystem::u8path(utf8);
}

namespace textfile_detail {

/// How a write ended: the file holds the whole text; the file could not even be opened (nothing
/// was made or changed); or it was opened — and so emptied — and the text did not all arrive.
enum class Outcome { Written, NotOpened, Failed };

/// @p text into @p file, in text mode. Written only when the stream took every byte and closed
/// without an error: the state is read AFTER the flush and the close — before them it says
/// nothing of what is still in the buffer.
inline Outcome writeAll(const std::filesystem::path& file, const std::string& text) {
    std::ofstream out(file);
    if (!out) {
        return Outcome::NotOpened;
    }
    out << text;
    out.flush();
    out.close();
    return out.fail() ? Outcome::Failed : Outcome::Written;
}

} // namespace textfile_detail

/// Saves @p text as the file @p utf8Path names — in TEXT mode, as a stream opened on the path
/// itself would write it — and returns true only when the file holds the whole of @p text.
///
/// The text goes to a temporary file beside the target first (`<name>.saving-<8 hex digits>`:
/// the same volume, so the rename is one step; a name of this save's own, so no file of the
/// user's is overwritten by it) and is renamed over the target once it is all written. So a save
/// that CANNOT BE WRITTEN — no room on the disk, a drive that has gone — returns false and
/// leaves the target exactly as it was; the temporary file is removed.
///
/// Two cases are left to the old way — the text written INTO the target, with the same check
/// of the flush and the close — so that a save which worked before this function existed still
/// works: (1) the temporary file cannot be MADE (a folder that lets its files be changed but no
/// new one be added; a target whose name is at the system's length limit, which the longer
/// temporary name passes); (2) the rename is REFUSED though the temporary file is whole —
/// another program holds the target open without allowing it to be replaced (a sync client, a
/// virus scanner, a preview), where it would still allow it to be written in place; the rename
/// is tried a few times over a tenth of a second first. Those two paths alone can leave a
/// damaged file behind, and only if the write then fails half way.
///
/// What a rename over a file cannot keep is the old file's own identity: a link is replaced by
/// a plain file, and the new file has a new file's permissions.
inline bool writeTextFileSafely(const std::string& utf8Path, const std::string& text) {
    namespace fs = std::filesystem;
    using textfile_detail::Outcome;
    using textfile_detail::writeAll;
    const fs::path target = fs::u8path(utf8Path);
    if (target.empty()) {
        return false;
    }
    char suffix[32];
    std::random_device random;
    std::snprintf(suffix, sizeof(suffix), ".saving-%08x", static_cast<unsigned>(random()));
    fs::path temporary = target;
    temporary += suffix;

    std::error_code ignored;
    switch (writeAll(temporary, text)) {
    case Outcome::Failed:
        fs::remove(temporary, ignored);
        return false; // (the target is as it was)
    case Outcome::NotOpened:
        // No temporary file here: in place, or not at all (a folder that is not there, or a
        // folder of the target's own name, cannot be opened either).
        return writeAll(target, text) == Outcome::Written;
    case Outcome::Written:
        break;
    }
    std::error_code failed;
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (attempt > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        failed.clear();
        fs::rename(temporary, target, failed);
        if (!failed) {
            return true;
        }
    }
    fs::remove(temporary, ignored);
    // The rename was refused. A target that is no regular file (a folder of that name) is not to
    // be written into; a file another program holds is, in place (above).
    if (!fs::is_regular_file(target, ignored)) {
        return false;
    }
    return writeAll(target, text) == Outcome::Written;
}

} // namespace pose

#endif // TEXTFILE_H
