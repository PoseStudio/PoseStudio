// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file figureutils.cpp
 * @brief Implementation of the shared figure-importer helpers. See figureutils.h.
 */

#include "figureutils.h"

#include "asciilower.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <initializer_list>
#include <utility>

namespace pose {

ChannelRef parseChannelRef(const std::string& ref) {
    ChannelRef out;
    std::string rest = ref;
    // Strip a leading "NodeName:" scope — but only when the colon precedes any '/' AND any '#',
    // so a colon inside a path or fragment ("/data/x.dsf#Some:Channel", "#Some:Channel") isn't
    // mistaken for a scope separator. (No scope holds a '#': it is a node's name.)
    if (const std::size_t colon = rest.find(':'); colon != std::string::npos) {
        const std::size_t slash = rest.find('/');
        const std::size_t hash = rest.find('#');
        if ((slash == std::string::npos || colon < slash) && (hash == std::string::npos || colon < hash)) {
            out.scope = rest.substr(0, colon);
            rest = rest.substr(colon + 1);
        }
    }
    const std::size_t q = rest.find('?');
    out.fileUrl = (q == std::string::npos) ? rest : rest.substr(0, q);
    out.property = (q == std::string::npos) ? std::string() : rest.substr(q + 1);
    const std::size_t hash = out.fileUrl.find('#');
    out.rawKey = (hash == std::string::npos) ? out.fileUrl : out.fileUrl.substr(hash + 1);
    out.decodedKey = urlDecode(out.rawKey);
    return out;
}

std::string urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            auto hexVal = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            const int hi = hexVal(s[i + 1]);
            const int lo = hexVal(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string referencedId(const std::string& reference) {
    const std::size_t hash = reference.find('#');
    return urlDecode(hash == std::string::npos ? reference : reference.substr(hash + 1));
}

int axisIndex(char letter) {
    switch (letter) {
        case 'x': return 0;
        case 'y': return 1;
        case 'z': return 2;
        default:  return -1;
    }
}

std::string toLowerAscii(std::string s) {
    // util/asciilower.h's rule — A-Z only, whatever the process locale. (std::tolower, which
    // stood here, follows the locale: in a single-byte one it rewrites the bytes of a UTF-8 name.)
    return asciiLower(std::move(s));
}

std::string directoryOf(const std::string& path) {
    return std::filesystem::path(path).parent_path().string();
}

bool channelDefault(const nlohmann::json& channel, double& out) {
    return numberOf(channel, "value", out) || numberOf(channel, "current_value", out);
}

const nlohmann::json& valuesArray(const nlohmann::json& node) {
    if (node.is_object()) {
        const auto it = node.find("values");
        if (it != node.end()) {
            return *it;
        }
    }
    return node;
}

const nlohmann::json* childOf(const nlohmann::json* node, const char* key) {
    if (!node) {
        return nullptr;
    }
    const auto it = node->find(key);
    return it == node->end() ? nullptr : &(*it);
}

// (json::find is safe on any type: it returns end() for a value that is no object.)

std::string stringOf(const nlohmann::json& object, const char* key, const std::string& fallback) {
    const auto it = object.find(key);
    return (it != object.end() && it->is_string()) ? it->get<std::string>() : fallback;
}

bool boolOf(const nlohmann::json& object, const char* key, bool fallback) {
    const auto it = object.find(key);
    if (it == object.end()) {
        return fallback;
    }
    if (it->is_boolean()) {
        return it->get<bool>();
    }
    return it->is_number() ? it->get<double>() != 0.0 : fallback;
}

// A BOOLEAN reads as 0 / 1 in the two below, as nlohmann's own get<float>() / get<int>() read
// it: a channel that is a switch writes its value as true / false, and a corrective's enable gate
// — a boolean channel whose default is true — must come out as 1 (read as "not a number", every
// corrective behind such a gate was folded to 0 and dropped).
float floatOf(const nlohmann::json& object, const char* key, float fallback) {
    const auto it = object.find(key);
    return (it != object.end() && (it->is_number() || it->is_boolean())) ? it->get<float>() : fallback;
}

int intOf(const nlohmann::json& object, const char* key, int fallback) {
    const auto it = object.find(key);
    return (it != object.end() && (it->is_number() || it->is_boolean())) ? it->get<int>() : fallback;
}

bool numberOf(const nlohmann::json& object, const char* key, double& out) {
    const auto it = object.find(key);
    if (it == object.end()) {
        return false;
    }
    if (it->is_number()) {
        out = it->get<double>();
        return true;
    }
    if (it->is_boolean()) {
        out = it->get<bool>() ? 1.0 : 0.0;
        return true;
    }
    return false;
}

const nlohmann::json* findGeometryEntry(const nlohmann::json& doc, const std::string& fragment) {
    const auto it = doc.find("geometry_library");
    if (it == doc.end() || !it->is_array() || it->empty()) {
        return nullptr;
    }
    if (!fragment.empty()) {
        for (const auto& g : *it) {
            if (stringOf(g, "id") == fragment) {
                return &g;
            }
        }
    }
    return &(*it)[0];
}

std::size_t geometryVertexCount(const nlohmann::json& doc) {
    const auto gl = doc.find("geometry_library");
    if (gl == doc.end() || !gl->is_array() || gl->empty()) {
        return 0;
    }
    const auto verts = gl->front().find("vertices");
    if (verts == gl->front().end()) {
        return 0;
    }
    if (const auto count = verts->find("count"); count != verts->end() && count->is_number()) {
        return count->get<std::size_t>();
    }
    const auto values = verts->find("values");
    return (values != verts->end() && values->is_array()) ? values->size() : 0;
}

const nlohmann::json* findModifierById(const nlohmann::json& doc, const std::string& id) {
    const auto lib = doc.find("modifier_library");
    if (lib == doc.end() || !lib->is_array()) {
        return nullptr;
    }
    for (const auto& m : *lib) {
        if (stringOf(m, "id") == id) {
            return &m;
        }
    }
    return nullptr;
}

const nlohmann::json* findMorphModifier(const nlohmann::json& doc, const std::string& fragment) {
    // The modifier the fragment names, and only that one: its morph — or nothing, for a control or
    // a scale, and nothing for an id the file does not define. Neither may borrow the shape of
    // whatever else the file holds: a morph driven by id alone, whose own file was not installed,
    // was once "found" in the file of the head that drives it and the head baked a second time.
    const nlohmann::json* modifier = fragment.empty() ? nullptr : findModifierById(doc, fragment);
    return (modifier && modifier->contains("morph")) ? modifier : nullptr;
}

float channelScalar(const nlohmann::json& channel, float fallback) {
    for (const char* key : {"current_value", "value"}) {
        const auto it = channel.find(key);
        if (it != channel.end() && it->is_number()) {
            return it->get<float>();
        }
    }
    return fallback;
}

bool channelBool(const nlohmann::json& channel, bool fallback) {
    for (const char* key : {"current_value", "value"}) {
        const auto it = channel.find(key);
        if (it != channel.end()) {
            if (it->is_boolean()) {
                return it->get<bool>();
            }
            if (it->is_number()) {
                return it->get<float>() != 0.0f;
            }
        }
    }
    return fallback;
}

bool rgbOf(const nlohmann::json& value, glm::vec3& out) {
    if (value.is_array() && value.size() >= 3 && value[0].is_number() && value[1].is_number() &&
        value[2].is_number()) {
        out = glm::vec3(value[0].get<float>(), value[1].get<float>(), value[2].get<float>());
        return true;
    }
    return false;
}

bool channelColor(const nlohmann::json& channel, glm::vec3& out) {
    for (const char* key : {"current_value", "value"}) {
        const auto it = channel.find(key);
        if (it != channel.end() && rgbOf(*it, out)) {
            return true;
        }
    }
    return false;
}

namespace {

// The URI of one image_library entry: its first layer that IS an image (see imageValueUri), and
// how many layers it has.
std::string libraryEntryUri(const nlohmann::json& entry, int* layers) {
    const auto map = entry.find("map");
    if (map == entry.end() || !map->is_array() || map->empty()) {
        return std::string();
    }
    if (layers != nullptr) {
        *layers = static_cast<int>(map->size());
    }
    for (const nlohmann::json& layer : *map) {
        if (std::string url = stringOf(layer, "url"); !url.empty()) {
            return url;
        }
    }
    return std::string();
}

} // namespace

std::string imageValueUri(const nlohmann::json& value, const nlohmann::json& imageLibrary, int* layers) {
    if (layers != nullptr) {
        *layers = 0;
    }
    if (value.is_string()) {
        const std::string& text = value.get_ref<const std::string&>();
        if (text.empty() || text[0] != '#') {
            if (layers != nullptr && !text.empty()) {
                *layers = 1;
            }
            return text;
        }
        const std::string id = urlDecode(text.substr(1));
        if (imageLibrary.is_array()) {
            for (const nlohmann::json& entry : imageLibrary) {
                if (stringOf(entry, "id") == id || stringOf(entry, "name") == id) {
                    return libraryEntryUri(entry, layers);
                }
            }
        }
        return std::string();
    }
    // (A boolean is no index: is_number_integer is false for one.)
    if (value.is_number_integer() && imageLibrary.is_array()) {
        const long long index = value.get<long long>();
        if (index >= 0 && static_cast<unsigned long long>(index) < imageLibrary.size()) {
            return libraryEntryUri(imageLibrary[static_cast<std::size_t>(index)], layers);
        }
    }
    return std::string();
}

std::string channelImageUri(const nlohmann::json& channel, const nlohmann::json& imageLibrary) {
    // (An EMPTY path names nothing: the library reference beside it is then the map.)
    if (const auto file = channel.find("image_file");
        file != channel.end() && file->is_string() && !file->get_ref<const std::string&>().empty()) {
        return imageValueUri(*file, imageLibrary);
    }
    if (const auto image = channel.find("image"); image != channel.end()) {
        return imageValueUri(*image, imageLibrary);
    }
    return std::string();
}

glm::vec3 restVec3Channels(const nlohmann::json& arr) {
    glm::vec3 out(0.0f);
    if (!arr.is_array()) {
        return out;
    }
    for (int i = 0; i < 3 && i < static_cast<int>(arr.size()); ++i) {
        const nlohmann::json& ch = arr[i];
        if (const auto v = ch.find("value"); v != ch.end() && v->is_number()) {
            out[i] = v->get<float>();
        } else if (const auto cv = ch.find("current_value"); cv != ch.end() && cv->is_number()) {
            out[i] = cv->get<float>();
        }
    }
    return out;
}

} // namespace pose
