// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file morphnameindex.cpp
 * @brief Implementation of MorphNameIndex. See morphnameindex.h.
 */

#include "morphnameindex.h"

#include "figureutils.h"
#include "uriresolver.h"

#include <cstddef>
#include <utility>
#include <vector>

namespace pose {

MorphNameIndex::MorphNameIndex(const UriResolver& resolver, std::string figureAssetFile)
    : m_resolver(resolver), m_figureAssetFile(std::move(figureAssetFile)) {}

const std::string& MorphNameIndex::fileNamed(const std::string& id) {
    static const std::string none;
    if (!m_listed) {
        m_listed = true;
        const std::size_t slash = m_figureAssetFile.find_last_of('/');
        if (slash != std::string::npos) {
            for (std::string& uri : m_resolver.listFiles(m_figureAssetFile.substr(0, slash) + "/Morphs", ".dsf")) {
                const std::size_t nameAt = uri.find_last_of('/') + 1;
                std::string stem = toLowerAscii(urlDecode(uri.substr(nameAt, uri.size() - nameAt - 4)));
                m_byStem.emplace(std::move(stem), std::move(uri)); // the first content root's wins
            }
        }
    }
    const auto named = m_byStem.find(toLowerAscii(id));
    return named == m_byStem.end() ? none : named->second;
}

} // namespace pose
