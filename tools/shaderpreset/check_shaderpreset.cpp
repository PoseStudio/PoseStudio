// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_shaderpreset.cpp
 * @brief The shader-preset reader on presets of its own (CTest `shader-preset-check`), and a
 *        report of what REAL presets read as.
 *
 * src/viewport/scene/shaderpresetfile.h turns a content library's shader preset (a `.duf`
 * file of asset type preset_shader, gzip-compressed or plain) into a PoseStudio material.
 * Checked here on presets written in this file, in the format's own layout — a shader
 * definition in the material library, the preset's values as tracks on "the selection's
 * materials": the three base mixing modes; colors taken from display to linear; the top coat
 * as a clear coat and merged; metallic flakes; refraction, translucency, sheen, the thin film,
 * emission and its units; the relief and the tiling; a glossiness map read inverted; a map's
 * mean deciding metal from dielectric; partial presets read onto a standing material; and
 * what is NOT a shader preset this reader reads.
 *
 *     PoseStudioShaderPresetCheck                          the checks; exit code = failures
 *     PoseStudioShaderPresetCheck --report <file|folder>   what each preset reads as, one line
 *                                 [--root <content root>]  each, and a tally (with a content
 *                                                          root, maps are decoded for their
 *                                                          mean color, as the application does)
 *     PoseStudioShaderPresetCheck --report-all <file|folder> [--root …]
 *                                                          the same, and under each preset EVERY
 *                                                          value at full precision, every map's
 *                                                          file and every note: what two builds
 *                                                          of the reader are compared by
 *
 * No Qt, no device.
 */

#include "shaderpresetfile.h"

#include "checktool.h"
#include "checktool_gzip.h"
#include "colorcurves.h"
#include "figuredocument.h" // readFileBytes
#include "figureutils.h"    // urlDecode

#include <nlohmann/json.hpp>
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using nlohmann::json;
using pose::MaterialMap;
using pose::MaterialParams;
using pose::ShaderPresetMaterial;

using checktool::check;

bool about(float a, float b, float tolerance = 2e-3f) {
    return std::fabs(a - b) <= tolerance;
}

bool about(const glm::vec3& a, float r, float g, float b, float tolerance = 2e-3f) {
    return about(a.x, r, tolerance) && about(a.y, g, tolerance) && about(a.z, b, tolerance);
}

float lin(float display) {
    return pose::colorcurves::srgbToLinear(display);
}

// --- A preset written here ---------------------------------------------------------------------

/// The standard shader's settings and their defaults, as a preset's definition carries them
/// (the ones the reader asks for; a real definition has about a hundred).
json defaults() {
    return json{{"Base Mixing", 0},
                {"Metallic Weight", 0.0},
                {"Diffuse Weight", 1.0},
                {"Diffuse Roughness", 0.0},
                {"Glossy Weight", 0.0},
                {"Glossy Layered Weight", 1.0},
                {"Glossy Color", {1.0, 1.0, 1.0}},
                {"Glossy Specular", {0.2313726, 0.2313726, 0.2313726}},
                {"Glossy Reflectivity", 0.5},
                {"Glossy Roughness", 0.5},
                {"Glossiness", 1.0},
                {"Glossy Anisotropy", 0.0},
                {"Glossy Anisotropy Rotations", 0.0},
                {"Roughness Squared", true},
                {"Share Glossy Inputs", true},
                {"Refraction Weight", 0.0},
                {"Refraction Index", 1.5},
                {"Refraction Color", {1.0, 1.0, 1.0}},
                {"Refraction Roughness", 0.0},
                {"Refraction Glossiness", 1.0},
                {"Abbe", 0.0},
                {"Thin Walled", false},
                {"Transmitted Color", {1.0, 1.0, 1.0}},
                {"Transmitted Measurement Distance", 0.1},
                {"Translucency Weight", 0.0},
                {"Translucency Color", {1.0, 1.0, 1.0}},
                {"SSS Direction", 0.0},
                {"Scattering Measurement Distance", 0.1},
                {"Backscattering Weight", 0.0},
                {"Backscattering Color", {1.0, 1.0, 1.0}},
                {"Backscattering Roughness", 0.5},
                {"Backscattering Glossiness", 0.5},
                {"Metallic Flakes Weight", 0.0},
                {"Metallic Flakes Color", {1.0, 1.0, 1.0}},
                {"Metallic Flakes Roughness", 0.0},
                {"Metallic Flakes Glossiness", 1.0},
                {"Metallic Flakes Size", 0.001},
                {"Metallic Flakes Density", 1.0},
                {"Top Coat Weight", 0.0},
                {"Top Coat Color", {1.0, 1.0, 1.0}},
                {"Top Coat Roughness", 0.0},
                {"Top Coat Glossiness", 1.0},
                {"Top Coat Layering Mode", 0},
                {"Reflectivity", 0.5},
                {"Top Coat IOR", 1.5},
                {"Top Coat Curve Normal", 0.04},
                {"Top Coat Anisotropy", 0.0},
                {"Top Coat Rotations", 0.0},
                {"Top Coat Bump", 1.0},
                {"Top Coat Thin Film", 0.0},
                {"Top Coat Thin Film IOR", 1.5},
                {"Base Thin Film", 0.0},
                {"Base Thin Film IOR", 1.5},
                {"Bump Strength", 1.0},
                {"Normal Map", 1.0},
                {"Displacement Strength", 1.0},
                {"Minimum Displacement", -0.1},
                {"Maximum Displacement", 0.1},
                {"SubD Displacement Level", 0},
                {"Cutout Opacity", 1.0},
                {"Emission Color", {0.0, 0.0, 0.0}},
                {"Emission Temperature", 6500.0},
                {"Luminance", 1500.0},
                {"Luminance Units", 0},
                {"Luminous Efficacy", 15.0},
                {"Horizontal Tiles", 1.0},
                {"Vertical Tiles", 1.0},
                {"Horizontal Offset", 0.0},
                {"Vertical Offset", 0.0},
                {"Tags", ""},
                {"Render Priority", 3}};
}

std::string encoded(const std::string& name) {
    std::string out;
    for (const char c : name) {
        if (c == ' ') {
            out += "%20";
        } else if (c == '/') {
            out += "%2F";
        } else {
            out += c;
        }
    }
    return out;
}

/// One track of a preset: a setting's value or its map.
json track(const std::string& setting, const char* leaf, const json& value) {
    const std::string path = setting == "diffuse" ? std::string("diffuse") : "extra/studio_material_channels/channels/" + encoded(setting);
    return json{{"url", "name://@selection#materials:?" + path + "/" + leaf}, {"keys", json::array({json::array({0, value})})}};
}

struct Spec {
    json                               values = json::object(); ///< Settings the preset dials (over the defaults).
    std::map<std::string, json>        images;                  ///< Setting -> image_file (a string or null), or an image-library index.
    bool                               full = true;             ///< Name every setting (a surface) or only `values` / `images` (a part).
    bool                               definition = true;       ///< Carry the shader's definition in the material library.
    std::string                        type = "preset_shader";
    bool                               standardShader = true;   ///< false: a definition with no base mixing mode (another shader).
    json                               imageLibrary = json::array();
};

std::string presetText(const Spec& spec) {
    json all = defaults();
    if (!spec.standardShader) {
        all.erase("Base Mixing");
    }
    json root;
    root["file_version"] = "0.6.0.0";
    root["asset_info"] = {{"id", "/Shader%20Presets/Test/Test.duf"}, {"type", spec.type}};
    if (!spec.imageLibrary.empty()) {
        root["image_library"] = spec.imageLibrary;
    }
    if (spec.definition) {
        json channels = json::array();
        for (auto it = all.begin(); it != all.end(); ++it) {
            channels.push_back({{"channel", {{"id", it.key()}, {"type", "float"}, {"value", it.value()}}}});
        }
        json material;
        material["id"] = "sphere";
        material["diffuse"] = {{"channel", {{"id", "diffuse"}, {"type", "float_color"}, {"value", {0.7529412, 0.7529412, 0.7529412}}}}};
        material["extra"] = json::array({json{{"type", "studio_material_channels"}, {"channels", channels}}});
        root["material_library"] = json::array({material});
    }
    json tracks = json::array();
    if (spec.full) {
        json dialed = all;
        dialed["diffuse"] = {0.7529412, 0.7529412, 0.7529412};
        for (auto it = spec.values.begin(); it != spec.values.end(); ++it) {
            dialed[it.key()] = it.value();
        }
        for (auto it = dialed.begin(); it != dialed.end(); ++it) {
            tracks.push_back(track(it.key(), "value", it.value()));
            const auto image = spec.images.find(it.key());
            // (A file goes out as image_file; an entry of the image library — by index or "#id" — as image.)
            const bool library = image != spec.images.end() &&
                                 (image->second.is_number() || (image->second.is_string() && image->second.get<std::string>().rfind("#", 0) == 0));
            tracks.push_back(track(it.key(), "image_file", image != spec.images.end() && !library ? image->second : json()));
            if (library) {
                tracks.push_back(track(it.key(), "image", image->second));
            }
        }
    } else {
        for (auto it = spec.values.begin(); it != spec.values.end(); ++it) {
            tracks.push_back(track(it.key(), "value", it.value()));
        }
        for (const auto& [setting, image] : spec.images) {
            tracks.push_back(track(setting, image.is_number() ? "image" : "image_file", image));
        }
    }
    root["scene"] = {{"materials", json::array({json{{"url", "#sphere"}}})}, {"animations", tracks}};
    return root.dump(1);
}

std::vector<std::uint8_t> bytesOf(const std::string& text) {
    return std::vector<std::uint8_t>(text.begin(), text.end());
}

/// @p text as a gzip stream (a preset is usually stored compressed; checktool_gzip.h).
std::vector<std::uint8_t> gzipped(const std::string& text) {
    return checktool::gzip(text);
}

struct Read {
    bool                 ok = false;
    ShaderPresetMaterial material;
    std::string          error;
};

Read read(const Spec& spec, const MaterialParams& standing = MaterialParams(), const pose::ShaderPresetMapMean& mean = {}) {
    Read r;
    r.ok = pose::readShaderPreset(bytesOf(presetText(spec)), standing, r.material, r.error, mean);
    return r;
}

const pose::ShaderPresetTexture* map(const ShaderPresetMaterial& m, MaterialMap slot) {
    for (const pose::ShaderPresetTexture& t : m.textures) {
        if (t.slot == slot) {
            return &t;
        }
    }
    return nullptr;
}

/// Whether the surface was read by merging its reflective layers into base color + metalness.
bool merged(const ShaderPresetMaterial& m) {
    return m.reading.rfind("merged", 0) == 0;
}

bool said(const ShaderPresetMaterial& m, const char* word) {
    for (const std::string& note : m.notes) {
        if (note.find(word) != std::string::npos) {
            return true;
        }
    }
    return false;
}

// --- The checks --------------------------------------------------------------------------------

void checkDocument() {
    Spec        spec;
    const std::string text = presetText(spec);
    check(pose::isShaderPreset(bytesOf(text)), "a shader preset is recognised");
    check(pose::isShaderPreset(gzipped(text)), "… and a gzip-compressed one");
    Spec other;
    other.type = "character";
    check(!pose::isShaderPreset(bytesOf(presetText(other))), "another kind of preset is not");
    check(!pose::isShaderPreset(bytesOf("not a document at all")), "nor is a file that is no document");

    ShaderPresetMaterial plain, packed;
    std::string          error;
    const bool           a = pose::readShaderPreset(bytesOf(text), MaterialParams(), plain, error);
    const bool           b = pose::readShaderPreset(gzipped(text), MaterialParams(), packed, error);
    check(a && b && plain.params.sameValues(packed.params) && plain.settings == packed.settings, "a compressed preset reads as the plain one does");
    check(a && !plain.partial && plain.settings >= 40, "a preset that names the whole shader is a full surface");
    check(a && plain.settings == static_cast<int>(defaults().size()) + 1 - 2, "bookkeeping settings are not counted");

    Read r = read(other);
    check(!r.ok && r.error.find("not a shader preset") != std::string::npos, "another kind of preset is refused, and said to be one");
    Spec zones;
    zones.type = "preset_material";
    r = read(zones);
    check(!r.ok && r.error.find("named surfaces") != std::string::npos, "a material preset of one object's surfaces is refused as that");
    ShaderPresetMaterial out;
    check(!pose::readShaderPreset(bytesOf("{ not json"), MaterialParams(), out, error) && !error.empty(), "broken text is refused with a reason");
    Spec foreign;
    foreign.standardShader = false;
    r = read(foreign);
    check(!r.ok && r.error.find("shader PoseStudio does not read") != std::string::npos, "a preset of another shader is refused as that");
    Spec empty;
    empty.full = false;
    r = read(empty);
    check(!r.ok, "a preset that sets nothing is refused");
}

/// A document whose parts are not what the format says they are: read or refused, with a
/// reason where refused, and never thrown out of the reader. (Each was read through and found
/// safe; these hold it.)
void checkMalformed() {
    const json whole = json::parse(presetText(Spec()));
    const auto reads = [](const json& document, ShaderPresetMaterial& out, std::string& error) {
        try {
            return pose::readShaderPreset(bytesOf(document.dump()), MaterialParams(), out, error) ? 1 : 0;
        } catch (...) {
            return -1; // thrown: what must not happen
        }
    };
    ShaderPresetMaterial plain, out;
    std::string          error;
    const bool           base = reads(whole, plain, error) == 1;

    // The scene's materials as something that is no list; the scene itself as no object.
    bool safe = base;
    for (const json& odd : {json("sphere"), json(7), json::object(), json()}) {
        json document = whole;
        document["scene"]["materials"] = odd;
        const int got = reads(document, out, error);
        safe = safe && got == 1 && out.params.sameValues(plain.params); // (the tracks still say the whole surface)
    }
    json noScene = whole;
    noScene["scene"] = json::array({1, 2, 3});
    const int sceneless = reads(noScene, out, error);
    check(safe && sceneless != -1 && (sceneless == 1 || !error.empty()),
          "a scene's materials that are no list are passed over (the tracks say the surface); a scene that is no object is read or refused, not thrown");

    // A map named by an index the image library does not have, or by none at all.
    bool noMap = base;
    for (const json& index : {json(99), json(-5), json(2147483647), json(std::int64_t(4294967296)), json(1.5), json(true)}) {
        Spec spec;
        spec.imageLibrary = json::array({json{{"id", "one"}, {"map", json::array({json{{"url", "/Runtime/Textures/T/one.jpg"}}})}}});
        json document = json::parse(presetText(spec));
        document["scene"]["animations"].push_back(track("diffuse", "image", index));
        const int got = reads(document, out, error);
        noMap = noMap && got == 1 && map(out, MaterialMap::BaseColor) == nullptr;
    }
    check(noMap, "a map named by an index the image library does not have (99, -5, two to the 32nd, a fraction, a switch) is no map");

    // Tracks with no keys, with keys of the wrong shape, with no url: passed over.
    json odd = whole;
    odd["scene"]["animations"].push_back(json{{"url", "name://@selection#materials:?diffuse/value"}});
    odd["scene"]["animations"].push_back(json{{"url", "name://@selection#materials:?diffuse/value"}, {"keys", json::array()}});
    odd["scene"]["animations"].push_back(json{{"url", "name://@selection#materials:?diffuse/value"}, {"keys", json::array({7})}});
    odd["scene"]["animations"].push_back(json{{"url", "name://@selection#materials:?diffuse/value"}, {"keys", json::array({json::array({0})})}});
    odd["scene"]["animations"].push_back(json{{"url", "name://@selection#materials:?diffuse/value"}, {"keys", "none"}});
    odd["scene"]["animations"].push_back(json{{"keys", json::array({json::array({0, 1.0})})}});
    odd["scene"]["animations"].push_back(json("not a track"));
    odd["scene"]["animations"].push_back(json{{"url", 12}, {"keys", json::array({json::array({0, 1.0})})}});
    const int tracks = reads(odd, out, error);
    check(base && tracks == 1 && out.params.sameValues(plain.params) && out.settings == plain.settings, "tracks with no keys, or keys of another shape, or no url are passed over");

    // Values of the wrong kind where a number or a color is expected: the setting's default.
    json wrong = whole;
    wrong["scene"]["animations"].push_back(track("Glossy Roughness", "value", "rough"));
    wrong["scene"]["animations"].push_back(track("diffuse", "value", json::array({0.5, "green"})));
    wrong["scene"]["animations"].push_back(track("Metallic Weight", "value", json::object()));
    const int kinds = reads(wrong, out, error);
    check(kinds == 1 && std::isfinite(out.params.roughness) && std::isfinite(out.params.metalness) && std::isfinite(out.params.baseColor.x),
          "a value of another kind than its setting's (text for a number, a short color) reads as no value");

    // The libraries as something else than lists.
    json libraries = whole;
    libraries["material_library"] = "none";
    libraries["image_library"] = 3;
    const int lib = reads(libraries, out, error);
    check(lib == 1 && out.params.sameValues(plain.params), "a material library and an image library that are no lists are passed over");
}

/// What a FILE is — the question a double-click in a library asks of every `.duf` before the
/// figure importer gets it (isShaderPresetFile), answered from the head of the file alone.
void checkSniff() {
    namespace fs = std::filesystem;
    const std::string text = presetText(Spec());
    Spec              figure;
    figure.type = "character";

    // The first lines decide: a document that names the type only further on is not one …
    const std::string late = std::string(5000, ' ') + text;
    check(pose::isShaderPreset(bytesOf(text)) && !pose::isShaderPreset(bytesOf(late)) && !pose::isShaderPreset(gzipped(late)),
          "the type is looked for in a document's first lines alone, plain or compressed");
    // … and one that names it there is, whatever follows and however much of it.
    const std::string large = text + std::string(std::size_t(24) << 20, ' ');
    const std::vector<std::uint8_t> packed = gzipped(large);
    check(pose::isShaderPreset(packed) && pose::isShaderPreset(bytesOf(large)), "a large document is told by its head (megabytes of it are not inflated to ask)");
    // The head of a file's BYTES is enough to ask with.
    std::vector<std::uint8_t> headOnly(packed.begin(), packed.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(packed.size(), 2048)));
    const std::vector<std::uint8_t> small = gzipped(text);
    check(pose::isShaderPreset(headOnly) && pose::isShaderPreset(std::vector<std::uint8_t>(small.begin(), small.begin() + static_cast<std::ptrdiff_t>(small.size() / 2))),
          "... and so is the first part of a compressed file");

    // A stream cut short, and one that is no stream: asked and read without anything thrown,
    // and the read says what is wrong.
    const std::vector<std::uint8_t> half(small.begin(), small.begin() + static_cast<std::ptrdiff_t>(small.size() / 2));
    std::vector<std::uint8_t>       noise = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff};
    for (int i = 0; i < 400; ++i) {
        noise.push_back(static_cast<std::uint8_t>((i * 197 + 91) & 0xff));
    }
    bool                 threw = false;
    bool                 noiseIsOne = true, halfRead = true, noiseRead = true;
    std::string          halfError, noiseError;
    ShaderPresetMaterial out;
    try {
        (void)pose::isShaderPreset(half);
        noiseIsOne = pose::isShaderPreset(noise);
        halfRead = pose::readShaderPreset(half, MaterialParams(), out, halfError);
        noiseRead = pose::readShaderPreset(noise, MaterialParams(), out, noiseError);
        (void)pose::isShaderPreset({});
        (void)pose::isShaderPreset({0x1f, 0x8b});
        (void)pose::isShaderPreset({0x1f, 0x8b, 8, 0x1c, 0, 0, 0, 0, 0, 0xff, 0xff, 0xff}); // (an extra field that runs past the end)
    } catch (...) {
        threw = true;
    }
    check(!threw && !noiseIsOne && !halfRead && !halfError.empty() && !noiseRead && !noiseError.empty(),
          "a compressed preset cut short, and noise behind a gzip header, are refused with a reason; nothing is thrown");

    // On disk: in a folder of this run's own, removed when the function returns.
    const checktool::TempDir run("shader-preset-check");
    const fs::path&          folder = run.path();
    const auto write = [&folder](const char* name, const std::vector<std::uint8_t>& bytes) {
        const fs::path file = folder / name;
        checktool::writeFile(file, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        return checktool::utf8(file);
    };
    const std::string preset = write("Gold Leaf.duf", gzipped(text));
    const std::string plain = write("plain.duf", bytesOf(text));
    const std::string big = write("big.duf", packed);
    const std::string character = write("character.duf", gzipped(presetText(figure)));
    const std::string nothing = write("empty.duf", {});
    bool onDisk = false, others = true;
    try {
        onDisk = pose::isShaderPresetFile(preset) && pose::isShaderPresetFile(plain) && pose::isShaderPresetFile(big);
        others = pose::isShaderPresetFile(character) || pose::isShaderPresetFile(nothing) || pose::isShaderPresetFile(folder.u8string()) ||
                 pose::isShaderPresetFile((folder / "no such file.duf").u8string());
    } catch (...) {
        threw = true;
    }
    check(onDisk, "a preset on disk is told as one: compressed, plain, and one far larger than what is read of it");
    check(!others && !threw, "a character's file, an empty file, a folder and a file that is not there are not, and nothing is thrown");
}

void checkMetallicRoughness() {
    Spec spec;
    spec.values = {{"diffuse", {0.7529412, 0.2, 0.2}}, {"Metallic Weight", 0.25}, {"Glossy Roughness", 0.4}};
    Read r = read(spec);
    const MaterialParams& m = r.material.params;
    check(r.ok && r.material.reading == "metallic/roughness", "metallicity / roughness is read as the material's own");
    check(about(m.baseColor, lin(0.7529412f), lin(0.2f), lin(0.2f)), "the base color comes out linear");
    check(about(m.metalness, 0.25f) && about(m.roughness, 0.4f), "metallic weight and roughness carry over");
    check(about(m.specular, 1.0f) && about(m.ior, 1.5f), "a reflectivity of a half is the standard dielectric");
    check(about(m.translucency, 0.0f) && about(m.topCoat, 0.0f) && about(m.transmission, 0.0f) && about(m.emission, 0.0f),
          "nothing the preset leaves off is switched on");
    check(about(m.lobeRatio, 1.0f), "the surface has one specular lobe");

    spec.values = {{"Glossy Reflectivity", 0.25}, {"Glossy Layered Weight", 0.5}, {"Glossy Color", {1.0, 0.5, 0.5}}};
    r = read(spec);
    check(r.ok && about(r.material.params.specular, 0.25f) && about(r.material.params.specularColor, 1.0f, lin(0.5f), lin(0.5f)),
          "a weaker glossy layer is a lower specular weight, its color the tint");
    spec.values = {{"Glossy Reflectivity", 1.0}};
    r = read(spec);
    check(r.ok && about(r.material.params.specular, 1.0f) && about(r.material.params.ior, 1.789f, 0.01f),
          "a reflectivity above a half raises the index");
    spec.values = {{"Glossy Layered Weight", 0.0}};
    r = read(spec);
    check(r.ok && about(r.material.params.specular, 0.0f), "a glossy layer switched off is a matte surface");
    spec.values = {{"Roughness Squared", false}, {"Glossy Roughness", 0.25}};
    r = read(spec);
    check(r.ok && about(r.material.params.roughness, 0.5f), "a roughness the shader does not square is the squared value");

    spec.values = {{"Normal Map", 2.5}, {"Bump Strength", 3.0}, {"Horizontal Tiles", 4.0}, {"Vertical Tiles", 2.0}, {"Horizontal Offset", 0.25},
                   {"Cutout Opacity", 0.8}, {"Glossy Roughness", 1.0}};
    spec.images = {{"diffuse", "/Runtime/Textures/T/color.jpg"},  {"Normal Map", "/Runtime/Textures/T/normal.jpg"},
                   {"Bump Strength", "/Runtime/Textures/T/bump.jpg"}, {"Glossy Roughness", "/Runtime/Textures/T/rough.jpg"},
                   {"Metallic Weight", "/Runtime/Textures/T/metal.jpg"}, {"Cutout Opacity", "/Runtime/Textures/T/cut.jpg"},
                   {"Glossy Layered Weight", "/Runtime/Textures/T/mask.jpg"}};
    r = read(spec);
    const ShaderPresetMaterial& t = r.material;
    check(r.ok && map(t, MaterialMap::BaseColor) && map(t, MaterialMap::BaseColor)->uri == "/Runtime/Textures/T/color.jpg", "the color map goes to Base Color");
    check(r.ok && map(t, MaterialMap::Normal) && about(t.params.normalStrength, 2.5f) && map(t, MaterialMap::Bump) && about(t.params.bumpStrength, 3.0f),
          "the normal and bump maps carry their strengths");
    check(r.ok && map(t, MaterialMap::Roughness) && !map(t, MaterialMap::Roughness)->inverted && map(t, MaterialMap::Metalness) &&
              map(t, MaterialMap::Opacity) && map(t, MaterialMap::SpecularMask),
          "the roughness, metallic, cutout and glossy-weight maps find their slots");
    check(r.ok && about(t.params.uvTiling.x, 4.0f) && about(t.params.uvTiling.y, 2.0f) && about(t.params.uvOffset.x, 0.25f) && about(t.params.opacity, 0.8f),
          "tiling, offset and opacity carry over");
    check(r.ok && t.notes.empty(), "a plain surface loses nothing");
}

void checkSpecularGlossiness() {
    Spec spec;
    spec.values = {{"Base Mixing", 1}, {"Glossiness", 0.7}};
    Read r = read(spec);
    check(r.ok && r.material.reading == "specular/glossiness" && about(r.material.params.metalness, 0.0f) && about(r.material.params.roughness, 0.3f),
          "specular / glossiness with the default specular is a dielectric, its roughness one less the glossiness");
    check(r.ok && about(r.material.params.ior, 1.525f, 0.02f) && about(r.material.params.specular, 1.0f), "… reflecting what the default specular says");

    spec.values = {{"Base Mixing", 1}, {"diffuse", {0.0, 0.0, 0.0}}, {"Glossy Specular", {1.0, 0.78, 0.34}}, {"Glossiness", 0.9}};
    r = read(spec);
    check(r.ok && merged(r.material) && r.material.params.metalness > 0.9f, "a bright specular color over black is a metal");
    check(r.ok && about(r.material.params.baseColor, 1.0f, lin(0.78f), lin(0.34f), 0.03f), "… in that color");
    check(r.ok && about(r.material.params.roughness, 0.1f) && said(r.material, "merged"), "… at the glossiness's roughness, and the merge is said");

    spec.values = {{"Base Mixing", 1}};
    spec.images = {{"Glossiness", "/Runtime/Textures/T/gloss.jpg"}};
    r = read(spec);
    check(r.ok && map(r.material, MaterialMap::Roughness) && map(r.material, MaterialMap::Roughness)->inverted && about(r.material.params.roughness, 1.0f),
          "a glossiness map is the roughness map read inverted");

    // "White × a map": only the map's mean says whether it is a metal.
    spec.values = {{"Base Mixing", 1}, {"diffuse", {0.0, 0.0, 0.0}}, {"Glossy Specular", {1.0, 1.0, 1.0}}};
    spec.images = {{"Glossy Specular", "/Runtime/Textures/T/spec.jpg"}};
    const auto dark = [](const std::string&, glm::vec3& mean) {
        mean = glm::vec3(0.04f);
        return true;
    };
    const auto bright = [](const std::string&, glm::vec3& mean) {
        mean = glm::vec3(0.9f, 0.7f, 0.3f);
        return true;
    };
    r = read(spec, MaterialParams(), dark);
    check(r.ok && about(r.material.params.metalness, 0.0f) && map(r.material, MaterialMap::SpecularColor), "a dark specular map is a dielectric's");
    r = read(spec, MaterialParams(), bright);
    check(r.ok && r.material.params.metalness > 0.9f && map(r.material, MaterialMap::BaseColor) &&
              map(r.material, MaterialMap::BaseColor)->uri == "/Runtime/Textures/T/spec.jpg" && about(r.material.params.baseColor, 1.0f, 1.0f, 1.0f, 0.05f),
          "a bright one is a metal's, and becomes its color map");
}

void checkWeighted() {
    Spec spec;
    spec.values = {{"Base Mixing", 2}, {"Diffuse Weight", 1.0}, {"Glossy Weight", 0.0}, {"diffuse", {0.5, 0.5, 0.5}}};
    Read r = read(spec);
    check(r.ok && about(r.material.params.metalness, 0.0f) && about(r.material.params.specular, 0.0f) && about(r.material.params.baseColor.x, lin(0.5f)),
          "weighted with no glossy weight is the diffuse alone");
    spec.values = {{"Base Mixing", 2}, {"Diffuse Weight", 0.0}, {"Glossy Weight", 1.0}, {"Glossy Color", {1.0, 0.78, 0.34}}, {"Glossy Roughness", 0.2}};
    r = read(spec);
    check(r.ok && r.material.params.metalness > 0.9f && about(r.material.params.baseColor, 1.0f, lin(0.78f), lin(0.34f), 0.03f) &&
              about(r.material.params.roughness, 0.2f),
          "weighted with the glossy layer alone is a metal in its color");
    spec.values = {{"Base Mixing", 2}, {"Diffuse Weight", 1.0}, {"Glossy Weight", 0.25}, {"Glossy Color", {0.5, 0.5, 0.5}}, {"diffuse", {0.8, 0.2, 0.2}}};
    spec.images = {{"diffuse", "/Runtime/Textures/T/color.jpg"}};
    r = read(spec);
    check(r.ok && about(r.material.params.metalness, 0.0f) && map(r.material, MaterialMap::BaseColor) &&
              map(r.material, MaterialMap::BaseColor)->uri == "/Runtime/Textures/T/color.jpg" && !merged(r.material) && r.material.notes.empty(),
          "a light glossy weight over a colored diffuse stays a dielectric with its color map, and nothing is said");
    check(r.ok && about(r.material.params.specular, 1.0f) && about(r.material.params.ior, 1.523f, 0.02f) &&
              about(r.material.params.baseColor.x, lin(0.8f) * 0.8f, 0.01f),
          "... reflecting what that weight reflects, the diffuse keeping its share");
    spec.images.clear();
    spec.values = {{"Base Mixing", 2}, {"Diffuse Weight", 1.0}, {"Glossy Weight", 0.05}, {"Glossy Color", {0.5, 0.5, 0.5}}};
    r = read(spec);
    check(r.ok && about(r.material.params.metalness, 0.0f) && r.material.params.specular < 0.3f && about(r.material.params.ior, 1.5f),
          "a faint glossy weight is a faint specular, not the standard one");
    spec.values = {{"Base Mixing", 2}, {"Diffuse Weight", 0.0}, {"Glossy Weight", 1.0}, {"Refraction Weight", 1.0}, {"Refraction Index", 1.46},
                   {"Glossy Roughness", 0.0}, {"Transmitted Color", {0.0, 0.0, 0.0}}};
    r = read(spec);
    check(r.ok && about(r.material.params.metalness, 0.0f) && about(r.material.params.transmission, 1.0f) && about(r.material.params.ior, 1.46f) &&
              about(r.material.params.specular, 1.0f) && about(r.material.params.roughness, 0.0f),
          "a refracting surface is glass in every mode: its glossy layer is the glass's own reflection");
    check(r.ok && about(r.material.params.transmissionColor, 1.0f, 1.0f, 1.0f) && about(r.material.params.transmissionDepth, 0.0f),
          "... and a black transmitted color absorbs nothing");
}

void checkCoatAndFlakes() {
    Spec spec;
    spec.values = {{"Top Coat Weight", 1.0}, {"Top Coat Layering Mode", 2}, {"Top Coat IOR", 1.6}, {"Top Coat Glossiness", 0.9}};
    Read r = read(spec);
    check(r.ok && about(r.material.params.topCoat, 1.0f) && about(r.material.params.coatIor, 1.6f, 0.01f) && about(r.material.params.topCoatRoughness, 0.1f) &&
              r.material.reading == "metallic/roughness",
          "a top coat with an index is a clear coat at that index");
    spec.values = {{"Top Coat Weight", 0.5}, {"Top Coat Layering Mode", 0}, {"Reflectivity", 0.5}, {"Top Coat Roughness", 0.3}};
    r = read(spec);
    check(r.ok && about(r.material.params.topCoat, 0.5f) && about(r.material.params.coatIor, 1.5f) && about(r.material.params.topCoatRoughness, 0.3f),
          "a top coat by reflectivity is the standard coat at its weight");
    spec.values = {{"Top Coat Weight", 0.2}, {"Top Coat Layering Mode", 1}};
    r = read(spec);
    check(r.ok && about(r.material.params.topCoat, 1.0f) && about(r.material.params.coatIor, 2.618f, 0.02f), "a lightly weighted coat becomes a coat of that reflectance");
    spec.values = {{"Top Coat Weight", 1.0}, {"Top Coat Layering Mode", 2}, {"Top Coat IOR", 300.0}, {"Top Coat Color", {1.0, 0.78, 0.34}},
                   {"diffuse", {0.0, 0.0, 0.0}}, {"Glossy Layered Weight", 0.0}, {"Top Coat Glossiness", 0.8}};
    r = read(spec);
    check(r.ok && merged(r.material) && r.material.params.metalness > 0.9f && about(r.material.params.topCoat, 0.0f) &&
              about(r.material.params.roughness, 0.2f),
          "a coat that reflects nearly everything, in a color, is merged as a metal at the coat's roughness");
    spec.values = {{"Top Coat Weight", 0.0}};
    r = read(spec);
    check(r.ok && about(r.material.params.topCoat, 0.0f), "no top coat is no coat");

    spec.values = {{"diffuse", {0.0, 0.0, 0.0}}, {"Glossy Layered Weight", 0.0}, {"Metallic Flakes Weight", 0.8}, {"Metallic Flakes Color", {0.9, 0.9, 0.9}}};
    r = read(spec);
    check(r.ok && r.material.params.metalness > 0.8f && r.material.params.roughness >= 0.3f && said(r.material, "flakes"),
          "metallic flakes become a metallic layer, never mirror-smooth, and the loss is said");
    spec.values = {{"Metallic Flakes Weight", 1.0}, {"Metallic Flakes Color", {0.03, 0.03, 0.03}}, {"Metallic Flakes Size", 0.0}};
    r = read(spec);
    check(r.ok && r.material.reading == "metallic/roughness" && about(r.material.params.baseColor.x, lin(0.7529412f)) && r.material.notes.empty(),
          "flakes of no size are no flakes");
}

void checkVolumeAndLight() {
    Spec spec;
    spec.values = {{"Refraction Weight", 1.0}, {"Refraction Index", 1.33}, {"Thin Walled", true}, {"Refraction Color", {0.5, 1.0, 0.5}}};
    Read r = read(spec);
    const MaterialParams* m = &r.material.params;
    check(r.ok && about(m->transmission, 1.0f) && about(m->ior, 1.33f) && m->thinWalled && about(m->transmissionColor, lin(0.5f), 1.0f, lin(0.5f)) &&
              about(m->transmissionDepth, 0.0f) && about(m->opacity, 1.0f),
          "a thin refracting surface transmits, tinted at the surface, and stays opaque to the cutout");
    spec.values = {{"Refraction Weight", 1.0}, {"Transmitted Color", {0.5, 0.8, 1.0}}, {"Transmitted Measurement Distance", 5.0}, {"Abbe", 40.0},
                   {"Share Glossy Inputs", false}, {"Refraction Roughness", 0.2}};
    r = read(spec);
    m = &r.material.params;
    check(r.ok && about(m->transmissionColor, lin(0.5f), lin(0.8f), 1.0f) && about(m->transmissionDepth, 0.05f) && about(m->dispersion, 0.5f) &&
              about(m->transmissionRoughness, 0.2f),
          "a solid tints by depth, disperses by its Abbe number, and keeps a transmission roughness of its own");

    spec.values = {{"Refraction Weight", 1.0}, {"SSS Amount", 1.0}, {"Transmitted Color", {0.6, 1.0, 0.7}}, {"Transmitted Measurement Distance", 20.0},
                   {"Scattering Measurement Distance", 20.0}, {"SSS Direction", 0.3}, {"Glossy Roughness", 0.2}};
    r = read(spec);
    m = &r.material.params;
    check(r.ok && about(m->transmission, 0.0f) && about(m->translucency, 1.0f) && about(m->baseColor, lin(0.6f), 1.0f, lin(0.7f)) &&
              about(m->subsurfaceRadius, 20.0f) && about(m->subsurfaceAnisotropy, 0.3f) && about(m->roughness, 0.2f),
          "a solid that scatters what it refracts is a subsurface solid in the volume's color, not glass");

    spec.values = {{"Translucency Weight", 0.4}, {"Translucency Color", {1.0, 0.5, 0.5}}, {"Backscattering Weight", 0.6}, {"Backscattering Roughness", 0.7},
                   {"Base Thin Film", 300.0}, {"Base Thin Film IOR", 1.4}};
    r = read(spec);
    m = &r.material.params;
    check(r.ok && about(m->translucency, 0.4f) && about(m->subsurfaceColor, 1.0f, lin(0.5f), lin(0.5f)), "translucency carries its weight and color");
    check(r.ok && about(m->sheen, 0.6f * 0.15f) && about(m->sheenRoughness, 0.7f), "backscattering is the sheen, at the share of it that looks alike");
    check(r.ok && about(m->thinFilm, 1.0f) && about(m->thinFilmThickness, 300.0f) && about(m->thinFilmIor, 1.4f), "a thin film's thickness switches it on");

    spec.values = {{"Emission Color", {1.0, 1.0, 1.0}}, {"Luminance", 5000.0}};
    r = read(spec);
    check(r.ok && about(r.material.params.emission, 5.0f, 0.02f) && about(r.material.params.emissionColor, 1.0f, 1.0f, 1.0f, 0.02f),
          "emission in candelas per square metre: a thousand is the engine's one");
    spec.values = {{"Emission Color", {1.0, 1.0, 1.0}}, {"Luminance", 5.0}, {"Luminance Units", 1}, {"Emission Temperature", 2700.0}};
    r = read(spec);
    check(r.ok && about(r.material.params.emission, 5.0f, 0.05f) &&
              r.material.params.emissionColor.x > r.material.params.emissionColor.z + 0.3f,
          "thousands of candelas are read as such, and a low temperature warms the color");
    spec.values = {{"Emission Color", {1.0, 1.0, 1.0}}, {"Luminance", 1600.0}, {"Luminance Units", 4}};
    r = read(spec);
    check(r.ok && r.material.params.emission > 1.0f && said(r.material, "lumens"), "a total in lumens is brought in for an assumed area, and said");
    spec.values = {{"Emission Color", {1.0, 1.0, 1.0}}, {"Luminance", 1500.0}, {"Luminance Units", 1}};
    r = read(spec);
    check(r.ok && about(r.material.params.emission, 100.0f) && said(r.material, "light source"), "a light source's emission stops at the top of the range, and that is said");
    spec.values = json::object();
    r = read(spec);
    check(r.ok && about(r.material.params.emission, 0.0f), "a black emission color is no emission");

    spec.values = {{"Displacement Strength", 2.0}, {"Minimum Displacement", -0.5}, {"Maximum Displacement", 1.5}, {"SubD Displacement Level", 3}};
    spec.images = {{"Displacement Strength", "/Runtime/Textures/T/height.jpg"}};
    r = read(spec);
    check(r.ok && about(r.material.params.displacementStrength, 4.0f) && about(r.material.params.displacementMidLevel, 0.25f) &&
              about(r.material.params.displacementSubdiv, 3.0f) && map(r.material, MaterialMap::Displacement),
          "displacement's lowest and highest become a strength and a mid level");

    Spec layered;
    layered.imageLibrary = json::array({json{{"name", "stack"}, {"map", json::array({json{{"url", "/Runtime/Textures/T/first.jpg"}}, json{{"url", "/Runtime/Textures/T/second.jpg"}}})}}});
    layered.images = {{"diffuse", 0}};
    r = read(layered);
    check(r.ok && map(r.material, MaterialMap::BaseColor) && map(r.material, MaterialMap::BaseColor)->uri == "/Runtime/Textures/T/first.jpg" && said(r.material, "layered"),
          "a map of layered images is its first image, and that is said");
    Spec byId;
    byId.imageLibrary = json::array({json{{"id", "other"}, {"map", json::array({json{{"url", "/Runtime/Textures/T/other.jpg"}}})}},
                                     json{{"id", "Knit 4B 4"}, {"map", json::array({json{{"label", "COLOR"}, {"color", {0.4, 0.1, 0.1}}},
                                                                                    json{{"url", "/Runtime/Textures/T/knit.jpg"}}})}}});
    byId.images = {{"diffuse", "#Knit%204B%204"}};
    r = read(byId);
    check(r.ok && map(r.material, MaterialMap::BaseColor) && map(r.material, MaterialMap::BaseColor)->uri == "/Runtime/Textures/T/knit.jpg",
          "an image named by its id in the image library is found, past a layer that is a flat color");
    byId.images = {{"diffuse", "#no%20such"}};
    r = read(byId);
    check(r.ok && map(r.material, MaterialMap::BaseColor) == nullptr, "an id the library does not have is no map");
}

/// What the reader holds itself to: the values within the material's ranges, and the text it
/// inflates within a ceiling.
void checkBounds() {
    // The tiling and the offsets are the file's own numbers: held like every reader's values.
    Spec wild;
    wild.values = {{"Horizontal Tiles", 1.0e30}, {"Vertical Tiles", -1.0e30}, {"Horizontal Offset", 3.0e9}, {"Vertical Offset", 0.25}};
    Read r = read(wild);
    check(r.ok && r.material.params.uvTiling.x == 1.0e6f && r.material.params.uvTiling.y == -1.0e6f && r.material.params.uvOffset.x == 1.0e6f &&
              r.material.params.uvOffset.y == 0.25f,
          "a whole surface's tiling and offsets are held to what the material holds (they went in as the file had them)");
    MaterialParams held = r.material.params;
    pose::clampMaterialParams(held);
    check(r.ok && held == r.material.params, "... and so is every other value: the hold changes nothing more");
    wild.full = false;
    wild.values = {{"Horizontal Tiles", 4.0e30}, {"Vertical Offset", -2.0e12}};
    r = read(wild);
    check(r.ok && r.material.partial && r.material.params.uvTiling.x == 1.0e6f && r.material.params.uvOffset.y == -1.0e6f, "a partial preset's likewise");
    // A sane preset is not touched by the hold.
    Spec sane;
    sane.values = {{"Horizontal Tiles", 6.0}, {"Vertical Tiles", 3.0}, {"Horizontal Offset", -0.5}, {"Glossy Roughness", 0.3}};
    r = read(sane);
    check(r.ok && r.material.params.uvTiling == glm::vec2(6.0f, 3.0f) && r.material.params.uvOffset.x == -0.5f && about(r.material.params.roughness, 0.3f),
          "a preset within the ranges reads as it did");

    // A mode or a unit that is no small number reads as the setting's first choice (no int holds
    // 1e30: converting it is undefined).
    Spec modes;
    modes.values = {{"Base Mixing", 1.0e30}, {"Top Coat Weight", 0.5}, {"Top Coat Layering Mode", -4.0e12}, {"Reflectivity", 0.5}, {"Emission Color", {1.0, 1.0, 1.0}},
                    {"Luminance", 2000.0}, {"Luminance Units", 9.0e20}};
    r = read(modes);
    check(r.ok && r.material.reading == "metallic/roughness" && about(r.material.params.topCoat, 0.5f) && about(r.material.params.coatIor, 1.5f) &&
              about(r.material.params.emission, 2.0f, 0.01f),
          "a mixing mode, a layering mode and a unit of 1e30 read as their first choices");
    modes.values = {{"Base Mixing", 1.4}, {"Glossiness", 0.75}};
    r = read(modes);
    check(r.ok && r.material.reading == "specular/glossiness" && about(r.material.params.roughness, 0.25f), "... and a mode a little off a whole number rounds to it, as before");

    // THE CEILING: a compressed stream of a few hundred kilobytes that inflates past it is
    // refused with its reason — without the text being made.
    std::vector<std::uint8_t> bomb;
    {
        const std::string big((std::size_t(256) << 20) + 4096, ' ');
        bomb = gzipped(big);
    }
    ShaderPresetMaterial     out;
    std::string              error;
    const bool               read256 = pose::readShaderPreset(bomb, MaterialParams(), out, error);
    check(bomb.size() < (std::size_t(1) << 20) && !read256 && error.find("too large") != std::string::npos,
          "a small compressed file that inflates past 256 MB of text is refused as too large");
    // ... while a large preset under the ceiling still reads (24 MB of padding before its end).
    Spec        plain;
    std::string padded = presetText(plain);
    padded.insert(padded.rfind('}'), std::string(std::size_t(24) << 20, ' '));
    check(pose::readShaderPreset(gzipped(padded), MaterialParams(), out, error) && !out.partial, "a large compressed preset under the ceiling reads");
    // A damaged stream keeps its own reason.
    auto cut = gzipped(presetText(plain));
    cut.resize(cut.size() / 2);
    check(!pose::readShaderPreset(cut, MaterialParams(), out, error) && error.find("too large") == std::string::npos && !error.empty(),
          "half a compressed preset is refused as unreadable, not as too large");
}

/// A setting's map by its TWO tracks (a file's path, an entry of the image library), in either
/// order. (presetText writes the path's track first and never both for one setting: these are
/// documents put together by hand.)
void checkImageTracks() {
    const auto document = [](const json& tracks, bool definitionMap) {
        json root;
        root["file_version"] = "0.6.0.0";
        root["asset_info"] = {{"id", "/Shader%20Presets/Test/Maps.duf"}, {"type", "preset_shader"}};
        root["image_library"] = json::array({json{{"id", "weave"}, {"map", json::array({json{{"url", "/Runtime/Textures/T/library.jpg"}}})}}});
        json normal = {{"id", "Normal Map"}, {"type", "float"}, {"value", 1.0}};
        if (definitionMap) {
            normal["image_file"] = "/Runtime/Textures/T/definition.jpg";
        }
        json material;
        material["id"] = "sphere";
        material["extra"] = json::array({json{{"type", "studio_material_channels"}, {"channels", json::array({json{{"channel", normal}}})}}});
        root["material_library"] = json::array({material});
        root["scene"] = {{"materials", json::array({json{{"url", "#sphere"}}})}, {"animations", tracks}};
        return bytesOf(root.dump(1));
    };
    const auto normalMap = [&](const json& tracks, bool definitionMap, std::string& uri) {
        ShaderPresetMaterial out;
        std::string          error;
        if (!pose::readShaderPreset(document(tracks, definitionMap), MaterialParams(), out, error) || !out.partial) {
            return false;
        }
        const pose::ShaderPresetTexture* t = map(out, MaterialMap::Normal);
        if (t == nullptr || out.textures.size() != 1) {
            return false;
        }
        uri = t->uri;
        return true;
    };
    const json  file = track("Normal Map", "image_file", "/Runtime/Textures/T/file.jpg");
    const json  noFile = track("Normal Map", "image_file", json());
    const json  entry = track("Normal Map", "image", 0);
    const json  noEntry = track("Normal Map", "image", json());
    const json  minusOne = track("Normal Map", "image", -1);
    std::string a, b;
    check(normalMap(json::array({noEntry, file}), false, a) && normalMap(json::array({file, noEntry}), false, b) && a == "/Runtime/Textures/T/file.jpg" && b == a,
          "a path and the other leaf's null: the path's map, whichever track comes first");
    check(normalMap(json::array({file, minusOne}), false, a) && a == "/Runtime/Textures/T/file.jpg", "... and with the library leaf at -1");
    check(normalMap(json::array({noFile, entry}), false, a) && normalMap(json::array({entry, noFile}), false, b) && a == "/Runtime/Textures/T/library.jpg" && b == a,
          "an entry of the image library and the path's null: the entry's image, in either order");
    check(normalMap(json::array({noFile, noEntry}), true, a) && a.empty() && normalMap(json::array({noFile}), true, b) && b.empty(),
          "both leaves null — or the one there is — still say \"no map\", over the shader definition's own");
    check(normalMap(json::array({file, entry}), false, a) && a == "/Runtime/Textures/T/library.jpg" && normalMap(json::array({entry, file}), false, b) &&
              b == "/Runtime/Textures/T/file.jpg",
          "two leaves that each name an image: the later one, as before");
}

/// A WEIGHT whose map is carried: the map's mean decides what the surface is, and is not in the
/// value the map then scales (it would count twice).
void checkWeightMaps() {
    // The mean of each map, as the application reads it off the image.
    const auto means = [](const std::string& uri, glm::vec3& mean) {
        mean = uri.find("label") != std::string::npos ? glm::vec3(0.7f) : uri.find("faint") != std::string::npos ? glm::vec3(0.3f) : glm::vec3(0.5f);
        return true;
    };
    // A bottle: clear glass under a label that masks it (the mask's mean 0.7).
    Spec bottle;
    bottle.values = {{"Refraction Weight", 1.0}, {"Refraction Index", 1.5}};
    bottle.images = {{"Refraction Weight", "/Runtime/Textures/T/label.jpg"}};
    Read r = read(bottle, MaterialParams(), means);
    check(r.ok && map(r.material, MaterialMap::TransmissionWeight) && map(r.material, MaterialMap::TransmissionWeight)->uri == "/Runtime/Textures/T/label.jpg" &&
              about(r.material.params.transmission, 1.0f, 1.0e-5f),
          "a refraction weight with a map: the value is the dial, the map is in its slot (the mean is not counted twice)");
    bottle.values = {{"Refraction Weight", 0.8}, {"Refraction Index", 1.5}};
    r = read(bottle, MaterialParams(), means);
    check(r.ok && about(r.material.params.transmission, 0.8f, 1.0e-5f) && about(r.material.params.ior, 1.5f) && about(r.material.params.specular, 1.0f),
          "... at the weight dialed, and it is glass by the mean (0.56: it refracts for the most part)");
    // The mean still DECIDES: a map that lets little through is no glass — and what little
    // passes is the dial's, under the map.
    bottle.values = {{"Refraction Weight", 1.0}, {"Refraction Index", 1.5}, {"Base Mixing", 2}, {"Diffuse Weight", 0.0}, {"Glossy Weight", 1.0}, {"Glossy Color", {1.0, 0.78, 0.34}}};
    bottle.images = {{"Refraction Weight", "/Runtime/Textures/T/faint.jpg"}};
    r = read(bottle, MaterialParams(), means);
    check(r.ok && merged(r.material) && r.material.params.metalness > 0.5f && about(r.material.params.transmission, 1.0f, 1.0e-5f),
          "a faint map (mean 0.3) leaves the glossy layer a reflector of its own — the decision is the mean's, the value the dial's");
    // Without a map nothing has changed: the value is the dial.
    Spec plain;
    plain.values = {{"Refraction Weight", 0.6}};
    r = read(plain, MaterialParams(), means);
    check(r.ok && about(r.material.params.transmission, 0.6f, 1.0e-6f) && map(r.material, MaterialMap::TransmissionWeight) == nullptr, "a refraction weight with no map is the weight");
    // A solid that scatters half of what it refracts, under a map: half the dial passes.
    Spec wax;
    wax.values = {{"Refraction Weight", 1.0}, {"SSS Amount", 0.5}, {"Transmitted Color", {0.9, 0.8, 0.6}}, {"Transmitted Measurement Distance", 2.0}};
    wax.images = {{"Refraction Weight", "/Runtime/Textures/T/label.jpg"}};
    r = read(wax, MaterialParams(), means);
    check(r.ok && about(r.material.params.transmission, 0.5f, 1.0e-5f) && about(r.material.params.translucency, 0.35f, 1.0e-4f),
          "... and of a solid that scatters half, half the dial passes (the scattered share stays the mean's)");

    // Specular / glossiness: the layered weight's map is carried as the specular mask.
    Spec masked;
    masked.values = {{"Base Mixing", 1}, {"Glossy Layered Weight", 1.0}};
    masked.images = {{"Glossy Layered Weight", "/Runtime/Textures/T/mask.jpg"}};
    const Read without = read(Spec{json{{"Base Mixing", 1}, {"Glossy Layered Weight", 1.0}}}, MaterialParams(), means);
    r = read(masked, MaterialParams(), means);
    check(r.ok && without.ok && map(r.material, MaterialMap::SpecularMask) && map(r.material, MaterialMap::SpecularMask)->uri == "/Runtime/Textures/T/mask.jpg" &&
              about(r.material.params.specular, without.material.params.specular, 1.0e-4f) && about(r.material.params.ior, without.material.params.ior, 1.0e-4f),
          "specular / glossiness with a layered-weight map (mean 0.5): the specular is what it is without the map, the map its mask");
    masked.values = {{"Base Mixing", 1}, {"Glossy Layered Weight", 0.5}, {"Glossy Specular", {0.2, 0.2, 0.2}}};
    r = read(masked, MaterialParams(), means);
    const Read half = read(Spec{json{{"Base Mixing", 1}, {"Glossy Layered Weight", 0.5}, {"Glossy Specular", {0.2, 0.2, 0.2}}}}, MaterialParams(), means);
    check(r.ok && half.ok && about(r.material.params.specular, half.material.params.specular, 1.0e-4f) && half.material.params.specular > 0.05f &&
              half.material.params.specular < 0.95f,
          "... at a weight of a half too (a specular between none and the standard one: the mean would have halved it again)");
    // Metallicity / roughness never had the mean in its value: unchanged with a map.
    Spec metalRough;
    metalRough.values = {{"Base Mixing", 0}, {"Glossy Layered Weight", 1.0}};
    metalRough.images = {{"Glossy Layered Weight", "/Runtime/Textures/T/mask.jpg"}};
    r = read(metalRough, MaterialParams(), means);
    const Read bare = read(Spec{json{{"Base Mixing", 0}, {"Glossy Layered Weight", 1.0}}}, MaterialParams(), means);
    check(r.ok && bare.ok && r.material.params.specular == bare.material.params.specular && r.material.params.ior == bare.material.params.ior,
          "metallicity / roughness with the same map reads as it did");
}

void checkPartial() {
    MaterialParams standing;
    standing.roughness = 0.123f;
    standing.metalness = 0.75f;
    standing.baseColor = glm::vec3(0.1f, 0.2f, 0.3f);

    Spec spec;
    spec.full = false;
    spec.values = {{"Horizontal Tiles", 6.0}, {"Vertical Tiles", 3.0}, {"Horizontal Offset", 0.0}, {"Vertical Offset", 0.5}, {"Tags", "tiling"}};
    Read r = read(spec, standing);
    check(r.ok && r.material.partial && r.material.settings == 4, "a preset that names a few settings is a partial one");
    check(r.ok && about(r.material.params.uvTiling.x, 6.0f) && about(r.material.params.uvTiling.y, 3.0f) && about(r.material.params.uvOffset.y, 0.5f),
          "it sets what it names");
    check(r.ok && about(r.material.params.roughness, 0.123f) && about(r.material.params.metalness, 0.75f) && about(r.material.params.baseColor, 0.1f, 0.2f, 0.3f) &&
              r.material.textures.empty(),
          "… and leaves the rest of the standing material, and every map, alone");

    spec.values = {{"Normal Map", 1.5}};
    spec.images = {{"Normal Map", "/Runtime/Textures/T/weave.jpg"}};
    r = read(spec, standing);
    check(r.ok && r.material.partial && r.material.textures.size() == 1 && map(r.material, MaterialMap::Normal) &&
              map(r.material, MaterialMap::Normal)->uri == "/Runtime/Textures/T/weave.jpg" && about(r.material.params.normalStrength, 1.5f),
          "a partial preset of one map names that slot alone");
    spec.values = json::object();
    spec.images = {{"Bump Strength", json()}};
    r = read(spec, standing);
    check(r.ok && r.material.textures.size() == 1 && map(r.material, MaterialMap::Bump) && map(r.material, MaterialMap::Bump)->uri.empty(),
          "a partial preset that says \"no map\" empties the slot");
    spec.images.clear();
    spec.values = {{"Glossiness", 0.8}};
    r = read(spec, standing);
    check(r.ok && about(r.material.params.roughness, 0.2f), "a partial glossiness is a roughness");
    // TWO DIALS FOR ONE QUANTITY, both named: read as a whole surface reads the pair.
    spec.values = {{"Glossiness", 0.7}, {"Glossy Roughness", 0.0}};
    r = read(spec, standing);
    check(r.ok && r.material.partial && about(r.material.params.roughness, 0.3f) && r.material.textures.empty(),
          "a partial preset that names a glossiness and the roughness at its unused 0: the glossiness counts (it made a mirror)");
    spec.values = {{"Glossiness", 0.2}, {"Glossy Roughness", 0.4}};
    r = read(spec, standing);
    check(r.ok && about(r.material.params.roughness, 0.4f), "... and a roughness above 0 counts over the glossiness, as in a whole surface");
    spec.values = {{"Glossiness", 0.7}, {"Glossy Roughness", 0.0}};
    spec.images = {{"Glossiness", "/Runtime/Textures/T/gloss.jpg"}, {"Glossy Roughness", json()}};
    r = read(spec, standing);
    check(r.ok && about(r.material.params.roughness, 1.0f) && r.material.textures.size() == 1 && map(r.material, MaterialMap::Roughness) &&
              map(r.material, MaterialMap::Roughness)->uri == "/Runtime/Textures/T/gloss.jpg" && map(r.material, MaterialMap::Roughness)->inverted,
          "... with a glossiness map: the roughness slot is named ONCE, the map read inverted at full strength");
    spec.images = {{"Glossiness", json()}, {"Glossy Roughness", json()}};
    r = read(spec, standing);
    check(r.ok && about(r.material.params.roughness, 0.3f) && r.material.textures.size() == 1 && map(r.material, MaterialMap::Roughness) &&
              map(r.material, MaterialMap::Roughness)->uri.empty(),
          "... both saying \"no map\": the slot is emptied once");
    spec.images.clear();
    spec.values = {{"Top Coat Glossiness", 0.9}, {"Top Coat Roughness", 0.0}};
    r = read(spec, standing);
    check(r.ok && about(r.material.params.topCoatRoughness, 0.1f), "the top coat's pair likewise");
    spec.values = {{"Top Coat Roughness", 0.35}};
    r = read(spec, standing);
    check(r.ok && about(r.material.params.topCoatRoughness, 0.35f), "one dial of a pair alone is read as before");
    spec.values = {{"Metallic Flakes Size", 0.01}, {"Metallic Flakes Density", 0.5}};
    r = read(spec, standing);
    check(!r.ok && r.error.find("Metallic Flakes Size") != std::string::npos, "a partial preset of settings with no equal is refused, naming them");
    spec.values = {{"Base Mixing", 0}, {"Glossy Roughness", 0.3}, {"Metallic Weight", 1.0}, {"diffuse", {1.0, 0.78, 0.34}}};
    r = read(spec, standing);
    check(r.ok && !r.material.partial && about(r.material.params.metalness, 1.0f) && about(r.material.params.roughness, 0.3f) &&
              about(r.material.params.topCoat, 0.0f),
          "a short preset that sets the base mixing mode is a whole surface, not a part of the standing one");
    spec.definition = false;
    spec.values = {{"Horizontal Tiles", 2.0}, {"Vertical Tiles", 2.0}};
    r = read(spec, standing);
    check(r.ok && r.material.partial && about(r.material.params.uvTiling.x, 2.0f), "a partial preset needs no shader definition");
}

// --- The report --------------------------------------------------------------------------------

/// Mean colors of the maps under a content root, decoded once each.
struct MapMeans {
    std::string                                 root;
    std::unordered_map<std::string, glm::vec3>  cache;
    std::unordered_map<std::string, bool>       known;

    bool operator()(const std::string& uri, glm::vec3& mean) {
        if (root.empty()) {
            return false;
        }
        if (const auto it = known.find(uri); it != known.end()) {
            mean = cache[uri];
            return it->second;
        }
        const std::string path = root + pose::urlDecode(uri);
        int               w = 0, h = 0, n = 0;
        unsigned char*    pixels = stbi_load(path.c_str(), &w, &h, &n, 3);
        bool              ok = false;
        if (pixels != nullptr && w > 0 && h > 0) {
            // (Every 8th texel each way is plenty for a mean.)
            double      sum[3] = {0.0, 0.0, 0.0};
            std::size_t count = 0;
            for (int y = 0; y < h; y += 8) {
                for (int x = 0; x < w; x += 8) {
                    const unsigned char* px = pixels + (static_cast<std::size_t>(y) * w + x) * 3;
                    for (int c = 0; c < 3; ++c) {
                        sum[c] += lin(px[c] / 255.0f);
                    }
                    ++count;
                }
            }
            mean = glm::vec3(sum[0] / count, sum[1] / count, sum[2] / count);
            ok = true;
        }
        stbi_image_free(pixels);
        cache[uri] = mean;
        known[uri] = ok;
        return ok;
    }
};

/// EVERY value of @p m at full precision, its maps with their files, and its notes in full: the
/// lines two builds of the reader are compared by (`--report-all`). The summary line above it
/// rounds to two decimals and shows fourteen values of some eighty; a change of the reader that
/// is meant to change nothing must leave THESE lines alike, byte for byte.
void printEveryValue(const ShaderPresetMaterial& m) {
    const MaterialParams& p = m.params;
    std::printf("  =");
    for (int i = 0; i < static_cast<int>(pose::MaterialField::Count); ++i) {
        const auto field = static_cast<pose::MaterialField>(i);
        if (field == pose::MaterialField::DoubleSided) {
            continue; // (printed at the line's end, where it stood before it was a field: two builds' reports compare byte for byte)
        }
        std::printf(" %s=%.9g", pose::materialFieldName(field), static_cast<double>(pose::materialFieldValue(p, field)));
    }
    for (int i = 0; i < static_cast<int>(pose::MaterialColor::Count); ++i) {
        const auto      which = static_cast<pose::MaterialColor>(i);
        const glm::vec3 c = pose::materialColorValue(p, which);
        std::printf(" %s=%.9g,%.9g,%.9g", pose::materialColorName(which), static_cast<double>(c.x), static_cast<double>(c.y), static_cast<double>(c.z));
    }
    // (The value no field stands for, and Double Sided.)
    std::printf(" transmissionroughness=%.9g doublesided=%d\n", static_cast<double>(p.transmissionRoughness), p.doubleSided ? 1 : 0);
    for (const pose::ShaderPresetTexture& t : m.textures) {
        std::printf("  = map %s%s <%s>\n", pose::materialMapName(t.slot), t.inverted ? " (inverted)" : "", t.uri.c_str());
    }
    for (const std::string& note : m.notes) {
        std::printf("  = note %s\n", note.c_str());
    }
}

int report(const std::string& target, const std::string& root, bool everyValue) {
    namespace fs = std::filesystem;
    std::vector<fs::path> files;
    std::error_code       ec;
    if (fs::is_directory(fs::u8path(target), ec)) {
        for (fs::recursive_directory_iterator it(fs::u8path(target), fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
            if (it->is_regular_file(ec)) {
                std::string ext = it->path().extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (ext == ".duf") {
                    files.push_back(it->path());
                }
            }
        }
        std::sort(files.begin(), files.end());
    } else {
        files.push_back(fs::u8path(target));
    }
    MapMeans                   means{root, {}, {}};
    std::map<std::string, int> tally;
    for (const fs::path& file : files) {
        const std::string name = fs::relative(file, fs::is_directory(fs::u8path(target), ec) ? fs::u8path(target) : file.parent_path(), ec).generic_u8string();
        // What the file is, by its head alone, as the application asks it of a double-clicked
        // `.duf` (a library holds tens of thousands of other presets, scenes and figures: read
        // whole only to be passed over, they made a report of one take most of an hour).
        const bool one = pose::isShaderPresetFile(file.u8string());
        std::error_code sizeError;
        if (!one && fs::file_size(file, sizeError) != 0 && !sizeError) {
            ++tally["not a shader preset"];
            continue;
        }
        std::vector<std::uint8_t> bytes;
        try {
            bytes = pose::readFileBytes(file.u8string()); // (an empty or unopenable file says so here)
        } catch (const std::exception& e) {
            std::printf("UNREADABLE | %s | %s\n", name.c_str(), e.what());
            ++tally["unreadable"];
            continue;
        }
        if (!one) {
            ++tally["not a shader preset"];
            continue;
        }
        ShaderPresetMaterial m;
        std::string          error;
        const bool           ok = pose::readShaderPreset(bytes, MaterialParams(), m, error, [&means](const std::string& uri, glm::vec3& mean) { return means(uri, mean); });
        if (!ok) {
            std::printf("REFUSED | %s | %.90s\n", name.c_str(), error.c_str());
            ++tally["refused: " + error.substr(0, 60)];
            continue;
        }
        const MaterialParams& p = m.params;
        std::string           maps;
        for (const pose::ShaderPresetTexture& t : m.textures) {
            maps += std::string(" ") + pose::materialMapName(t.slot) + (t.inverted ? "(inv)" : "") + (t.uri.empty() ? "=none" : "");
        }
        std::printf("%s | %s | %s n=%d | base %.2f %.2f %.2f metal %.2f rough %.2f spec %.2f ior %.2f | coat %.2f r%.2f ior %.2f | trans %.2f transl %.2f sheen %.2f emit "
                    "%.2f op %.2f tile %.1fx%.1f |%s | notes %zu\n",
                    m.partial ? "PARTIAL" : "FULL", name.c_str(), m.reading.c_str(), m.settings, p.baseColor.x, p.baseColor.y, p.baseColor.z, p.metalness,
                    p.roughness, p.specular, p.ior, p.topCoat, p.topCoatRoughness, p.coatIor, p.transmission, p.translucency, p.sheen, p.emission, p.opacity,
                    p.uvTiling.x, p.uvTiling.y, maps.c_str(), m.notes.size());
        if (everyValue) {
            printEveryValue(m);
        }
        ++tally[std::string(m.partial ? "partial" : "full: ") + (m.partial ? "" : m.reading)];
        for (const std::string& note : m.notes) {
            ++tally["note: " + note.substr(0, 50)];
        }
    }
    std::printf("\n== %zu files\n", files.size());
    for (const auto& [what, count] : tally) {
        std::printf("%6d  %s\n", count, what.c_str());
    }
    return 0;
}

/// What the tool says of itself: for --help, and for an argument it does not know.
const char* const kUsage =
    "usage: PoseStudioShaderPresetCheck                     the checks of the shader-preset reader (CTest shader-preset-check)\n"
    "       PoseStudioShaderPresetCheck --report <file|folder> [--root <content root>]\n"
    "                                                       what each preset reads as, one line each, and a tally\n"
    "       PoseStudioShaderPresetCheck --report-all <file|folder> [--root <content root>]\n"
    "                                                       the same, with every value at full precision: two builds\n"
    "                                                       of the reader are compared by it\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {{"--report", 1}, {"--report-all", 1}}, kUsage); code >= 0) {
        return code;
    }
    if (argc >= 3 && (std::string(argv[1]) == "--report" || std::string(argv[1]) == "--report-all")) {
        std::string root;
        for (int i = 3; i + 1 < argc; ++i) {
            if (std::string(argv[i]) == "--root") {
                root = argv[i + 1];
            }
        }
        return report(argv[2], root, std::string(argv[1]) == "--report-all");
    }
    checkDocument();
    checkMalformed();
    checkSniff();
    checkMetallicRoughness();
    checkSpecularGlossiness();
    checkWeighted();
    checkCoatAndFlakes();
    checkVolumeAndLight();
    checkBounds();
    checkImageTracks();
    checkWeightMaps();
    checkPartial();
    return checktool::finish();
}
