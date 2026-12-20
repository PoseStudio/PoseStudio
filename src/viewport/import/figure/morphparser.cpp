// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file morphparser.cpp
 * @brief Implementation of parseMorphDeltas. See morphparser.h.
 */

#include "morphparser.h"

#include "figureutils.h"

#include <nlohmann/json.hpp>

namespace pose {

std::size_t morphVertexCount(const nlohmann::json& morph) {
    if (const auto vc = morph.find("vertex_count"); vc != morph.end() && vc->is_number_integer()) {
        const long long count = vc->get<long long>();
        return count > 0 ? static_cast<std::size_t>(count) : 0;
    }
    return 0;
}

std::vector<MorphDelta> readMorphDeltas(const nlohmann::json& morph) {
    std::vector<MorphDelta> out;
    const auto deltas = morph.find("deltas");
    if (deltas == morph.end()) {
        return out;
    }
    const nlohmann::json& values = valuesArray(*deltas);
    if (!values.is_array()) {
        return out;
    }
    out.reserve(values.size());
    for (const auto& entry : values) {
        if (entry.is_array() && entry.size() >= 4) {
            out.emplace_back(entry[0].get<uint32_t>(),
                             glm::vec3(entry[1].get<float>(), entry[2].get<float>(),
                                       entry[3].get<float>()));
        }
    }
    return out;
}

std::vector<MorphDelta> parseMorphDeltas(const nlohmann::json& morphDoc,
                                         const std::string& fragment, std::size_t* outVertexCount) {
    if (outVertexCount) {
        *outVertexCount = 0;
    }

    // The modifier the fragment names, if it has a morph (see findMorphModifier).
    const nlohmann::json* mod = findMorphModifier(morphDoc, fragment);
    if (!mod) {
        return {}; // no shape here (a formula-only driver modifier; an id this file does not define)
    }

    const nlohmann::json& morph = (*mod)["morph"];
    if (outVertexCount) {
        *outVertexCount = morphVertexCount(morph);
    }
    return readMorphDeltas(morph);
}

} // namespace pose
