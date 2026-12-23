// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materialpresetfile.cpp
 * @brief Implementation of readMaterialPreset — see materialpresetfile.h for what a material
 *        preset is and what each surface becomes.
 *
 * THE STEPS, per surface (a node and a zone):
 *   1. its SETTINGS: the tracks the preset addresses to it (`<node>#materials/<zone>:?<path>`),
 *      and the own settings of the scene material that assigns it a definition;
 *   2. its DEFINITION: that scene material (made the zone's alone) and the shader definition it
 *      extends — in the document's `material_library`, or in another file (loaded through the
 *      caller's resolver);
 *   3. the settings WRITTEN INTO the scene material, each over a copy of the definition's channel
 *      (so a map or a value the setting does not touch is the definition's), three times: as the
 *      file has them, and moved up and moved down (`Shift`);
 *   4. each of the three read by the figure importer's reader (parseMaterials) and turned into
 *      PoseStudio's material as an import turns a zone (copyZoneMaterial, importedmaterial.h);
 *   5. what the moves change is what the preset sets (`named`, `mapNamed`).
 */

#include "materialpresetfile.h"

#include "figuredocument.h" // FigureDocument (a definition in another file)
#include "figuremodel.h"     // copyZoneMaterial: a zone's FigureMaterial as the import turns it
#include "figureutils.h"     // urlDecode, stringOf, channelImageUri
#include "importedmaterial.h"
#include "materialjson.h"    // materialToJson: the codec's keys are what `named` lists
#include "materialparser.h"
#include "shaderpresetfile.h" // presetHeadText, presetFileHead, parsePresetDocument
#include "uriresolver.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <unordered_map>
#include <utility>

namespace pose {

namespace {

using nlohmann::json;

/// A value of the codec a material preset never names: the object's own (the smoothing, the
/// eye, the overlays) or not a value at all.
bool neverNamed(const std::string& key) {
    return key == "smoothByAngle" || key == "smoothAngle" || key == "hidden" || key == "overlays" || key == "textures";
}

// --- 1. THE SETTINGS --------------------------------------------------------------------------

/// One setting of one surface: the property path below the surface (decoded, split at '/') —
/// {"diffuse", "value"}, {"extra", "studio_material_channels", "channels", "Glossy Roughness",
/// "image_file"} — and its value.
struct Setting {
    std::vector<std::string> path;
    const json*              value = nullptr;
};

/// A surface's settings, gathered.
struct SurfaceSettings {
    std::string          node;
    std::string          zone;
    std::vector<Setting> settings;
};

/// The node a track's url addresses, from the part before its '#': "" for the selection
/// (`name://@selection`), the node's id for `<node>` and `name://@selection/<node>:`.
std::string nodeOf(const std::string& raw) {
    std::string node = urlDecode(raw);
    if (node.rfind("name://", 0) == 0) {
        node = node.substr(7);
        if (node == "@selection" || node == "@selection/") {
            return std::string();
        }
        if (node.rfind("@selection/", 0) == 0) {
            node = node.substr(11);
        }
    }
    while (!node.empty() && (node.back() == ':' || node.back() == '/')) {
        node.pop_back();
    }
    return node;
}

/// Splits a track url into its node, zone and property path. False for a track that is no
/// material setting (a node's own property, a morph).
bool parseTrackUrl(const std::string& url, std::string& node, std::string& zone, std::vector<std::string>& path) {
    const std::size_t hash = url.find('#');
    if (hash == std::string::npos) {
        return false;
    }
    static const std::string kMaterials = "materials/";
    const std::string        rest = url.substr(hash + 1);
    if (rest.rfind(kMaterials, 0) != 0) {
        return false;
    }
    const std::size_t sep = rest.find(":?", kMaterials.size());
    if (sep == std::string::npos) {
        return false;
    }
    node = nodeOf(url.substr(0, hash));
    zone = urlDecode(rest.substr(kMaterials.size(), sep - kMaterials.size()));
    path.clear();
    const std::string property = rest.substr(sep + 2);
    std::size_t       from = 0;
    while (from <= property.size()) {
        const std::size_t slash = property.find('/', from);
        const std::size_t end = slash == std::string::npos ? property.size() : slash;
        path.push_back(urlDecode(property.substr(from, end - from)));
        if (slash == std::string::npos) {
            break;
        }
        from = slash + 1;
    }
    return !zone.empty() && !path.empty() && !path.front().empty();
}

/// What a setting's path names: a CORE property's channel ("diffuse", "transparency", …) or a
/// shader channel of the studio block, and which leaf of it ("value", "image_file", "image").
/// False for any other path (an image's adjustment, the UV layout, a tag).
struct SettingTarget {
    bool        core = false;
    std::string channel; ///< the core property, or the shader channel's id
    std::string leaf;
};
bool targetOf(const std::vector<std::string>& path, SettingTarget& out) {
    if (path.size() == 5 && path[0] == "extra" && path[1] == "studio_material_channels" && path[2] == "channels") {
        out.core = false;
        out.channel = path[3];
        out.leaf = path[4];
    } else if (path.size() == 2 && path[0] != "extra") {
        out.core = true;
        out.channel = path[0];
        out.leaf = path[1];
    } else {
        return false;
    }
    return out.leaf == "value" || out.leaf == "image_file" || out.leaf == "image";
}

// --- 2. THE DEFINITION ------------------------------------------------------------------------

/// A shader definition (a material_library entry) and the image library its "image" references
/// are read through.
struct Definition {
    const json* entry = nullptr;
    const json* images = nullptr;
    bool        crossFile = false;
    std::string key; ///< (cross-file) the file and the id, as parseMaterials' overrides file it
};

/// The library entry @p id names (ids compared decoded, as parseMaterials compares them).
const json* entryById(const json& library, const std::string& id) {
    if (!library.is_array()) {
        return nullptr;
    }
    for (const json& entry : library) {
        if (entry.is_object() && urlDecode(stringOf(entry, "id")) == id) {
            return &entry;
        }
    }
    return nullptr;
}

/// The studio block channel @p id of material @p mat (ids compared decoded), or null.
json* studioChannel(json& mat, const std::string& id) {
    const auto extra = mat.find("extra");
    if (extra == mat.end() || !extra->is_array()) {
        return nullptr;
    }
    for (json& block : *extra) {
        if (!block.is_object() || stringOf(block, "type") != "studio_material_channels") {
            continue;
        }
        const auto channels = block.find("channels");
        if (channels == block.end() || !channels->is_array()) {
            continue;
        }
        for (json& wrapper : *channels) {
            const auto ch = wrapper.find("channel");
            if (ch != wrapper.end() && ch->is_object() && urlDecode(stringOf(*ch, "id")) == id) {
                return &(*ch);
            }
        }
    }
    return nullptr;
}
const json* studioChannel(const json& mat, const std::string& id) {
    return studioChannel(const_cast<json&>(mat), id);
}

/// A channel copied from a definition that lives in another file: its image reference read
/// through THAT file's image library and written as the URI it names (the preset's own library
/// is the one the copy will be read through).
json copiedChannel(const json& channel, const Definition& definition) {
    json copy = channel;
    if (definition.crossFile && definition.images != nullptr && copy.contains("image")) {
        const std::string uri = channelImageUri(channel, *definition.images);
        copy.erase("image");
        copy["image_file"] = uri;
    }
    return copy;
}

/// The channel of @p mat the setting @p target writes: the material's own, else a copy of the
/// definition's, else a new one — so that what the setting does not touch is the definition's.
json& channelToWrite(json& mat, const SettingTarget& target, const Definition& definition) {
    if (target.core) {
        json& property = mat[target.channel];
        if (!property.is_object()) {
            property = json::object();
        }
        if (!property.contains("channel") || !property["channel"].is_object()) {
            const json* base = definition.entry != nullptr && definition.entry->contains(target.channel)
                                   ? &(*definition.entry)[target.channel]
                                   : nullptr;
            if (base != nullptr && base->is_object() && base->contains("channel") && (*base)["channel"].is_object()) {
                property["channel"] = copiedChannel((*base)["channel"], definition);
            } else {
                property["channel"] = json{{"id", target.channel}};
            }
        }
        return property["channel"];
    }
    if (json* own = studioChannel(mat, target.channel)) {
        return *own;
    }
    json copy = json{{"id", target.channel}};
    if (definition.entry != nullptr) {
        if (const json* base = studioChannel(*definition.entry, target.channel)) {
            copy = copiedChannel(*base, definition);
        }
    }
    json& extra = mat["extra"];
    if (!extra.is_array()) {
        extra = json::array();
    }
    json* block = nullptr;
    for (json& candidate : extra) {
        if (candidate.is_object() && stringOf(candidate, "type") == "studio_material_channels" && candidate.contains("channels") &&
            candidate["channels"].is_array()) {
            block = &candidate;
            break;
        }
    }
    if (block == nullptr) {
        extra.push_back(json{{"type", "studio_material_channels"}, {"channels", json::array()}});
        block = &extra.back();
    }
    (*block)["channels"].push_back(json{{"channel", std::move(copy)}});
    return (*block)["channels"].back()["channel"];
}

// --- 3. THE SETTINGS WRITTEN IN, as the file has them or moved --------------------------------

/// Which way the values are moved: not at all (the preset as it is), up, or down.
enum class Shift { None, Up, Down };

/// The image a moved image setting names instead: one that is not there, and differs per
/// setting and per direction — the slot's map then differs from the preset's.
std::string movedImage(std::size_t index, Shift shift) {
    return "/__moved__/" + std::to_string(index) + (shift == Shift::Up ? "/up" : "/down") + ".png";
}

/// A number moved by an amount that grows with its size and differs per setting (so that two
/// settings read together cannot cancel each other's move).
double movedNumber(double v, std::size_t index, Shift shift) {
    const double amount = (0.0731 + 0.137 * std::fabs(v)) * (1.0 + 0.29 * static_cast<double>(index % 7));
    return shift == Shift::Up ? v + amount : v - amount;
}

/// @p value moved (Shift::None: as it is). A string that is no image reference is left.
json movedValue(const json& value, std::size_t index, Shift shift) {
    if (shift == Shift::None) {
        return value;
    }
    if (value.is_boolean()) {
        return !value.get<bool>();
    }
    if (value.is_number()) {
        return movedNumber(value.get<double>(), index, shift);
    }
    if (value.is_array()) {
        json out = value;
        for (std::size_t i = 0; i < out.size(); ++i) {
            if (out[i].is_number()) {
                out[i] = movedNumber(out[i].get<double>(), index + 3 * i + 1, shift);
            }
        }
        return out;
    }
    return value;
}

/// Writes setting @p setting (the @p index'th of its surface) into scene material @p mat.
void writeSetting(json& mat, const SettingTarget& target, const json& value, const Definition& definition, std::size_t index, Shift shift) {
    json& channel = channelToWrite(mat, target, definition);
    if (target.leaf == "value") {
        channel["current_value"] = movedValue(value, index, shift);
        return;
    }
    // An image: a path ("image_file"), a reference into the image library ("image"), or nothing
    // (null, or an empty path) — the channel then carries no map.
    if (shift != Shift::None) {
        channel.erase("image");
        channel["image_file"] = movedImage(index, shift);
        return;
    }
    const bool none = value.is_null() || (value.is_string() && value.get_ref<const std::string&>().empty());
    if (none) {
        channel.erase("image");
        channel["image_file"] = "";
    } else if (target.leaf == "image_file") {
        channel.erase("image");
        channel["image_file"] = value;
    } else {
        channel.erase("image_file");
        channel["image"] = value;
    }
}

// --- 4. ONE READING --------------------------------------------------------------------------

/// A surface as PoseStudio's material: its values, and per slot the map's URI.
struct Reading {
    bool                                       ok = false;
    MaterialParams                             params;
    std::array<std::string, kMaterialMapCount> maps{};
    float                                      specularWithoutMask = 1.0f;
};

/// The surface @p mat (a scene material made the zone's alone) read by the importer's reader
/// and turned into PoseStudio's material as an import turns a zone.
Reading readSurface(const json& mat, const std::string& zone, const json& library, const json& images, const Definition& definition) {
    Reading reading;
    json    scene = json::array();
    scene.push_back(mat);
    MaterialBaseOverrides overrides;
    if (definition.crossFile && definition.entry != nullptr) {
        overrides.extraBases.emplace(definition.key, definition.entry);
        overrides.crossFileBase.emplace(&scene[0], definition.key);
    }
    std::unordered_map<std::string, FigureMaterial> parsed;
    try {
        parsed = parseMaterials(scene, library, images, &overrides);
    } catch (const std::exception&) {
        return reading;
    }
    const auto it = parsed.find(zone);
    if (it == parsed.end()) {
        return reading;
    }
    MeshData data;
    copyZoneMaterial(it->second, data);
    const int normalMode = data.normal.path.empty() ? 0 : data.normalMode;
    importedMaterialValues(data, normalMode, reading.params);
    const std::array<ImportedSlot, kMaterialMapCount> slots = importedSlots(data, normalMode);
    for (int i = 0; i < kMaterialMapCount; ++i) {
        reading.maps[static_cast<std::size_t>(i)] = slots[static_cast<std::size_t>(i)].path;
    }
    // A value read WITH a specular mask is the material's undiscounted weight (the decode
    // layer's rule for a mask that decodes); without one, the parser's discounted guess.
    reading.specularWithoutMask = data.specularWeight;
    if (!reading.maps[static_cast<std::size_t>(MaterialMap::SpecularMask)].empty()) {
        reading.params.specular = data.specularWeightWithMap;
    }
    reading.ok = true;
    return reading;
}

// --- The surfaces ------------------------------------------------------------------------------

/// The scene material that assigns a surface its definition, and the node it belongs to.
struct SceneMaterialRef {
    const json* material = nullptr;
    std::string node;
};

/// The own settings of a scene material (its core properties' channels and its studio block's
/// channels), as settings of the surface — each leaf that is there.
void ownSettingsOf(const json& material, std::vector<std::pair<std::vector<std::string>, const json*>>& out) {
    static const char* kLeaves[] = {"current_value", "value", "image_file", "image"};
    const auto         add = [&out](std::vector<std::string> head, const json& channel) {
        bool value = false;
        for (const char* leaf : kLeaves) {
            const auto it = channel.find(leaf);
            if (it == channel.end()) {
                continue;
            }
            std::string name = leaf;
            if (name == "current_value" || name == "value") {
                if (value) {
                    continue; // (current_value wins: it is read first)
                }
                value = true;
                name = "value";
            }
            std::vector<std::string> path = head;
            path.push_back(name);
            out.emplace_back(std::move(path), &(*it));
        }
    };
    for (auto it = material.begin(); it != material.end(); ++it) {
        if (it.key() == "extra" && it->is_array()) {
            for (const json& block : *it) {
                if (!block.is_object() || stringOf(block, "type") != "studio_material_channels" || !block.contains("channels") ||
                    !block["channels"].is_array()) {
                    continue;
                }
                for (const json& wrapper : block["channels"]) {
                    const auto ch = wrapper.find("channel");
                    if (ch != wrapper.end() && ch->is_object()) {
                        add({"extra", "studio_material_channels", "channels", urlDecode(stringOf(*ch, "id"))}, *ch);
                    }
                }
            }
        } else if (it->is_object() && it->contains("channel") && (*it)["channel"].is_object()) {
            add({it.key()}, (*it)["channel"]);
        }
    }
}

} // namespace

bool isMaterialPreset(const std::vector<std::uint8_t>& bytes) {
    const std::string head = presetHeadText(bytes);
    return head.find("\"preset_material\"") != std::string::npos || head.find("\"preset_hierarchical_material\"") != std::string::npos;
}

bool isMaterialPresetFile(const std::string& path) {
    const std::vector<std::uint8_t> head = presetFileHead(path);
    return !head.empty() && isMaterialPreset(head);
}

bool readMaterialPreset(const std::vector<std::uint8_t>& bytes, MaterialPreset& out, std::string& error, UriResolver* resolver,
                        const std::string& referringDir) {
    out = MaterialPreset();
    error.clear();
    json root;
    if (!parsePresetDocument(bytes, root, error)) {
        return false;
    }
    const std::string type = root.contains("asset_info") && root["asset_info"].is_object() ? stringOf(root["asset_info"], "type") : std::string();
    if (type != "preset_material" && type != "preset_hierarchical_material") {
        error = "This file is not a material preset" + (type.empty() ? std::string(".") : " (it is a \"" + type + "\" file).");
        return false;
    }
    out.hierarchical = type == "preset_hierarchical_material";
    const json  none = json::array();
    const json  noScene = json::object();
    const json& images = root.contains("image_library") ? root["image_library"] : none;
    const json& library = root.contains("material_library") ? root["material_library"] : none;
    const json& scene = root.contains("scene") && root["scene"].is_object() ? root["scene"] : noScene;

    // The nodes (a hierarchical preset), and which node each geometry belongs to.
    std::unordered_map<std::string, std::string> nodeOfGeometry;
    if (const auto nodes = scene.find("nodes"); nodes != scene.end() && nodes->is_array()) {
        for (const json& node : *nodes) {
            if (!node.is_object()) {
                continue;
            }
            MaterialPresetNode entry;
            entry.id = urlDecode(stringOf(node, "id"));
            const std::string url = stringOf(node, "url");
            entry.name = url.empty() ? urlDecode(stringOf(node, "name")) : nodeOf(url);
            if (const auto geometries = node.find("geometries"); geometries != node.end() && geometries->is_array()) {
                for (const json& geometry : *geometries) {
                    if (geometry.is_object()) {
                        nodeOfGeometry[urlDecode(stringOf(geometry, "id"))] = entry.id;
                    }
                }
            }
            out.nodes.push_back(std::move(entry));
        }
    }

    // 1. THE SETTINGS, per surface, in the order the file first names the surfaces.
    std::vector<SurfaceSettings>             surfaces;
    std::map<std::pair<std::string, std::string>, std::size_t> indexOf;
    const auto surfaceFor = [&](const std::string& node, const std::string& zone) -> SurfaceSettings& {
        const auto key = std::make_pair(node, zone);
        auto       it = indexOf.find(key);
        if (it == indexOf.end()) {
            it = indexOf.emplace(key, surfaces.size()).first;
            surfaces.push_back(SurfaceSettings{node, zone, {}});
        }
        return surfaces[it->second];
    };
    if (const auto animations = scene.find("animations"); animations != scene.end() && animations->is_array()) {
        for (const json& track : *animations) {
            if (!track.is_object()) {
                continue;
            }
            std::string              node;
            std::string              zone;
            std::vector<std::string> path;
            if (!parseTrackUrl(stringOf(track, "url"), node, zone, path)) {
                continue;
            }
            // (A track's value: its first key's — `keys: [[time, value]]`.)
            const auto keys = track.find("keys");
            if (keys == track.end() || !keys->is_array() || keys->empty() || !(*keys)[0].is_array() || (*keys)[0].size() < 2) {
                continue;
            }
            surfaceFor(node, zone).settings.push_back(Setting{std::move(path), &(*keys)[0][1]});
        }
    }
    // 2. THE DEFINITIONS: each scene material for the zones it lists, on its node.
    std::map<std::pair<std::string, std::string>, SceneMaterialRef> definitionOf;
    if (const auto materials = scene.find("materials"); materials != scene.end() && materials->is_array()) {
        for (const json& material : *materials) {
            if (!material.is_object()) {
                continue;
            }
            std::string node;
            if (out.hierarchical) {
                std::string geometry = urlDecode(stringOf(material, "geometry"));
                if (!geometry.empty() && geometry.front() == '#') {
                    geometry.erase(0, 1);
                }
                if (const auto it = nodeOfGeometry.find(geometry); it != nodeOfGeometry.end()) {
                    node = it->second;
                }
            }
            if (const auto groups = material.find("groups"); groups != material.end() && groups->is_array()) {
                for (const json& group : *groups) {
                    if (group.is_string()) {
                        const std::string zone = group.get<std::string>();
                        definitionOf.emplace(std::make_pair(node, zone), SceneMaterialRef{&material, node});
                        surfaceFor(node, zone); // (a surface with a definition and no tracks is still one)
                    }
                }
            }
        }
    }
    if (surfaces.empty()) {
        error = "The material preset names no surface.";
        return false;
    }

    std::vector<std::shared_ptr<const FigureDocument>> documents; // (definitions in other files, kept while read)
    int                                                 definitionsNotFound = 0;
    for (SurfaceSettings& surface : surfaces) {
        // The surface's scene material: its own node's, else — a track addressed to a node no
        // scene material names its geometry for — the one listed for the zone alone.
        const SceneMaterialRef* ref = nullptr;
        if (const auto it = definitionOf.find({surface.node, surface.zone}); it != definitionOf.end()) {
            ref = &it->second;
        } else {
            const SceneMaterialRef* only = nullptr;
            int                     count = 0;
            for (const auto& [key, candidate] : definitionOf) {
                if (key.second == surface.zone) {
                    only = &candidate;
                    ++count;
                }
            }
            ref = count == 1 ? only : nullptr;
        }
        Definition definition;
        json       mat = json::object();
        if (ref != nullptr) {
            mat = *ref->material;
            const std::string url = stringOf(mat, "url");
            if (url.size() >= 2 && url[0] == '#') {
                definition.entry = entryById(library, urlDecode(url.substr(1)));
                definition.images = &images;
            } else if (url.size() >= 2 && resolver != nullptr) {
                try {
                    const ResolvedUri resolved = resolver->resolve(url, referringDir);
                    if (resolved.resolved() && !resolved.fragment.empty()) {
                        const std::shared_ptr<const FigureDocument> document = resolver->loadDocument(resolved);
                        documents.push_back(document);
                        const json& other = document->root();
                        if (other.contains("material_library")) {
                            definition.entry = entryById(other["material_library"], resolved.fragment);
                        }
                        definition.images = other.contains("image_library") ? &other["image_library"] : &none;
                        definition.crossFile = true;
                        definition.key = resolved.path + '#' + resolved.fragment;
                    }
                } catch (const std::exception&) {
                    definition = Definition(); // (unreadable: the surface is read from its own settings)
                }
            }
            if (definition.entry == nullptr && url.size() >= 2) {
                ++definitionsNotFound;
            }
        }
        mat["groups"] = json::array({surface.zone});
        mat.erase("uv_set");

        // The scene material's OWN settings count as the preset's (a track of the same setting
        // wins: it is written after them).
        std::vector<std::pair<std::vector<std::string>, const json*>> own;
        if (ref != nullptr) {
            ownSettingsOf(*ref->material, own);
        }
        std::vector<std::pair<SettingTarget, const json*>> targets;
        for (const auto& [path, value] : own) {
            SettingTarget target;
            if (targetOf(path, target)) {
                targets.emplace_back(target, value);
            }
        }
        for (const Setting& setting : surface.settings) {
            SettingTarget target;
            if (targetOf(setting.path, target)) {
                targets.emplace_back(target, setting.value);
            }
        }

        // 3 + 4. Read three times: as it is, moved up, moved down.
        const auto readAs = [&](Shift shift) {
            json written = mat;
            for (std::size_t i = 0; i < targets.size(); ++i) {
                writeSetting(written, targets[i].first, *targets[i].second, definition, i, shift);
            }
            return readSurface(written, surface.zone, library, images, definition);
        };
        const Reading asIs = readAs(Shift::None);
        if (!asIs.ok) {
            out.notes.push_back("The surface \"" + surface.zone + "\" could not be read.");
            continue;
        }
        MaterialPresetSurface result;
        result.node = surface.node;
        result.zone = surface.zone;
        result.params = asIs.params;
        result.maps = asIs.maps;
        result.specularWithoutMask = asIs.specularWithoutMask;
        result.definition = ref != nullptr;
        result.settings = static_cast<int>(targets.size());
        if (targets.empty()) {
            // A definition and not one setting: the surface is the definition, whole.
            const json all = materialToJson(asIs.params, {});
            for (auto it = all.begin(); it != all.end(); ++it) {
                if (!neverNamed(it.key())) {
                    result.named.push_back(it.key());
                }
            }
            result.mapNamed.fill(true);
        } else {
            // 5. What the moves change is what the preset sets.
            const Reading up = readAs(Shift::Up);
            const Reading down = readAs(Shift::Down);
            const json    a = materialToJson(asIs.params, {});
            const json    b = up.ok ? materialToJson(up.params, {}) : json::object();
            const json    c = down.ok ? materialToJson(down.params, {}) : json::object();
            for (auto it = a.begin(); it != a.end(); ++it) {
                if (neverNamed(it.key())) {
                    continue;
                }
                const auto inB = b.find(it.key());
                const auto inC = c.find(it.key());
                if (inB == b.end() || inC == c.end() || *inB != *it || *inC != *it) {
                    result.named.push_back(it.key());
                }
            }
            for (std::size_t m = 0; m < result.maps.size(); ++m) {
                result.mapNamed[m] = !up.ok || !down.ok || up.maps[m] != asIs.maps[m] || down.maps[m] != asIs.maps[m];
            }
        }
        out.surfaces.push_back(std::move(result));
    }
    if (definitionsNotFound > 0) {
        out.notes.push_back(std::to_string(definitionsNotFound) +
                            (definitionsNotFound == 1 ? " surface's shader definition is" : " surfaces' shader definitions are") +
                            " in a file that was not found: the settings the preset names are applied, read without it.");
    }
    if (out.surfaces.empty()) {
        error = "No surface of the material preset could be read.";
        return false;
    }
    return true;
}

} // namespace pose
