// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_materialpreset.cpp
 * @brief The material-preset reader on presets of its own (CTest `material-preset-check`), and a
 *        report of what REAL presets read as.
 *
 * src/viewport/scene/materialpresetfile.h reads a content library's MATERIAL preset (a `.duf`
 * of asset type preset_material or preset_hierarchical_material: an object's named surfaces,
 * all at once) into per-surface materials, each with the values and texture slots the preset
 * SETS. Checked here on presets written in this file, in the format's own layout: what the
 * routing sniff says of each kind of `.duf`; a preset of one setting naming that setting alone
 * — also when the value it sets is the definition's own (a "strands on" preset); a colour
 * variant naming the base colour and its map; a map set to nothing emptying its slot; an image
 * named through the image library; a full surface; the scene material's own settings counted
 * as the preset's; a definition with no settings applied whole; a definition in ANOTHER file,
 * its image found through that file's library; a hierarchical preset's surfaces kept apart by
 * node (two zones of one name); tracks with no definition; a compressed preset; and what is no
 * material preset.
 *
 *     PoseStudioMaterialPresetCheck                          the checks; exit code = failures
 *     PoseStudioMaterialPresetCheck --report <file|folder>   what each material preset reads as,
 *                                   [--root <content root>]  one line each, and a tally
 *
 * No Qt, no device.
 */

#include "materialpresetfile.h"

#include "checktool.h"
#include "checktool_gzip.h"
#include "figuredocument.h" // readFileBytes
#include "materialparams.h"
#include "shaderpresetfile.h"
#include "uriresolver.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using checktool::check;
using checktool::note;
using checktool::section;
using nlohmann::json;
using pose::MaterialMap;
using pose::MaterialPreset;
using pose::MaterialPresetSurface;

namespace {

// --- Writing presets ------------------------------------------------------------------------------

/// A channel of the shader's studio block.
json channel(const std::string& id, json value, const std::string& type = "float") {
    return json{{"channel", {{"id", id}, {"type", type}, {"value", std::move(value)}}}};
}

/// A shader definition (a material_library entry) of the standard surface shader: a base colour
/// with a map, a glossy layer and a cutout, each a channel the figure reader reads.
json definition(const std::string& id, float roughness = 0.4f, const std::string& diffuseMap = "/Runtime/Textures/Test/base.jpg") {
    json def = {{"id", id}, {"type", "studio/material/uber"}};
    def["diffuse"] = {{"channel", {{"id", "diffuse"}, {"type", "color"}, {"value", {0.8, 0.8, 0.8}}, {"image_file", diffuseMap}}}};
    def["extra"] = json::array({json{{"type", "studio_material_channels"},
                                     {"channels", json::array({channel("Base Mixing", 0, "enum"), channel("Metallic Weight", 0.0),
                                                               channel("Glossy Layered Weight", 1.0), channel("Glossy Roughness", roughness),
                                                               channel("Glossy Reflectivity", 0.5), channel("Cutout Opacity", 1.0),
                                                               channel("Normal Map", 1.0)})}}});
    return def;
}

/// A track: the setting @p property of @p zone on @p node ("" = the selection), set to @p value.
json track(const std::string& node, const std::string& zone, const std::string& property, json value) {
    const std::string target = node.empty() ? std::string("name://@selection") : node;
    std::string       encoded = zone;
    for (std::size_t at = 0; (at = encoded.find(' ', at)) != std::string::npos;) {
        encoded.replace(at, 1, "%20");
    }
    return json{{"url", target + "#materials/" + encoded + ":?" + property}, {"keys", json::array({json::array({0, std::move(value)})})}};
}

/// A studio channel's property path, percent-encoded as the format writes it.
std::string studio(const std::string& id, const std::string& leaf = "value") {
    std::string encoded = id;
    for (std::size_t at = 0; (at = encoded.find(' ', at)) != std::string::npos;) {
        encoded.replace(at, 1, "%20");
    }
    return "extra/studio_material_channels/channels/" + encoded + "/" + leaf;
}

/// A preset_material document: a definition per zone and the tracks.
json materialPreset(const std::vector<std::pair<std::string, json>>& zones, const std::vector<json>& tracks,
                    const std::string& type = "preset_material") {
    json doc = {{"file_version", "0.6.0.0"}, {"asset_info", {{"id", "/Test/preset.duf"}, {"type", type}}}};
    doc["material_library"] = json::array();
    doc["scene"] = {{"materials", json::array()}, {"animations", json::array()}};
    for (const auto& [zone, def] : zones) {
        doc["material_library"].push_back(def);
        doc["scene"]["materials"].push_back(json{{"url", "#" + def["id"].get<std::string>()}, {"groups", json::array({zone})}});
    }
    for (const json& t : tracks) {
        doc["scene"]["animations"].push_back(t);
    }
    return doc;
}

std::vector<std::uint8_t> bytesOf(const json& doc) {
    const std::string text = doc.dump();
    return std::vector<std::uint8_t>(text.begin(), text.end());
}

bool read(const json& doc, MaterialPreset& out, std::string* error = nullptr, pose::UriResolver* resolver = nullptr,
          const std::string& dir = std::string()) {
    std::string why;
    const bool  ok = pose::readMaterialPreset(bytesOf(doc), out, why, resolver, dir);
    if (error != nullptr) {
        *error = why;
    }
    if (!ok) {
        note("refused: %s", why.c_str());
    }
    return ok;
}

bool named(const MaterialPresetSurface& s, const std::string& key) {
    return std::find(s.named.begin(), s.named.end(), key) != s.named.end();
}

std::string namedList(const MaterialPresetSurface& s) {
    std::string out;
    for (const std::string& key : s.named) {
        out += (out.empty() ? "" : ", ") + key;
    }
    return out.empty() ? std::string("(nothing)") : out;
}

int slotsNamed(const MaterialPresetSurface& s) {
    return static_cast<int>(std::count(s.mapNamed.begin(), s.mapNamed.end(), true));
}

const MaterialPresetSurface* surfaceOf(const MaterialPreset& preset, const std::string& node, const std::string& zone) {
    for (const MaterialPresetSurface& s : preset.surfaces) {
        if (s.node == node && s.zone == zone) {
            return &s;
        }
    }
    return nullptr;
}

std::size_t slot(MaterialMap map) {
    return static_cast<std::size_t>(map);
}

// --- The checks -----------------------------------------------------------------------------------

void checkSniff() {
    section("what a .duf is, by its first lines");
    const json material = materialPreset({{"Body", definition("Body")}}, {});
    json       hierarchical = material;
    hierarchical["asset_info"]["type"] = "preset_hierarchical_material";
    json shader = material;
    shader["asset_info"]["type"] = "preset_shader";
    json figure = {{"asset_info", {{"type", "figure"}}}, {"scene", json::object()}};
    check(pose::isMaterialPreset(bytesOf(material)), "a preset_material is a material preset");
    check(pose::isMaterialPreset(bytesOf(hierarchical)), "a preset_hierarchical_material is a material preset");
    check(pose::isMaterialPreset(checktool::gzip(material.dump())), "a compressed one is too");
    check(!pose::isMaterialPreset(bytesOf(shader)), "a shader preset is not");
    check(!pose::isShaderPreset(bytesOf(material)), "… and a material preset is no shader preset");
    check(!pose::isMaterialPreset(bytesOf(figure)), "a figure is not");
    MaterialPreset out;
    std::string    error;
    const bool     shaderRead = pose::readMaterialPreset(bytesOf(shader), out, error);
    check(!shaderRead && error.find("not a material preset") != std::string::npos,
          "reading a shader preset as a material preset is refused, saying what it is", error);
    const json empty = materialPreset({}, {});
    const bool emptyRead = pose::readMaterialPreset(bytesOf(empty), out, error);
    check(!emptyRead && !error.empty(), "a material preset that names no surface is refused", error);
}

void checkPartial() {
    section("a preset of one setting names that setting alone");
    MaterialPreset preset;
    if (!check(read(materialPreset({{"Hair", definition("Hair", 0.7f)}}, {track("", "Hair", studio("Cutout Opacity"), 0.0)}), preset),
               "a 'strands off' preset is read")) {
        return;
    }
    const MaterialPresetSurface& s = preset.surfaces.front();
    check(preset.surfaces.size() == 1 && s.zone == "Hair" && s.node.empty() && !preset.hierarchical, "one surface, Hair, of the selection");
    check(s.named.size() == 1 && named(s, "opacity") && s.params.opacity < 0.001f, "it names the opacity alone, at 0", namedList(s));
    check(slotsNamed(s) == 0, "and no texture slot");
    check(!named(s, "roughness") && std::abs(s.params.roughness - 0.7f) < 0.05f,
          "the definition's roughness is read (0.7) and NOT named: the zone keeps its own");

    section("… also where the value it sets is the definition's own");
    MaterialPreset on;
    if (check(read(materialPreset({{"Hair", definition("Hair")}}, {track("", "Hair", studio("Cutout Opacity"), 1.0)}), on),
              "a 'strands on' preset (the cutout at 1, as the definition has it) is read")) {
        check(on.surfaces.size() == 1 && named(on.surfaces.front(), "opacity") && on.surfaces.front().params.opacity > 0.999f,
              "it names the opacity, at 1", namedList(on.surfaces.front()));
    }
}

void checkColourAndMaps() {
    section("a colour variant: the base colour and its map");
    MaterialPreset preset;
    if (!check(read(materialPreset({{"Fabric", definition("Fabric")}},
                                   {track("", "Fabric", "diffuse/value", json::array({1.0, 0.0, 0.0})),
                                    track("", "Fabric", "diffuse/image_file", "/Runtime/Textures/Test/red.jpg")}),
                    preset),
               "read")) {
        return;
    }
    const MaterialPresetSurface& s = preset.surfaces.front();
    check(named(s, "baseColor") && s.params.baseColor.r > 0.9f && s.params.baseColor.g < 0.05f, "the base colour is named, red", namedList(s));
    check(s.mapNamed[slot(MaterialMap::BaseColor)] && s.maps[slot(MaterialMap::BaseColor)] == "/Runtime/Textures/Test/red.jpg",
          "the base colour's slot is named, with the variant's map", s.maps[slot(MaterialMap::BaseColor)]);
    check(!named(s, "roughness") && !named(s, "opacity") && !named(s, "metalness"), "nothing else is named", namedList(s));
    check(slotsNamed(s) == 1, "and no other slot", std::to_string(slotsNamed(s)));

    section("a map set to nothing empties its slot");
    MaterialPreset cleared;
    json           def = definition("Skin");
    def["extra"][0]["channels"].push_back(json{{"channel", {{"id", "Normal Map"}, {"value", 1.0}, {"image_file", "/Runtime/n.png"}}}});
    if (check(read(materialPreset({{"Skin", def}}, {track("", "Skin", studio("Normal Map", "image_file"), nullptr)}), cleared), "read")) {
        const MaterialPresetSurface& c = cleared.surfaces.front();
        check(c.mapNamed[slot(MaterialMap::Normal)] && c.maps[slot(MaterialMap::Normal)].empty(), "the normal map's slot is named, and empty");
    }

    section("an image named through the image library");
    json withLibrary = materialPreset({{"Wood", definition("Wood")}}, {track("", "Wood", "diffuse/image", "#oak")});
    withLibrary["image_library"] = json::array({json{{"id", "oak"}, {"map", json::array({json{{"url", "/Runtime/Textures/Test/oak.jpg"}}})}}});
    MaterialPreset library;
    if (check(read(withLibrary, library), "read")) {
        const MaterialPresetSurface& w = library.surfaces.front();
        check(w.mapNamed[slot(MaterialMap::BaseColor)] && w.maps[slot(MaterialMap::BaseColor)] == "/Runtime/Textures/Test/oak.jpg",
              "the base colour's map is the library entry's file", w.maps[slot(MaterialMap::BaseColor)]);
    }
}

void checkFullAndOwn() {
    section("a full surface names every value its settings reach");
    MaterialPreset preset;
    const json     tracks = json::array({track("", "Metal", "diffuse/value", json::array({0.9, 0.8, 0.5})),
                                         track("", "Metal", studio("Metallic Weight"), 1.0), track("", "Metal", studio("Glossy Roughness"), 0.2),
                                         track("", "Metal", studio("Glossy Layered Weight"), 1.0), track("", "Metal", studio("Cutout Opacity"), 1.0),
                                         track("", "Metal", studio("Render Priority"), 0)});
    if (!check(read(materialPreset({{"Metal", definition("Metal")}}, std::vector<json>(tracks.begin(), tracks.end())), preset), "read")) {
        return;
    }
    const MaterialPresetSurface& s = preset.surfaces.front();
    check(named(s, "baseColor") && named(s, "metalness") && named(s, "roughness") && named(s, "opacity"),
          "colour, metalness, roughness and opacity are named", namedList(s));
    check(s.params.metalness > 0.99f && std::abs(s.params.roughness - 0.2f) < 0.05f, "metal, at roughness 0.2");
    check(s.settings == 6, "six settings counted (a render priority among them, which names nothing)", std::to_string(s.settings));

    section("the scene material's own settings count as the preset's");
    json own = materialPreset({{"Glass", definition("Glass")}}, {track("", "Glass", "diffuse/value", json::array({0.2, 0.2, 0.2}))});
    own["scene"]["materials"][0]["extra"] =
        json::array({json{{"type", "studio_material_channels"}, {"channels", json::array({channel("Cutout Opacity", 0.25)})}}});
    MaterialPreset ownRead;
    if (check(read(own, ownRead), "read")) {
        const MaterialPresetSurface& g = ownRead.surfaces.front();
        check(named(g, "opacity") && std::abs(g.params.opacity - 0.25f) < 0.01f && named(g, "baseColor"),
              "the scene material's cutout (0.25) is named beside the track's colour", namedList(g));
    }

    section("a definition and not one setting is applied whole");
    MaterialPreset whole;
    if (check(read(materialPreset({{"Plain", definition("Plain", 0.55f)}}, {}), whole), "read")) {
        const MaterialPresetSurface& p = whole.surfaces.front();
        check(named(p, "roughness") && named(p, "baseColor") && slotsNamed(p) == pose::kMaterialMapCount,
              "every value and every slot is named", std::to_string(p.named.size()) + " values");
        check(!named(p, "smoothByAngle") && !named(p, "overlays"), "never the object's smoothing or overlays");
    }
}

void checkCrossFile() {
    section("a definition in another file, its image read through THAT file's library");
    checktool::TempDir dir("materialpreset");
    if (!dir.valid()) {
        return;
    }
    std::filesystem::create_directories(dir.file("data/Test"));
    json defs = {{"asset_info", {{"type", "material"}}}};
    json def = definition("SkinBase", 0.62f, "");
    def["diffuse"]["channel"].erase("image_file");
    def["diffuse"]["channel"]["image"] = "#skin";
    defs["material_library"] = json::array({def});
    defs["image_library"] = json::array({json{{"id", "skin"}, {"map", json::array({json{{"url", "/Runtime/Textures/Test/skin.jpg"}}})}}});
    std::ofstream(dir.file("data/Test/defs.dsf"), std::ios::binary) << defs.dump();
    json preset = {{"asset_info", {{"type", "preset_material"}}}};
    preset["scene"] = {{"materials", json::array({json{{"url", "/data/Test/defs.dsf#SkinBase"}, {"groups", json::array({"Torso"})}}})},
                       {"animations", json::array({track("", "Torso", "diffuse/value", json::array({0.7, 0.5, 0.4}))})}};
    pose::UriResolver resolver({dir.path().generic_string()});
    MaterialPreset    out;
    if (!check(read(preset, out, nullptr, &resolver, dir.path().generic_string()), "read with a resolver")) {
        return;
    }
    const MaterialPresetSurface& s = out.surfaces.front();
    check(named(s, "baseColor") && !s.mapNamed[slot(MaterialMap::BaseColor)], "the colour is named, its map not", namedList(s));
    check(s.maps[slot(MaterialMap::BaseColor)] == "/Runtime/Textures/Test/skin.jpg",
          "the map kept from the other file's definition is that file's image", s.maps[slot(MaterialMap::BaseColor)]);
    check(std::abs(s.params.roughness - 0.62f) < 0.05f && out.notes.empty(), "its roughness is the definition's, and nothing is noted");
    MaterialPreset unresolved;
    if (check(read(preset, unresolved), "read without one")) {
        check(!unresolved.notes.empty() && named(unresolved.surfaces.front(), "baseColor"),
              "the colour is still applied, and the missing definition noted", unresolved.notes.empty() ? "" : unresolved.notes.front());
    }
}

void checkHierarchical() {
    section("a hierarchical preset keeps its nodes' surfaces apart");
    json doc = {{"asset_info", {{"type", "preset_hierarchical_material"}}}};
    doc["material_library"] = json::array({definition("Moisture"), definition("LashMoisture")});
    doc["scene"] = {
        {"nodes", json::array({json{{"id", "Fig"}, {"url", "name://@selection/Fig:"}, {"geometries", json::array({json{{"id", "Fig-1"}}})}},
                               json{{"id", "FigEyelashes"},
                                    {"url", "name://@selection/FigEyelashes:"},
                                    {"parent", "#Fig"},
                                    {"geometries", json::array({json{{"id", "geometry"}}})}}})},
        {"materials", json::array({json{{"url", "#Moisture"}, {"geometry", "#Fig-1"}, {"groups", json::array({"EyeMoisture"})}},
                                   json{{"url", "#LashMoisture"}, {"geometry", "#geometry"}, {"groups", json::array({"EyeMoisture"})}}})},
        {"animations", json::array({track("Fig", "EyeMoisture", studio("Cutout Opacity"), 0.1),
                                    track("FigEyelashes", "EyeMoisture", studio("Cutout Opacity"), 0.9),
                                    track("FigEyelashes", "Eyelashes", "diffuse/value", json::array({0.05, 0.05, 0.05}))})}};
    MaterialPreset preset;
    if (!check(read(doc, preset), "read")) {
        return;
    }
    check(preset.hierarchical && preset.nodes.size() == 2 && preset.nodes[1].name == "FigEyelashes", "two nodes, named");
    const MaterialPresetSurface* body = surfaceOf(preset, "Fig", "EyeMoisture");
    const MaterialPresetSurface* lash = surfaceOf(preset, "FigEyelashes", "EyeMoisture");
    const MaterialPresetSurface* lashes = surfaceOf(preset, "FigEyelashes", "Eyelashes");
    check(body != nullptr && lash != nullptr && lashes != nullptr && preset.surfaces.size() == 3, "three surfaces, by node and zone");
    if (body != nullptr && lash != nullptr) {
        check(std::abs(body->params.opacity - 0.1f) < 0.01f && std::abs(lash->params.opacity - 0.9f) < 0.01f,
              "the two EyeMoisture surfaces have their own opacities (0.1 and 0.9)");
        check(body->definition && lash->definition, "each read over its own node's definition");
    }
    if (lashes != nullptr) {
        check(!lashes->definition && named(*lashes, "baseColor") && lashes->named.size() == 1,
              "a surface with tracks and no definition names what its tracks set", namedList(*lashes));
    }
    MaterialPreset compressed;
    std::string    error;
    check(pose::readMaterialPreset(checktool::gzip(doc.dump()), compressed, error) && compressed.surfaces.size() == 3,
          "the same preset, compressed, reads the same");
}

// --- The report --------------------------------------------------------------------------------------

/// The content root of a file: the nearest folder above it that holds a data or Runtime folder.
std::string contentRootOf(const std::filesystem::path& file) {
    std::error_code ec;
    for (std::filesystem::path dir = file.parent_path(); !dir.empty() && dir.has_relative_path(); dir = dir.parent_path()) {
        if (std::filesystem::is_directory(dir / "data", ec) || std::filesystem::is_directory(dir / "Runtime", ec)) {
            return dir.generic_string();
        }
        if (dir == dir.parent_path()) {
            break;
        }
    }
    return std::string();
}

int report(const std::string& target, const std::string& extraRoot, bool everySurface) {
    std::vector<std::filesystem::path> files;
    std::error_code                    ec;
    if (std::filesystem::is_directory(target, ec)) {
        for (auto it = std::filesystem::recursive_directory_iterator(target, std::filesystem::directory_options::skip_permission_denied, ec);
             it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) {
                break;
            }
            std::string ext = it->path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (it->is_regular_file(ec) && ext == ".duf") {
                files.push_back(it->path());
            }
        }
    } else {
        files.emplace_back(target);
    }
    std::sort(files.begin(), files.end());
    int                        presets = 0;
    int                        read = 0;
    int                        refused = 0;
    long long                  surfaces = 0;
    long long                  withNothing = 0;
    long long                  definitionLess = 0;
    long long                  namedValues = 0;
    long long                  namedSlots = 0;
    std::map<std::string, int> refusals;
    std::map<std::string, int> notes;
    std::map<std::string, int> keys;
    const auto                 start = std::chrono::steady_clock::now();
    std::map<std::string, std::unique_ptr<pose::UriResolver>> resolvers;
    for (const std::filesystem::path& file : files) {
        const std::string path = file.generic_string();
        if (!pose::isMaterialPresetFile(path)) {
            continue;
        }
        ++presets;
        const std::string root = contentRootOf(file);
        auto&             resolver = resolvers[root];
        if (!resolver) {
            std::vector<std::string> roots;
            if (!root.empty()) {
                roots.push_back(root);
            }
            if (!extraRoot.empty()) {
                roots.push_back(extraRoot);
            }
            resolver = std::make_unique<pose::UriResolver>(roots);
        }
        MaterialPreset preset;
        std::string    error;
        bool           ok = false;
        try {
            ok = pose::readMaterialPreset(pose::readFileBytes(path), preset, error, resolver.get(), file.parent_path().generic_string());
        } catch (const std::exception& e) {
            error = std::string("threw: ") + e.what();
        }
        if (resolvers.size() > 8) {
            resolvers.clear(); // (each keeps every document it loaded)
        }
        if (!ok) {
            ++refused;
            ++refusals[error.substr(0, 80)];
            std::printf("REFUSED %s: %s\n", path.c_str(), error.c_str());
            continue;
        }
        ++read;
        int values = 0;
        int slots = 0;
        for (const MaterialPresetSurface& s : preset.surfaces) {
            ++surfaces;
            values += static_cast<int>(s.named.size());
            slots += slotsNamed(s);
            withNothing += (s.named.empty() && slotsNamed(s) == 0) ? 1 : 0;
            definitionLess += s.definition ? 0 : 1;
            for (const std::string& key : s.named) {
                ++keys[key];
            }
        }
        namedValues += values;
        namedSlots += slots;
        for (const std::string& n : preset.notes) {
            ++notes[n.substr(0, 90)];
        }
        std::printf("%s %s: %zu surfaces, %d values and %d slots named%s\n", preset.hierarchical ? "HIER" : "MAT ", path.c_str(),
                    preset.surfaces.size(), values, slots, preset.notes.empty() ? "" : " (notes)");
        if (everySurface) {
            for (const MaterialPresetSurface& s : preset.surfaces) {
                std::printf("    %s%s%s: %s, %d settings, %d slots; %s\n", s.node.c_str(), s.node.empty() ? "" : " / ", s.zone.c_str(),
                            s.definition ? "a definition" : "no definition", s.settings, slotsNamed(s), namedList(s).c_str());
            }
        }
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("\n%d material presets: %d read, %d refused, in %.1f s\n", presets, read, refused, seconds);
    std::printf("%lld surfaces: %lld with nothing named, %lld with no definition; %.1f values and %.1f slots named a surface on average\n",
                surfaces, withNothing, definitionLess, surfaces > 0 ? static_cast<double>(namedValues) / surfaces : 0.0,
                surfaces > 0 ? static_cast<double>(namedSlots) / surfaces : 0.0);
    for (const auto& [why, count] : refusals) {
        std::printf("  refused %5d  %s\n", count, why.c_str());
    }
    for (const auto& [why, count] : notes) {
        std::printf("  noted   %5d  %s\n", count, why.c_str());
    }
    std::printf("values named, by key:\n");
    std::vector<std::pair<int, std::string>> byCount;
    for (const auto& [key, count] : keys) {
        byCount.emplace_back(count, key);
    }
    std::sort(byCount.rbegin(), byCount.rend());
    for (const auto& [count, key] : byCount) {
        std::printf("  %6d  %s\n", count, key.c_str());
    }
    return 0;
}

const char* const kUsage =
    "usage: PoseStudioMaterialPresetCheck                     the checks of the material-preset reader (CTest material-preset-check)\n"
    "       PoseStudioMaterialPresetCheck --report <file|folder> [--root <content root>] [--surfaces]\n"
    "                                                         what each material preset reads as, one line each (with\n"
    "                                                         --surfaces a line for each surface too), and a tally\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {{"--report", 1}}, kUsage); code >= 0) {
        return code;
    }
    if (argc >= 3 && std::string(argv[1]) == "--report") {
        std::string root;
        bool        everySurface = false;
        for (int i = 3; i < argc; ++i) {
            if (std::string(argv[i]) == "--root" && i + 1 < argc) {
                root = argv[++i];
            } else if (std::string(argv[i]) == "--surfaces") {
                everySurface = true;
            }
        }
        return report(argv[2], root, everySurface);
    }
    checkSniff();
    checkPartial();
    checkColourAndMaps();
    checkFullAndOwn();
    checkCrossFile();
    checkHierarchical();
    return checktool::finish();
}
