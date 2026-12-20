// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file correctivescan.cpp
 * @brief Implementation of discoverCorrectives. See correctivescan.h.
 */

#include "correctivescan.h"

#include "correctiveparser.h"
#include "figuredocument.h"
#include "figureutils.h"
#include "morphnameindex.h"
#include "parallelfor.h"
#include "uriresolver.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>

namespace pose {

namespace {

namespace fs = std::filesystem;

// Appends every directory under @p morphsRoot (recursively) whose name marks it as a corrective /
// flexion pack. Directory NAMES are the one naming convention relied on, and only as a bound on
// what to inflate — the modifiers inside are still confirmed structurally by parseCorrective.
void collectCorrectiveDirs(const fs::path& morphsRoot, std::vector<std::string>& dirs) {
    std::error_code ec;
    if (!fs::exists(morphsRoot, ec)) {
        return;
    }
    for (fs::recursive_directory_iterator it(morphsRoot, ec), end; it != end; it.increment(ec)) {
        if (ec) {
            break;
        }
        if (!it->is_directory(ec)) {
            continue;
        }
        const std::string name = toLowerAscii(it->path().filename().string());
        if (name.find("corrective") != std::string::npos || name.find("flexion") != std::string::npos) {
            dirs.push_back(it->path().string());
        }
    }
}

// SIBLING-BASE fallback: some figure generations ship NO corrective packs of their own — a
// "point-release" variant figure (its Morphs tree holds only head/FACS content) inherits the
// previous generation's correctives through the source app's content database. That link is
// re-created STRUCTURALLY here: a sibling figure directory (same parent as @p baseDir) whose
// base file's digit-stripped name matches ours (a point-release file name and its predecessor's
// differ by digits and an underscore, so both strip to the same stem — a sibling figure of another
// body does not) AND whose base cage has the SAME vertex count is morph-compatible by
// construction — identical topology means its corrective delta indices land on our vertices
// verbatim, and the shared bone names drive them. The check parses the sibling's base file (~a
// second), which is why the caller only attempts it when the figure's own tree yielded nothing.
// Appends the first matching sibling's pack directories.
void siblingBaseMorphsDirs(const std::string& baseDir, const std::string& baseGeometryFile,
                           std::size_t cageVertexCount, std::vector<std::string>& dirs) {
    const auto strippedStem = [](const fs::path& p) {
        std::string out;
        for (const char c : p.stem().string()) {
            if (!(c >= '0' && c <= '9') && c != '_' && c != ' ' && c != '.') {
                out.push_back(c);
            }
        }
        return toLowerAscii(std::move(out)); // (ASCII digits and capitals only, whatever the locale)
    };
    std::error_code ec;
    const std::string ownStem = strippedStem(fs::path(baseGeometryFile));
    const fs::path parent = fs::path(baseDir).parent_path();
    bool matched = false;
    for (fs::directory_iterator sib(parent, ec), sibEnd; !matched && sib != sibEnd;
         sib.increment(ec)) {
        if (ec || !sib->is_directory(ec)) {
            continue;
        }
        // The figure's OWN folder is no sibling. Asked of the file system, not of the spelling:
        // @p baseDir is spelled as the preset's reference spelled it, the listing as the disk
        // does, and where the two differ by case alone the own folder "matched" — same stem,
        // same vertex count — its empty Morphs tree was collected and the search ended there.
        std::error_code sameEc;
        if (sib->path() == fs::path(baseDir) || fs::equivalent(sib->path(), fs::path(baseDir), sameEc)) {
            continue;
        }
        for (fs::directory_iterator f(sib->path(), ec), fEnd; !matched && f != fEnd;
             f.increment(ec)) {
            // Extension compared case-insensitively: a pack saved as ".DSF" is the same file.
            if (ec || !f->is_regular_file(ec) ||
                toLowerAscii(f->path().extension().string()) != ".dsf" ||
                strippedStem(f->path()) != ownStem) {
                continue;
            }
            try {
                const FigureDocument sibDoc = FigureDocument::loadFromFile(f->path().string());
                if (cageVertexCount == 0 || geometryVertexCount(sibDoc.root()) != cageVertexCount) {
                    continue; // different topology: its deltas would land on wrong vertices
                }
            } catch (const std::exception&) {
                continue;
            }
            matched = true;
            collectCorrectiveDirs(sib->path() / "Morphs", dirs);
        }
    }
}

// THE GATE RESOLVER: what a corrective's character / enable gate reads. A value-channel driver
// resolves to what the morph walk found that channel to be for this preset (@p channelValues:
// its dial, what drives it, its limits — and zero where the preset turns it off), else to the
// channel's own default (loaded once and cached). This makes base correctives (gated by a
// default-on toggle) fire, a non-loaded character's correctives (gated by that character's shape
// morph, default 0) drop, and a toggle the preset switches OFF drop what it gates — uniformly,
// without any figure-specific knowledge.
//
// Ids are compared URL-DECODED: vendor morph ids commonly contain spaces
// ("Some%20Character%20Body%201") and a corrective's gate url must match the walk's id for
// the channel, which is decoded — an encoded mismatch silently resolved the gate to the
// channel's default (0 for a character shape) and dropped every one of that character's own
// correctives.
//
// The file defaults are keyed by channel id ALONE (not id + document): a gate id names one
// channel across the figure's files in practice, so the first default FOUND stands for every
// later reference. FOUND: a gate whose channel is not found reads 0 and is NOT remembered under
// its id. It was — and switched off every later corrective gated by that id, the one whose own
// file defines the switch (on by default) included: which correctives a figure had depended on
// the order its pack's files were listed in. (What is remembered of a miss is where it was
// looked for — see m_missed — so that a pack of a hundred correctives behind one gate that is
// not there asks the file system once.)
//
// A GATE NAMED BY ITS ID ALONE ("Figure:#Master?value", no file) is "that channel of this
// figure", whichever file defines it: it is looked for in the document it stands in and then BY
// FILE NAME under the figure's Morphs folder — the morph walk's rule, through the import's one
// MorphNameIndex. (Until 2026-12-01 the first place was the only one.)
//
// Not thread-safe (the resolver's document cache, these caches): the serial modifier walk calls it.
class GateResolver {
public:
    /// @p ctx is the scan's context: its ownerDoc — the document being parsed, set per document
    /// by the walk — is where a same-file gate is read first. @p names (may be null) is the
    /// figure's morph files by name.
    GateResolver(UriResolver& resolver, const std::string& baseDir,
                 const std::unordered_map<std::string, float>& channelValues, const CorrectiveContext& ctx,
                 MorphNameIndex* names)
        : m_resolver(resolver), m_baseDir(baseDir), m_channelValues(channelValues), m_ctx(ctx), m_names(names) {}

    /// The scan moved on to another document (ctx.ownerDoc): what was not found in the last one
    /// may be in this one.
    void ownerChanged() { m_missedHere.clear(); }

    float valueOf(const std::string& url) {
        const ChannelRef ref = parseChannelRef(url);
        const std::string& id = ref.decodedKey;
        if (const auto it = m_channelValues.find(id); it != m_channelValues.end()) {
            return it->second;
        }
        if (const auto it = m_cache.find(id); it != m_cache.end()) {
            return it->second;
        }
        const bool sameFile = ref.fileUrl.empty() || ref.fileUrl[0] == '#';
        std::unordered_set<std::string>& missed = sameFile ? m_missedHere : m_missed;
        const std::string&               missKey = sameFile ? id : ref.fileUrl;
        if (missed.count(missKey) != 0) {
            return 0.0f;
        }
        float def = 0.0f;
        bool  found = false;
        try {
            if (sameFile) {
                // A same-file gate ("#Toggle?value", no file part) names a channel in the document
                // being parsed — the resolver has nothing to load, so read its default from the
                // owner (ctx.ownerDoc, set per document by the walk) — or, the owner not
                // defining it, in the file of the figure's Morphs folder that is named after it.
                found = m_ctx.ownerDoc != nullptr && defaultIn(*m_ctx.ownerDoc, id, def);
                if (!found && m_names != nullptr) {
                    if (const std::string& named = m_names->fileNamed(id); !named.empty()) {
                        const std::shared_ptr<const FigureDocument> doc = m_resolver.loadDocument(named, m_baseDir);
                        found = defaultIn(doc->root(), id, def);
                    }
                }
            } else {
                // Any other gate loads its file (cached by the resolver).
                const std::shared_ptr<const FigureDocument> doc = m_resolver.loadDocument(ref.fileUrl, m_baseDir);
                found = defaultIn(doc->root(), id, def);
            }
        } catch (const std::exception&) {
            found = false;
        }
        if (!found) {
            missed.insert(missKey);
            return 0.0f;
        }
        m_cache[id] = def;
        return def;
    }

private:
    // The default of channel @p id as @p root defines it (0 where its modifier states none):
    // false where @p root has no such modifier.
    static bool defaultIn(const nlohmann::json& root, const std::string& id, float& def) {
        const nlohmann::json* m = findModifierById(root, id);
        if (!m) {
            return false;
        }
        double own = 0.0;
        if (const auto ch = m->find("channel"); ch != m->end()) {
            channelDefault(*ch, own);
        }
        def = static_cast<float>(own);
        return true;
    }

    UriResolver&                                  m_resolver;
    const std::string&                            m_baseDir;
    const std::unordered_map<std::string, float>& m_channelValues;
    const CorrectiveContext&                      m_ctx;
    MorphNameIndex*                               m_names;
    std::unordered_map<std::string, float>        m_cache;      ///< channel id -> its file's default (found ones only)
    std::unordered_set<std::string>               m_missed;     ///< "<file>#<id>" references whose channel was not found
    std::unordered_set<std::string>               m_missedHere; ///< ids not found from the CURRENT owner document
};

// THE CANDIDATE FILES: every .dsf directly inside the corrective / flexion packs under
// <baseDir>/Morphs — or, where the figure's own tree has none, a topology-compatible sibling
// figure's — and inside each dialed morph's own directory. Sorted by directory, in each
// directory's own listing order.
std::vector<std::string> candidateFiles(UriResolver& resolver, const std::string& baseDir,
                                        const std::vector<DialedMorph>& dialed,
                                        const std::string& baseGeometryFile, std::size_t cageVertexCount) {
    // Candidate directories: corrective/flexion packs under <baseDir>/Morphs, plus each dialed morph's
    // own directory.
    std::vector<std::string> dirs;
    std::error_code ec;
    collectCorrectiveDirs(fs::path(baseDir) / "Morphs", dirs);

    // Only when our own tree yielded nothing: a topology-compatible sibling figure's packs (the
    // check parses the sibling's base file — ~a second — so same-generation figures with their
    // own packs never pay it).
    if (dirs.empty()) {
        siblingBaseMorphsDirs(baseDir, baseGeometryFile, cageVertexCount, dirs);
    }

    for (const DialedMorph& d : dialed) {
        const ResolvedUri ru = resolver.resolve(d.url, baseDir);
        if (ru.resolved()) {
            dirs.push_back(fs::path(ru.path).parent_path().string());
        }
    }
    std::sort(dirs.begin(), dirs.end());
    dirs.erase(std::unique(dirs.begin(), dirs.end()), dirs.end());

    // Gather the candidate files first, so the expensive part — file read + gzip inflate + JSON
    // parse, across hundreds of morph files — can run on all cores. The modifier walk stays serial:
    // parseCorrective itself is cheap, and its gate resolution goes through the resolver/caches
    // above, which aren't thread-safe.
    std::vector<std::string> files;
    for (const std::string& dir : dirs) {
        for (fs::directory_iterator it(dir, ec), end; it != end; it.increment(ec)) {
            if (ec) {
                break;
            }
            if (!it->is_regular_file(ec) || toLowerAscii(it->path().extension().string()) != ".dsf") {
                continue;
            }
            files.push_back(it->path().string());
        }
    }
    return files;
}

// Loads @p n candidate files starting at @p base into @p docs (resized to @p n; an entry stays
// null for a file that cannot be a corrective or cannot be read): from the resolver's cache
// where the morph walk already parsed the file, else read + inflated + parsed across cores.
void loadCandidateChunk(const UriResolver& resolver, const std::vector<std::string>& files, std::size_t base,
                        std::size_t n, std::vector<std::shared_ptr<const FigureDocument>>& docs) {
    docs.clear();
    docs.resize(n);
    // The dialed morphs' own folders are among the candidate dirs, and every dialed morph
    // document is in the resolver's cache already (the morph walk read it) — reuse those
    // instead of re-reading and re-inflating them. (Serial: the cache isn't touched from the
    // workers.)
    for (std::size_t i = 0; i < n; ++i) {
        docs[i] = resolver.cached(files[base + i]);
    }
    parallelFor(static_cast<int>(n), [&](int i) {
        if (docs[static_cast<std::size_t>(i)]) {
            return; // already parsed by the morph walk
        }
        try {
            const std::string& file = files[base + static_cast<std::size_t>(i)];
            // Pre-filter before the (expensive) DOM parse: a corrective's driver formula always
            // references a joint rotation channel as the literal text "?rotation/" (the format
            // writes these urls unencoded — every parser here splits on the raw '?'). The
            // candidate dirs include each dialed morph's own folder, which can hold hundreds of
            // plain shape morphs; inflating is cheap, but DOM-parsing them all dominated the
            // corrective scan, and none can ever pass parseCorrective. (A cached document
            // skips the filter — parseCorrective rejects it just the same, only slower.)
            std::vector<uint8_t> bytes = readFileBytes(file); // (throws: caught below)
            if (isGzip(bytes)) {
                bytes = gunzip(bytes.data(), bytes.size());
            }
            const std::string_view text(reinterpret_cast<const char*>(bytes.data()),
                                        bytes.size());
            if (text.find("?rotation/") == std::string_view::npos) {
                return; // no joint-rotation driver anywhere — cannot be a corrective
            }
            docs[static_cast<std::size_t>(i)] = std::make_shared<FigureDocument>(
                FigureDocument::loadFromBytes(std::move(bytes), file));
        } catch (const std::exception&) {
            // unreadable/!gzip/!json — left null, skipped below
        }
    });
}

} // namespace

std::vector<PoseCorrective> discoverCorrectives(UriResolver& resolver, const std::string& baseDir,
                                                const std::unordered_set<std::string>& boneNames,
                                                const std::vector<DialedMorph>& dialed,
                                                const std::unordered_map<std::string, float>& channelValues,
                                                const std::string& baseGeometryFile,
                                                std::size_t cageVertexCount,
                                                std::vector<std::string>* skipped, MorphNameIndex* names) {
    CorrectiveContext ctx;
    ctx.boneNames = &boneNames;
    ctx.cageVertexCount = cageVertexCount;
    GateResolver gates(resolver, baseDir, channelValues, ctx, names);
    ctx.resolveValue = [&gates](const std::string& url) -> float { return gates.valueOf(url); };

    const std::vector<std::string> files =
        candidateFiles(resolver, baseDir, dialed, baseGeometryFile, cageVertexCount);

    std::vector<PoseCorrective> correctives;
    std::unordered_set<std::string> seenIds;
    // What was refused, by id, in the order met. Said at the end, and only for an id that no
    // other file supplied after all (a pack's own corrective beside a namesake of another
    // geometry in a dialed folder is carried, and nothing was left out).
    std::vector<std::pair<std::string, std::string>> refusals;
    // Bounded chunks keep peak memory at ~a couple of parsed documents per core rather than the
    // whole candidate set at once (a corrective pack's parsed JSON is megabytes each).
    const unsigned hw = std::thread::hardware_concurrency();
    const std::size_t chunk = std::max<std::size_t>(1, static_cast<std::size_t>(hw > 1 ? hw : 1) * 2);
    std::vector<std::shared_ptr<const FigureDocument>> docs;
    for (std::size_t base = 0; base < files.size(); base += chunk) {
        const std::size_t n = std::min(chunk, files.size() - base);
        loadCandidateChunk(resolver, files, base, n, docs);
        for (const std::shared_ptr<const FigureDocument>& doc : docs) {
            if (!doc) {
                continue;
            }
            const auto ml = doc->root().find("modifier_library");
            if (ml == doc->root().end() || !ml->is_array()) {
                continue;
            }
            ctx.ownerDoc = &doc->root(); // for same-file gate references
            gates.ownerChanged();
            for (const auto& mod : *ml) {
                PoseCorrective pc;
                std::string refused;
                try {
                    if (parseCorrective(mod, ctx, pc, &refused)) {
                        if (seenIds.insert(pc.id).second) {
                            correctives.push_back(std::move(pc));
                        }
                    } else if (!refused.empty()) {
                        refusals.emplace_back(pc.id, std::move(refused));
                    }
                } catch (const std::exception&) {
                    // A malformed modifier (non-numeric knot/delta, a numeric "clamped", string
                    // limits) throws out of the JSON accessors — skip just that modifier, matching
                    // the tolerance of the parallel load above.
                    continue;
                }
            }
        }
    }
    ctx.ownerDoc = nullptr;
    if (skipped) {
        std::unordered_set<std::string> said;
        for (const auto& [id, why] : refusals) {
            if (seenIds.find(id) == seenIds.end() && said.insert(id).second) {
                skipped->push_back("corrective '" + id + "': " + why);
            }
        }
    }
    return correctives;
}

} // namespace pose
