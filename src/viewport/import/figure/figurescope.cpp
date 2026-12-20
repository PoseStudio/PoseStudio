// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figurescope.cpp
 * @brief Implementation of the figure-node lookup, FigureScope and the figure-file sniff. See
 *        figurescope.h.
 */

#include "figurescope.h"

#include "figuredocument.h" // isGzip / gunzip (figureFileKind)
#include "figureutils.h"    // stringOf, parseChannelRef, referencedId

#include <nlohmann/json.hpp>

#include <algorithm>
#include <exception>
#include <string_view>

namespace pose {

namespace {

// True for a scene node that IS a figure of the file: it carries a geometry, by a reference that
// leads somewhere. A wearable saved to be ADDED to a figure lists that figure first as a
// placeholder — "name://@selection…", whatever is selected when it is loaded — which is no figure
// of the file: taken for one, such a preset could not be imported at all (its "base geometry" is
// the selection), and read as a character where its wearable has bones enough.
bool isFigureInstance(const nlohmann::json& node) {
    if (!node.is_object()) {
        return false;
    }
    const auto geos = node.find("geometries");
    if (geos == node.end() || !geos->is_array() || geos->empty() || !(*geos)[0].is_object()) {
        return false;
    }
    const std::string url = stringOf((*geos)[0], "url");
    return !url.empty() && url.rfind("name:", 0) != 0;
}

} // namespace

const nlohmann::json* findFigureNode(const nlohmann::json& root) {
    const auto scene = root.find("scene");
    if (scene == root.end() || !scene->contains("nodes")) {
        return nullptr;
    }
    for (const auto& node : (*scene)["nodes"]) {
        if (isFigureInstance(node)) {
            return &node;
        }
    }
    return nullptr;
}

std::string findGeometryUri(const nlohmann::json& root) {
    const nlohmann::json* node = findFigureNode(root);
    return node ? stringOf((*node)["geometries"][0], "url") : std::string();
}

const nlohmann::json* findFigureNode(const nlohmann::json& root, const std::string& nodeId) {
    if (nodeId.empty()) {
        return findFigureNode(root);
    }
    const auto scene = root.find("scene");
    if (scene == root.end() || !scene->contains("nodes")) {
        return nullptr;
    }
    for (const auto& node : (*scene)["nodes"]) {
        if (isFigureInstance(node) && stringOf(node, "id") == nodeId) {
            return &node;
        }
    }
    return nullptr;
}

std::string findGeometryUri(const nlohmann::json& root, const std::string& nodeId) {
    const nlohmann::json* node = findFigureNode(root, nodeId);
    return node ? stringOf((*node)["geometries"][0], "url") : std::string();
}

std::vector<std::string> fittedFigureNodes(const nlohmann::json& root) {
    std::vector<std::string> ids;
    const auto scene = root.find("scene");
    if (scene == root.end() || !scene->contains("nodes")) {
        return ids;
    }
    for (const auto& node : (*scene)["nodes"]) {
        if (isFigureInstance(node) && node.contains("conform_target")) {
            ids.push_back(stringOf(node, "id"));
        }
    }
    if (ids.empty()) {
        if (const nlohmann::json* first = findFigureNode(root)) {
            ids.push_back(stringOf(*first, "id"));
        }
    }
    return ids;
}

bool hasGeneratedStrands(const nlohmann::json& root) {
    const auto scene = root.find("scene");
    if (scene == root.end() || !scene->is_object()) {
        return false;
    }
    const auto modifiers = scene->find("modifiers");
    if (modifiers == scene->end() || !modifiers->is_array()) {
        return false;
    }
    for (const auto& modifier : *modifiers) {
        const auto extra = modifier.is_object() ? modifier.find("extra") : modifier.end();
        if (extra == modifier.end() || !extra->is_array()) {
            continue;
        }
        for (const auto& entry : *extra) {
            if (entry.is_object() && stringOf(entry, "type") == "studio/modifier/dynamic_generate_hair") {
                return true;
            }
        }
    }
    return false;
}

bool FigureScope::owns(const std::string& reference) const {
    if (!scoped || reference.empty()) {
        return true;
    }
    const std::string id = referencedId(reference);
    return id == nodeId || std::find(geometryIds.begin(), geometryIds.end(), id) != geometryIds.end();
}

bool FigureScope::namesAnotherFigure(const std::string& name) const {
    return scoped && !name.empty() &&
           std::find(otherFigures.begin(), otherFigures.end(), name) != otherFigures.end();
}

FigureScope figureScopeOf(const nlohmann::json& root, const nlohmann::json* figureNode) {
    FigureScope scope;
    if (!figureNode) {
        figureNode = findFigureNode(root);
    }
    if (!figureNode) {
        return scope;
    }
    const ChannelRef asset = parseChannelRef(stringOf(*figureNode, "url"));
    scope.nodeId = stringOf(*figureNode, "id");
    scope.assetId = asset.decodedKey;
    if (const std::size_t hash = asset.fileUrl.find('#'); hash != std::string::npos && hash > 0) {
        scope.assetFile = asset.fileUrl.substr(0, hash);
    }
    if (const auto geos = figureNode->find("geometries"); geos != figureNode->end() && geos->is_array()) {
        for (const auto& geo : *geos) {
            if (geo.is_object()) {
                scope.geometryIds.push_back(stringOf(geo, "id"));
            }
        }
    }
    // One figure in the scene: nothing to tell apart, and a preset that names its parents some
    // other way keeps importing as it always did.
    int figures = 0;
    if (const auto scene = root.find("scene"); scene != root.end() && scene->contains("nodes")) {
        for (const auto& node : (*scene)["nodes"]) {
            if (!isFigureInstance(node)) {
                continue;
            }
            ++figures;
            if (&node == figureNode) {
                continue;
            }
            // A second instance of the SAME figure shares the asset id (two characters on one
            // base): only what tells the two apart is recorded.
            for (const std::string& name : {stringOf(node, "id"),
                                            parseChannelRef(stringOf(node, "url")).decodedKey}) {
                if (!name.empty() && name != scope.nodeId && name != scope.assetId) {
                    scope.otherFigures.push_back(name);
                }
            }
        }
    }
    scope.scoped = figures > 1;
    return scope;
}

bool isFigureRoot(const nlohmann::json& root) {
    if (!root.is_object()) {
        return false;
    }
    if (const auto gl = root.find("geometry_library"); gl != root.end()) {
        return gl->is_array() && !gl->empty();
    }
    return findFigureNode(root) != nullptr;
}

FigureFileKind figureFileKind(std::vector<std::uint8_t> bytes, std::string* figureName, bool* generatedStrands) {
    try {
        if (isGzip(bytes)) {
            bytes = gunzip(bytes.data(), bytes.size());
        }
    } catch (const std::exception&) {
        return FigureFileKind::NotAFigure;
    }
    // A figure names its geometry: a base file its "geometry_library", a preset a scene node's
    // "geometries". A pose, material or shape preset names neither (a material preset's key is
    // the singular "geometry"), so most of a content folder never reaches the parse.
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (text.find("\"geometries\"") == std::string_view::npos &&
        text.find("\"geometry_library\"") == std::string_view::npos) {
        return FigureFileKind::NotAFigure;
    }
    const nlohmann::json root = nlohmann::json::parse(bytes.begin(), bytes.end(), nullptr, false);
    // The caller is a GUI slot asking about every file of a folder, with no handler of its own:
    // whatever a wrongly typed file makes the walk below throw is "not a figure" too.
    try {
        if (root.is_discarded() || !isFigureRoot(root)) {
            return FigureFileKind::NotAFigure;
        }
        // A wearable's figure node is fitted onto another figure ("conform_target": the figure it
        // was saved on, or the scene's selection) or hangs from one of its bones ("parent": a prop
        // attached to "name://@selection/hip:") — a character's figure node is neither.
        const nlohmann::json* node = findFigureNode(root);
        if (!node) {
            return FigureFileKind::Character; // a base figure file (its geometry_library)
        }
        if (figureName != nullptr) {
            const auto label = node->find("label");
            const auto name = node->find("name");
            *figureName = label != node->end() && label->is_string() && !label->get_ref<const std::string&>().empty()
                              ? label->get<std::string>()
                              : (name != node->end() && name->is_string() ? name->get<std::string>() : std::string());
        }
        if (generatedStrands != nullptr) {
            *generatedStrands = hasGeneratedStrands(root);
        }
        if (node->contains("conform_target") || node->contains("parent")) {
            return FigureFileKind::Wearable;
        }
        // Its skeleton: the scene nodes the file parents within itself ("#hip" under "#Figure" …).
        // Every human figure generation lists a hundred and more; a prop, none or a hinge or two.
        constexpr std::size_t kCharacterMinBones = 20;
        std::size_t bones = 0;
        for (const auto& n : root.at("scene").at("nodes")) {
            const auto parent = n.find("parent");
            if (parent != n.end() && parent->is_string() && parent->get_ref<const std::string&>().rfind('#', 0) == 0) {
                ++bones;
            }
        }
        return bones >= kCharacterMinBones ? FigureFileKind::Character : FigureFileKind::Prop;
    } catch (const std::exception&) {
        return FigureFileKind::NotAFigure;
    }
}

} // namespace pose
