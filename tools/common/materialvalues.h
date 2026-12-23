// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materialvalues.h
 * @brief A material with EVERY value set, and the value-by-value comparison of two materials —
 *        what the two checks of the material codec share (tools/materialfile: the codec itself
 *        and the `.psm` document; tools/projectfile: a zone's material through a `.pss` project).
 *
 * The material codec (scene/materialjson.cpp) is a hand-written list of keys. A value added to
 * MaterialParams and forgotten there is a value that is not saved — and a check that sets a dozen
 * values cannot see it: what is forgotten reads back as its default, which is what it was. So
 * both checks walk the material's own TABLES (every MaterialField, MaterialColor, MaterialLayer,
 * MaterialMap) through these: everyValueSet() moves each value off its default, sameAsWritten()
 * asks for each one back.
 *
 * Needs scene/materialparams.h and scene/materialjson.h on the include path (and
 * materialparams.cpp compiled in): both tools have them.
 */

#ifndef POSESTUDIO_CHECK_MATERIALVALUES_H
#define POSESTUDIO_CHECK_MATERIALVALUES_H

#include "checktool.h"

#include "materialjson.h"
#include "materialparams.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace checkmaterial {

using namespace pose;

/// A material whose EVERY value is off its default, and as far as the ranges allow no two alike
/// (two values that came back swapped must show): each field through its own setter, each color,
/// and the members no table stands for.
inline MaterialParams everyValueSet() {
    const MaterialParams fresh;
    MaterialParams       p;
    std::vector<float>   used;
    for (int i = 0; i < static_cast<int>(MaterialField::Count); ++i) {
        const auto  field = static_cast<MaterialField>(i);
        const float rest = materialFieldValue(fresh, field);
        // A step off the default, up or down, large and then small: a percentage takes the large
        // one, an index of refraction (1 .. 3) the small one, a switch whichever flips it.
        const float steps[4] = {2.0f + 0.25f * static_cast<float>(i), -(2.0f + 0.25f * static_cast<float>(i)),
                                0.2f + 0.004f * static_cast<float>(i), -(0.2f + 0.004f * static_cast<float>(i))};
        float chosen = rest;
        for (const float step : steps) {
            MaterialParams trial = p;
            setMaterialField(trial, field, rest + step);
            const float got = materialFieldValue(trial, field);
            if (got == rest) {
                continue; // the range held it at the default
            }
            if (chosen == rest) {
                chosen = rest + step; // the first that moves it at all
            }
            if (std::find(used.begin(), used.end(), got) == used.end()) {
                chosen = rest + step; // … and the first no other field holds
                break;
            }
        }
        setMaterialField(p, field, chosen);
        used.push_back(materialFieldValue(p, field));
    }
    for (int i = 0; i < static_cast<int>(MaterialColor::Count); ++i) {
        const float k = static_cast<float>(i);
        materialColorRef(p, static_cast<MaterialColor>(i)) = glm::vec3(0.11f + 0.1f * k, 0.23f + 0.07f * k, 0.31f + 0.05f * k);
    }
    // The value no field and no color stands for.
    p.transmissionRoughness = 0.37f;
    return p;
}

/// Whether @p back holds every value of @p written — asked value by value through the tables,
/// never through MaterialParams::sameValues alone (which is one of the hand-written lists this
/// guards). @p smoothingKept: a project's material object carries the object's smoothing and its
/// eye (hidden), a material file leaves both at the default. Prints what differs.
inline bool sameAsWritten(const MaterialParams& written, const MaterialParams& back, bool smoothingKept) {
    const MaterialParams fresh;
    bool                 same = true;
    for (int i = 0; i < static_cast<int>(MaterialField::Count); ++i) {
        const auto field = static_cast<MaterialField>(i);
        const bool smoothing = field == MaterialField::SmoothByAngle || field == MaterialField::SmoothAngle || field == MaterialField::Hidden;
        const float want = materialFieldValue(smoothing && !smoothingKept ? fresh : written, field);
        if (materialFieldValue(back, field) != want) {
            checktool::note("%s came back %.9g, not %.9g", materialFieldName(field), static_cast<double>(materialFieldValue(back, field)),
                        static_cast<double>(want));
            same = false;
        }
    }
    for (int i = 0; i < static_cast<int>(MaterialColor::Count); ++i) {
        const auto which = static_cast<MaterialColor>(i);
        if (materialColorValue(back, which) != materialColorValue(written, which)) {
            checktool::note("%s came back another color", materialColorName(which));
            same = false;
        }
    }
    for (int i = 0; i < static_cast<int>(MaterialLayer::Count); ++i) {
        const auto layer = static_cast<MaterialLayer>(i);
        if (materialLayerIsEnabled(back, layer) != materialLayerIsEnabled(written, layer)) {
            checktool::note("layer switch %d came back flipped", i);
            same = false;
        }
    }
    if (back.transmissionRoughness != written.transmissionRoughness) {
        checktool::note("the transmission roughness came back another");
        same = false;
    }
    return same;
}

/// Every slot with a map of its own name — some read from a channel, some inverted, one both.
inline std::vector<ProjectTexture> everySlotMapped() {
    std::vector<ProjectTexture> textures;
    for (int i = 0; i < kMaterialMapCount; ++i) {
        const char* slot = materialMapName(static_cast<MaterialMap>(i));
        textures.push_back({slot, textureSourceWithChannel(std::string("maps/") + slot + ".png", i % 4, i % 5 == 0)});
    }
    return textures;
}

inline bool sameTextures(const std::vector<ProjectTexture>& a, const std::vector<ProjectTexture>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].slot != b[i].slot || a[i].source != b[i].source) {
            return false;
        }
    }
    return true;
}

} // namespace checkmaterial

#endif // POSESTUDIO_CHECK_MATERIALVALUES_H
