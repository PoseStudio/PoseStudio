// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file texturefinder.cpp
 * @brief The texture file search. See texturefinder.h. (The FBX reader's, moved to
 *        import/rigged/ on 2026-11-04 when the glTF and USD readers came, and here on 2026-12-01
 *        so that the OBJ reader can use it too.)
 */

#include "texturefinder.h"

#include "asciilower.h"

#include <system_error>

namespace pose {

namespace fs = std::filesystem;

namespace {

/// True for the file extensions the texture finder's index takes as images.
bool isImageFile(const fs::path& p) {
    static const char* const kExt[] = {".png", ".jpg", ".jpeg", ".tga", ".bmp", ".tif", ".tiff", ".webp", ".exr", ".hdr", ".dds", ".psd", ".gif"};
    const std::string ext = asciiLower(p.extension().string());
    for (const char* e : kExt) {
        if (ext == e) {
            return true;
        }
    }
    return false;
}

/// The file-name part of a path as a MODEL FILE spells it. An FBX names its textures by its
/// author's paths — Windows ones as often as not — and std::filesystem splits a path by the
/// host's rules: elsewhere `C:\maps\skin.png` would be one long name, so what follows the last
/// backslash is taken there too (on Windows there is none left).
std::string fileNameOf(const std::string& candidate) {
    std::string name = fs::path(candidate).filename().string();
    if (const std::size_t slash = name.find_last_of('\\'); slash != std::string::npos) {
        name = name.substr(slash + 1);
    }
    return name;
}

/// A path on a network share or in a device namespace, as a model file may spell one:
/// "\\host\share\...", "//host/share/...", "\\?\...", "\\.\...".
bool isRemoteOrDevice(const std::string& candidate) {
    const auto slash = [](char c) { return c == '\\' || c == '/'; };
    return candidate.size() >= 2 && slash(candidate[0]) && slash(candidate[1]);
}

/// Whether two paths have the same root name (the drive, or the host of a share), whatever the
/// case and the slashes either is written with.
bool sameRootName(const fs::path& a, const fs::path& b) {
    return asciiLower(a.root_name().generic_string()) == asciiLower(b.root_name().generic_string());
}

} // namespace

// ---- TextureFinder ----------------------------------------------------------------------------

TextureSource TextureFinder::resolve(const std::vector<std::string>& candidates, TextureSearchReport* info, const std::string& shown) {
    // ASKED BEFORE: a reader asks once per material slot per mesh part, and a model's parts
    // share their textures — the same question came a hundred times for a hundred parts, each
    // with its file-system probes. The answer is kept; a repeat counts as the first did (a
    // found file, or a miss — whose note was written the first time).
    std::string key = shown;
    for (const std::string& c : candidates) {
        key += '\n';
        key += c;
    }
    if (const auto known = m_resolved.find(key); known != m_resolved.end()) {
        if (info != nullptr) {
            ++(known->second.path.empty() ? info->missingTextures : info->externalTextures);
        }
        return known->second;
    }
    TextureSource& out = m_resolved[key]; // (empty: a miss, unless a pass below finds the file)
    out = search(candidates, info);
    if (out.path.empty() && info != nullptr) {
        ++info->missingTextures;
        if (m_missingNoted.insert(shown).second && m_missingNoted.size() <= 8) {
            info->notes.push_back("texture not found: " + shown);
        }
    }
    return out;
}

TextureSource TextureFinder::search(const std::vector<std::string>& candidates, TextureSearchReport* info) {
    std::error_code ec;
    for (const std::string& c : candidates) {
        if (c.empty()) {
            continue;
        }
        const fs::path p(c);
        if (p.is_absolute()) {
            // AS WRITTEN, and only so (joined to the model's folder an absolute path is itself
            // again: it was tested three times). A MODEL FILE MUST NOT MAKE THIS MACHINE CALL ON
            // ANOTHER: a path on a network share, or in a device namespace, is opened only when
            // the model itself lies under the same root — a file double-clicked in a library
            // could otherwise send the user's credentials to a host of its author's choosing
            // (and a studio file that names a server this machine cannot reach held the import
            // for the connection's timeout, once per texture slot). The script-link reader's
            // rule (assets/assetscriptlink.cpp). Such a path still gives its file NAME to the
            // passes below, so the textures lying beside the model are found as before.
            if ((!isRemoteOrDevice(c) || sameRootName(p, m_dir)) && fs::is_regular_file(p, ec)) {
                return found(p, info);
            }
            continue;
        }
        const fs::path rel = m_dir / p;
        if (fs::is_regular_file(rel, ec)) {
            return found(rel, info);
        }
        // (... or against the folder ABOVE the file's: exports keep "textures/" beside a
        // "formats/" folder, and write the path relative to the project.)
        const fs::path above = m_dir.parent_path() / p;
        if (!m_dir.parent_path().empty() && fs::is_regular_file(above, ec)) {
            return found(above, info);
        }
    }
    // By NAME: beside the model first — one folder's listing, where the walk below would have to
    // list the whole tree under the model's folder to find the file that lies next to it.
    for (const std::string& c : candidates) {
        const std::string name = asciiLower(fileNameOf(c));
        if (name.empty()) {
            continue;
        }
        indexBeside();
        const auto it = m_beside.find(name);
        if (it != m_beside.end()) {
            return found(it->second, info);
        }
    }
    for (const std::string& c : candidates) {
        const std::string name = asciiLower(fileNameOf(c));
        if (name.empty()) {
            continue;
        }
        index(info);
        const auto it = m_byName.find(name);
        if (it != m_byName.end()) {
            return found(it->second, info);
        }
    }
    return TextureSource();
}

std::shared_ptr<const std::vector<uint8_t>> TextureFinder::embedded(const uint8_t* bytes, std::size_t size) {
    auto& kept = m_embedded[{bytes, size}];
    if (!kept) {
        kept = std::make_shared<const std::vector<uint8_t>>(bytes, bytes + size);
    }
    return kept;
}

std::shared_ptr<const std::vector<uint8_t>> TextureFinder::embedded(const void* identity, const std::function<std::vector<uint8_t>()>& make) {
    auto& kept = m_embedded[{identity, std::size_t(0)}];
    if (!kept) {
        kept = std::make_shared<const std::vector<uint8_t>>(make());
    }
    return kept;
}

TextureSource TextureFinder::found(const fs::path& p, TextureSearchReport* info) {
    TextureSource out;
    out.path = p.string();
    if (info != nullptr) {
        ++info->externalTextures;
    }
    return out;
}

void TextureFinder::indexBeside() {
    if (m_besideIndexed) {
        return;
    }
    m_besideIndexed = true;
    std::error_code ec;
    if (m_dir.empty() || !fs::is_directory(m_dir, ec)) {
        return;
    }
    fs::directory_iterator       it(m_dir, fs::directory_options::skip_permission_denied, ec);
    const fs::directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && isImageFile(it->path())) {
            m_beside.emplace(asciiLower(it->path().filename().string()), it->path());
        }
    }
}

void TextureFinder::index(TextureSearchReport* info) {
    if (m_indexed) {
        return;
    }
    m_indexed = true;
    std::error_code ec;
    // The file's own folder, deep (an export's texture tree is a few folders deep), then the
    // folder above it, shallower (a "textures/" beside a "formats/"; a library root is not what
    // sits beside a character — the walk is capped either way).
    const fs::path above = m_dir.parent_path();
    const struct { fs::path dir; int depth; } roots[] = {{m_dir, 8}, {above, 3}};
    std::size_t files = 0;   // image files indexed
    std::size_t visited = 0; // entries looked at, of any kind: what the walk's time goes by
    for (const auto& r : roots) {
        if (r.dir.empty() || !fs::is_directory(r.dir, ec)) {
            continue;
        }
        const bool                             isAbove = &r != &roots[0];
        fs::recursive_directory_iterator       it(r.dir, fs::directory_options::skip_permission_denied, ec);
        const fs::recursive_directory_iterator end;
        for (; it != end && files < kMaxFiles && visited < kMaxVisited; it.increment(ec)) {
            ++visited;
            if (ec) {
                ec.clear();
                continue;
            }
            if (isAbove && it.depth() == 0 && it->path().filename() == m_dir.filename()) {
                // (The model's own folder, met again in the listing of the folder above it: it
                // has been walked, deeper, and its files would only be counted a second time.)
                it.disable_recursion_pending();
                continue;
            }
            if (it.depth() > r.depth) {
                it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(ec) || !isImageFile(it->path())) {
                continue;
            }
            ++files;
            m_byName.emplace(asciiLower(it->path().filename().string()), it->path()); // (the first found wins: the model's folder is walked first)
        }
    }
    if ((visited >= kMaxVisited || files >= kMaxFiles) && info != nullptr) {
        info->notes.push_back("the search for texture files by name stopped after " +
                              (visited >= kMaxVisited ? std::to_string(kMaxVisited) + " folder entries" : std::to_string(kMaxFiles) + " picture files") +
                              ": a texture reported missing may lie deeper under the model's folder");
    }
}

} // namespace pose
