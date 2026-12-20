// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file texturefinder.h
 * @brief Finds the FILE a model's texture reference means: the search every reader of a model
 *        whose textures lie beside it shares (the FBX, glTF and USD readers; the OBJ reader's MTL
 *        maps). Qt-free (std).
 *
 * A model file names its textures by paths that were true on the machine that wrote it: absolute
 * paths of its author's disk, paths relative to a project folder that was flattened when the files
 * were zipped. The finder tries what the file says, then looks for a file of that NAME near the
 * model, and counts what it found and what it did not for the import's log
 * (TextureSearchReport). It lives beside the format-neutral IR (modeldata.h) because it is not
 * about any one format. It also keeps the images a file carries INSIDE itself, one buffer each
 * (embedded()), for the readers of formats that embed.
 */

#ifndef TEXTUREFINDER_H
#define TEXTUREFINDER_H

#include "modeldata.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace pose {

/// What a texture search found and did not: counters and notes for the import's log. A reader's
/// own summary carries one (RiggedImportInfo derives from it), so the finder's notes fall in
/// line with the reader's in the order they were made.
struct TextureSearchReport {
    int                      externalTextures = 0; ///< Textures found as files.
    int                      missingTextures = 0;  ///< Texture references no file was found for.
    std::vector<std::string> notes;                ///< Anything worth a line in the log.
};

/// Finds a texture's file for a model whose textures are files beside it: the paths the file
/// gives (absolute, or relative to the model's folder, or to the folder ABOVE it — exports keep
/// "textures/" beside a "formats/" folder and write the path relative to the project), then a
/// file of that NAME — right beside the model first (one folder listing: an FBX names its
/// textures by its author's absolute paths, and the files usually lie beside it), then anywhere
/// under the model's folder (deep) or the folder above (shallower), a walk that gives up after
/// kMaxVisited folder entries and says so.
///
/// WHAT IT NEVER DOES: open a path on a network share or in a device namespace ("\\host\...",
/// "//host/...", "\\?\...") because a model file names it — unless the model itself lies under
/// that root. A file's texture path is its author's word, and following it to another machine
/// would be the file reaching out of this one. The file's NAME is still looked for beside the
/// model, like any other path that leads nowhere here.
class TextureFinder {
public:
    explicit TextureFinder(std::filesystem::path dir) : m_dir(std::move(dir)) {}

    /// Tries each of @p candidates in order (empty ones skipped), then their file names beside the
    /// model, then against the folder index; counts the outcome in @p info and notes the first
    /// few misses under @p shown (the name to log, usually the first non-empty candidate).
    TextureSource resolve(const std::vector<std::string>& candidates, TextureSearchReport* info, const std::string& shown);

    /// AN EMBEDDED IMAGE, KEPT ONCE. A model file that carries its images inside itself (a GLB's
    /// buffer, an FBX's embedded content, a USDZ package) is asked for an image once per material
    /// SLOT that samples it. The reader calls this with where the image's encoded bytes lie in
    /// the file as it has it in memory, and every slot gets the SAME buffer: copied at the first
    /// call, shared after. The bytes' address and length are the image's identity, for the
    /// length of one import (the finder lives no longer). Not a file search — it is here because
    /// the finder is the one object every reader hands to all of its texture lookups.
    std::shared_ptr<const std::vector<uint8_t>> embedded(const uint8_t* bytes, std::size_t size);
    /// The same for an image that has to be MADE from the file first (a base64 data URI,
    /// decoded): @p identity names it — where its text lies — and @p make is called at the first
    /// request alone. What @p make returned is kept even when it is empty (a text that decodes
    /// to nothing is not decoded again): the caller tests the buffer.
    std::shared_ptr<const std::vector<uint8_t>> embedded(const void* identity, const std::function<std::vector<uint8_t>()>& make);

    /// How many folder entries (files and folders alike) the walk for a name looks at before it
    /// stops: a model saved at a drive's or a library's root would otherwise list the whole tree
    /// under it for one missing texture.
    static constexpr std::size_t kMaxVisited = 200000;
    /// ... and how many picture files it indexes at most.
    static constexpr std::size_t kMaxFiles = 20000;

private:
    /// The search itself, for a question not asked before: the file's source, or an empty one.
    TextureSource search(const std::vector<std::string>& candidates, TextureSearchReport* info);
    TextureSource found(const std::filesystem::path& p, TextureSearchReport* info);
    void          indexBeside();
    void          index(TextureSearchReport* info);

    std::filesystem::path                                      m_dir;
    bool                                                       m_besideIndexed = false;
    bool                                                       m_indexed = false;
    std::unordered_map<std::string, std::filesystem::path>     m_beside; ///< the image files in the model's own folder, by lower-case name
    std::unordered_map<std::string, std::filesystem::path>     m_byName; ///< those under it and under the folder above
    std::unordered_set<std::string>                            m_missingNoted;
    std::unordered_map<std::string, TextureSource>             m_resolved; ///< every question asked so far (the name logged + the candidates) and its answer
    /// The embedded images handed out so far, by (where the image lies, its length; 0 for one that was made).
    std::map<std::pair<const void*, std::size_t>, std::shared_ptr<const std::vector<uint8_t>>> m_embedded;
};

} // namespace pose

#endif // TEXTUREFINDER_H
