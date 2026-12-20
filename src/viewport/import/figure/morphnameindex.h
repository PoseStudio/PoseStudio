// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file morphnameindex.h
 * @brief A figure's morph files BY NAME: where a channel that is named by its id alone is found.
 *
 * A reference usually names its file ("Figure:/data/…/Some%20Head.dsf#Some%20Head?value"). One
 * that does not ("Figure:#Some%20Head?value") means "that channel of this figure", whichever
 * file defines it. The format's own loader knows every morph of the figure; this importer looks
 * where the file nearly always is — under the figure's `Morphs` folder, in a file NAMED AFTER THE
 * ID. This is the list of those names: the folder is listed once, on the first lookup (about
 * 20 ms for 3,000 files), and nothing is opened.
 *
 * One index per figure import, shared by the two readers that resolve such a reference — the
 * morph walk (morphresolver: a formula's output or operand) and the corrective scan's gates
 * (correctivescan: a switch or a character's shape that a corrective is multiplied by). Until
 * 2026-12-01 the walk kept the list to itself and a gate named by id alone was looked for in the
 * file it stood in, and nowhere else.
 *
 * Single-threaded, like the resolver it asks. Pure std (+ UriResolver) — no Qt.
 */

#ifndef MORPHNAMEINDEX_H
#define MORPHNAMEINDEX_H

#include <string>
#include <unordered_map>

namespace pose {

class UriResolver;

class MorphNameIndex {
public:
    /// @p figureAssetFile is the figure's base file as a root-relative URI
    /// ("/data/Maker/Figure/Figure.dsf": FigureScope::assetFile); its folder's `Morphs` tree is
    /// what is listed. Empty (or a name with no folder): no index, every lookup misses.
    /// @p resolver must outlive the index.
    MorphNameIndex(const UriResolver& resolver, std::string figureAssetFile);

    /// The root-relative URI of the `.dsf` under the figure's Morphs folder whose file name is
    /// @p id (percent-decoded; compared without case), or an empty string where there is none.
    /// Of two files of that name — one under each of two content roots, or in two folders — the
    /// first listed stands. The reference returned stays valid for the index's life.
    const std::string& fileNamed(const std::string& id);

private:
    const UriResolver&                           m_resolver;
    std::string                                  m_figureAssetFile;
    bool                                         m_listed = false;
    std::unordered_map<std::string, std::string> m_byStem; ///< lowercase file stem -> root-relative uri
};

} // namespace pose

#endif // MORPHNAMEINDEX_H
